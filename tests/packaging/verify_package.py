#!/usr/bin/env python3
"""Verifies a built NLang Windows release package (zip + NSIS installer).

Locates the newest NLang-*-win64.zip under release/, extracts it to a
temporary directory, asserts the install layout (binaries, Qt runtime,
examples, docs site, license), then smoke-tests the packaged toolchain by
compiling and running examples/hello.n with the packaged ncc/nvm.
Also asserts the NSIS installer (.exe) exists and is non-empty.

This is a release-step verifier, intentionally not registered in ctest
(packaging is a publishing step, not a per-commit gate).

Usage: python verify_package.py [release_dir]
"""

import glob
import os
import re
import subprocess
import sys
import tempfile
import zipfile

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, '..', '..'))
DEFAULT_RELEASE_DIR = os.path.join(REPO_ROOT, 'release')
# The packaged site is audited by the same nlang-docs checker the build
# gates on (spec D6: single audit source, no hand-rolled link sampling).
# The tool is not installed; PYTHONPATH into the subproject's src/ is its
# documented no-install invocation. Each tree's repo config is passed
# explicitly so the nav-coverage rule is enforced (the CWD fallback in
# the CLI would silently skip it) — the package site subtree is the
# exact build product of that config, so page/nav drift means a stale
# package.
DOCS_CONFIGS = [
    ('docs/mkdocs.zh.yml', 'zh'),
    ('docs/mkdocs.en.yml', 'en'),
]
DOCS_TOOL_SRC = os.path.join(REPO_ROOT, 'tools', 'nlang-docs', 'src')

sys.path.insert(0, DOCS_TOOL_SRC)
from nlang_docs.public_text import find_violations  # noqa: E402

# examples/hello.n: public int main() { return 42; }
SMOKE_EXIT_CODE = 42
TIMEOUT_SEC = 60
# .ncu format floor asserted in the smoke: magic "NLANGCU" (NUL-padded) +
# u16 major + u16 minor. Parsed from CompiledModule.h (the single source)
# so this check cannot drift when NCU_FORMAT_MINOR bumps. The header lives
# in include/nlang/core since the library-layering refactor.
NCU_MAGIC = b'NLANGCU\x00'
with open(os.path.join(REPO_ROOT, 'include', 'nlang', 'core',
                       'CompiledModule.h'), encoding='utf-8') as hdr:
    _hdr_text = hdr.read()
_major_m = re.search(r'NCU_FORMAT_MAJOR\s*=\s*(\d+)', _hdr_text)
_minor_m = re.search(r'NCU_FORMAT_MINOR\s*=\s*(\d+)', _hdr_text)
assert _major_m and _minor_m, \
    'NCU_FORMAT_MAJOR/MINOR not found in CompiledModule.h'
NCU_MAJOR = int(_major_m.group(1))
NCU_MINOR = int(_minor_m.group(1))

BIN_FILES = [
    'nide.exe', 'ncc.exe', 'nvm.exe', 'ndisasm.exe', 'ndb.exe',
    'nlang.exe', 'embed_host.exe',
    # The tensor native module and its CUDA device plugin ship together:
    # one release then adapts at runtime (auto -> cuda or cpu).
    'nlang_tensor.dll', 'nlang_tensor_cuda.dll',
    'Qt5Core.dll', 'Qt5Gui.dll', 'Qt5Widgets.dll',
    # QtWebEngine runtime for the embedded help browser (the closure
    # defined beside find_package(Qt5) in the root CMakeLists).
    'Qt5WebEngineWidgets.dll', 'Qt5WebEngineCore.dll',
    'Qt5WebChannel.dll', 'Qt5Qml.dll', 'Qt5QmlModels.dll',
    'Qt5Quick.dll', 'Qt5QuickWidgets.dll', 'Qt5Network.dll',
    'Qt5Positioning.dll', 'Qt5PrintSupport.dll',
    'QtWebEngineProcess.exe',
    'resources/icudtl.dat', 'resources/qtwebengine_resources.pak',
    'resources/qtwebengine_resources_100p.pak',
    'resources/qtwebengine_resources_200p.pak',
    'translations/qtwebengine_locales/en-US.pak',
    'translations/qtwebengine_locales/zh-CN.pak',
    'platforms/qwindows.dll',
]
ROOT_FILES = ['LICENSE', 'README.md', 'README.zh-CN.md',
              'CHANGELOG.md', 'CHANGELOG.zh-CN.md']
