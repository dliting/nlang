"""Contract expressiveness: length relations, mul/div/mod and pure calls
in clauses (v0.16.34 sec2)."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:3]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as d:
        path = Path(d) / "probe.n"

        def check(source, expected):
            path.write_text(source, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            reasons = [(c["status"], c["message"]) for c in report_checks(report)
                       if c["status"] not in ("Verified", "Feasible", "Unreachable", "MayWrap")]
            assert (run.returncode == 0) == (expected == "Verified"), (reasons, run.stderr, source)
            assert any(c["status"] == expected for c in report_checks(report)), (reasons, source)

        # 1. A length relation is provable: requires pins non-null and a
        #    bounded length (the caller's contract — unbounded, len+1
        #    would wrap at MAX and the clause would be genuinely false),
        #    ensures carries the length+one shape the body computes.
        #    RED (v0.16.33 tree): "expression is not permitted in a contract".
        check("""@requires(a != null && 0 < a.length() && a.length() < 100)
@ensures(result == a.length() + 1)
int probe(int[] a) {
    return a.length() + 1;
}
""", "Verified")
        # 2. The reversed relation is refuted on the arithmetic, with the
        #    same caller contract in force.
        check("""@requires(a != null && 0 < a.length() && a.length() < 100)
@ensures(result == a.length() - 1)
int probe(int[] a) {
    return a.length() + 1;
}
""", "Failed")
        # 3. Multiplication, division and modulo compute in clauses.
        #    The caller bounds x (unbounded, x * 2 wraps at INT_MIN/2 and
        #    the clause diverges from the machine — genuinely false, the
        #    verifier refutes it). RED: "operator is not permitted in a
        #    contract".
        check("""@requires(-1000000 < x && x < 1000000)
@ensures(result == x * 2 + y % 3)
int probe(int x, int y) {
    return x * 2 + y % 3;
}
""", "Verified")
        # 4. A wrong arithmetic clause is refuted under the same bound.
        check("""@requires(-1000000 < x && x < 1000000)
@ensures(result == x * 3 + y % 3)
int probe(int x, int y) {
    return x * 2 + y % 3;
}
""", "Failed")
        # 5. A division inside a caller-owed requires: the unguarded site
        #    fails (the clause is false at d == 0 — total division makes the
        #    arithmetic honest, no separate fault goal), and a partial guard
        #    fails too (10 / 12 == 0, so d > 0 alone is not where the clause
        #    holds); the exact guard proves.
        check("""@requires(10 / d > 0)
@ensures(result == 0)
int probe(int d) {
    return 0;
}
@ensures(result == 0)
int caller(int d) {
    probe(d);
    return 0;
}
""", "Failed")
        check("""@requires(10 / d > 0)
@ensures(result == 0)
int probe(int d) {
    return 0;
}
@ensures(result == 0)
int caller(int d) {
    if (d > 0) {
        probe(d);
    }
    return 0;
}
""", "Failed")
        check("""@requires(10 / d > 0)
@ensures(result == 0)
int probe(int d) {
    return 0;
}
@ensures(result == 0)
int caller(int d) {
    if (d > 0 && d <= 10) {
        probe(d);
    }
    return 0;
}
""", "Verified")
        # 6. A pure expression function computes inside a clause.
        #    RED: "expected an interface observation".
        check("""bool inRange(int x) {
    return -9 <= x && x <= 9;
}
@requires(inRange(x))
@ensures(result == 1)
int probe(int x) {
    return 1;
}
""", "Verified")
        # 7. The caller owes the pure call exactly where it holds.
        check("""bool inRange(int x) {
    return -9 <= x && x <= 9;
}
@requires(inRange(x))
@ensures(result == 1)
int probe(int x) {
    return 1;
}
@ensures(result == 0)
int caller(int x) {
    probe(x);
    return 0;
}
""", "Failed")
        # 8. An impure helper in a clause is a configuration error, not a
        #    per-site guess — the design's single purity judgment.
        check("""int helper(int x) {
    noise(x);
    return x;
}
int noise(int x) {
    return 0;
}
@requires(helper(x) == x)
@ensures(result == 1)
int probe(int x) {
    return 1;
}
""", "Error")
    print("check_contract_extras: clauses ok")


if __name__ == "__main__":
    main()
