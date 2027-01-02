# e2e_shard.py -- manifest sharder for the tiered gates
# (docs/dev/gate_tiering_design.md). Splits an e2e manifest into K
# shards (deterministic round-robin, row text verbatim), runs the
# shard legs through run_e2e_tests.py with NLANG_E2E_MANIFEST, and
# aggregates one verdict. The default tour is THE RUNNER'S to define:
# this tool imports the runner module and asks it (default_tour), and
# owns no copy of "what the default tour is made of" — the duplicated
# knowledge whose stale copy once dropped the 46-row examples leg
# (E1). Both modes run their legs through ONE collector (run_legs), so
# "a red leg means FAIL" exists in one place, not one per mode (E2).
# An ambient NLANG_E2E_MANIFEST with no --manifest is refused: the
# front door has exactly two shapes, the full default tour or
# --manifest, and an environment variable is not a third one.
#
# The A/B mode compares a serial full-tour run against a sharded run
# by per-entry verdict SETS keyed per (scope, name) — per the
# deterministic-test ruling the assertions are time-independent, so
# equal sets prove verdict equivalence; shards become a T1 default
# only after one such A/B passes on a fixed commit.
#
# Usage:
#   python e2e_shard.py run --ncc NCC --nvm NVM [--ndb NDB] --shards K
#         --work-dir DIR [--manifest FILE] [--config CFG] [--timeout SEC]
#         (--manifest absent = the runner's default tour)
#   python e2e_shard.py ab --ncc NCC --nvm NVM --shards K --work-dir DIR
#         [--manifest FILE] [--config CFG] [--timeout SEC]
# Verdict line: "GATE e2e_shard_<mode>: PASS" (or FAIL), exit code
# follows.

import argparse
import collections
import importlib.util
import os
import subprocess
import sys
from pathlib import Path

RUNNER_PATH = Path(__file__).resolve().parent.parent / "tests" / "e2e" / \
    "run_e2e_tests.py"


def _load_runner():
    """The runner module loaded by path — the same importlib shape the
    runner itself uses for the gate-time table (_load_gate_time_table):
    the tour contract is the runner's to own, so the tool imports the
    module instead of restating the contract. The runner validates the
    ambient NLANG_E2E_SCRATCH_TAG at import; a bad value exits cleanly
    naming the variable, not as a raw traceback."""
    spec = importlib.util.spec_from_file_location("run_e2e_tests",
                                                  RUNNER_PATH)
    #An absent runner file is missing input, not a silent fallback.
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load %s" % RUNNER_PATH)
    module = importlib.util.module_from_spec(spec)
    try:
        spec.loader.exec_module(module)
    except ValueError as e:
        print("ERROR: %s (bad NLANG_E2E_SCRATCH_TAG — unset it or use "
              "a valid tag)" % e, file=sys.stderr)
        sys.exit(2)
    return module


RUNNER = _load_runner()

Leg = collections.namedtuple("Leg", "kind label scope manifest log")
#One runner invocation: the manifest to run, the log to write and the
#scope prefix its collected verdict keys carry. kind 'shard' = one of
#the main pass's K splits (counts in the GATE PASS line); 'serial' = a
#pass carried whole (the examples leg, ab's unsharded side).


def _scope_prefix(scope):
    """The collection prefix for one tour pass's verdict keys, pinned
    verbatim — 'examples:' — so DIFF lines keep the committed shape.
    A scope the map does not know (some future third pass) fails
    loudly here instead of collapsing two passes' keys into one
    bucket."""
    if scope == "manifest.txt":
        return ""
    if scope == "examples_manifest.txt":
        return "examples:"
    raise KeyError("no collection prefix for scope %r" % scope)


def tool_argv(args):
    """The runner prefix: tools first, optional --config last."""
    out = [args.ncc, args.nvm]
    if args.ndb:
        out.append(args.ndb)
    if args.config:
        out.append("--config=" + args.config)
    return out


