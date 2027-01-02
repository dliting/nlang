"""asan_droots.py - direct-leak roots per test from a ctest ASan log.

One of the three census scripts that anchored the v0.16.27 deferred
settlement (docs/dev/deferred_settlement_v01627_design.md 3.3). Prints
every DIRECT leak root (the block the allocation stack attributes to)
for the requested tests, grouped by first frame. Direct roots are where
a holder fix must land; indirect blocks fall with them.

Usage:
    python3 -I tools/asan_droots.py /tmp/asan_ctest.log [test ...]

With no test names, every test with direct roots is listed.
"""

import re
import sys
from collections import Counter

HEAD = re.compile(r'^(Direct|Indirect) leak of (\d+) byte\(s\) in (\d+) object\(s\)')
RESULT = re.compile(r'^\s*\d+/\d+ Test\s+#\d+: (\S+)\s+\.+\s*\**(\w+)')
FRAME_NAME = re.compile(r'in ([A-Za-z_:][\w:<>(), *& ]*?)\(')


def roots(log_path):
    test = '?'
    cur = None
    found = {}   # test -> list of (bytes, frames)
    for line in open(log_path, encoding='utf-8', errors='replace'):
        line = line.rstrip('\n')
        m = RESULT.match(line)
        if m:
            test = m.group(1)
            cur = None
            continue
        m = HEAD.match(line)
        if m:
            cur = None
            if m.group(1) == 'Direct':
                cur = (int(m.group(2)), [])
                found.setdefault(test, []).append(cur)
            continue
        if cur is not None and line.strip().startswith('#'):
            fm = FRAME_NAME.search(line[line.find('#'):])
            if fm and not fm.group(1).startswith(('std::', 'operator ',
                                                   'malloc', 'calloc',
                                                   'realloc')):
                cur[1].append(fm.group(1))
    return found


def main():
    if len(sys.argv) < 2:
        print('usage: %s <ctest_asan_log> [test ...]' % sys.argv[0])
        return 2
    found = roots(sys.argv[1])
    want = sys.argv[2:]
    #Named tests print only themselves (an absent name prints nothing)
    #— no silent fallback to every test in the log.
    tests = [t for t in want if t in found] if want else sorted(found)
    for t in tests:
        rs = found.get(t, [])
        print('\n=== %s: %d direct roots ===' % (t, len(rs)))
        fam = Counter()
        for by, fr in rs:
            fam[fr[0] if fr else '??'] += 1
        for k, n in fam.most_common(12):
            one = next((by, fr) for by, fr in rs
                       if (fr[0] if fr else '??') == k)
            print('  %-46s n=%-3d bytes~%d' % (k, n, one[0]))
            print('      %s' % ' <- '.join(one[1][:6]))
    return 0


if __name__ == '__main__':
    sys.exit(main())
