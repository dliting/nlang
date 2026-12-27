# e2e_shard_test.py -- self-test corpus for the manifest sharder.
# Pins the invariants the tiered gates depend on: shard assignment is
# deterministic, every manifest data row lands in exactly one shard
# (coverage without loss or duplication), row text travels verbatim
# (expectations carry spaces), and the A/B comparator judges verdict-
# set equality rather than line order. The systemic-fix pins: the tour
# comes FROM THE RUNNER (E1 -- the tool holds no copy of what the
# default tour is made of; the fake-tree sentinel catches the
# import-time-constant trap C3), an ambient NLANG_E2E_MANIFEST with
# no --manifest is refused (C2), and both modes collect red legs
# through ONE code path (E2 -- an all-green leg set must PASS).
# Run: python e2e_shard_test.py
# Verdict line: "GATE e2e_shard_selftest: PASS" (or FAIL), exit code
# follows. Per the ctest-override lesson the sentinel is computed from
# the assertions themselves, never printed unconditionally.

import contextlib
import io
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import e2e_shard
from e2e_shard import (parse_manifest, shard_rows, write_shards,
                       parse_runner_output, ab_compare, resolve_tour,
                       tool_argv, plan_legs, ab_serial_legs,
                       _leg_digest)


failures = []

def check(cond, msg):
    if not cond:
        failures.append(msg)

MANIFEST = """#section header comment
return_literal 42

var_decl_init 10
# another comment
compound_subscript_struct_elem_error compile_error compound assignment is not supported on struct values
stabilize_indep_sweep 42
stdlib_regex_size 0
conc_mutex_counter 16
"""


def test_parse_manifest():
    rows = parse_manifest(MANIFEST)
    check(len(rows) == 6, "parse: expected 6 data rows, got %d" % len(rows))
    check(rows[2] == "compound_subscript_struct_elem_error compile_error "
                     "compound assignment is not supported on struct values",
          "parse: row text must travel verbatim (expectation spaces), got %r"
          % rows[2])
    check(not any(r.lstrip().startswith("#") for r in rows),
          "parse: comment lines must be dropped")


def test_shard_rows_round_robin():
    rows = ["a 1", "b 2", "c 3", "d 4", "e 5", "f 6", "g 7"]
    shards = shard_rows(rows, 3)
    check(len(shards) == 3, "shard: expected 3 shards, got %d" % len(shards))
    check([len(s) for s in shards] == [3, 2, 2],
          "shard: round-robin sizes must be [3, 2, 2], got %r"
          % [len(s) for s in shards])
    check(shards[0] == ["a 1", "d 4", "g 7"],
          "shard: shard 0 must hold rows 0/3/6 in order, got %r" % shards[0])
    union = [r for s in shards for r in s]
    check(sorted(union) == sorted(rows),
          "shard: shards must cover every row exactly once")


def test_shard_rows_deterministic_and_clamped():
    rows = ["a 1", "b 2"]
    check(shard_rows(rows, 4) == shard_rows(rows, 4),
          "shard: assignment must be deterministic")
    clamped = shard_rows(rows, 4)
    check(len([s for s in clamped if s]) == 2,
          "shard: k above row count must clamp to one row per shard")


def test_parse_runner_output():
    log = """PASS return_literal (exit=42)
PASS var_decl_init (exit=10)

Failures:
  stabilize_indep_sweep: expected=42 actual=1
  stdlib_regex_size: runtime error: timed out
"""
    passed, failed = parse_runner_output(log)
    check(passed == {"return_literal", "var_decl_init"},
          "verdicts: passed set wrong, got %r" % passed)
    check(failed == {"stabilize_indep_sweep", "stdlib_regex_size"},
          "verdicts: failed set wrong, got %r" % failed)


def test_ab_compare():
    p1, f1 = {"a"}, set()
    p2, f2 = {"a"}, set()
    match, diffs = ab_compare(p1, f1, p2, f2)
    check(match and not diffs, "ab: identical sets must match")
    match, diffs = ab_compare(p1, {"b"}, p2, f2)
    check(not match and "b" in "".join(diffs),
          "ab: a serial-only failure must be reported")


