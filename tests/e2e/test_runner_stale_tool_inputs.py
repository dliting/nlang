#Unit tests for the e2e runner's stale-tool guard input set
#(_fail_on_stale_tools, tool half). The guard asks the repository which
#files are its own sources, so a git-ignored generated file no longer
#condemns a tool that never consumes it: the in-source parser directory
#src/compiler/generated/ is shared by every build tree of a worktree and
#the Bison/Flex steps re-emit it on the first build after any grammar
#edit, which refused build-dev's nvm.exe in the 2026-12-01 T2 batch even
#though nvm links no compiler code and MSBuild had nothing to relink --
#the advised rebuild could not clear the refusal. Human-written sources
#keep their full force, including files not yet added. When git cannot
#answer for this exact directory the guard falls back to the older
#over-approximation instead of trusting an unknown ignore state.
import os
import shutil
import subprocess
import sys

import pytest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import run_e2e_tests as runner

#Pinned stamps on one timeline: a tool at TOOL_STAMP must survive a source
#at OLD_SOURCE_STAMP, refuse one at NEW_SOURCE_STAMP, and -- for a source
#the repository declares as generated -- say nothing about one at
#GENERATED_STAMP.
OLD_SOURCE_STAMP = 500
TOOL_STAMP = 1000
NEW_SOURCE_STAMP = 2000
GENERATED_STAMP = 3000

GIT = shutil.which('git') is not None
needs_git = pytest.mark.skipif(not GIT, reason='git is not installed')


def pin(path, stamp):
    os.utime(str(path), (stamp, stamp))


def make_tools(root):
    """Placeholder tools in the build-root layout, stamped as built after
    the old sources and before the new ones. Returns {tool: path}."""
    tools = {}
    for tool in ('ncc', 'nvm', 'ndb'):
        path = root / 'src' / 'tools' / tool / 'Release' / f'{tool}.cmd'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('stub', encoding='utf-8')
        pin(path, TOOL_STAMP)
        tools[tool] = str(path)
    return tools


def write_source(root, rel, stamp):
    path = root / rel
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text('// stub source', encoding='utf-8')
    pin(path, stamp)
    return path


def make_repo(root):
    """A scratch repository holding one tracked source, one git-ignored
    generated source and one untracked-not-ignored source. The tracked
    file is added but never committed (git answers for the index, and a
    scratch commit would need a configured identity)."""
    (root / '.gitignore').write_text('src/compiler/generated/\n',
                                     encoding='utf-8')
    tracked = write_source(root, 'src/compiler/builder/tracked.cpp',
                           OLD_SOURCE_STAMP)
    generated = write_source(root, 'src/compiler/generated/nlang.lex.cpp',
                             GENERATED_STAMP)
    untracked = write_source(root, 'src/compiler/new_untracked.cpp',
                             OLD_SOURCE_STAMP)
    for args in (('init', '-q'),
                 ('add', '--', 'src/compiler/builder/tracked.cpp')):
        subprocess.run(['git', '-C', str(root)] + list(args), check=True,
                       capture_output=True)
    return tracked, generated, untracked


def refuse(tools):
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])
    assert exit_info.value.code == 2


@needs_git
def test_ignored_generated_source_does_not_stale_the_tools(tmp_path,
                                                           monkeypatch):
    #Tonight's red, as a regression test: the generated lexer is the newest
    #file under src/, the tool predates it, and the tool links no compiler
    #code -- so the run must go ahead.
    make_repo(tmp_path)
    tools = make_tools(tmp_path)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])


@needs_git
def test_tracked_source_newer_than_the_tools_is_refused(tmp_path, capsys,
                                                        monkeypatch):
    make_repo(tmp_path)
    pin(tmp_path / 'src' / 'compiler' / 'builder' / 'tracked.cpp',
        NEW_SOURCE_STAMP)
    tools = make_tools(tmp_path)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    refuse(tools)
    out = capsys.readouterr().out
    assert 'ncc.cmd' in out
    assert 'tracked.cpp' in out


@needs_git
def test_untracked_source_is_refused(tmp_path, capsys, monkeypatch):
    #A source written but not yet added is still a human input: the
    #repository declares it as untracked-and-not-ignored, so it must
    #demand a rebuild like any tracked edit.
    make_repo(tmp_path)
    pin(tmp_path / 'src' / 'compiler' / 'new_untracked.cpp',
        NEW_SOURCE_STAMP)
    tools = make_tools(tmp_path)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    refuse(tools)
    out = capsys.readouterr().out
    assert 'new_untracked.cpp' in out


