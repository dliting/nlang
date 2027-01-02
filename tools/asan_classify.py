"""asan_classify.py - per-test failure/leak summary from a ctest ASan log.

One of the three census scripts that anchored the v0.16.27 deferred
settlement (docs/dev/deferred_settlement_v01627_design.md 3.3). Reads a
`ctest --output-on-failure` log produced with ASAN_OPTIONS=detect_leaks=1
and groups failing tests by their sanitizer error signature, with the
top in-namespace frames per test.

Caveat pinned by the settlement sessions: on a PARALLEL (-j) run the
RESULT line may be interleaved with leak output, so this tool's
per-test counts are indicative, never the gate. The gate metric is the
strict extraction `Test #N: <name> ...***Failed` (see asan_families.py
usage notes) diffed against the previous census.

Usage:
    python3 -I tools/asan_classify.py /tmp/asan_ctest.log
"""

import re
import sys

HEAD = re.compile(r'^(?:Direct|Indirect) leak of (\d+) byte\(s\) in (\d+) object\(s\)')
RESULT = re.compile(r'^\s*\d+/\d+ Test\s+#\d+: (\S+)\s+\.+\s*\**(\w+)')
FRAME = re.compile(r'in nlang::([A-Za-z_][A-Za-z0-9_:]*)')
ERR = re.compile(r'ERROR: AddressSanitizer: ([\w-]+)')


def classify(log_path):
    tests = {}
    pending = {'blocks': 0, 'bytes': 0, 'errs': [], 'frames': {}}

    def flush(name, status):
        tests[name] = dict(status=status, **pending)

    for line in open(log_path, encoding='utf-8', errors='replace'):
        line = line.rstrip('\n')
        m = RESULT.match(line)
        if m:
            flush(m.group(1), m.group(2))
            pending = {'blocks': 0, 'bytes': 0, 'errs': [], 'frames': {}}
            continue
        m = HEAD.match(line)
        if m:
            pending['blocks'] += 1
            pending['bytes'] += int(m.group(1))
            continue
        m = ERR.search(line)
        if m and m.group(1) not in pending['errs']:
            pending['errs'].append(m.group(1))
            continue
        m = FRAME.search(line)
        if m:
            f = m.group(1)
            pending['frames'][f] = pending['frames'].get(f, 0) + 1
    return tests


def main():
    if len(sys.argv) != 2:
        print('usage: %s <ctest_asan_log>' % sys.argv[0])
        return 2
    tests = classify(sys.argv[1])
    fails = {n: t for n, t in tests.items() if t['status'] != 'Passed'}
    print('tests parsed=%d failed=%d' % (len(tests), len(fails)))
    groups = {}
    for n, t in fails.items():
        key = '+'.join(t['errs']) if t['errs'] else (
            'leak-exit' if t['blocks'] else 'other')
        groups.setdefault(key, []).append((n, t))
    for key in sorted(groups, key=lambda k: -len(groups[k])):
        g = groups[key]
        print('\n=== %s (%d tests) ===' % (key, len(g)))
        for n, t in g:
            top = sorted(t['frames'].items(), key=lambda kv: -kv[1])[:3]
            print('  %-38s blocks=%-5d top=%s' % (n, t['blocks'],
                  ','.join('%s:%d' % kv for kv in top)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