def test_parse_runner_output_scope():
    p, f = parse_runner_output("PASS a\nPASS b\n", "examples:")
    check(p == {"examples:a", "examples:b"},
          "scope keys: prefix rides the verdict names, got %r" % p)
    p, f = parse_runner_output("PASS a\nFailures:\n  b: boom\n",
                               "examples:")
    check(f == {"examples:b"},
          "scope keys: failures prefix too, got %r" % f)


class _Args:
    def __init__(self, ncc, nvm, ndb=None, config=None):
        self.ncc, self.nvm, self.ndb, self.config = ncc, nvm, ndb, config


def test_tool_argv():
    check(tool_argv(_Args("n", "v")) == ["n", "v"],
          "argv: bare shape is tools only, got %r"
          % tool_argv(_Args("n", "v")))
    check(tool_argv(_Args("n", "v", ndb="d")) == ["n", "v", "d"],
          "argv: ndb appends, got %r" % tool_argv(_Args("n", "v", ndb="d")))
    check(tool_argv(_Args("n", "v", ndb="d", config="Debug")) ==
          ["n", "v", "d", "--config=Debug"],
          "argv: config rides last, got %r"
          % tool_argv(_Args("n", "v", ndb="d", config="Debug")))


def test_write_shards_round_trip():
    import tempfile
    rows = parse_manifest(MANIFEST)
    with tempfile.TemporaryDirectory() as tmp:
        paths = write_shards(rows, 2, Path(tmp))
        check(len(paths) == 2, "write: expected 2 shard files")
        merged = []
        for p in paths:
            merged.extend(parse_manifest(p.read_text(encoding="utf-8")))
        check(sorted(merged) == sorted(rows),
              "write: shard files must round-trip every row verbatim")


def _fake_runner_tree(base):
    """A minimal runner-layout tree: families/*.txt plus the committed
    examples manifest at the SCRIPT_DIR level, every file carrying
    sentinel rows distinct from the real tree's -- a content check can
    then tell the fake derivation from the real one's (C3's trap: a
    structural "two passes" assertion passes even when the derivation
    still reads the real tree)."""
    script_dir = Path(base) / "runner"
    fam = script_dir / "families"
    fam.mkdir(parents=True, exist_ok=True)
    (fam / "01-a.txt").write_text("# comment\nA1 0 ok\n", encoding="utf-8")
    (fam / "02-b.txt").write_text("B2 42\n", encoding="utf-8")
    (script_dir / "examples_manifest.txt").write_text("X9 42\n",
                                                      encoding="utf-8")
    return script_dir


def _with_runner_script_dir(script_dir, fn):
    """Run fn with the loaded runner module's SCRIPT_DIR pointing at a
    fake tree. default_tour() derives every path from SCRIPT_DIR at
    CALL time (never the import-time EXAMPLES_MANIFEST constant), so
    this one patch redirects the whole derivation."""
    old = e2e_shard.RUNNER.SCRIPT_DIR
    e2e_shard.RUNNER.SCRIPT_DIR = str(script_dir)
    try:
        fn()
    finally:
        e2e_shard.RUNNER.SCRIPT_DIR = old


def test_default_tour():
    with tempfile.TemporaryDirectory() as tmp:
        def derive():
            tour = e2e_shard.RUNNER.default_tour()
            check([s for s, _ in tour] ==
                  ["manifest.txt", "examples_manifest.txt"],
                  "tour: two passes (E1), got %r" % [s for s, _ in tour])
            main_rows = parse_manifest("".join(
                Path(p).read_text(encoding="utf-8") for p in tour[0][1]))
            check(main_rows == ["A1 0 ok", "B2 42"],
                  "tour main: the fake families' rows, name-sorted -- an "
                  "import-time path constant would return the real "
                  "tree's rows here (C3)")
            check([Path(p).name for p in tour[1][1]] ==
                  ["examples_manifest.txt"],
                  "tour examples: the pass is the scope-named file")
            check(parse_manifest(Path(tour[1][1][0]).read_text(
                      encoding="utf-8")) == ["X9 42"],
                  "tour examples: the fake pass's rows, not the real "
                  "tree's (C3)")
        _with_runner_script_dir(_fake_runner_tree(tmp), derive)
        #C2's pure-function face: an ambient override must not narrow
        #the tour the tool derives from.
        old_env = os.environ.get("NLANG_E2E_MANIFEST")
        os.environ["NLANG_E2E_MANIFEST"] = "stale/override.txt"
        try:
            _with_runner_script_dir(_fake_runner_tree(tmp), derive)
        finally:
            if old_env is None:
                del os.environ["NLANG_E2E_MANIFEST"]
            else:
                os.environ["NLANG_E2E_MANIFEST"] = old_env


