"""Default-range cases against ncc (v0.16.32 design §2).

With no contract anywhere, every function defined in the analyzed
sources is a target: a contract-less function with a real fault is
defective (exit 1), a clean file passes (exit 0), unsupported
constructs and empty target sets report 未能检查完 (exit 2), and tool
errors get their own exit code (3). Idiomatic throws and may-fail
runtime asserts are never defects; they land in the possibleExceptions
and possibleAssertFailures lists, which the JSON report always carries.
"""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

DEFECTIVE_BOUNDS = """int first(int[] a) {
    return a[0];
}
"""
CLEAN_TWO = """int tidy(int x) {
    if (x > 0) {
        return 1;
    }
    return 0;
}
int safe(int a, int b) {
    if (b != 0) {
        return a / b;
    }
    return 0;
}
"""
THROW_LISTED = """int f(int x) {
    if (x > 0) {
        throw Exception("x");
    }
    return 0;
}
"""
ASSERT_LISTED = """int g() {
    assert(1 == 2);
    return 1;
}
"""
INCOMPLETE_FOR = """int loopy(int n) {
    int s = 0;
    for (int i = 0; i < n; i = i + 1) {
        s = s + i;
    }
    return s;
}
"""
ZERO_OBLIGATION = """int tidy(int x) {
    if (x > 0) {
        return 1;
    }
    return 0;
}
"""


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        def run(source, z3=None):
            path = Path(tmp) / "range.n"
            path.write_text(source, encoding="utf8")
            return subprocess.run([compiler, "--verify", "--format=json",
                                   "--z3", z3 or solver, path],
                                  capture_output=True, timeout=90)

        # A contract-less function with a real fault is defective: exit 1,
        # overall conclusion defective, a Failed fault row reported.
        run1 = run(DEFECTIVE_BOUNDS)
        report1 = json.loads(run1.stdout)
        assert run1.returncode == 1, (run1.returncode, report1)
        assert report1["conclusion"] == "defective", report1
        assert any(c["status"] == "Failed" and c["property"].startswith("array_")
                   for c in report_checks(report1)), report1

        # A clean contract-less file passes: exit 0, conclusion passed,
        # the guarded division proves as a nonzero_divisor obligation.
        run2 = run(CLEAN_TWO)
        report2 = json.loads(run2.stdout)
        assert run2.returncode == 0, (run2.returncode, report2)
        assert report2["conclusion"] == "passed", report2
        assert any(c["status"] == "Verified" and c["property"] == "nonzero_divisor"
                   for c in report_checks(report2)), report2

        # An idiomatic throw is not a defect: the exception is named in
        # possibleExceptions and no Failed row appears. A throw-only file
        # has no obligations at all, so the overall verdict is
        # 未能检查完 (exit 2) — nothing was proven here.
        run3 = run(THROW_LISTED)
        report3 = json.loads(run3.stdout)
        assert run3.returncode == 2, (run3.returncode, report3)
        assert report3["conclusion"] == "incomplete", report3
        assert not any(c["status"] == "Failed" for c in report_checks(report3)), report3
        assert any(e.get("exception") == "Exception" and
                   e.get("function") == "Int32 f(Int32 x)"
                   for e in report3.get("possibleExceptions", [])), report3

        # A may-fail runtime assert is not a defect: exit 0, the row still
        # reports Failed runtime_assert, the assert named in
        # possibleAssertFailures.
        run4 = run(ASSERT_LISTED)
        report4 = json.loads(run4.stdout)
        assert run4.returncode == 0, (run4.returncode, report4)
        assert report4["conclusion"] == "passed", report4
        assert any(c["status"] == "Failed" and c["property"] == "runtime_assert"
                   for c in report_checks(report4)), report4
        assert len(report4.get("possibleAssertFailures", [])) == 1, report4

        # An unsupported construct yields 未能检查完: exit 2, conclusion
        # incomplete, an Unknown row reported (v0.16.34 sec5), not silent.
        run5 = run(INCOMPLETE_FOR)
        report5 = json.loads(run5.stdout)
        assert run5.returncode == 2, (run5.returncode, report5)
        assert report5["conclusion"] == "incomplete", report5
        assert any(c["status"] == "Unknown"
                   for c in report_checks(report5)), report5

        # Defect outranks incompleteness in the overall verdict: a file
        # with one defective and one unsupported function exits 1.
        run6 = run(INCOMPLETE_FOR + DEFECTIVE_BOUNDS)
        report6 = json.loads(run6.stdout)
        assert run6.returncode == 1, (run6.returncode, report6)
        assert report6["conclusion"] == "defective", report6

        # A tool error gets its own exit code, distinct from defect and
        # incompleteness: a solver that cannot start exits 3.
        run7 = run(CLEAN_TWO, z3=str(Path(tmp) / "missing-z3.exe"))
        report7 = json.loads(run7.stdout)
        assert run7.returncode == 3, (run7.returncode, report7)

        # Zero obligations overall cannot pass: a file whose only function
        # generates no obligation reports 未能检查完, exit 2.
        run8 = run(ZERO_OBLIGATION)
        report8 = json.loads(run8.stdout)
        assert run8.returncode == 2, (run8.returncode, report8)
        assert report8["conclusion"] == "incomplete", report8


if __name__ == "__main__":
    main()
