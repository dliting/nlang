#Unit tests for the e2e runner's stale-artifact refusal
#(_fail_on_stale_tools): the stdlib package half. The tree's generated
#projects name the package set, so a project without its package is
#refused by name (every import of that domain would otherwise fail at
#load time and read as a test-content bug), and each package is judged
#on its own stamp against ncc and the repo's newest stdlib source (the
#2026-10-31 lesson: a full sweep ran green against a stale package).
#The function only stats the tools, never runs them, so empty
#placeholder files laid out like a build root are enough; stamps are
#pinned with os.utime, never by sleeping. A nested stub pair pins the
#fourth D-8 location: a two-level-deep source (stdlib/web/form/body.n)
#joins the same bound set once the recursive packaging puts one in play.
import os
import sys

import pytest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import run_e2e_tests as runner

#Pinned stamps on one timeline: a package at PACKAGE_STAMP is older than
#a source at NEW_SOURCE_STAMP and newer than one at OLD_SOURCE_STAMP;
#REBUILT_PACKAGE_STAMP is a package repacked past that same edit.
EPOCH = 1
PACKAGE_STAMP = 1000
NEW_SOURCE_STAMP = 2000
OLD_SOURCE_STAMP = 500
REBUILT_PACKAGE_STAMP = 3000


def pin(path, stamp):
    os.utime(str(path), (stamp, stamp))


def make_tree(root, packages, missing=()):
    """Placeholder tools in the build-root layout the guard derives the
    stdlib dir from, a generated project per named domain, and a package
    per domain except those in `missing`, written last (fresh). Returns
    {tool: path}."""
    tools = {}
    for tool in ('ncc', 'nvm', 'ndb'):
        path = root / 'src' / 'tools' / tool / 'Release' / f'{tool}.cmd'
        path.parent.mkdir(parents=True)
        path.write_text('stub', encoding='utf-8')
        tools[tool] = str(path)
    #v0.16.29: the build root now derives from the loader-order native
    #locator (design §2.3), which anchors on a dir that judges an
    #artifact — this is a build-root layout, so it plants one fresh
    #native module, written LAST like the packages (no pin: the native
    #arm judges it against real or repo-local native sources, and the
    #fixture philosophy here is fresh-by-write-order; src/native is
    #empty locally, so the package half below is what judges).
    native_cfg = root / 'native' / 'Release'
    native_cfg.mkdir(parents=True)
    (native_cfg / runner.NATIVE_ARTIFACT_PATTERN.replace(
        '*', 'net')).write_text('stub', encoding='utf-8')
    (root / 'stdlib').mkdir(exist_ok=True)
    for domain in packages:
        (root / 'stdlib' / f'{domain}.nproj').write_text(
            '<Project/>', encoding='utf-8')
    for domain in packages:
        if domain not in missing:
            (root / 'stdlib' / f'{domain}.npkg').write_text(
                'stub package', encoding='utf-8')
    return tools


def refuse(tools):
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])
    assert exit_info.value.code == 2


def test_fresh_domain_packages_pass(tmp_path):
    tools = make_tree(tmp_path, ('io', 'web'))
    runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])


def test_project_without_its_package_is_refused(tmp_path, capsys):
    tools = make_tree(tmp_path, ('io', 'web'), missing=('web',))
    refuse(tools)
    out = capsys.readouterr().out
    assert 'web.npkg' in out
    assert 'nlang_stdlib_package' in out
    assert 'io.npkg' not in out


def test_stale_package_is_refused_with_its_bound(tmp_path, capsys):
    #Each package is judged on its own stamp: the fresh sibling is not
    #named, the stale one is, with the input it predates.
    tools = make_tree(tmp_path, ('io', 'web'))
    pin(tmp_path / 'stdlib' / 'web.npkg', EPOCH)
    refuse(tools)
    out = capsys.readouterr().out
    assert 'web.npkg' in out
    assert 'ncc.cmd' in out
    assert 'io.npkg' not in out


def test_tree_without_projects_is_not_judged(tmp_path):
    #An installed tool tree ships its packages beside the binaries, with
    #no generated project to name them.
    tools = make_tree(tmp_path, ())
    package = tmp_path / 'stdlib' / 'io.npkg'
    package.write_text('stub package', encoding='utf-8')
    pin(package, EPOCH)
    runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])