class _RunArgs:
    def __init__(self, shards=2, manifest=None, work_dir=""):
        self.manifest = manifest
        self.shards = shards
        self.work_dir = work_dir
        self.ncc = "ncc"
        self.nvm = "nvm"
        self.ndb = None
        self.config = None
        self.timeout = None


def test_resolve_tour():
    with tempfile.TemporaryDirectory() as tmp:
        def resolve():
            work = Path(tmp) / "work"
            tour = resolve_tour(_RunArgs(), work)
            check([s for s, _ in tour] ==
                  ["manifest.txt", "examples_manifest.txt"],
                  "resolve: the runner's tour, scope-named, got %r"
                  % [s for s, _ in tour])
            main = tour[0][1]
            ex = tour[1][1]
            check(main == work / "manifest.txt",
                  "resolve: main materializes at work/manifest.txt, got %r"
                  % main)
            check(ex == work / "examples" / "examples_manifest.txt",
                  "resolve: examples copy is scope-named, got %r" % ex)
            check(parse_manifest(main.read_text(encoding="utf-8"))
                  == ["A1 0 ok", "B2 42"],
                  "resolve: main rows follow the patched derivation (C3), "
                  "not the real tree's")
            check(parse_manifest(ex.read_text(encoding="utf-8"))
                  == ["X9 42"], "resolve: examples rows travel verbatim")
        _with_runner_script_dir(_fake_runner_tree(tmp), resolve)
        #A tree without the committed examples manifest: one pass only.
        bare = Path(tmp) / "runner_bare"
        (bare / "families").mkdir(parents=True)
        (bare / "families" / "01-a.txt").write_text("A1 0 ok\n",
                                                    encoding="utf-8")
        _with_runner_script_dir(bare, lambda: check(
            [s for s, _ in resolve_tour(_RunArgs(), Path(tmp) / "work_bare")]
            == ["manifest.txt"],
            "resolve: absent examples manifest means no second pass"))
        ov = resolve_tour(_RunArgs(manifest="/some/override.txt"),
                          Path(tmp) / "work_ov")
        check(ov == [(None, Path("/some/override.txt"))],
              "resolve: explicit --manifest stays single-scope, got %r"
              % ov)


def test_plan_and_run_legs():
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp) / "w"
        def plan():
            args = _RunArgs(shards=2, work_dir=str(work))
            legs = plan_legs(args, work)
            shape = [(l.kind, l.scope) for l in legs]
            check(shape == [("shard", ""), ("shard", ""),
                            ("serial", "examples:")],
                  "plan: the main pass splits K ways, the examples pass "
                  "rides whole with the committed scope spelling, "
                  "got %r" % shape)
            check(legs[2].manifest == work / "examples" /
                  "examples_manifest.txt",
                  "plan: the serial leg carries the scope-named copy")
            check(legs[2].log == work / "examples.log",
                  "plan: the serial leg's log keeps the committed name")
            a = ab_serial_legs(args, work)
            check([(l.scope, l.log.name) for l in a] ==
                  [("", "ab_serial.log"),
                   ("examples:", "ab_examples.log")],
                  "plan: ab's A side is the tour run whole with "
                  "ab_-prefixed logs (the examples pass runs in BOTH "
                  "legs), got %r" % [(l.scope, l.log.name) for l in a])
        _with_runner_script_dir(_fake_runner_tree(tmp), plan)
        #E2's class, pinned on the ONE shared collector: an all-green
        #leg set must PASS (the shipped bug appended the examples leg
        #unconditionally and failed an all-green run); a red leg set
        #must FAIL -- shard red and examples red both.
        stub = {}
        def fake_run_one(runner_args, manifest, log, timeout):
            Path(log).write_text(
                "Results: 2 passed, 0 failed, 0 skipped\n",
                encoding="utf-8")
            return stub.get(Path(manifest).name, 0)
        old_run_one = e2e_shard._run_one
        e2e_shard._run_one = fake_run_one
        try:
            results = {}
            def gates():
                def gate():
                    buf = io.StringIO()
                    with contextlib.redirect_stdout(buf):
                        rc = e2e_shard.cmd_run(_RunArgs(shards=2,
                                                        work_dir=str(work)))
                    return rc, buf.getvalue()
                results["green"] = gate()
                stub["shard_002.txt"] = 1
                results["shard_red"] = gate()
                del stub["shard_002.txt"]
                stub["examples_manifest.txt"] = 1
                results["examples_red"] = gate()
            _with_runner_script_dir(_fake_runner_tree(tmp), gates)
            rc, out = results["green"]
            check(rc == 0 and "GATE e2e_shard_run: PASS (2 shards)" in out,
                  "run mode: an all-green leg set must PASS (E2's class), "
                  "rc=%r out=%r" % (rc, out))
            check("examples pass rc=0" in out,
                  "run mode: the examples leg reports its rc line")
            check("Results: 2 passed" in out,
                  "run mode: each leg's Results line reaches the console "
                  "(a bare rc line hides every count behind a discarded "
                  "CI VM)")
            rc, out = results["shard_red"]
            check(rc == 1 and "GATE e2e_shard_run: FAIL (1 run(s) red)"
                  in out,
                  "run mode: a red shard must FAIL, rc=%r out=%r"
                  % (rc, out))
            rc, out = results["examples_red"]
            check(rc == 1 and "GATE e2e_shard_run: FAIL (1 run(s) red)"
                  in out,
                  "run mode: a red examples leg must FAIL (the "
                  "conditional append), rc=%r out=%r" % (rc, out))
        finally:
            e2e_shard._run_one = old_run_one


