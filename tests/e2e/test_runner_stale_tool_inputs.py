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


def test_locator_finds_both_native_layouts(tmp_path):
    tools = make_tools(tmp_path)
    for sub in ('Release', None):
        native_dir = make_native_layout(tmp_path, sub)
        artifact = native_dir / 'nlang_net.dll'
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
    stale = two / 'nlang_net.dll'
    stale.write_text('stub', encoding='utf-8')
    pin(stale, OLD_SOURCE_STAMP)
    fresh = one / 'nlang_net.dll'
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
    assert runner._native_build_root(tools['nvm']) == str(tmp_path)
    shutil.rmtree(two)
    one = make_native_layout(tmp_path, None)
    assert runner._native_build_root(tools['nvm']) == str(tmp_path)
