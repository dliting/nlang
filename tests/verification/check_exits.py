"""Run exception cleanup and recursive induction cases against ncc."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

CLEANUP = """@ensures(result == 3)
int test() {
    int g = 0;
    try {
        try { throw Exception("boom"); }
        finally { g = g + 1; }
    } catch (Exception e) { g = g + 2; }
    return g;
}
"""
RECUR = """@requires(n >= 0)
@ensures(result == 0)
@decreases(n)
int down(int n) {
    if (n == 0) { return 0; }
    return down(n - 1);
}
"""


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        def check(source, expected, prop=None):
            path = Path(tmp) / "exit.n"
            path.write_text(source, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (expected == "Verified"), report
            assert any(c["status"] == expected and (not prop or c["property"] == prop)
                       for c in report_checks(report)), report

        check(CLEANUP, "Verified", "normal_return")
        check(CLEANUP.replace("g + 1", "g + 2"), "Failed", "normal_return")
        check(CLEANUP.replace("g = g + 1;", "return 3;"), "Error")
        check("@ensures(result == 5) int test() { int x = 5; try { return x; } "
              "finally { x = 9; } return 0; }", "Verified", "normal_return")
        #An explicit throw leaving the function is idiomatic, not a
        #defect (v0.16.32 sec2): no exception_escape row, the throw
        #lands in possibleExceptions. Nothing normal-returning remains
        #to prove, so the overall verdict is 未能检查完 (exit 2).
        path = Path(tmp) / "exit.n"
        path.write_text('@ensures(result == 0) int test() { throw Exception("x"); return 0; }',
                        encoding="utf8")
        run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                             capture_output=True, timeout=90)
        report = json.loads(run.stdout)
        assert run.returncode == 2, report
        assert not any(c["property"] == "exception_escape"
                       for c in report_checks(report)), report
        assert any(e["exception"] == "Exception"
                   for e in report.get("possibleExceptions", [])), report
        check(RECUR, "Verified", "measure_decrease")
        check(RECUR.replace("@decreases(n)", "@decreases(0 - n)"), "Failed", "measure_nonnegative")
        check(RECUR.replace("n - 1", "n - 2"), "Failed", "call_precondition")
        check(RECUR.replace("n - 1", "n"), "Failed", "measure_decrease")
        check(RECUR.replace("@decreases(n)", ""), "Unsupported")
        mutual = RECUR.replace("return down(", "return alt(") + RECUR.replace("int down(", "int alt(")
        check(mutual, "Verified", "measure_decrease")
        check(mutual.replace("alt(n - 1)", "alt(n)"), "Failed", "measure_decrease")


if __name__ == "__main__":
    main()
