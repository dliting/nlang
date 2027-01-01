"""Check guarded array reads and one-token boundary mutations with ncc and Z3."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile


SOURCE = """@ensures(result == 0 || result == 1)
int probe(int[] a, int i) {
    if (a != null && i >= 0 && i < a.length() && a[i] == 7) { return 1; }
    return 0;
}
"""


def main():
    compiler, solver = map(Path.resolve, map(Path, sys.argv[1:3]))
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        def check(source, failure=None):
            path = Path(tmp) / "probe.n"
            path.write_text(source, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (failure is None), report
            assert report["gate"] == ("blocked" if failure else "passed"), report
            checks = report_checks(report)
            if failure in ("Unsupported", "Unknown"):
                assert any(c["status"] == failure for c in checks), report
                return
            if failure:
                failed = [c for c in checks if c["property"] == failure and c["status"] == "Failed"]
                assert failed and failed[0]["location"]["line"] == 3, report
                return failed[0]["values"]
            verified = {c["property"] for c in checks if c["status"] == "Verified"}
            assert {"array_nonnull", "array_bounds", "normal_return"} <= verified, report

        check(SOURCE)
        check(SOURCE.replace("a != null && i >= 0 && i < a.length() && a[i] == 7",
                             "null == a || i < 0 || i >= a.length() || a[i] == 7"))
        check(SOURCE.replace("a[i] == 7", "a[i] != a[i]").replace(
            "result == 0 || result == 1", "result == 0"))
        check(SOURCE.replace("a != null && ", ""), "array_nonnull")
        check(SOURCE.replace("a != null && i >= 0 && i < a.length()",
                             "i >= 0 && i < a.length() && a != null"), "array_nonnull")
        #v0.16.34 sec5: a store through a formal parameter stays unmodeled
        #— the row reports Unknown now, never a silent pass.
        check(SOURCE.replace("return 1;", "a[i] = 0; return 1;"), "Unknown")
        check(SOURCE.replace("int[] a", "int[] a, int[] b").replace("a[i]", "b[i]"),
              "array_nonnull")
        low = check(SOURCE.replace("i >= 0", "i >= -1"), "array_bounds")
        assert low["i"] == "-1", low
        high = check(SOURCE.replace("i < a.length()", "i <= a.length()"), "array_bounds")
        assert high["i"] == high["a.length"], high

        fixed = SOURCE.replace("a != null &&", "a != null && a.length() == 1 &&")
        for mutant, expected in [(fixed.replace("i >= 0", "i >= -2"), "-2"),
                                 (fixed.replace("i < a.length()", "i <= a.length()"), "1")]:
            values = check(mutant, "array_bounds")
            assert values["i"] == expected and values["a.length"] == "1", values
            if len(sys.argv) == 4:
                replay = Path(tmp) / "replay.n"
                artifact = replay.with_suffix(".ncu")
                replay.write_text(mutant + "int main() { int[] a = int[1]; return probe(a, "
                                  + values["i"] + "); }\n", encoding="utf8")
                subprocess.run([compiler, "build", replay, "-o", artifact], check=True, timeout=30)
                run = subprocess.run([sys.argv[3], artifact], capture_output=True, timeout=30)
                assert run.returncode != 0 and b"array index out of bounds" in (
                    run.stderr + run.stdout).lower(), run


if __name__ == "__main__":
    main()
