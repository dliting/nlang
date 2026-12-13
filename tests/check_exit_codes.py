#!/usr/bin/env python3
"""ctest guard: uncaught-run exit codes and report text beyond the e2e
manifests' exit-code-only channel.

Usage: python check_exit_codes.py <case> <nlang-path> <nvm-path> <ncc-path>

Cases (one ctest entry each):
  filter_recursion   a catch filter whose evaluation never terminates
                     (infinite recursion) dies at the host level: the
                     RECURSE_LIMIT runtime_error surfaces as the plain
                     "Runtime error" report with rc 101 (spec §7.1 and
                     D-9: uncaught host-level deaths take the dedicated
                     runtime-termination code). No nlang clause can
                     catch the depth death, so the corpus's own return
                     values are unreachable — the report text and the
                     code together are the pin.
  nloader_failed     nvm on an unopenable artifact: the nloader failure
                     family throws while the closure loads, before the
                     user program's first instruction — a load-class
                     tool failure that keeps exit 1 (D-9 discriminator
                     arm).
  no_entry_artifact  nvm on an artifact whose source has no entry
                     point: the entry check throws at the Execute-time
                     entry inspection — the other load/entry-missing
                     arm, exit 1 stays (the exit-codes.md no-entry
                     convention keeps).
  ncc_compile_fail   ncc on a source that does not compile: compile
                     failure stays exit 1 (D-9).
  ncc_run_uncaught   ncc run on a compiled top-level thrower: the ncc
                     run arm's runtime death takes exit 101 (D-9
                     acceptance: every tool's runtime-error leg moves).
  nlang_run_channel  nlang on the D-9 discriminator corpus: the thrown
                     user exception's message carries an "nlink:" load
                     prefix, so a prefix-only classification would keep
                     exit 1 — the nlang leg must classify on the
                     host-error channel first and take 101 like its
                     three sibling legs (the family-75 manifest row
                     pins nvm/ncc at 101 for the same source).
"""
import os
import shutil
import subprocess
import sys
import tempfile

TIMEOUT_SEC = 60
SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
DEPTH_CORPUS = os.path.join(SCRIPT_DIR, 'e2e', 'filter_depth_hostdeath.n')
NLINK_CORPUS = os.path.join(
    SCRIPT_DIR, 'e2e', 'uncaught_nlink_named_class_101.n')
THROWER = os.path.join(SCRIPT_DIR, 'fixtures', 'nlang', 'thrower.n')


def fail(msg, r=None):
    print('FAIL %s' % msg)
    if r is not None:
        print('  rc=%d' % r.returncode)
        print('  stderr=%r' % r.stderr[:400])
    return 1


def run(argv):
    return subprocess.run(argv, capture_output=True, timeout=TIMEOUT_SEC)


def err_of(r):
    return r.stderr.decode('utf-8', 'replace')


def case_filter_recursion(tools):
    nlang = tools[0]
    r = run([nlang, DEPTH_CORPUS])
    if r.returncode != 101:
        return fail('filter recursion must exit 101', r)
    if 'Runtime error' not in err_of(r):
        return fail('host-level death must print the Runtime error report', r)
    if 'recursion limit exceeded' not in err_of(r):
        return fail('report must name the recursion limit', r)
    return 0


def case_nloader_failed(tools):
    nvm = tools[1]
    scratch = tempfile.mkdtemp(prefix='t10_nloader_')
    try:
        r = run([nvm, os.path.join(scratch, 'no_such_artifact.ncu')])
        if r.returncode != 1:
            return fail('nloader failure must exit 1 (tool layer)', r)
        if 'Runtime error: nloader failed:' not in err_of(r):
            return fail('report must carry the nloader failed prefix', r)
        return 0
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def case_no_entry_artifact(tools):
    nvm, ncc = tools[1], tools[2]
    scratch = tempfile.mkdtemp(prefix='t10_noentry_')
    try:
        src = os.path.join(scratch, 'no_entry.n')
        with open(src, 'w', encoding='utf-8') as f:
            f.write('// a source without main: links but has no entry\n')
        ncu = os.path.join(scratch, 'no_entry.ncu')
        built = run([ncc, 'build', src, '-o', ncu])
        if built.returncode != 0:
            return fail('a comment-only source must still build', built)
        r = run([nvm, ncu])
        if r.returncode != 1:
            return fail('no-entry artifact must exit 1 (tool layer)', r)
        if 'NLang VM: module has no entry point' not in err_of(r):
            return fail('report must name the missing entry point', r)
        return 0
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def case_ncc_compile_fail(tools):
    ncc = tools[2]
    scratch = tempfile.mkdtemp(prefix='t10_ccfail_')
    try:
        src = os.path.join(scratch, 'broken_syntax.n')
        with open(src, 'w', encoding='utf-8') as f:
            f.write('int x = ;\n')
        r = run([ncc, 'build', src,
                 '-o', os.path.join(scratch, 'broken_syntax.ncu')])
        if r.returncode != 1:
            return fail('compile failure must exit 1 (tool layer)', r)
        if 'Compilation failed.' not in err_of(r):
            return fail('compile failure must print the terminal marker', r)
        return 0
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def case_ncc_run_uncaught(tools):
    ncc = tools[2]
    scratch = tempfile.mkdtemp(prefix='t10_nccrun_')
    try:
        ncu = os.path.join(scratch, 'thrower.ncu')
        built = run([ncc, 'build', THROWER, '-o', ncu])
        if built.returncode != 0:
            return fail('thrower.n must compile', built)
        r = run([ncc, 'run', ncu])
        if r.returncode != 101:
            return fail('ncc run runtime arm must exit 101', r)
        if 'Runtime error' not in err_of(r) or 'boom' not in err_of(r):
            return fail('run arm must keep the Runtime error report', r)
        return 0
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def case_nlang_run_channel(tools):
    nlang = tools[0]
    r = run([nlang, NLINK_CORPUS])
    if r.returncode != 101:
        return fail('user-exception channel must exit 101 on nlang', r)
    if 'Runtime error' not in err_of(r):
        return fail('runtime death must print the Runtime error report', r)
    if 'nlink:' not in err_of(r):
        return fail('report must carry the exception message', r)
    return 0


CASES = {
    'filter_recursion': case_filter_recursion,
    'nloader_failed': case_nloader_failed,
    'no_entry_artifact': case_no_entry_artifact,
    'ncc_compile_fail': case_ncc_compile_fail,
    'ncc_run_uncaught': case_ncc_run_uncaught,
    'nlang_run_channel': case_nlang_run_channel,
}


def main():
    if len(sys.argv) != 5:
        print('usage: check_exit_codes.py <case> <nlang> <nvm> <ncc>')
        return 2
    handler = CASES.get(sys.argv[1])
    if handler is None:
        print('FAIL unknown case %r' % sys.argv[1])
        return 2
    rc = handler([os.path.abspath(p) for p in sys.argv[2:5]])
    if rc == 0:
        print('exitcodes %s: OK' % sys.argv[1])
    return rc


if __name__ == '__main__':
    sys.exit(main())