def test_unknown_ignore_state_uses_the_strict_approximation(tmp_path,
                                                            capsys,
                                                            monkeypatch):
    #No repository to ask (a plain scratch directory): the guard may not
    #conclude that a newer source is generated, so it keeps refusing.
    write_source(tmp_path, 'src/compiler/generated/nlang.lex.cpp',
                 GENERATED_STAMP)
    tools = make_tools(tmp_path)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    refuse(tools)
    out = capsys.readouterr().out
    assert 'nlang.lex.cpp' in out


@needs_git
def test_refusal_names_the_delete_first_remedy(tmp_path, capsys,
                                               monkeypatch):
    #A targeted rebuild can report the tools up to date while one of them
    #still predates the newest source, because that tool's own inputs did
    #not change; naming the delete makes the remedy executable (the
    #alternative -- touching the timestamp -- is the forging this guard
    #exists to catch).
    make_repo(tmp_path)
    pin(tmp_path / 'src' / 'compiler' / 'builder' / 'tracked.cpp',
        NEW_SOURCE_STAMP)
    tools = make_tools(tmp_path)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    refuse(tools)
    out = capsys.readouterr().out
    assert 'delete' in out


def test_final_exit_code_is_a_verdict_not_a_count():
    #The process exit code must be a verdict, never the failure count:
    #POSIX takes sys.exit's argument mod 256, so a 256-failure run read
    #green to every shell consumer while Windows (32-bit rc) read 256 --
    #two platforms, two truths off one channel. The count stays in the
    #Results line, where every leg's log already carries it.
    assert runner._final_exit_code(0) == 0
    for count in (1, 46, 255, 256, 355):
        assert runner._final_exit_code(count) == 1
#--- the non-tool subtrees (native modules, IDE targets) ---


def add_tracked_source(root, rel, stamp):
    """write_source plus git add: a human-written source the
    repository declares as its own."""
    path = write_source(root, rel, stamp)
    subprocess.run(['git', '-C', str(root), 'add', '--', rel],
                   check=True, capture_output=True)
    return path


@needs_git
def test_native_source_edits_do_not_red_the_tool_guard(tmp_path,
                                                       monkeypatch):
    #The dlopen'd modules are the native guard's jurisdiction (its
    #bound and its remedy name the nlang_<module> target, which no
    #tool rebuild can fix): editing src/native must leave the tool
    #bound, as the guard's docstring has claimed since the glob era.
    make_repo(tmp_path)
    add_tracked_source(tmp_path, 'src/native/net/net_core.cpp',
                       NEW_SOURCE_STAMP)
    tools = make_tools(tmp_path)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])


@needs_git
def test_ide_source_edits_do_not_red_the_tool_guard(tmp_path,
                                                    monkeypatch):
    #src/tools/nide feeds only the IDE targets behind NLANG_BUILD_IDE;
    #a stale IDE binary belongs to the IDE tree's batch gate, not to a
    #tool rebuild this runner could name.
    make_repo(tmp_path)
    add_tracked_source(tmp_path, 'src/tools/nide/ide_main.cpp',
                       NEW_SOURCE_STAMP)
    tools = make_tools(tmp_path)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])


def test_fallback_bound_skips_the_non_tool_subtrees(tmp_path,
                                                    monkeypatch):
    #No repository to ask: the glob fallback must judge the same set
    #the git arm does, so the non-tool subtrees stay out here too.
    write_source(tmp_path, 'src/compiler/builder/plain.cpp',
                 OLD_SOURCE_STAMP)
    write_source(tmp_path, 'src/native/net/net_core.cpp',
                 NEW_SOURCE_STAMP)
    write_source(tmp_path, 'src/tools/nide/ide_main.cpp',
                 NEW_SOURCE_STAMP)
    tools = make_tools(tmp_path)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    runner._fail_on_stale_tools(tools['ncc'], tools['nvm'], tools['ndb'])


#--- v0.16.29 native-module locator (design §2.2) ---


