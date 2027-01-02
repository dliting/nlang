#Unit tests for what the runner records when a compile leaves no artifact.
#An entry whose .ncu never appeared is judged "compilation failed", and the
#verdict line is the only record a gate leg keeps: the 2026-12-02 T2 ASan
#leg lost stdlib_web_route_use and stdlib_web_group_conflict that way, and
#nothing in the log could say whether ncc rejected the source, died, or
#reported success without writing the file -- the compiler's exit code and
#stderr were dropped at the verdict site. These cases pin the two things
#that distinguish them: the exit code and the head of the compiler's
#stderr, folded onto the verdict line itself.
#
#The pure cases call the helper directly. The five end-to-end cases drive
#the runner's main() in-process over stub tools laid out like a build root
#(same shape as test_runner_timing_gate.py), one stub shape per way a
#compile can leave no artifact: the rejecting stub reads the wanted exit
#code from the source's first line, writes the artifact only on exit 0 and
#echoes its own rejection line to stderr; the sleeping stub idles past the
#priced kill point and raises the runner's own timeout; and a text-file
#stub cannot spawn at all, so the compile raises the OS's own error. Either
#way the text that has to reach the verdict line is the compiler's or the
#system's, never the fixture's. Corpus names carry a per-invocation suffix
#because the manifest override resolves corpora against this file's
#directory, which every build tree shares.
import os
import shutil
import sys
import uuid

import pytest

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SCRIPT_DIR)

import run_e2e_tests as runner

_REJECT_PREFIX = 'failure_detail_reject_probe'
_MODULE_PREFIX = 'failure_detail_module_probe'
_TAG_PREFIX = 'runner_failure_detail'

_NCC_STUB_REJECT = (
    '@echo off\n'
    'setlocal\n'
    'set /p exitcode=<"%~2"\n'
    '1>&2 echo ncc: rejected %~nx2\n'
    'if not "%exitcode%"=="0" exit /b %exitcode%\n'
    '> "%~4" echo %exitcode%\n'
    'exit /b %exitcode%\n')
_NVM_STUB = (
    '@echo off\n'
    'setlocal\n'
    'set /p exitcode=<"%~1"\n'
    'exit /b %exitcode%\n')
_NDB_STUB = '@echo off\nexit /b 0\n'
#Sleeping stub-compiler variant for the two cap-kill cases below: it idles
#past the priced kill point and never writes the artifact, so the compile
#raises the runner's own TimeoutExpired. The sleep is a PowerShell
#Start-Sleep -- the wall-clock timer test_runner_timing_gate.py settled on
#after `ping -n` proved to idle for as long as loopback ICMP chose to take.
_NCC_STUB_SLEEP = (
    '@echo off\n'
    'setlocal\n'
    'if defined NLANG_STUB_SLEEP powershell -NoProfile -Command '
    '"Start-Sleep -Seconds %NLANG_STUB_SLEEP%" >nul\n'
    'exit /b 0\n')


#Unspawnable stub-compiler variant for the plain-raise case below: put it
#at the tool's own path under a name the OS will not load. It exists and is
#fresh, so both stale guards pass and the run reaches the compile, but the
#compile raises the system's own spawn error instead of the runner's
#timeout -- the other half of the arm that judges a compile which never
#returned.
_NCC_BODY_UNSPAWNABLE = 'a text file where ncc belongs\n'

#The POSIX twins: the runner spawns the tool directly, so the stub is a
#shell script with the execute bit instead of a .cmd batch file. Argument
#positions match the compile line `ncc build <src> -o <out> -I <dir>`.
_NCC_STUB_REJECT_SH = (
    '#!/bin/sh\n'
    'code=$(head -n 1 "$2" | tr -d "\\r")\n'
    'echo "ncc: rejected $(basename "$2")" >&2\n'
    '[ "$code" = "0" ] || exit "$code"\n'
    'printf "%s\\n" "$code" > "$4"\n'
    'exit "$code"\n')
_NVM_STUB_SH = (
    '#!/bin/sh\n'
    'code=$(head -n 1 "$1" | tr -d "\\r")\n'
    'exit "$code"\n')
_NDB_STUB_SH = '#!/bin/sh\nexit 0\n'
_NCC_STUB_SLEEP_SH = (
    '#!/bin/sh\n'
    '[ -z "$NLANG_STUB_SLEEP" ] || sleep "$NLANG_STUB_SLEEP"\n'
    'exit 0\n')

