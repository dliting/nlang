# e2e_shard.py -- manifest sharder for the tiered gates
# (docs/dev/gate_tiering_design.md). Splits an e2e manifest into K
# shards (deterministic round-robin, row text verbatim), runs the
# shard legs through run_e2e_tests.py with NLANG_E2E_MANIFEST, and
# aggregates one verdict. The default run covers the runner's full
# default tour: the families bundle split K ways plus the examples
# pass carried by one scope-named override (a families-only default
# would silently drop the 46-row examples leg). The A/B mode compares
# a serial full-tour run against a sharded run by per-entry verdict
# SETS keyed per (scope, name) — per the deterministic-test ruling
# the assertions are time-independent, so equal sets prove verdict
# equivalence; shards become a T1 default only after one such A/B
# passes on a fixed commit.
#
# Usage:
#   python e2e_shard.py run --ncc NCC --nvm NVM [--ndb NDB] --shards K
#         --work-dir DIR [--manifest FILE] [--config CFG] [--timeout SEC]
#         (--manifest absent = the runner's default tour: the families
#          bundle plus the examples pass)
#   python e2e_shard.py ab --ncc NCC --nvm NVM --shards K --work-dir DIR
#         [--manifest FILE] [--config CFG] [--timeout SEC]
# Verdict line: "GATE e2e_shard_<mode>: PASS" (or FAIL), exit code
# follows.

import argparse
import os
import subprocess
import sys
from pathlib import Path

RUNNER = Path(__file__).resolve().parent.parent / "tests" / "e2e" / \
    "run_e2e_tests.py"

FAMILIES_DIR = RUNNER.parent / "families"
EXAMPLES_MANIFEST = RUNNER.parent / "examples_manifest.txt"


def default_tour_text(families_dir=None, examples_path=None):
    """The runner's default tour is TWO passes (run_e2e_tests.py's
    _manifest_configs): the families bundle as the main scope plus the
    examples pass when its committed manifest exists — the families
    bundle alone is NOT the default (2840 vs 2886 rows on this tree).
    Returns (main_text, examples_text)."""
    d = Path(families_dir) if families_dir else FAMILIES_DIR
    main = "".join(p.read_text(encoding="utf-8")
                    for p in sorted(d.glob("*.txt")))
    ex = Path(examples_path) if examples_path else EXAMPLES_MANIFEST
    examples = ex.read_text(encoding="utf-8") if ex.is_file() else ""
    return main, examples


def tool_argv(args):
    """The runner prefix: tools first, optional --config last."""
    out = [args.ncc, args.nvm]
    if args.ndb:
        out.append(args.ndb)
    if args.config:
        out.append("--config=" + args.config)
    return out


def resolve_tour(args, work_dir, families_dir=None, examples_path=None):
    """--manifest wins (a single-scope override, as before); absent
    it materializes the runner's default tour: the families bundle
    as manifest.txt plus, when the committed examples manifest
    exists, a scope-named examples_manifest.txt copy — the runner
    keys an override's sources, artifacts and pricing on that
    basename, so the copy rides the committed pass's machinery.
    Returns (main_path, examples_path_or_None)."""
    if args.manifest:
        return Path(args.manifest), None
    work_dir.mkdir(parents=True, exist_ok=True)
    main_text, examples_text = default_tour_text(families_dir,
                                                  examples_path)
    main = work_dir / "manifest.txt"
    main.write_text(main_text, encoding="utf-8")
    if not examples_text:
        return main, None
    ex_dir = work_dir / "examples"
    ex_dir.mkdir(parents=True, exist_ok=True)
    examples = ex_dir / "examples_manifest.txt"
    examples.write_text(examples_text, encoding="utf-8")
    return main, examples


def parse_manifest(text):
    """Data rows only: comments and blank lines dropped, row text kept
    verbatim (the expectations column carries spaces)."""
    rows = []
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue
        rows.append(line.rstrip("\r\n").rstrip())
    return rows


def shard_rows(rows, shard_count):
    """Deterministic round-robin: row i goes to shard i % K, preserving
    manifest order within each shard. K above the row count clamps to
    one row per shard (empty shards would spawn pointless subprocess
    runs)."""
    shard_count = max(1, min(shard_count, len(rows)))
    shards = [[] for _ in range(shard_count)]
    for index, row in enumerate(rows):
        shards[index % shard_count].append(row)
    return shards


def write_shards(rows, shard_count, work_dir):
    """Write shard manifests next to the real one and return their
    paths. The override loader skips comments, so shards carry data
    rows only."""
    work_dir.mkdir(parents=True, exist_ok=True)
    paths = []
    for number, shard in enumerate(shard_rows(rows, shard_count), start=1):
        path = work_dir / ("shard_%03d.txt" % number)
        path.write_text("\n".join(shard) + "\n", encoding="utf-8",
                        newline="\n")
        paths.append(path)
    return paths


def parse_runner_output(text, scope=""):
    """Per-entry verdict sets from a run_e2e_tests.py log: PASS lines
    and the trailing Failures: list ("<name>: <reason>"). scope
    prefixes the keys: the default tour runs two passes whose names
    may repeat (class_basic exists in both corpora), so bare-name
    sets would collapse the two verdicts and could mask opposite
    flips."""
    passed, failed = set(), set()
    in_failures = False
    for line in text.splitlines():
        if line.startswith("PASS "):
            passed.add(scope + line.split()[1])
            continue
        if line.strip() == "Failures:":
            in_failures = True
            continue
        if in_failures and line.startswith("  "):
            failed.add(scope + line.strip().split(":", 1)[0])
    return passed, failed