def test_front_door_refusal():
    old_env = os.environ.get("NLANG_E2E_MANIFEST")
    os.environ["NLANG_E2E_MANIFEST"] = "stale/override.txt"
    calls = []
    old_argv = sys.argv
    with tempfile.TemporaryDirectory() as tmp:
        sys.argv = ["e2e_shard.py", "run", "--ncc", "n", "--nvm", "v",
                    "--shards", "2", "--work-dir", str(Path(tmp) / "w")]
        old_run_one = e2e_shard._run_one
        e2e_shard._run_one = \
            lambda a, m, l, t: calls.append(1) or 0
        try:
            buf = io.StringIO()
            try:
                with contextlib.redirect_stderr(buf):
                    e2e_shard.main()
                check(False, "front door: an ambient override with no "
                      "--manifest must be refused")
            except SystemExit as e:
                check(e.code == 2, "front door: refusal exits 2, got %r"
                      % e.code)
                check("NLANG_E2E_MANIFEST" in buf.getvalue(),
                      "front door: the message names the variable")
            check(not calls,
                  "front door: refusal runs no leg (a regressed check "
                  "must not spawn real runner processes or write into "
                  "the worktree)")
        finally:
            sys.argv = old_argv
            e2e_shard._run_one = old_run_one
            if old_env is None:
                del os.environ["NLANG_E2E_MANIFEST"]
            else:
                os.environ["NLANG_E2E_MANIFEST"] = old_env


def test_leg_digest():
    with tempfile.TemporaryDirectory() as tmp:
        log = Path(tmp) / "leg.log"
        log.write_text("Results: 2 passed, 0 failed, 0 skipped\n",
                       encoding="utf-8")
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            _leg_digest(log, 0)
        check("Results: 2 passed" in buf.getvalue(),
              "digest: a green leg still shows its Results count")
        check("Failures:" not in buf.getvalue(),
              "digest: a green leg shows no Failures block")
        log.write_text("ERROR: nvm is older than net_state.h\n"
                       "second startup guard line\n"
                       "PASS A (exit=0)\n"
                       "Results: 0 passed, 1 failed, 0 skipped\n"
                       "Failures:\n  B: compile error\n",
                       encoding="utf-8")
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            _leg_digest(log, 1)
        out = buf.getvalue()
        check("Results: 0 passed" in out,
              "digest: a red leg shows its Results count")
        check("B: compile error" in out,
              "digest: a red leg shows its Failures block")
        check("ERROR: nvm is older" in out,
              "digest: a red leg shows the log head (startup guards)")
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            _leg_digest(Path(tmp) / "absent.log", 1)
        check(buf.getvalue() == "",
              "digest: an absent log stays silent (stubbed runs)")