_IS_POSIX = os.name != 'nt'
_DEFAULT_SLEEP_BODY = (_NCC_STUB_SLEEP if not _IS_POSIX else _NCC_STUB_SLEEP_SH)
_STUB_NAME = 'ncc.cmd' if not _IS_POSIX else 'ncc'
_DEFAULT_NCC_BODY = (_NCC_STUB_REJECT if not _IS_POSIX
                     else _NCC_STUB_REJECT_SH)


def _make_stub_tools(root, ncc_body=None, ncc_name=_STUB_NAME):
    """Stub tool tree in the build-root layout the stale guards read: the
    tools are written fresh, so they outrank every repository source, and
    the one generated project gets its package last, so the package guard
    sees a package newer than ncc and the stdlib sources alike. `ncc_name`
    picks the stub compiler's file name, which is how a case puts a
    non-executable file at the tool's path."""
    if ncc_body is None:
        ncc_body = _DEFAULT_NCC_BODY
    if _IS_POSIX:
        mv_stub, db_stub = _NVM_STUB_SH, _NDB_STUB_SH
    else:
        mv_stub, db_stub = _NVM_STUB, _NDB_STUB
    tools = {}
    for tool, body in (('ncc', ncc_body), ('nvm', mv_stub),
                       ('ndb', db_stub)):
        name = ncc_name if tool == 'ncc' else (
            tool if _IS_POSIX else f'{tool}.cmd')
        path = root / 'src' / 'tools' / tool / 'Release' / name
        path.parent.mkdir(parents=True)
        path.write_text(body, encoding='utf-8')
        if _IS_POSIX and tool != 'ncc' or (
                _IS_POSIX and ncc_name == 'ncc'):
            path.chmod(0o755)
        tools[tool] = str(path)
    project = root / 'stdlib' / 'io.nproj'
    project.parent.mkdir(parents=True)
    project.write_text('<Project name="io"/>', encoding='utf-8')
    project.with_suffix('.npkg').write_text('stub package', encoding='utf-8')
    return tools


def _write_source(path, exit_code):
    """One module source: first line = the exit code the stub tools honour.
    CRLF so the stubs' `set /p` reads a clean first line."""
    with open(path, 'w', encoding='utf-8', newline='\r\n') as sf:
        sf.write(f'{exit_code}\n')


def _corpus(request, prefix):
    """A unique corpus name under `prefix`, plus the finalizer that removes
    whatever form it takes -- the same discipline test_runner_timing_gate.py
    uses, since tests/e2e is shared by every build tree that runs this entry
    concurrently and a ctest-killed run can strand a corpus behind."""
    name = f'{prefix}_{uuid.uuid4().hex[:8]}'
    single = os.path.join(SCRIPT_DIR, name + '.n')
    dir_path = os.path.join(SCRIPT_DIR, name)

    def remove_corpus():
        if os.path.isdir(dir_path):
            shutil.rmtree(dir_path, ignore_errors=True)
        elif os.path.exists(single):
            os.remove(single)
    remove_corpus()
    request.addfinalizer(remove_corpus)
    return name


def _make_single_corpus(request, prefix, exit_code):
    """Single-file corpus: one .n whose first line is the exit code."""
    name = _corpus(request, prefix)
    _write_source(os.path.join(SCRIPT_DIR, name + '.n'), exit_code)
    return name


def _make_module_corpus(request, prefix, module_exit_codes):
    """Directory-form (multi-module) corpus: order.txt names the modules in
    compile order and each source carries its own exit code, so a case can
    make exactly one module fail to compile."""
    name = _corpus(request, prefix)
    dir_path = os.path.join(SCRIPT_DIR, name)
    os.makedirs(dir_path, exist_ok=True)
    with open(os.path.join(dir_path, 'order.txt'), 'w',
              encoding='utf-8') as of:
        of.write(''.join(f'{module}\n' for module in module_exit_codes))
    for module, exit_code in module_exit_codes.items():
        _write_source(os.path.join(dir_path, f'{module}.n'), exit_code)
    return name


#Kill-point floors for the cap-kill case: the reference table's real floors
#put the kill point at minutes, so the floors are shrunk on the table module
#main() loads (the same trick test_runner_timing_gate.py's kill-point cases
#use) and one stub row -- ref 1 s, ref_work 1, form e2e-serial -- prices the
#entry at budget 2.00 / watchdog 10.00.
_SMALL_MIN_CAP_S = 2.0
_SMALL_MIN_WATCHDOG_S = 4.0


