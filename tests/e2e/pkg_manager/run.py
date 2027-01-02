#!/usr/bin/env python3
"""End-to-end package-manager corpus (v0.16.25).

CTest passes the real ncc, nvm and npkg. Every project, registry and
store lives below one isolated scratch directory, and NLANG_REGISTRY is
stripped from every child environment, so no ambient registry can leak
into a scenario. Each scenario runs the author loop with the real tools
- a project with declared dependencies consumes its own lock to build,
so dep-carrying libraries install before they publish - and main()
aggregates the per-scenario booleans into one exit code.

Scenarios (docs/dev/package_manager_design.md section 5):
  1 publish_install_run  transitive closure with only the top declared
  2 narrowing            a pin narrows a caret to the older version
  3 conflict             disjoint ranges name both requirers
  4 stale_lock           edited dependencies refuse to build
  5 idempotent           a repeat install changes no bytes
  6 publish_dup          a published version is immutable
  7 nvm_lock             nvm runs the artifact through the store
  8 multi_registry       the first registry wins the same version
  9 upgrade              a re-install jumps to the newer version
 10 wrong_slot           a hand-copied slot fails the identity check
"""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

COMMAND_TIMEOUT_SECONDS = 60


class CorpusFailure(RuntimeError):
    pass


def normalized_path(path):
    return str(Path(path).resolve()).replace('\\', '/')


