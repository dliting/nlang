"""Concrete generic calls and closed callback targets."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

CASES = [
    """T identity<T>(T x) { return x; }
@ensures(result == n)
int probe(int n) { return identity<int>(n); }
""",
    """@ensures(result == n)
int probe(int n) { func<int, int> f = (x) -> n; return f(2); }
""",
    """int apply(func<int, int> f, int x) { return f(x); }
@ensures(result == n)
int probe(int n) { return apply((x) -> x, n); }
""",
]


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        def check(source, expected):
            path = Path(tmp) / "probe.n"
            path.write_text(source, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (expected == "Verified"), (source, report)
            assert any(c["status"] == expected for c in report_checks(report)), report

        check(CASES[1].replace("return f(2);", "n = 9; return f(2);").replace("result == n", "result == 9"),
              "Verified")
        check(CASES[1].replace("(x) -> n", "(x) -> { return n; }"), "Unsupported")
        for case in CASES:
            check(case, "Verified")
            check(case.replace("result == n", "result != n"), "Failed")


if __name__ == "__main__":
    main()