def _main_run(monkeypatch, capsys, tmp_path, entry, *, ncc_body=None,
              ncc_name=None, sleep_ticks=None, table_fmt=None, extra_args=(),
              scale: 'str | None' = '1.0', expected: str = '0',
              reject_pin: 'str | None' = None):
    """One real main() pass in-process over the stub tools, with a
    single-entry manifest naming `entry` and expecting `expected` (the
    manifest's second column) and pinning `reject_pin` in the third column
    (the diagnostics a `compile_error` row requires the compiler to have
    printed). Returns (stdout lines, main()'s exit code) -- the exit code
    arrives through SystemExit and is main()'s failure count.
    `ncc_body`/`ncc_name`/`sleep_ticks` pick the stub compiler's behaviour
    and file name, `table_fmt` (one {name} placeholder) prices the entry
    from a stub reference table instead of leaving it unpriced, and `scale`
    pins the machine scale that calibration multiplies the kill point by
    (None leaves it absent -- the uncalibrated path, which kills at the
    watchdog rather than at the budget)."""
    tools = _make_stub_tools(tmp_path / 'stub_build_root',
                             ncc_body=ncc_body or _DEFAULT_NCC_BODY,
                             ncc_name=ncc_name or _STUB_NAME)
    manifest = tmp_path / 'stub_manifest.txt'
    row = f'{entry} {expected}'
    if reject_pin is not None:
        row += f' {reject_pin}'
    manifest.write_text(row + '\n', encoding='utf-8')
    monkeypatch.setenv('NLANG_E2E_MANIFEST', str(manifest))
    #The runner binds its scratch globals at import time, so an in-process
    #main() cannot be tagged through NLANG_E2E_SCRATCH_TAG: patch the
    #globals or the run would wipe and tear down the real untagged
    #tests/temp dirs.
    tag = f'{_TAG_PREFIX}_{uuid.uuid4().hex[:8]}'
    paths = runner.scratch_paths(tag)
    monkeypatch.setattr(runner, 'SCRATCH_TAG', tag)
    monkeypatch.setattr(runner, 'SCRATCH_NS', paths.ns)
    monkeypatch.setattr(runner, 'FS_SCRATCH', paths.fs)
    monkeypatch.setattr(runner, 'IMPORTS_TMP', paths.imports)
    monkeypatch.setattr(runner, 'EXAMPLES_TMP', paths.examples)
    monkeypatch.setattr(runner, 'RUN_CWD', paths.run_cwd)
    #An ambient work factor or machine scale would move the priced kill point
    #from outside the case, so both are dropped and the scale is then re-set
    #to the value the case asks for.
    monkeypatch.delenv('NLANG_TEST_WORK_FACTOR', raising=False)
    monkeypatch.delenv('NLANG_GATE_MACHINE_SCALE', raising=False)
    if scale is not None:
        monkeypatch.setenv('NLANG_GATE_MACHINE_SCALE', scale)
    argv = ['run_e2e_tests.py', tools['ncc'], tools['nvm'], tools['ndb'],
            '--config=Debug']
    if sleep_ticks is not None:
        monkeypatch.setenv('NLANG_STUB_SLEEP', str(sleep_ticks))
    if table_fmt is not None:
        #_load_gate_time_table builds a fresh module per call, so one patched
        #instance stands in for the loader and carries the shrunk floors.
        table = tmp_path / 'gate_table.txt'
        table.write_text(table_fmt.format(name=entry), encoding='utf-8')
        table_mod = runner._load_gate_time_table()
        monkeypatch.setattr(table_mod, 'MIN_CAP_S', _SMALL_MIN_CAP_S)
        monkeypatch.setattr(table_mod, 'MIN_WATCHDOG_S',
                            _SMALL_MIN_WATCHDOG_S)
        monkeypatch.setattr(runner, '_load_gate_time_table',
                            lambda: table_mod)
        argv += ['--table', str(table)]
    monkeypatch.setattr(sys, 'argv', argv + list(extra_args))
    with pytest.raises(SystemExit) as caught:
        try:
            runner.main()
        finally:
            runner.teardown_scratch()
    return capsys.readouterr().out.splitlines(), caught.value.code


def _results_line(lines):
    for line in lines:
        if line.startswith('Results:'):
            return line
    raise AssertionError(f'no Results summary line in {lines}')