# The mkdocs-generated site ships (the nide Help menu shows it in the
# embedded viewer from <prefix>/docs/site); the two-column stylesheet
# is part of that site. The landing page picks the tree, then each
# tree keeps its own pages, search index and stylesheet.
DOC_FILES = [
    'docs/site/index.html',  # bilingual landing page
    'docs/site/zh/index.html',
    'docs/site/zh/getting-started/what-is-nlang.html',
    'docs/site/zh/search/search_index.json',
    # The file:// search enabler: material's bundle script-tags this
    # .js (written by the build's offline-search inlining step) when it
    # detects the file: protocol — its own fallback choice, not a
    # Chromium restriction (file:// XHR to file:// works). Without the
    # .js the installed IDE's help search is silently empty.
    'docs/site/zh/search/search_index.js',
    'docs/site/zh/stylesheets/two-column-layout.css',
    'docs/site/en/index.html',
    'docs/site/en/specification/index.html',
    'docs/site/en/vm-architecture/overview.html',
    'docs/site/en/search/search_index.json',
    'docs/site/en/search/search_index.js',
    'docs/site/en/stylesheets/two-column-layout.css',
]
# Markdown sources and internal dev-process docs stay out of the public
# package (only the rendered site ships; roadmap and ci_design reference
# spec files the package doesn't include); Qt debug plugin variants must
# not ship either (release Qt has separate d-suffixed dlls). The devtools
# pak and non-UI locales are over-deployment canaries: the WebEngine
# runtime ships as an exact whitelist (en-US/zh-CN only).
ABSENT_PATHS = [
    #Markdown sources stay out (only the rendered site ships); the
    #bilingual sources live in docs/user_manual/zh/ and docs/user_manual/en/ (the rendered site
    #under docs/site/<tree> is a different path, not caught here).
    'docs/user_manual/zh', 'docs/user_manual/en',
    'docs/superpowers', 'docs/roadmap.md', 'docs/ci_design.md',
    'docs/nide-file-rename-and-layout.md', 'bin/platforms/qwindowsd.dll',
    'bin/resources/qtwebengine_devtools_resources.pak',
    'bin/translations/qtwebengine_locales/fr.pak',
]


def fail(msg):
    print(f'FAIL {msg}')
    sys.exit(1)


def scan_public_text(pkg):
    """Assert the package's prose surfaces carry no predecessor refs.

    Shares the single pattern source with the repo-level pytest gate
    (tools/nlang-docs/src/nlang_docs/public_text.py), so the two gates
    cannot drift. Scans root documents, the rendered docs site and
    examples; binaries are skipped by null-byte probe.
    """
    paths = [os.path.join(pkg, f) for f in ROOT_FILES]
    for rel in ('docs' + os.sep + 'site', 'examples'):
        for dirpath, _, filenames in os.walk(os.path.join(pkg, rel)):
            paths.extend(os.path.join(dirpath, f) for f in filenames)
    violations = []
    for path in paths:
        with open(path, 'rb') as f:
            raw = f.read()
        if b'\0' in raw[:8192]:
            continue
        for name, line_no, excerpt in find_violations(
                raw.decode('utf-8', errors='replace')):
            rel = os.path.relpath(path, pkg)
            violations.append(f'{rel}:{line_no} [{name}] {excerpt}')
    return violations


