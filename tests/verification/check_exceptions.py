"""Fault-to-catch unification cases against ncc (v0.16.32 design §1).

The four runtime faults — integer division/modulo by zero, array index
out of bounds, null array dereference and the runtime assert — share
the explicit-throw path machinery: a fault a matching catch can absorb
must not surface as a defect, a catch whose type does not name the
fault's class or an ancestor must not absorb it, and an unabsorbed
fault still reports. Outside try/catch every fault keeps its
pre-existing goal (nonzero_divisor, array_bounds, array_nonnull,
runtime_assert) so the no-catch verdicts stay byte-identical.
"""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

CAUGHT_DIV = """@ensures(result == 1)
int probe(int x) {
    try {
        int y = 1 / x;
        return 1;
    } catch (DivByZeroException e) {
        return 1;
    }
}
"""
ANCESTOR_DIV = CAUGHT_DIV.replace("catch (DivByZeroException e)",
                                  "catch (Exception e)")
MULTI_DIV = CAUGHT_DIV.replace(
    "catch (DivByZeroException e)",
    "catch (IndexOutOfBoundsException | DivByZeroException e)")
MISMATCH_DIV = CAUGHT_DIV.replace("catch (DivByZeroException e)",
                                  "catch (NullPointerException e)")
BOUNDS = """@ensures(result == 1)
int bounds(int[] a) {
    try {
        int v = a[5];
        return 1;
    } catch (IndexOutOfBoundsException | NullPointerException e) {
        return 1;
    }
}
"""
NULLREAD = """@ensures(result == 1)
int nullread(int[] a) {
    try {
        int v = a.length();
        return 1;
    } catch (NullPointerException e) {
        return 1;
    }
}
"""
CAUGHT_ASSERT = """@ensures(result == 1)
int checkit() {
    try {
        assert(1 == 2);
        return 1;
    } catch (AssertionException e) {
        return 1;
    }
}
"""
#requires(x == 0) leaves only the firing path, so the sample pins the
#ordering too: the finally body runs before the catch body adds its two.
FINALLY_ORDER = """@requires(x == 0)
@ensures(result == 3)
int fin(int x) {
    int g = 0;
    try {
        try {
            int y = 1 / x;
        } finally {
            g = g + 1;
        }
    } catch (DivByZeroException e) {
        g = g + 2;
    }
    return g;
}
"""
BARE_DIV = """@ensures(result == 1)
int bare(int x) {
    int y = 1 / x;
    return 1;
}
"""
BARE_ASSERT = """@ensures(result == 1)
int barecheck() {
    assert(1 == 2);
    return 1;
}
"""


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        def check(source, expected, prop):
            path = Path(tmp) / "exceptions.n"
            path.write_text(source, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (expected == "Verified"), report
            assert any(c["status"] == expected and c["property"] == prop
                       for c in report_checks(report)), report

        #Caught faults prove through the normal path.
        check(CAUGHT_DIV, "Verified", "normal_return")
        check(ANCESTOR_DIV, "Verified", "normal_return")
        check(MULTI_DIV, "Verified", "normal_return")
        check(BOUNDS, "Verified", "normal_return")
        check(NULLREAD, "Verified", "normal_return")
        check(CAUGHT_ASSERT, "Verified", "normal_return")
        check(FINALLY_ORDER, "Verified", "normal_return")
        #A catch whose type does not name the fault class or Exception
        #cannot absorb it: the fault reports as exception_escape.
        check(MISMATCH_DIV, "Failed", "exception_escape")
        #Outside try the pre-existing goals keep their names. A bare
        #div stays a defect; a bare may-fail assert is idiomatic
        #(v0.16.32 sec2): the row still reports Failed runtime_assert,
        #but the assert lands in possibleAssertFailures and exit is 0.
        check(BARE_DIV, "Failed", "nonzero_divisor")
        path = Path(tmp) / "exceptions.n"
        path.write_text(BARE_ASSERT, encoding="utf8")
        run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                             capture_output=True, timeout=90)
        report = json.loads(run.stdout)
        assert run.returncode == 0, report
        assert any(c["status"] == "Failed" and c["property"] == "runtime_assert"
                   for c in report_checks(report)), report
        assert len(report.get("possibleAssertFailures", [])) == 1, report


if __name__ == "__main__":
    main()