def ab_compare(serial_passed, serial_failed, shard_passed, shard_failed):
    """Verdict-set equality. Returns (match, human-readable diffs)."""
    diffs = []
    for name in sorted(serial_passed - shard_passed):
        diffs.append("serial PASS, shard not: %s" % name)
    for name in sorted(shard_passed - serial_passed):
        diffs.append("shard PASS, serial not: %s" % name)
    for name in sorted(serial_failed - shard_failed):
        diffs.append("serial FAIL, shard not: %s" % name)
    for name in sorted(shard_failed - serial_failed):
        diffs.append("shard FAIL, serial not: %s" % name)
    return (not diffs), diffs


def _run_one(runner_args, manifest_path, log_path, timeout):
    env = dict(os.environ)
    env["NLANG_E2E_MANIFEST"] = str(manifest_path)
    argv = [sys.executable, str(RUNNER)] + runner_args
    if timeout:
        argv.append("--timeout=%d" % timeout)
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.run(argv, env=env, stdout=log,
                              stderr=subprocess.STDOUT)
    return proc.returncode


def _collect(log_path, scope=""):
    text = log_path.read_text(encoding="utf-8", errors="replace")
    return parse_runner_output(text, scope)


def cmd_run(args):
    work_dir = Path(args.work_dir)
    manifest, examples = resolve_tour(args, work_dir)
    rows = parse_manifest(manifest.read_text(encoding="utf-8"))
    paths = write_shards(rows, args.shards, work_dir)
    tool_args = tool_argv(args)
    results = []
    for path in paths:
        log = work_dir / (path.stem + ".log")
        rc = _run_one(tool_args, path, log, args.timeout)
        results.append((path.stem, rc))
    bad = [(name, rc) for name, rc in results if rc != 0]
    for name, rc in results:
        print("shard %s rc=%d" % (name, rc))
    if examples is not None:
        #The default tour's second pass: one serial invocation of the
        #scope-named examples copy (46 tiny rows — the split under
        #test is the main corpus; the tour stays covered either way).
        log = work_dir / "examples.log"
        rc = _run_one(tool_args, examples, log, args.timeout)
        print("examples pass rc=%d" % rc)
        if rc != 0:
            bad.append(("examples", rc))
    if bad:
        print("GATE e2e_shard_run: FAIL (%d run(s) red)" % len(bad))
        return 1
    print("GATE e2e_shard_run: PASS (%d shards)" % len(paths))
    return 0


def cmd_ab(args):
    """Serial full-tour run vs sharded run on the same commit and
    tools: verdict sets keyed per (scope, name) must be equal
    (deterministic assertions). The examples pass runs in both legs
    with the same invocation shape — the comparison proves the
    main split preserves verdicts while the tour's second pass
    stays covered."""
    work_dir = Path(args.work_dir)
    manifest, examples = resolve_tour(args, work_dir)
    rows = parse_manifest(manifest.read_text(encoding="utf-8"))
    tool_args = tool_argv(args)
    red = []
    serial_log = work_dir / "ab_serial.log"
    red.append(_run_one(tool_args, manifest, serial_log, args.timeout))
    sp, sf = _collect(serial_log)
    if examples is not None:
        ex_log = work_dir / "ab_examples.log"
        red.append(_run_one(tool_args, examples, ex_log, args.timeout))
        p, f = _collect(ex_log, "examples:")
        sp |= p
        sf |= f
    paths = write_shards(rows, args.shards, work_dir)
    for path in paths:
        log = work_dir / (path.stem + ".log")
        red.append(_run_one(tool_args, path, log, args.timeout))
    shard_p, shard_f = set(), set()
    for path in paths:
        p, f = _collect(work_dir / (path.stem + ".log"))
        shard_p |= p
        shard_f |= f
    if examples is not None:
        ex_log = work_dir / "examples.log"
        red.append(_run_one(tool_args, examples, ex_log, args.timeout))
        p, f = _collect(ex_log, "examples:")
        shard_p |= p
        shard_f |= f
    match, diffs = ab_compare(sp, sf, shard_p, shard_f)
    for d in diffs:
        print("DIFF: %s" % d)
    red_rcs = [rc for rc in red if rc != 0]
    if red_rcs:
        #A red underlying run makes the comparison void — the A/B
        #is only evidence on green runs.
        print("GATE e2e_shard_ab: FAIL (underlying run red: %d of %d)"
              % (len(red_rcs), len(red)))
        return 1
    if not match:
        print("GATE e2e_shard_ab: FAIL (%d verdict diffs)" % len(diffs))
        return 1
    print("GATE e2e_shard_ab: PASS (%d entries, %d shards)"
          % (len(sp) + len(sf), len(paths)))
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="mode", required=True)

    for name in ("run", "ab"):
        p = sub.add_parser(name)
        p.add_argument("--manifest", default=None,
                       help="e2e manifest to shard (default: the "
                            "runner's default tour — families "
                            "bundle plus the examples pass)")
        p.add_argument("--ncc", required=True)
        p.add_argument("--nvm", required=True)
        p.add_argument("--ndb")
        p.add_argument("--config", default=None,
                       help="passed through to the runner (e.g. Debug)")
        p.add_argument("--shards", type=int, required=True)
        p.add_argument("--work-dir", required=True)
        p.add_argument("--timeout", type=int, default=None)

    args = parser.parse_args()
    if args.mode == "run":
        sys.exit(cmd_run(args))
    sys.exit(cmd_ab(args))


if __name__ == "__main__":
    main()