def main():
    release_dir = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_RELEASE_DIR

    # --- Locate artifacts -------------------------------------------------
    zips = sorted(glob.glob(os.path.join(release_dir, 'NLang-*-win64.zip')),
                  key=os.path.getmtime)
    if not zips:
        fail(f'no NLang-*-win64.zip found under {release_dir} '
             f'(build packages first: cpack -C Release -B <release_dir>)')
    zip_path = zips[-1]
    print(f'package: {os.path.basename(zip_path)}')

    # The installer shares the zip's file stem — derive it instead of
    # globbing separately, so a stale exe from an older build is never
    # paired with the current zip.
    installer = os.path.splitext(zip_path)[0] + '.exe'
    if not os.path.isfile(installer):
        fail(f'NSIS installer for {os.path.basename(zip_path)} not found: '
             f'expected {installer}')
    if os.path.getsize(installer) == 0:
        fail(f'NSIS installer is empty: {installer}')
    print(f'installer: {os.path.basename(installer)} '
          f'({os.path.getsize(installer) // 1024} KiB)')

    # Version single-source guard: the package stem must carry the repo's
    # VERSION (CPack derives both from the same file), so a stale package
    # from a pre-bump build fails here instead of shipping silently.
    with open(os.path.join(REPO_ROOT, 'VERSION'), encoding='utf-8') as f:
        version = f.read().strip()
    if os.path.basename(zip_path) != f'NLang-{version}-win64.zip':
        fail(f'package {os.path.basename(zip_path)} does not match '
             f'repository VERSION {version}')
    print(f'version: OK ({version})')

    # --- Extract and assert layout ----------------------------------------
    with tempfile.TemporaryDirectory(prefix='nlang_pkg_') as tmp:
        with zipfile.ZipFile(zip_path) as zf:
            names = zf.namelist()
            tops = {n.split('/')[0] for n in names if '/' in n}
            if len(tops) != 1:
                fail(f'expected exactly one top-level dir in zip, got: {tops}')
            pkg_name = tops.pop()
            zf.extractall(tmp)
        pkg = os.path.join(tmp, pkg_name)

        # BIN_FILES are relative to bin/, the rest to the package root.
        for rel in BIN_FILES:
            path = os.path.join(pkg, 'bin', rel.replace('/', os.sep))
            if not os.path.isfile(path):
                fail(f'missing from package bin/: {rel}')
        for rel in ROOT_FILES + DOC_FILES:
            path = os.path.join(pkg, rel.replace('/', os.sep))
            if not os.path.isfile(path):
                fail(f'missing from package: {rel}')
        for rel in ABSENT_PATHS:
            path = os.path.join(pkg, rel.replace('/', os.sep))
            if os.path.exists(path):
                fail(f'internal path shipped in package: {rel}')
        print(f'layout: OK ({len(BIN_FILES)} bin files, '
              f'{len(ROOT_FILES)} root files, {len(DOC_FILES)} site files)')

        # --- Public-text scan: shipped prose names no predecessor ------
        forbidden = scan_public_text(pkg)
        if forbidden:
            fail('forbidden public text in package:\n  '
                 + '\n  '.join(forbidden[:10]))
        print('public-text: OK (no predecessor references in shipped prose)')

        # --- Toolchain smoke: compile + run examples/hello.n --------------
        smoke_cwd = os.path.join(tmp, 'smoke')
        os.makedirs(smoke_cwd)
        bin_dir = os.path.join(pkg, 'bin')
        ncc = os.path.join(bin_dir, 'ncc.exe')
        nvm = os.path.join(bin_dir, 'nvm.exe')
        hello = os.path.join(pkg, 'examples', 'hello.n')
        ncu = os.path.join(smoke_cwd, 'hello.ncu')

        r = subprocess.run([ncc, 'build', hello, '-o', ncu],
                           capture_output=True, timeout=TIMEOUT_SEC,
                           cwd=smoke_cwd)
        if r.returncode != 0:
            fail(f'ncc build failed: {r.stderr.decode("utf-8", "replace")[:500]}')
        if not os.path.isfile(ncu):
            fail('ncc reported success but .ncu was not written')
        with open(ncu, 'rb') as fh:
            header = fh.read(12)
        if (header[:8] != NCU_MAGIC
                or int.from_bytes(header[8:10], 'little') != NCU_MAJOR
                or int.from_bytes(header[10:12], 'little') != NCU_MINOR):
            fail(f'.ncu header mismatch: got {header[:12].hex()}, '
                 f'expected magic {NCU_MAGIC!r} + version '
                 f'{NCU_MAJOR}.{NCU_MINOR}')

        r = subprocess.run([nvm, ncu], capture_output=True,
                           timeout=TIMEOUT_SEC, cwd=smoke_cwd)
        if r.returncode != SMOKE_EXIT_CODE:
            fail(f'nvm returned {r.returncode}, expected {SMOKE_EXIT_CODE}: '
                 f'{r.stderr.decode("utf-8", "replace")[:500]}')
        print('smoke: OK (packaged ncc compiled and nvm ran hello.n)')

        # --- ndb version smoke: debugger ships and reports its version ----
        ndb = os.path.join(bin_dir, 'ndb.exe')
        r = subprocess.run([ndb, '--version'], capture_output=True,
                           timeout=TIMEOUT_SEC, cwd=smoke_cwd)
        if r.returncode != 0 or b'ndb (NLang)' not in r.stdout:
            fail(f'ndb --version failed: rc={r.returncode}, '
                 f'stdout={r.stdout[:200]!r}')
        print('ndb: OK (packaged ndb reports its version)')

        # --- embed_host usage smoke: host demo ships and reports usage ---
        # embed_host with no argument prints its usage line and exits 2
        # (the host demo's no-arg contract, examples/embed_host/main.cpp);
        # a packaged binary that cannot even reach that path is broken.
        embed_host = os.path.join(bin_dir, 'embed_host.exe')
        r = subprocess.run([embed_host], capture_output=True,
                           timeout=TIMEOUT_SEC, cwd=smoke_cwd)
        if r.returncode != 2 or b'usage: embed_host' not in r.stderr:
            fail(f'embed_host usage smoke failed: rc={r.returncode}, '
                 f'stderr={r.stderr[:200]!r}')
        print('embed_host: OK (packaged host demo reports its usage)')

        # --- nlang script-mode smoke: no explicit main, exit 42 -----------
        # Script mode is the runner's defining feature: top-level
        # statements wrapped in a synthesized entry. A script with no
        # main() must run and exit with the script's return value.
        nlang = os.path.join(bin_dir, 'nlang.exe')
        smoke_script = os.path.join(smoke_cwd, 'nlang_smoke.n')
        with open(smoke_script, 'w', encoding='utf-8', newline='\n') as fh:
            fh.write('int six = 6;\nint seven = 7;\nreturn six * seven;\n')
        r = subprocess.run([nlang, smoke_script], capture_output=True,
                           timeout=TIMEOUT_SEC, cwd=smoke_cwd)
        if r.returncode != SMOKE_EXIT_CODE:
            fail(f'nlang script smoke failed: rc={r.returncode}, expected '
                 f'{SMOKE_EXIT_CODE}: '
                 f'{r.stderr.decode("utf-8", "replace")[:500]}')
        print('nlang: OK (packaged nlang ran a no-main script)')

        # --- Docs-site audit: same checker the build gates on -------------
        # Catches broken internal links / #fragments and page-vs-nav drift
        # inside the shipped site (a stale package fails here even though
        # its files all exist). Each tree is audited with the repo config
        # it was built from; see the DOCS_* note above the constants.
        env = dict(os.environ)
        env['PYTHONPATH'] = DOCS_TOOL_SRC
        for config_name, tree in DOCS_CONFIGS:
            r = subprocess.run(
                [sys.executable, '-m', 'nlang_docs', 'check',
                 '--site-dir', os.path.join(pkg, 'docs', 'site', tree),
                 '--config', os.path.join(REPO_ROOT, config_name)],
                capture_output=True, timeout=TIMEOUT_SEC, env=env)
            if r.returncode != 0:
                fail(f'packaged docs site {tree}/ failed the nlang_docs '
                     'audit:\n'
                     + (r.stdout + r.stderr).decode('utf-8', 'replace')[:1500])
            # Success-path stderr still carries degradation notes (e.g.
            # pyyaml missing → nav rule skipped); a silently narrowed
            # audit must not pass unnoticed.
            if r.stderr:
                sys.stderr.write(r.stderr.decode('utf-8', 'replace'))
            print(f'docs-site audit: OK ({tree}/ tree, nlang_docs check '
                  'passed)')

        # Every generated page carries the language-switch anchor (the
        # link target itself is depth-dependent; presence is the gate).
        for _config, tree in DOCS_CONFIGS:
            tree_dir = os.path.join(pkg, 'docs', 'site', tree)
            checked = 0
            for root, _dirs, files in os.walk(tree_dir):
                for name in files:
                    if not name.endswith('.html'):
                        continue
                    full = os.path.join(root, name)
                    with open(full, encoding='utf-8') as handle:
                        if 'nlang-lang-switch' not in handle.read():
                            fail(f'no language switch on {full}')
                    checked += 1
            if checked == 0:
                fail(f'docs/site/{tree} has no pages')
        print('lang-switch: OK (anchor present on every shipped page)')

    print('PASS')


if __name__ == '__main__':
    main()
