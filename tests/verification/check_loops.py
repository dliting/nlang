"""Loop induction and optional progress checks through the actual CLI."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

SOURCE = """@requires(n >= 0)
@ensures(result == n)
int countTo(int n) {
    int i = 0;
    @invariant(0 <= i && i <= n)
    @decreases(n - i)
    while (i < n) { i += 1; }
    return i;
}
"""


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        def check(source, failed=None):
            path = Path(tmp) / "loop.n"
            path.write_text(source, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (failed is None), report
            checks = report_checks(report)
            if failed:
                assert any(c["property"] == failed and c["status"] == "Failed" for c in checks), report
            return {c["property"] for c in checks if c["status"] == "Verified"}

        assert {"loop_entry", "loop_preservation", "measure_nonnegative", "measure_decrease",
                "normal_return"} <= check(SOURCE)
        check(SOURCE.replace("i = 0", "i = 1"), "loop_entry")
        check(SOURCE.replace("i += 1;", "i += 2;"), "loop_preservation")
        check(SOURCE.replace("n - i", "i - n"), "measure_nonnegative")
        check(SOURCE.replace("i += 1;", "break;"), "normal_return")
        assert "loop_preservation" in check(SOURCE.replace("i += 1;", "continue;"), "measure_decrease")
        check(SOURCE.replace("i += 1;", "i += 1; continue;"))
        check(SOURCE.replace("@decreases(n - i)", ""))
        check(SOURCE.replace("i += 1;", "if (i == 1) { continue; } i += 1;"),
              "measure_decrease")
        check(SOURCE.replace("i += 1;", "if (i == 1) { break; } i += 1;"),
              "normal_return")
        check(SOURCE.replace("0 <= i && i <= n", "0 <= i) @invariant(i <= n"))
        check(SOURCE.replace("i += 1;", "i += 1; if (i == n) { break; }"))


if __name__ == "__main__":
    main()