def make_native_layout(root, sub):
    """The loader's two real layouts under root: sub='Release' plants
    the two-level MSVC shape (root/native/Release), sub=None the
    single-level WSL shape (root/native). Returns the artifact dir."""
    native_dir = root / 'native' / sub if sub else root / 'native'
    #exist_ok: one test plants both layouts in one tree (the Release
    #layout leaves the plain native/ parent behind after its rmtree).
    native_dir.mkdir(parents=True, exist_ok=True)
    return native_dir


def artifact_name(module):
    """The per-platform artifact spelling the locator hunts for --
    derived from the runner's own pattern so fixture and production
    never drift (the spellings themselves are pinned by
    test_module_of_native_dll_strips_both_prefixes)."""
    return runner.NATIVE_ARTIFACT_PATTERN.replace('*', module)


def test_locator_finds_both_native_layouts(tmp_path):
    tools = make_tools(tmp_path)
    for sub in ('Release', None):
        native_dir = make_native_layout(tmp_path, sub)
        artifact = native_dir / artifact_name('net')
        artifact.write_text('stub', encoding='utf-8')
        pin(artifact, TOOL_STAMP)
        found = runner._native_module_files(tools['nvm'])
        assert found.get('net') == str(artifact)
        shutil.rmtree(native_dir)


def test_locator_first_hit_wins_per_module(tmp_path):
    #The judged file is the FIRST hit in the loader's own order, not
    #the newest anywhere: the leaf-probe dir outranks the plain
    #native dir at the same walk-up level.
    tools = make_tools(tmp_path)
    two = make_native_layout(tmp_path, 'Release')
    one = make_native_layout(tmp_path, None)
    stale = two / artifact_name('net')
    stale.write_text('stub', encoding='utf-8')
    pin(stale, OLD_SOURCE_STAMP)
    fresh = one / artifact_name('net')
    fresh.write_text('stub', encoding='utf-8')
    pin(fresh, NEW_SOURCE_STAMP)
    found = runner._native_module_files(tools['nvm'])
    assert found.get('net') == str(stale)


def test_locator_no_native_dirs_answers_empty(tmp_path):
    tools = make_tools(tmp_path)
    assert runner._native_module_files(tools['nvm']) == {}


def test_module_of_native_dll_strips_both_prefixes():
    gate = runner._gate_freshness_module()
    assert gate.module_of_native_dll('nlang_net.dll') == 'net'
    assert gate.module_of_native_dll('/x/build/native/libnlang_net.so') == 'net'
    assert gate.module_of_native_dll('weird.dll') is None


def test_native_build_root_is_the_native_dirs_parent(tmp_path):
    tools = make_tools(tmp_path)
    two = make_native_layout(tmp_path, 'Release')
    #the build root anchors on a dir that JUDGES an artifact (design
    #§2.3): an in-repo src/native sources dir exists earlier on the
    #walk in real layouts and must never answer, so each layout here
    #plants one.
    (two / artifact_name('net')).write_text('stub', encoding='utf-8')
    assert runner._native_build_root(tools['nvm']) == str(tmp_path)
    shutil.rmtree(two)
    one = make_native_layout(tmp_path, None)
    (one / artifact_name('net')).write_text('stub', encoding='utf-8')
    assert runner._native_build_root(tools['nvm']) == str(tmp_path)


#--- v0.16.29 native staleness in the throat (design §2.2/§2.3) ---


def make_native_repo_tree(tmp_path, with_project):
    """A scratch repo that the native judgment can bind: the build
    tree layout (tools + native/Release artifacts) and src/native
    sources in one root; with_project plants a readable vcxproj so
    the refined bound applies (listing the module's own sources
    only)."""
    tools = make_tools(tmp_path)
    artifact = make_native_layout(tmp_path, 'Release')         / artifact_name('net')
    artifact.write_text('stub', encoding='utf-8')
    pin(artifact, TOOL_STAMP)
    own = write_source(
        tmp_path, 'src/native/net/net_core.cpp', OLD_SOURCE_STAMP)
    if with_project:
        project = tmp_path / 'src' / 'native' / 'nlang_net.vcxproj'
        project.write_text(
            '<?xml version="1.0" encoding="utf-8"?>\n'
            '<Project xmlns="http://schemas.microsoft.com/developer/'
            'msbuild/2003">\n'
            '  <ItemGroup>\n'
            '    <ClCompile Include="net/net_core.cpp" />\n'
            '  </ItemGroup>\n'
            '</Project>\n', encoding='utf-8')
        pin(project, OLD_SOURCE_STAMP)
    return tools, own, artifact