#The helper itself: what one verdict line may say about a compile that
#produced no artifact.
def test_exit_code_is_reported_when_stderr_is_empty():
    #ncc reporting success without writing the artifact (the shape of a
    #death before the artifact flush) has to be tellable from a rejection,
    #so the exit code prints on its own.
    detail = runner._compile_detail(0, b'')
    assert detail.startswith('exit=0')
    assert 'stderr' not in detail


def test_stderr_is_folded_onto_the_verdict_line():
    #One entry must stay one line: the gate salvages verdicts out of a leg's
    #output file by grepping whole lines, so a multi-line stderr would
    #strand the reason below the FAIL line that carries it.
    detail = runner._compile_detail(3, b'error: line one\r\nline two\n')
    assert '\n' not in detail and '\r' not in detail
    assert 'error: line one line two' in detail


def test_long_stderr_is_capped_after_the_exit_code():
    #The cap keeps one entry's verdict legible in a 2000-entry log; the exit
    #code precedes it, so truncation can never hide which kind of failure
    #this was.
    detail = runner._compile_detail(1, b'e' * 5000)
    head = detail.split('stderr: ', 1)[1]
    assert len(head) == runner.COMPILE_DETAIL_LIMIT
    assert detail.startswith('exit=1; ')


def test_undecodable_stderr_bytes_keep_the_exit_code():
    #A compiler that dies mid-write leaves partial bytes behind; decoding
    #must degrade to replacement characters, not take the exit code with it.
    detail = runner._compile_detail(2, b'\xff\xfe crashed')
    assert 'exit=2' in detail
    assert 'crashed' in detail


#End to end through main(), covering both sites that judge an absent artifact
#unexpectedly: the single-file path (one case), and the multi-module path
#(one case for the compile that returned without writing the artifact, plus
#three for a compile that never returned -- killed at the cap with an
#unexpected failure, killed at the cap against an expected rejection, and
#refused by the system before it ever started).
def test_single_file_compile_failure_verdict_names_the_compiler_reason(
        request, monkeypatch, capsys, tmp_path):
    entry = _make_single_corpus(request, _REJECT_PREFIX, exit_code=3)
    lines, code = _main_run(monkeypatch, capsys, tmp_path, entry)
    assert code == 1, lines
    fails = [ln for ln in lines if ln.startswith(f'FAIL {entry}')]
    assert len(fails) == 1, lines
    assert ('(compilation failed: exit=3; stderr: ncc: rejected '
            in fails[0]), fails[0]
    assert f'{entry}.n' in fails[0], fails[0]
    assert (_results_line(lines)
            == 'Results: 0 passed, 1 failed, 0 skipped (env-gated)'), lines


def test_multi_module_compile_failure_verdict_names_the_compiler_reason(
        request, monkeypatch, capsys, tmp_path):
    entry = _make_module_corpus(request, _MODULE_PREFIX,
                                {'mod_a': 3, 'mod_b': 0})
    lines, code = _main_run(monkeypatch, capsys, tmp_path, entry)
    assert code == 1, lines
    fails = [ln for ln in lines if ln.startswith(f'FAIL {entry}')]
    assert len(fails) == 1, lines
    assert ('(compilation failed: exit=3; stderr: ncc: rejected '
            in fails[0]), fails[0]
    #The compiler's own line names the module that failed; mod_b never got
    #compiled past it, so its name cannot appear.
    assert 'mod_a.n' in fails[0], fails[0]
    assert 'mod_b' not in fails[0], fails[0]


def test_multi_module_compile_timeout_counts_one_failure(
        request, monkeypatch, capsys, tmp_path):
    #A compile killed at the derived cap raises rather than returning with no
    #artifact, and that arm already judged the entry -- so the shared
    #"compilation failed" tail must not judge it a second time. Two verdicts
    #for one entry double main()'s failure count and write the entry's
    #MEASURE row twice, which is how the timing recorder would take the
    #second, meaningless reading as the entry's timing.
    entry = _make_module_corpus(request, _MODULE_PREFIX,
                                {'mod_a': 0, 'mod_b': 0})
    record = tmp_path / 'measure_rows.txt'
    lines, code = _main_run(
        monkeypatch, capsys, tmp_path, entry, ncc_body=_DEFAULT_SLEEP_BODY,
        sleep_ticks=5,
        table_fmt='# stub gate table\n'
                  'e2e-Debug {name} 1.00 1 e2e-serial - stub entry row\n',
        extra_args=['--record-out', str(record)])
    fails = [ln for ln in lines if ln.startswith(f'FAIL {entry}')]
    assert len(fails) == 1, lines
    #The one verdict is the timeout's own line: the exception names the
    #compile call that was killed, and the cap note marks it as the runner's
    #kill rather than a compiler rejection.
    assert '(compile error: ' in fails[0], fails[0]
    assert ('(TIMEOUT_BUDGET budget=2.00 watchdog=10.00)'
            in fails[0]), fails[0]
    assert code == 1, lines
    assert (_results_line(lines)
            == 'Results: 0 passed, 1 failed, 0 skipped (env-gated)'), lines
    rows = [ln for ln in record.read_text(encoding='utf-8').splitlines()
            if ln.startswith(f'MEASURE {entry} ')]
    assert len(rows) == 1, rows


