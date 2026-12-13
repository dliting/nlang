#!/usr/bin/env python3
"""ctest guard: uncaught-run exit codes and report text beyond the e2e
manifests' exit-code-only channel.

Usage: python check_exit_codes.py <case> <nlang-path>

Cases (one ctest entry each):
  filter_recursion  a catch filter whose evaluation never terminates
                    (infinite recursion) dies at the host level: the
                    RECURSE_LIMIT runtime_error surfaces as the plain
                    "Runtime error" report with rc 1 (spec §7.1; the
                    Task 10 migration retargets this to exit 101). No
                    nlang clause can catch the depth death, so the
                    corpus's own return values are unreachable — the
                    report text and the code together are the pin.
"""
import os
import subprocess
import sys

TIMEOUT_SEC = 60
SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
DEPTH_CORPUS = os.path.join(SCRIPT_DIR, 'e2e', 'filter_depth_hostdeath.n')


def fail(msg, r=None):
    print('FAIL %s' % msg)
    if r is not None:
        print('  rc=%d' % r.returncode)
        print('  stderr=%r' % r.stderr[:400])
    return 1


def case_filter_recursion(nlang):
    r = subprocess.run([nlang, DEPTH_CORPUS],
                       capture_output=True, timeout=TIMEOUT_SEC)
    err = r.stderr.decode('utf-8', 'replace')
    if r.returncode != 1:
        return fail('filter recursion must exit 1', r)
    if 'Runtime error' not in err:
        return fail('host-level death must print the Runtime error report', r)
    if 'recursion limit exceeded' not in err:
        return fail('report must name the recursion limit', r)
    return 0


CASES = {
    'filter_recursion': case_filter_recursion,
}


def main():
    if len(sys.argv) != 3:
        print('usage: check_exit_codes.py <case> <nlang-path>')
        return 2
    handler = CASES.get(sys.argv[1])
    if handler is None:
        print('FAIL unknown case %r' % sys.argv[1])
        return 2
    rc = handler(os.path.abspath(sys.argv[2]))
    if rc == 0:
        print('exitcodes %s: OK' % sys.argv[1])
    return rc


if __name__ == '__main__':
    sys.exit(main())