def test_native_module_source_staleness_refuses_with_rebuild_remedy(
        tmp_path, monkeypatch):
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    tools, own, artifact = make_native_repo_tree(tmp_path, False)
    pin(own, NEW_SOURCE_STAMP)
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_native_modules(tools['nvm'])
    assert exit_info.value.code == 2


def test_native_remedy_shape_depends_on_the_bound(
        tmp_path, monkeypatch, capsys):
    #Fallback bound (no readable project): the message carries the
    #forced-clean tail — the WSL face's unperformable-plain-rebuild
    #shape (design §2.2 / Review Focus 4).
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    tools, own, artifact = make_native_repo_tree(tmp_path, False)
    posix = write_source(
        tmp_path, 'src/native/net/net_platform_posix.cpp',
        NEW_SOURCE_STAMP)
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_native_modules(tools['nvm'])
    assert exit_info.value.code == 2
    out = capsys.readouterr().out
    #the message names the judged artifact (its per-platform spelling).
    assert os.path.basename(artifact) in out
    assert 'rebuild the nlang_net target' in out
    assert 'force a clean of the target first' in out
    assert 'ninja -t clean nlang_net' in out
    #Refined bound (project readable): the sibling platform unit is
    #out of the bound and the refusal must NOT fire — nor may the
    #plain remedy appear for the refined shape.
    tools, own, artifact = make_native_repo_tree(tmp_path, True)
    pin(posix, NEW_SOURCE_STAMP)
    assert runner._fail_on_stale_native_modules(tools['nvm']) is None


def test_native_header_in_closure_stales_the_artifact(
        tmp_path, monkeypatch):
    #The header, not the edit's own mtime, must be load-bearing: the
    #appended include is re-pinned OLD, so only the include-closure
    #walk can bring the NEW-stamped header into the bound.
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    tools, own, artifact = make_native_repo_tree(tmp_path, False)
    header = tmp_path / 'include' / 'nlang_native_probe.h'
    header.parent.mkdir()
    header.write_text('// stub header', encoding='utf-8')
    pin(header, NEW_SOURCE_STAMP)
    with open(own, 'a', encoding='utf-8') as f:
        #write_source pins no trailing newline; without the leading
        #one the include fuses into the stub comment line and the
        #line-anchored INCLUDE_LINE never sees it.
        f.write('\n#include "nlang_native_probe.h"\n')
    pin(own, OLD_SOURCE_STAMP)
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_native_modules(tools['nvm'])
    assert exit_info.value.code == 2


def test_package_build_root_now_derives_from_the_locator(
        tmp_path, monkeypatch):
    #Design §2.3: a WSL-shape tool layout (ninja: no config leaf) made
    #the old dirname^5 derivation land one level ABOVE the build root
    #and silently skip the package check; the locator-derived root must
    #judge the stdlib pieces planted under the real build root. (A
    #five-level MSVC shape would hand the old derivation the same
    #root, so the red must come from the four-level shape.)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    make_repo(tmp_path)
    for tool in ('ncc', 'nvm', 'ndb'):
        path = tmp_path / 'src' / 'tools' / tool / tool
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('stub', encoding='utf-8')
        pin(path, TOOL_STAMP)
    (tmp_path / 'native').mkdir()
    #the locator anchors on an artifact it judged (design §2.3); the
    #fixture plants the per-platform spelling (the libnlang_ arm
    #itself is unit-pinned by
    #test_module_of_native_dll_strips_both_prefixes).
    native_dll = tmp_path / 'native' / artifact_name('net')
    native_dll.write_text('stub', encoding='utf-8')
    pin(native_dll, TOOL_STAMP)
    (tmp_path / 'stdlib').mkdir()
    for rel, stamp in (('stdlib/stdlib_x.nproj', TOOL_STAMP),
                       ('stdlib/stdlib_x.npkg', OLD_SOURCE_STAMP),
                       ('stdlib/stdlib_x.n', NEW_SOURCE_STAMP)):
        path = tmp_path / rel
        path.write_text('stub', encoding='utf-8')
        pin(path, stamp)
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_tools(
            str(tmp_path / 'src' / 'tools' / 'ncc' / 'ncc'),
            str(tmp_path / 'src' / 'tools' / 'nvm' / 'nvm'),
            str(tmp_path / 'src' / 'tools' / 'ndb' / 'ndb'))
    assert exit_info.value.code == 2