def test_multi_module_timeout_on_expected_rejection_still_counts_once(
        request, monkeypatch, capsys, tmp_path):
    #Pins the deliberate half of the same change: an entry whose manifest
    #expected a compiler rejection -- and pinned in column 3 which rejection
    #-- but whose compile was killed instead of returning. The kill is the
    #one verdict, because a killed compile says nothing about what the
    #compiler would have printed. The old code judged the kill and then fell
    #through to the column-3 check against the empty diagnostics, so this
    #entry was counted failed *and* passed at once; a FAIL-line count alone
    #cannot see that, so the column-3 pin, the PASS absence and the Results
    #line are all asserted. The pin names the reject stub's own wording --
    #the killed compile prints nothing, so any expectation would fail it,
    #and with column 3 empty the fall-through verdict had been a bogus PASS
    #rather than a mismatch, which is why the pin is needed at all.
    entry = _make_module_corpus(request, _MODULE_PREFIX,
                                {'mod_a': 0, 'mod_b': 0})
    lines, code = _main_run(
        monkeypatch, capsys, tmp_path, entry, ncc_body=_DEFAULT_SLEEP_BODY,
        sleep_ticks=5, expected='compile_error', reject_pin='ncc: rejected',
        table_fmt='# stub gate table\n'
                  'e2e-Debug {name} 1.00 1 e2e-serial - stub entry row\n')
    fails = [ln for ln in lines if ln.startswith(f'FAIL {entry}')]
    assert len(fails) == 1, lines
    assert '(compile error: ' in fails[0], fails[0]
    assert not any(ln.startswith(f'PASS {entry}') for ln in lines), lines
    assert not any('(diagnostic mismatch)' in ln for ln in lines), lines
    assert not any('(compilation failed' in ln for ln in lines), lines
    assert code == 1, lines
    assert (_results_line(lines)
            == 'Results: 0 passed, 1 failed, 0 skipped (env-gated)'), lines


def test_multi_module_unspawnable_compiler_counts_one_failure_without_cap_note(
        request, monkeypatch, capsys, tmp_path):
    #The other half of the arm that judges a compile which never returned: a
    #tool that sits at its own path, fresh, so both stale guards pass and
    #the run reaches the compile -- but the system refuses to load it, so
    #nothing killed the compile and the verdict carries the system's own
    #error with no cap-provenance note. It must also be this entry's only
    #verdict, which is the same count fix as the cap-kill case above proven
    #for a plain raise: the old code judged the raise in the loop and again
    #in the shared tail for every exception, not only for the runner's kill.
    entry = _make_module_corpus(request, _MODULE_PREFIX,
                                {'mod_a': 0, 'mod_b': 0})
    record = tmp_path / 'measure_rows.txt'
    lines, code = _main_run(
        monkeypatch, capsys, tmp_path, entry,
        ncc_body=_NCC_BODY_UNSPAWNABLE, ncc_name='ncc.txt',
        extra_args=['--record-out', str(record)])
    fails = [ln for ln in lines if ln.startswith(f'FAIL {entry}')]
    assert len(fails) == 1, lines
    assert '(compile error: ' in fails[0], fails[0]
    assert not any('(TIMEOUT_' in ln for ln in lines), lines
    assert not any('(compilation failed' in ln for ln in lines), lines
    assert code == 1, lines
    assert (_results_line(lines)
            == 'Results: 0 passed, 1 failed, 0 skipped (env-gated)'), lines
    rows = [ln for ln in record.read_text(encoding='utf-8').splitlines()
            if ln.startswith(f'MEASURE {entry} ')]
    assert len(rows) == 1, rows
