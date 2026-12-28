"""End-to-end verification CLI checks with a real compiler and solver."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    compiler, solver = (Path(arg).resolve() for arg in sys.argv[1:])
    baseline = "@requires(x >= 0)\n@ensures(result == x)\nint identity(int x) { return x; }\n"
    identity = "Int32 identity(Int32 x)"
    policy = ('<verification baseline="accepted.n"><target name="%s">'
              '<example name="zero" inputs="0" expected="0"/></target></verification>' % identity)
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as d:
        root = Path(d)
        (root / "accepted.n").write_text(baseline, encoding="utf8")
        (root / "policy.xml").write_text(policy, encoding="utf8")

        def check(source, expected, *args, tool=solver):
            (root / "current.n").write_text(source, encoding="utf8")
            command = [compiler, "--verify", "--strict", "--format=json", "--policy",
                       "policy.xml", "--z3", tool, *args, "current.n"]
            run = subprocess.run(command, cwd=root, capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (expected == "Verified"), (run, report)
            assert report["gate"] == ("passed" if run.returncode == 0 else "blocked"), report
            assert expected in [item["status"] for item in report_checks(report)], report

            return report

        check(baseline, "Verified")
        check(baseline.replace("identity", "renamed"), "MissingTarget")
        check(baseline.replace("@ensures(result == x)", ""), "MissingProperty")
        check(baseline, "ToolError", tool=root / "missing.exe")
        check(baseline, "Unknown", "--timeout-ms", "0")
        failed = check(baseline.replace("return x;", "return 0;"), "Failed")
        item = next(x for x in report_checks(failed) if x["status"] == "Failed")
        assert item["location"]["line"] == 2 and item["related_lines"] == [3], item
        assert int(item["values"]["x"]) > 0, item
        check("native int sub(int x);\n" + baseline.replace("return x;", "return sub(x);"), "Unsupported")
        helper = "@ensures(result == x)\nint sub(int x) { return 0; }\n"
        dependency = check(helper + baseline.replace("return x;", "return sub(x);"), "Failed")
        assert any(c["function"] == "Int32 sub(Int32 x)" and c["target"] == identity
                   for c in report_checks(dependency)), dependency
        (root / "accepted.n").write_text(baseline.replace(
            "return x;", "@assert(x >= 0); return x;"), encoding="utf8")
        check(baseline, "MissingProperty")
        check(baseline.replace("return x;", "if (false) { @assert(false); } return x;"),
              "MissingProperty")
        (root / "policy.xml").write_text('<verification baseline="accepted.n"/>', encoding="utf8")
        check(baseline, "Error")


if __name__ == "__main__":
    main()