def test_cmd_ab_stubbed():
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp) / "w"
        stub = {"extra_shard": False}
        def fake_run_one(runner_args, manifest, log, timeout):
            name = Path(manifest).name
            content = "PASS A1 (exit=0)\nPASS B2 (exit=0)\n"
            if name == "examples_manifest.txt":
                content = "PASS X9 (exit=42)\n"
            elif name.startswith("shard") and stub["extra_shard"]:
                content += "PASS C3 (exit=0)\n"
            Path(log).write_text(content, encoding="utf-8")
            return 0
        def gate():
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                rc = e2e_shard.cmd_ab(_RunArgs(shards=2,
                                               work_dir=str(work)))
            return rc, buf.getvalue()
        results = {}
        def both():
            results["green"] = gate()
            stub["extra_shard"] = True
            results["diff"] = gate()
        old_run_one = e2e_shard._run_one
        e2e_shard._run_one = fake_run_one
        try:
            _with_runner_script_dir(_fake_runner_tree(tmp), both)
        finally:
            e2e_shard._run_one = old_run_one
        rc, out = results["green"]
        check(rc == 0 and "GATE e2e_shard_ab: PASS" in out,
              "ab: equal verdict sets gate PASS, rc=%r out=%r"
              % (rc, out[-200:]))
        rc, out = results["diff"]
        check(rc == 1 and "shard PASS, serial not: C3" in out
              and "GATE e2e_shard_ab: FAIL (1 verdict diffs)" in out,
              "ab: a shard-only PASS is a DIFF and a FAIL, rc=%r out=%r"
              % (rc, out[-200:]))


def test_resolve_tour_row_boundary():
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp) / "runner"
        fam = tree / "families"
        fam.mkdir(parents=True)
        (fam / "01-x.txt").write_text("X1 1", encoding="utf-8")
        (fam / "02-y.txt").write_text("Y2 2\n", encoding="utf-8")
        def derive():
            tour = resolve_tour(_RunArgs(), Path(tmp) / "wb")
            rows = parse_manifest(
                Path(tour[0][1]).read_text(encoding="utf-8"))
            check(rows == ["X1 1", "Y2 2"],
                  "resolve: a family file saved without a final newline "
                  "must not fuse its last row into the next file's "
                  "first, got %r" % rows)
        _with_runner_script_dir(tree, derive)


def test_tool_paths_absolute():
    seen = []
    def recorder(runner_args, manifest, log, timeout):
        seen.append(runner_args)
        Path(log).write_text("Results: 1 passed, 0 failed, 0 skipped\n",
                             encoding="utf-8")
        return 0
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp) / "w"
        old_argv = sys.argv
        old_run_one = e2e_shard._run_one
        e2e_shard._run_one = recorder
        sys.argv = ["e2e_shard.py", "run", "--ncc", "ncc", "--nvm", "v",
                    "--shards", "2", "--work-dir", str(work)]
        rc = []
        def go():
            try:
                with contextlib.redirect_stdout(io.StringIO()):
                    e2e_shard.main()
            except SystemExit as e:
                rc.append(e.code)
        try:
            _with_runner_script_dir(_fake_runner_tree(tmp), go)
        finally:
            sys.argv = old_argv
            e2e_shard._run_one = old_run_one
        check(rc == [0], "argv: a stubbed green run still exits 0, "
              "rc=%r" % rc)
        check(seen and all(os.path.isabs(a[0]) and os.path.isabs(a[1])
                           for a in seen),
              "argv: the door resolves tool paths to absolute before "
              "the legs — the runner pins each entry's cwd, a relative "
              "path passes the throat's isfile check and then dies "
              "with ENOENT on every entry, got %r" % (seen[:1],))


def main():
    test_parse_manifest()
    test_shard_rows_round_robin()
    test_shard_rows_deterministic_and_clamped()
    test_write_shards_round_trip()
    test_parse_runner_output()
    test_ab_compare()
    test_parse_runner_output_scope()
    test_tool_argv()
    test_default_tour()
    test_resolve_tour()
    test_plan_and_run_legs()
    test_front_door_refusal()
    test_leg_digest()
    test_cmd_ab_stubbed()
    test_resolve_tour_row_boundary()
    test_tool_paths_absolute()
    if failures:
        for f in failures:
            print("FAIL: %s" % f)
        print("GATE e2e_shard_selftest: FAIL (%d)" % len(failures))
        return 1
    print("GATE e2e_shard_selftest: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