def resolve_tour(args, work_dir):
    """--manifest wins (a single-scope override, as before); absent,
    the RUNNER's default tour, materialized under the work dir: each
    (scope, files) pass concatenates verbatim into a scope-named file
    — a file NAMED examples_manifest.txt rides the committed pass's
    machinery (the runner keys an override's sources, artifacts and
    gate pricing on that basename). The tool holds no knowledge of
    what the tour contains. Returns [(scope, path)]; scope None for
    the --manifest override."""
    if args.manifest:
        return [(None, Path(args.manifest))]
    work_dir.mkdir(parents=True, exist_ok=True)
    tour = []
    for scope, files in RUNNER.default_tour():
        chunks = [Path(p).read_text(encoding="utf-8") for p in files]
        #The runner reads each pass's files as line streams, so a
        #family file saved without a final newline costs it nothing;
        #THIS concat is the tool's own and owns the boundary — without
        #the guard the last row fuses into the next file's first in
        #every sharded run while the A/B (both sides read the same
        #materialized file) stays blind to it.
        text = "".join(c if c.endswith("\n") else c + "\n"
                       for c in chunks)
        path = work_dir / scope
        if scope == "examples_manifest.txt":
            ex_dir = work_dir / "examples"
            ex_dir.mkdir(parents=True, exist_ok=True)
            path = ex_dir / scope
        path.write_text(text, encoding="utf-8")
        tour.append((scope, path))
    return tour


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


def _shard_legs(manifest, args, work_dir):
    """One shard leg per split of the main corpus; logs named after
    the shard files."""
    rows = parse_manifest(Path(manifest).read_text(encoding="utf-8"))
    legs = []
    for path in write_shards(rows, args.shards, work_dir):
        legs.append(Leg("shard", "shard " + path.stem, "", path,
                        work_dir / (path.stem + ".log")))
    return legs


def plan_legs(args, work_dir):
    """The sharded-side leg plan both modes share: --manifest shards
    alone (the override is the whole plan); the default tour shards
    its manifest.txt pass K ways and carries every other pass whole —
    splitting the big corpus while the 46-row examples leg rides the
    runner's scope machinery is this tool's split POLICY; WHAT the
    tour contains stays the runner's to say."""
    tour = resolve_tour(args, work_dir)
    if args.manifest:
        return _shard_legs(tour[0][1], args, work_dir)
    legs = []
    for scope, path in tour:
        if scope == "manifest.txt":
            legs.extend(_shard_legs(path, args, work_dir))
        else:
            legs.append(Leg("serial",
                            "examples pass" if scope == "examples_manifest.txt"
                            else "pass " + scope,
                            _scope_prefix(scope), path,
                            work_dir / "examples.log"))
    return legs


def ab_serial_legs(args, work_dir):
    """The A leg: the same tour (or override) run whole, unsharded —
    the ab_-prefixed logs never collide with the B side's. The
    examples pass runs in BOTH legs (once here, once on the sharded
    side), so the tour's second pass stays covered while the
    comparison proves the split preserves verdicts."""
    legs = []
    for scope, path in resolve_tour(args, work_dir):
        if scope is None or scope == "manifest.txt":
            legs.append(Leg("serial", "", "", path,
                            work_dir / "ab_serial.log"))
        else:
            legs.append(Leg("serial", "", _scope_prefix(scope), path,
                            work_dir / "ab_examples.log"))
    return legs


def _run_one(runner_args, manifest_path, log_path, timeout):
    env = dict(os.environ)
    env["NLANG_E2E_MANIFEST"] = str(manifest_path)
    argv = [sys.executable]
    if sys.flags.isolated:
        #Both committed chains launch this tool under -I; the legs
        #inherit that isolation instead of silently dropping it.
        argv.append("-I")
    argv.append(str(RUNNER_PATH))
    argv.extend(runner_args)
    if timeout:
        argv.append("--timeout=%d" % timeout)
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.run(argv, env=env, stdout=log,
                              stderr=subprocess.STDOUT)
    return proc.returncode


def run_legs(legs, args, quiet=False):
    """Run every leg through the same _run_one shell and collect
    (leg, rc) — the ONE red-leg collection path both modes share. E2's
    defect class was two hand-written aggregations (ab filtered reds
    at the end, run appended unconditionally mid-loop); one collector,
    one condition. The modes differ only in what they do with the
    results."""
    tool_args = tool_argv(args)
    results = []
    for leg in legs:
        rc = _run_one(tool_args, leg.manifest, leg.log, args.timeout)
        if not quiet:
            print("%s rc=%d" % (leg.label, rc))
        results.append((leg, rc))
    return results


def _collect(log_path, scope=""):
    text = log_path.read_text(encoding="utf-8", errors="replace")
    return parse_runner_output(text, scope)


