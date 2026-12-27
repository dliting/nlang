"""asan_families.py - leak allocation-site families from a ctest ASan log.

One of the three census scripts that anchored the v0.16.27 deferred
settlement (docs/dev/deferred_settlement_v01627_design.md 3.3). Groups
every Direct/Indirect leak block by its first non-allocating stack
frame (the allocation "family") and prints the families by total bytes,
with the deepest representative stack per family.

This grouping is the census's primary signal: the settlement's fix
wave landed when whole families (yylex, view handles, freed shells)
collapsed to zero rather than when byte totals moved.

Usage:
    python3 -I tools/asan_families.py /tmp/asan_ctest.log
"""

import re
import sys
from collections import Counter

HEAD = re.compile(r'^(Direct|Indirect) leak of (\d+) byte\(s\) in (\d+) object\(s\)')
RESULT = re.compile(r'^\s*\d+/\d+ Test\s+#\d+: (\S+)\s+\.+\s*\**(\w+)')
FRAME_NAME = re.compile(r'in ([A-Za-z_:][\w:<>(), *& ]*?)\(')
ALLOC_SITES = ('operator new', 'operator new[]', 'malloc', 'calloc',
               'realloc', 'strdup')


def families(log_path):
    blocks = []          # (bytes, direct, test, frames tuple)
    test = '?'

    for line in open(log_path, encoding='utf-8', errors='replace'):
        line = line.rstrip('\n')
        m = RESULT.match(line)
        if m:
            test = m.group(1)
            continue
        m = HEAD.match(line)
        if m:
            blocks.append((int(m.group(2)), m.group(1), test, []))
            continue
        if blocks and line.strip().startswith('#'):
            fm = FRAME_NAME.search(line[line.find('#'):])
            if fm:
                fn = fm.group(1)
                if fn in ALLOC_SITES or fn.startswith('std::'):
                    continue
                blocks[-1][3].append(fn)
    return blocks


def main():
    if len(sys.argv) != 2:
        print('usage: %s <ctest_asan_log>' % sys.argv[0])
        return 2
    blocks = families(sys.argv[1])
    fam = Counter()
    fam_direct = Counter()
    fam_bytes = Counter()
    fam_tests = {}
    fam_stack = {}
    for by, d, t, fr in blocks:
        key = (fr[0] if fr else '??')
        fam[key] += 1
        if d == 'Direct':
            fam_direct[key] += 1
        fam_bytes[key] += by
        fam_tests.setdefault(key, set()).add(t)
        if key not in fam_stack or len(fr) > len(fam_stack[key]):
            fam_stack[key] = fr

    print('FAMILIES BY BYTES (blocks [direct]/bytes/tests):')
    for key, by in fam_bytes.most_common(30):
        tests = sorted(fam_tests[key])
        print('\n%s : %d blocks [%d direct], %d bytes, %d tests'
              % (key, fam[key], fam_direct[key], by, len(tests)))
        print('  tests: %s' % ','.join(tests[:4]))
        print('  stack: %s' % ' <- '.join(fam_stack[key][:7]))
    return 0


if __name__ == '__main__':
    sys.exit(main())