def write_text(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('w', encoding='utf-8', newline='\n') as stream:
        stream.write(text)


def write_project(root, name, sources, version=None, dependencies=()):
    """Write one .nproj. version=None builds without a manifest member;
    dependencies are (name, range) rows of the <Dependencies> block."""
    version_attr = f' version="{version}"' if version else ''
    source_rows = ''.join(f'<File path="{s}"/>' for s in sources)
    dep_rows = ''.join(
        f'<Dep name="{n}" range="{r}"/>' for n, r in dependencies)
    deps_block = (f'  <Dependencies>{dep_rows}</Dependencies>\n'
                  if dependencies else '')
    path = root / f'{name}.nproj'
    write_text(
        path,
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        f'<Project name="{name}"{version_attr}>\n'
        f'  <Sources>{source_rows}</Sources>\n'
        f'{deps_block}'
        '</Project>\n')
    return path


def invoke(args, expected=0, env_extra=None):
    #NLANG_REGISTRY is dropped from every child environment: an ambient
    #registry would inject phantom packages into every scenario. The
    #store and -I layers outrank NLANG_PATH, so that one stays ambient.
    environment = dict(os.environ)
    environment.pop('NLANG_REGISTRY', None)
    if env_extra:
        environment.update(env_extra)
    result = subprocess.run(
        [normalized_path(arg) if isinstance(arg, Path) else str(arg)
         for arg in args],
        capture_output=True,
        text=True,
        timeout=COMMAND_TIMEOUT_SECONDS,
        env=environment)
    if result.returncode != expected:
        raise CorpusFailure(
            f"command returned {result.returncode}, expected {expected}:\n"
            f"  {' '.join(str(arg) for arg in args)}\n"
            f"stdout:\n{result.stdout}\n"
            f"stderr:\n{result.stderr}")
    return result


def build_package(ncc, project, output):
    output.parent.mkdir(parents=True, exist_ok=True)
    invoke([ncc, 'build', '-p', project, '-o', output])


def publish(npkg, package, registry):
    return invoke([npkg, 'publish', package, '--registry', registry])


def install(npkg, project, registries, expected=0):
    args = [npkg, 'install', '-p', project]
    for registry in registries:
        args.extend(['--registry', registry])
    return invoke(args, expected=expected)


def make_library(root, name, version, sources, dependencies=()):
    for relative_path, source in sources.items():
        write_text(root / relative_path, source)
    return write_project(
        root, name, sources.keys(), version=version,
        dependencies=dependencies)


def make_app(root, name, source, dependencies):
    write_text(root / 'main.n', source)
    return write_project(root, name, ['main.n'], dependencies=dependencies)


def build_and_publish(ncc, npkg, project, registry, out, own_registries=()):
    """The author loop for one library. A project with declared
    dependencies consumes its own lock at build time, so dep-carrying
    libraries install first; then the .npkg builds and publishes."""
    if own_registries:
        install(npkg, project, own_registries)
    package = out / f'{project.stem}.npkg'
    build_package(ncc, project, package)
    publish(npkg, package, registry)
    return package


def lock_text(project_dir):
    return (project_dir / 'nlang.lock').read_text(encoding='utf-8')


def store_file(project_dir, name, version):
    return (project_dir / 'packages' / name / version
            / f'{name}-{version}.npkg')


def scenario_publish_install_run(ncc, nvm, npkg, root):
    """The app declares only libfoo; libfoo's own dependency on libbar
    still lands in the lock and the store, and the built app prints the
    value that only the transitive unit can produce."""
    registry = root / 'registry'
    out = root / 'out'

    libbar = make_library(
        root / 'libbar', 'libbar', '1.0.0',
        {'libbar.n': 'int libbar_value() { return 7; }\n'})
    build_and_publish(ncc, npkg, libbar, registry, out)

    libfoo = make_library(
        root / 'libfoo', 'libfoo', '1.0.0',
        {'libfoo.n': 'import libbar;\n'
                     'int libfoo_value() { return 3 + libbar.libbar_value(); }\n'},
        dependencies=[('libbar', '^1.0.0')])
    build_and_publish(ncc, npkg, libfoo, registry, out,
                      own_registries=[registry])

    app = make_app(
        root / 'app', 'app',
        'import io;\n'
        'import libfoo;\n'
        'int main() { io.printLine(libfoo.libfoo_value()); return 0; }\n',
        dependencies=[('libfoo', '^1.0.0')])
    result = install(npkg, app, [registry])
    report = result.stdout
    if 'libfoo 1.0.0' not in report or 'direct' not in report:
        raise CorpusFailure(f'direct libfoo row missing:\n{report}')
    if 'libbar 1.0.0' not in report or 'transitive' not in report:
        raise CorpusFailure(f'transitive libbar row missing:\n{report}')
    lock = lock_text(root / 'app')
    if 'name="libbar"' not in lock:
        raise CorpusFailure(f'transitive package missing from lock:\n{lock}')

    run_out = root / 'run'
    #The app artifact goes to a dir with NO library archives: with the
    #build artifacts of libfoo/libbar still in out/, a bare run would
    #resolve them from the module dir and the lock would never be
    #exercised. Here the run needs the lock's store, and a bare run
    #fails by design.
    app_package = run_out / 'app.npkg'
    build_package(ncc, app, app_package)
    invoke([ncc, 'run', app_package], expected=1)
    run = invoke(
        [ncc, 'run', app_package, '--lock', root / 'app' / 'nlang.lock'])
    if run.stdout.strip() != '10':
        raise CorpusFailure(f'app printed {run.stdout!r}, expected 10')
    return True


def scenario_narrowing(ncc, nvm, npkg, root):
    """base 1.3.0 and 1.9.0 are published; a wants ^1.2.0 (which alone
    would take 1.9.0), b pins 1.3.0 - the app's lock lands on 1.3.0."""
    registry = root / 'registry'
    out = root / 'out'

    base = make_library(
        root / 'base', 'base', '1.3.0',
        {'base.n': 'int base_value() { return 1; }\n'})
    build_and_publish(ncc, npkg, base, registry, out)
    write_project(root / 'base', 'base', ['base.n'], version='1.9.0')
    build_and_publish(
        ncc, npkg, root / 'base' / 'base.nproj', registry, out)

    project_a = make_library(
        root / 'a', 'a', '1.0.0',
        {'a.n': 'int a_value() { return 1; }\n'},
        dependencies=[('base', '^1.2.0')])
    build_and_publish(ncc, npkg, project_a, registry, out,
                      own_registries=[registry])
    project_b = make_library(
        root / 'b', 'b', '1.0.0',
        {'b.n': 'int b_value() { return 1; }\n'},
        dependencies=[('base', '1.3.0')])
    build_and_publish(ncc, npkg, project_b, registry, out,
                      own_registries=[registry])

    app = make_app(
        root / 'app', 'app', 'int main() { return 0; }\n',
        dependencies=[('a', '^1.0.0'), ('b', '^1.0.0')])
    install(npkg, app, [registry])
    lock = lock_text(root / 'app')
    if 'name="base" version="1.3.0"' not in lock:
        raise CorpusFailure(f'base not pinned to 1.3.0:\n{lock}')
    if '1.9.0' in lock:
        raise CorpusFailure(f'base 1.9.0 leaked into the lock:\n{lock}')
    return True


def scenario_conflict(ncc, nvm, npkg, root):
    """a wants x ^1.0.0 and b wants x ^2.0.0: no x satisfies both, and
    the failure names both requirers with their ranges."""
    registry = root / 'registry'
    out = root / 'out'

    make_library(
        root / 'x', 'x', '1.0.0', {'x.n': 'int x_value() { return 1; }\n'})
    build_and_publish(
        ncc, npkg, root / 'x' / 'x.nproj', registry, out)
    write_project(root / 'x', 'x', ['x.n'], version='2.0.0')
    build_and_publish(
        ncc, npkg, root / 'x' / 'x.nproj', registry, out)

    project_a = make_library(
        root / 'a', 'a', '1.0.0',
        {'a.n': 'int a_value() { return 1; }\n'},
        dependencies=[('x', '^1.0.0')])
    build_and_publish(ncc, npkg, project_a, registry, out,
                      own_registries=[registry])
    project_b = make_library(
        root / 'b', 'b', '1.0.0',
        {'b.n': 'int b_value() { return 1; }\n'},
        dependencies=[('x', '^2.0.0')])
    build_and_publish(ncc, npkg, project_b, registry, out,
                      own_registries=[registry])

    app = make_app(
        root / 'app', 'app', 'int main() { return 0; }\n',
        dependencies=[('a', '^1.0.0'), ('b', '^1.0.0')])
    result = install(npkg, app, [registry], expected=1)
    text = result.stdout + result.stderr
    for needle in ("'x'", 'a@1.0.0 wants ^1.0.0', 'b@1.0.0 wants ^2.0.0'):
        if needle not in text:
            raise CorpusFailure(
                f'conflict report does not name {needle!r}:\n{text}')
    return True


def scenario_stale_lock(ncc, nvm, npkg, root):
    """After install, the app builds; editing the declared range leaves
    the lock stale, and the next build refuses with the npkg install
    pointer instead of compiling against a half-closed closure."""
    registry = root / 'registry'
    out = root / 'out'

    make_library(
        root / 'lib', 'lib', '1.0.0',
        {'lib.n': 'int lib_value() { return 5; }\n'})
    build_and_publish(ncc, npkg, root / 'lib' / 'lib.nproj', registry, out)

    app = make_app(
        root / 'app', 'app',
        'import io;\n'
        'import lib;\n'
        'int main() { io.printLine(lib.lib_value()); return 0; }\n',
        dependencies=[('lib', '^1.0.0')])
    install(npkg, app, [registry])
    build_package(ncc, app, out / 'app.npkg')

    write_project(
        root / 'app', 'app', ['main.n'],
        dependencies=[('lib', '^2.0.0')])
    result = invoke(
        [ncc, 'build', '-p', app, '-o', out / 'app.npkg'], expected=1)
    if 'npkg install' not in result.stderr:
        raise CorpusFailure(
            f'stale-lock failure does not point at npkg install:\n'
            f'{result.stderr}')
    return True


def scenario_idempotent(ncc, nvm, npkg, root):
    """A second install re-resolves and rewrites the same bytes: the
    lock and the store files are unchanged."""
    registry = root / 'registry'
    out = root / 'out'

    make_library(
        root / 'lib', 'lib', '1.0.0',
        {'lib.n': 'int lib_value() { return 5; }\n'})
    build_and_publish(ncc, npkg, root / 'lib' / 'lib.nproj', registry, out)

    app = make_app(
        root / 'app', 'app', 'int main() { return 0; }\n',
        dependencies=[('lib', '^1.0.0')])
    app_dir = root / 'app'
    install(npkg, app, [registry])
    lock_before = (app_dir / 'nlang.lock').read_bytes()
    store_before = store_file(app_dir, 'lib', '1.0.0').read_bytes()

    install(npkg, app, [registry])
    lock_after = (app_dir / 'nlang.lock').read_bytes()
    store_after = store_file(app_dir, 'lib', '1.0.0').read_bytes()
    if lock_before != lock_after:
        raise CorpusFailure(
            f'repeat install changed the lock:\n{lock_before!r}\n{lock_after!r}')
    if store_before != store_after:
        raise CorpusFailure('repeat install changed the store file bytes')
    return True


def scenario_publish_dup(ncc, nvm, npkg, root):
    """Publishing the same name@version twice is refused: versions are
    immutable."""
    registry = root / 'registry'
    out = root / 'out'

    make_library(
        root / 'lib', 'lib', '1.0.0',
        {'lib.n': 'int lib_value() { return 5; }\n'})
    package = out / 'lib.npkg'
    build_package(ncc, root / 'lib' / 'lib.nproj', package)
    publish(npkg, package, registry)
    result = invoke(
        [npkg, 'publish', package, '--registry', registry], expected=1)
    if 'already published' not in result.stderr:
        raise CorpusFailure(
            f'duplicate publish does not say already published:\n'
            f'{result.stderr}')
    return True


def scenario_nvm_lock(ncc, nvm, npkg, root):
    """nvm runs the built artifact out-of-process with --lock: the
    store dirs enter the search path and the app prints its value."""
    registry = root / 'registry'
    out = root / 'out'

    make_library(
        root / 'libone', 'libone', '1.0.0',
        {'libone.n': 'int one_value() { return 21; }\n'})
    build_and_publish(
        ncc, npkg, root / 'libone' / 'libone.nproj', registry, out)

    app = make_app(
        root / 'app', 'app',
        'import io;\n'
        'import libone;\n'
        'int main() { io.printLine(libone.one_value()); return 0; }\n',
        dependencies=[('libone', '^1.0.0')])
    install(npkg, app, [registry])
    run_out = root / 'run'
    #out/ still holds libone.npkg from the publish step; built there,
    #the artifact would resolve libone from its own module dir and the
    #lock would never be exercised. A clean dir makes the bare run fail
    #by design and puts the store on the path only through --lock.
    app_package = run_out / 'app.npkg'
    build_package(ncc, app, app_package)
    invoke([nvm, app_package], expected=1)
    run = invoke(
        [nvm, app_package, '--lock', root / 'app' / 'nlang.lock'])
    if run.stdout.strip() != '21':
        raise CorpusFailure(f'nvm printed {run.stdout!r}, expected 21')
    glued = invoke(
        [nvm, app_package, f'--lock={root / "app" / "nlang.lock"}'])
    if glued.stdout.strip() != '21':
        raise CorpusFailure(
            f'nvm --lock= glued form printed {glued.stdout!r}, expected 21')
    return True


def scenario_multi_registry(ncc, nvm, npkg, root):
    """Two registries offer y 1.0.0 with different bytes: the first
    flag wins, the lock records its origin and the app prints its
    value."""
    registry_a = root / 'registry_a'
    registry_b = root / 'registry_b'
    out = root / 'out'

    make_library(
        root / 'ya', 'y', '1.0.0',
        {'y.n': 'int y_value() { return 10; }\n'})
    build_and_publish(
        ncc, npkg, root / 'ya' / 'y.nproj', registry_a, out)
    make_library(
        root / 'yb', 'y', '1.0.0',
        {'y.n': 'int y_value() { return 20; }\n'})
    build_and_publish(
        ncc, npkg, root / 'yb' / 'y.nproj', registry_b, out)

    app = make_app(
        root / 'app', 'app',
        'import io;\n'
        'import y;\n'
        'int main() { io.printLine(y.y_value()); return 0; }\n',
        dependencies=[('y', '^1.0.0')])
    install(npkg, app, [registry_a, registry_b])
    lock = lock_text(root / 'app')
    if normalized_path(registry_a) not in lock:
        raise CorpusFailure(f'lock origin is not registry A:\n{lock}')
    if normalized_path(registry_b) in lock:
        raise CorpusFailure(f'lock origin names registry B:\n{lock}')

    build_package(ncc, app, out / 'app.npkg')
    run = invoke(
        [ncc, 'run', out / 'app.npkg', '--lock', root / 'app' / 'nlang.lock'])
    if run.stdout.strip() != '10':
        raise CorpusFailure(
            f'app printed {run.stdout!r}, expected registry A value 10')
    return True


def scenario_upgrade(ncc, nvm, npkg, root):
    """A re-install after a new version is published jumps the lock to
    the highest satisfying version."""
    registry = root / 'registry'
    out = root / 'out'

    make_library(
        root / 'z', 'z', '1.0.0', {'z.n': 'int z_value() { return 1; }\n'})
    build_and_publish(ncc, npkg, root / 'z' / 'z.nproj', registry, out)

    app = make_app(
        root / 'app', 'app', 'int main() { return 0; }\n',
        dependencies=[('z', '^1.0.0')])
    install(npkg, app, [registry])
    lock_before = lock_text(root / 'app')
    if 'name="z" version="1.0.0"' not in lock_before:
        raise CorpusFailure(f'first install did not pin z 1.0.0:\n'
                            f'{lock_before}')

    write_project(root / 'z', 'z', ['z.n'], version='1.5.0')
    build_and_publish(ncc, npkg, root / 'z' / 'z.nproj', registry, out)
    install(npkg, app, [registry])
    lock_after = lock_text(root / 'app')
    if 'name="z" version="1.5.0"' not in lock_after:
        raise CorpusFailure(f're-install did not jump to z 1.5.0:\n'
                            f'{lock_after}')
    return True


def scenario_wrong_slot(ncc, nvm, npkg, root):
    """A z 1.0.0 file hand-copied into the 1.6.0 slot is caught by the
    identity check: the failure names both the expected and the
    embedded identity."""
    registry = root / 'registry'
    out = root / 'out'

    make_library(
        root / 'z', 'z', '1.0.0', {'z.n': 'int z_value() { return 1; }\n'})
    package = out / 'z.npkg'
    build_package(ncc, root / 'z' / 'z.nproj', package)
    #Hand-poison the 1.6.0 slot: same registry layout, wrong bytes.
    slot_dir = registry / 'z' / '1.6.0'
    slot_dir.mkdir(parents=True, exist_ok=True)
    (slot_dir / 'z-1.6.0.npkg').write_bytes(package.read_bytes())

    app = make_app(
        root / 'app', 'app', 'int main() { return 0; }\n',
        dependencies=[('z', '^1.6.0')])
    result = install(npkg, app, [registry], expected=1)
    text = result.stdout + result.stderr
    for needle in ('identity mismatch', 'z@1.6.0', 'z@1.0.0'):
        if needle not in text:
            raise CorpusFailure(
                f'identity check does not name {needle!r}:\n{text}')
    return True


def scenario_list_no_lock(ncc, nvm, npkg, root):
    """npkg list before the first install fails, and the error names
    the remedy: the manual's list section promises the missing-lock
    error points at install."""
    registry = root / 'registry'
    out = root / 'out'
    lib = make_library(
        root / 'lib', 'lib', '1.0.0',
        {'lib.n': 'int lib_value() { return 7; }\n'})
    build_and_publish(ncc, npkg, lib, registry, out)
    app = make_app(
        root / 'app', 'app', 'int main() { return 0; }\n',
        dependencies=[('lib', '^1.0.0')])
    run = invoke([npkg, 'list', '-p', app], expected=1)
    if 'run npkg install' not in run.stderr:
        raise CorpusFailure(
            f'list error lacks the install guidance:\n{run.stderr!r}')
    return True


SCENARIOS = [
    ('publish_install_run', scenario_publish_install_run),
    ('narrowing', scenario_narrowing),
    ('conflict', scenario_conflict),
    ('stale_lock', scenario_stale_lock),
    ('idempotent', scenario_idempotent),
    ('publish_dup', scenario_publish_dup),
    ('nvm_lock', scenario_nvm_lock),
    ('multi_registry', scenario_multi_registry),
    ('upgrade', scenario_upgrade),
    ('wrong_slot', scenario_wrong_slot),
    ('list_no_lock', scenario_list_no_lock),
]


def run_scenario(name, scenario, tools, scratch_root):
    """One scenario in its own tree below the scratch root; returns the
    scenario's boolean."""
    with tempfile.TemporaryDirectory(
            prefix=f'pkg_manager_{name}_', dir=scratch_root) as temp:
        try:
            passed = scenario(*tools, Path(temp))
        except (CorpusFailure, subprocess.TimeoutExpired) as error:
            print(f'pkg_manager {name} FAILED:\n{error}')
            return False
    print(f'pkg_manager {name} passed')
    return bool(passed)


def main():
    if len(sys.argv) != 5:
        print(f'usage: {Path(sys.argv[0]).name} <ncc> <nvm> <npkg> '
              f'<scratch-root>')
        return 2
    tools = tuple(normalized_path(argument) for argument in sys.argv[1:4])
    scratch_root = Path(sys.argv[4]).resolve()
    scratch_root.mkdir(parents=True, exist_ok=True)
    failures = [
        name for name, scenario in SCENARIOS
        if not run_scenario(name, scenario, tools, scratch_root)]
    if failures:
        print('pkg_manager FAILED scenarios: ' + ', '.join(failures))
        return 1
    print('pkg_manager passed (10 scenarios)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