def _leg_digest(log_path, rc):
    """The console's one window into a leg log: the Results: count
    always — a green leg still shows its pass/skip counts online —
    and on a red leg the Failures: block plus the log head, where
    the startup guards print. CI keeps only what the console
    carried: a bare "rc=355" line hides every entry name and every
    guard message behind a discarded VM."""
    if not Path(log_path).is_file():
        return
    lines = Path(log_path).read_text(
        encoding="utf-8", errors="replace").splitlines()
    for line in lines:
        if line.startswith("Results:"):
            print(line)
            break
    if rc == 0:
        return
    head = next((i for i, line in enumerate(lines)
                 if line.strip() == "Failures:"), None)
    if head is not None:
        for line in lines[head + 1:]:
            if line.strip() and not line.startswith(" "):
                break
            print(line)
    for line in lines[:10]:
        print(line)


def cmd_run(args):
    work_dir = Path(args.work_dir)
    results = run_legs(plan_legs(args, work_dir), args)
    for leg, rc in results:
        _leg_digest(leg.log, rc)
    bad = [(leg.label, rc) for leg, rc in results if rc != 0]
    if bad:
        print("GATE e2e_shard_run: FAIL (%d run(s) red)" % len(bad))
        return 1
    shards = sum(1 for leg, _ in results if leg.kind == "shard")
    print("GATE e2e_shard_run: PASS (%d shards)" % shards)
    return 0


def cmd_ab(args):
    """Serial full-tour run vs sharded run on the same commit and
    tools: verdict sets keyed per (scope, name) must be equal
    (deterministic assertions). Both sides' legs flow through the
    same run_legs; each side's keys carry its legs' scope prefixes."""
    work_dir = Path(args.work_dir)
    a = run_legs(ab_serial_legs(args, work_dir), args, quiet=True)
    b = run_legs(plan_legs(args, work_dir), args, quiet=True)
    sp = set()
    sf = set()
    for leg, _ in a:
        p, f = _collect(leg.log, leg.scope)
        sp |= p
        sf |= f
    shard_p = set()
    shard_f = set()
    for leg, _ in b:
        p, f = _collect(leg.log, leg.scope)
        shard_p |= p
        shard_f |= f
    match, diffs = ab_compare(sp, sf, shard_p, shard_f)
    for d in diffs:
        print("DIFF: %s" % d)
    red = [rc for _, rc in a + b if rc != 0]
    if red:
        #A red underlying run makes the comparison void — the A/B is
        #only evidence on green runs.
        print("GATE e2e_shard_ab: FAIL (underlying run red: %d of %d)"
              % (len(red), len(a) + len(b)))
        return 1
    if not match:
        print("GATE e2e_shard_ab: FAIL (%d verdict diffs)" % len(diffs))
        return 1
    shards = sum(1 for leg, _ in b if leg.kind == "shard")
    print("GATE e2e_shard_ab: PASS (%d entries, %d shards)"
          % (len(sp) + len(sf), shards))
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="mode", required=True)

    for name in ("run", "ab"):
        p = sub.add_parser(name)
        p.add_argument("--manifest", default=None,
                       help="e2e manifest to shard (default: the "
                            "runner's default tour)")
        p.add_argument("--ncc", required=True)
        p.add_argument("--nvm", required=True)
        p.add_argument("--ndb")
        p.add_argument("--config", default=None,
                       help="passed through to the runner (e.g. Debug)")
        p.add_argument("--shards", type=int, required=True)
        p.add_argument("--work-dir", required=True)
        p.add_argument("--timeout", type=int, default=None)

    args = parser.parse_args()
    #The runner pins each entry's compile to its artifact directory
    #(run_e2e_tests.py's cwd=out_dir), so a relative tool path passes
    #the throat's isfile check and then dies with ENOENT on every
    #entry — the 2026-12-28 acceptance misfire. Resolve at the door;
    #the legs only ever see absolute tool paths.
    for tool in ("ncc", "nvm", "ndb"):
        if getattr(args, tool):
            setattr(args, tool, os.path.abspath(getattr(args, tool)))
    if not args.manifest and os.environ.get("NLANG_E2E_MANIFEST"):
        #The front door has exactly two shapes: the runner's full
        #default tour, or --manifest. An ambient NLANG_E2E_MANIFEST is
        #not a third door — honoring it would silently narrow the
        #front door (E1's class), and silently ignoring it would hand
        #an interactive user an unexpected full run. Refuse loudly.
        print("ERROR: NLANG_E2E_MANIFEST is set; this tool's front "
              "door is the full default tour or --manifest — unset "
              "the variable or pass --manifest to scope the run",
              file=sys.stderr)
        sys.exit(2)
    if args.mode == "run":
        sys.exit(cmd_run(args))
    sys.exit(cmd_ab(args))


if __name__ == "__main__":
    main()