def make_repo_with_submodule(root, unit='web', submodule='static'):
    """A repo whose newest stdlib source is a dotted sub-module under
    stdlib/<unit>/ -- the <unit>/<name>.n form, whichever unit owns it."""
    stdlib = root / 'stdlib'
    (stdlib / unit).mkdir(parents=True)
    for rel in ('util.n', '%s/%s.n' % (unit, submodule)):
        (stdlib / rel).write_text('// stub source', encoding='utf-8')
    pin(stdlib / 'util.n', OLD_SOURCE_STAMP)
    return stdlib / unit / ('%s.n' % submodule)


def test_submodule_source_older_than_package_passes(
        tmp_path, monkeypatch):
    tools = make_tree(tmp_path, ('web',))
    static_n = make_repo_with_submodule(tmp_path / 'repo')
    pin(static_n, OLD_SOURCE_STAMP)
    #ncc predates the package, so the stdlib sources are the only bound
    #in play.
    pin(tools['ncc'], EPOCH)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path / 'repo'))
    pin(tmp_path / 'stdlib' / 'web.npkg', PACKAGE_STAMP)
    runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])


def test_submodule_source_edit_stales_the_package(tmp_path, capsys,
                                                  monkeypatch):
    tools = make_tree(tmp_path, ('web',))
    static_n = make_repo_with_submodule(tmp_path / 'repo')
    pin(static_n, NEW_SOURCE_STAMP)
    pin(tools['ncc'], EPOCH)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path / 'repo'))
    pin(tmp_path / 'stdlib' / 'web.npkg', PACKAGE_STAMP)
    refuse(tools)
    out = capsys.readouterr().out
    assert 'web.npkg' in out
    assert 'static.n' in out


def test_non_web_submodule_source_joins_the_stale_set(tmp_path, capsys,
                                                      monkeypatch):
    #The sub-module sweep must follow the unit directory instead of one
    #named package: editing stdlib/http/client.n bounds http.npkg the way
    #editing web/static.n bounds web.npkg, or a sub-module edit rebuilds
    #no package and the run reads the stale one.
    tools = make_tree(tmp_path, ('http',))
    client_n = make_repo_with_submodule(tmp_path / 'repo', unit='http',
                                        submodule='client')
    pin(client_n, NEW_SOURCE_STAMP)
    pin(tools['ncc'], EPOCH)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path / 'repo'))
    pin(tmp_path / 'stdlib' / 'http.npkg', PACKAGE_STAMP)
    refuse(tools)
    out = capsys.readouterr().out
    assert 'http.npkg' in out
    assert 'client.n' in out


def make_repo_with_nested_submodule(root, unit='web', sub='form',
                                    leaf='body'):
    """A repo whose newest stdlib source is a sub-module two directories
    under stdlib/ -- the <unit>/<sub>/<name>.n form the recursive
    packaging (D-8) puts in play; the one-level stubs never see it."""
    stdlib = root / 'stdlib'
    (stdlib / unit / sub).mkdir(parents=True)
    for rel in ('util.n', '%s/%s/%s.n' % (unit, sub, leaf)):
        (stdlib / rel).write_text('// stub source', encoding='utf-8')
    pin(stdlib / 'util.n', OLD_SOURCE_STAMP)
    return stdlib / unit / sub / ('%s.n' % leaf)


def test_nested_stdlib_source_stale_reds_the_runner_guard(tmp_path, capsys,
                                                          monkeypatch):
    #stdlib/web/form/body.n two levels deep: editing it past the npkg
    #timestamp must red the runner's inline freshness guard (D-8's
    #fourth location) -- today's one-level stubs never see this depth.
    tools = make_tree(tmp_path, ('web',))
    body_n = make_repo_with_nested_submodule(tmp_path / 'repo')
    pin(body_n, NEW_SOURCE_STAMP)
    pin(tools['ncc'], EPOCH)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path / 'repo'))
    pin(tmp_path / 'stdlib' / 'web.npkg', PACKAGE_STAMP)
    refuse(tools)
    out = capsys.readouterr().out
    assert 'web.npkg' in out
    assert 'body.n' in out


def test_nested_stdlib_source_fresh_passes_the_runner_guard(
        tmp_path, monkeypatch):
    #Same tree, package rebuilt: the guard passes and the corpus runs --
    #widening the sweep to nested sources must not refuse a fresh pair.
    tools = make_tree(tmp_path, ('web',))
    body_n = make_repo_with_nested_submodule(tmp_path / 'repo')
    pin(body_n, NEW_SOURCE_STAMP)
    pin(tools['ncc'], EPOCH)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path / 'repo'))
    pin(tmp_path / 'stdlib' / 'web.npkg', REBUILT_PACKAGE_STAMP)
    runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])
