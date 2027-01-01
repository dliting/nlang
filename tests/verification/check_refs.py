"""Reference values participate in reasoning as wholes: enums first (v0.16.34 sec1)."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    compiler, solver = (Path(arg).resolve() for arg in sys.argv[1:3])
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as d:
        root = Path(d)

        def policy(*targets):
            row = "".join('<target name="%s"/>' % name for name in targets)
            (root / "policy.xml").write_text(
                '<verification baseline="refs.n">%s</verification>' % row,
                encoding="utf8")

        def verify(*args):
            return subprocess.run([compiler, "--verify", "--format=json", "--policy",
                                   "policy.xml", "--z3", solver, *args, "refs.n"],
                                  cwd=root, capture_output=True, timeout=90)

        # 1. An enum parameter binds as its int value; branch equality is
        #    proven through it. RED (v0.16.33 tree): "expected a bound
        #    integer or bool" at the declaration line.
        (root / "refs.n").write_text(
            "enum Color {\n"
            "    Red = 1, Green = 2, Blue = 3;\n"
            "}\n"
            "@requires(c == Color.Red)\n"
            "@ensures(result == 10)\n"
            "int pick(Color c) {\n"
            "    if (c == Color.Red) {\n"
            "        return 10;\n"
            "    }\n"
            "    return 20;\n"
            "}\n", encoding="utf8")
        policy("Int32 pick(Color c)")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks
        assert report["totals"]["Verified"] >= 1, report["totals"]

        # 2. A deliberately wrong clause on the same body is refuted:
        #    the infeasible second return cannot rescue it.
        (root / "refs.n").write_text(
            "enum Color {\n"
            "    Red = 1, Green = 2, Blue = 3;\n"
            "}\n"
            "@requires(c == Color.Red)\n"
            "@ensures(result == 20)\n"
            "int pick(Color c) {\n"
            "    if (c == Color.Red) {\n"
            "        return 10;\n"
            "    }\n"
            "    return 20;\n"
            "}\n", encoding="utf8")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 3. An enum local compares against a member constant under a
        #    verification assertion.
        (root / "refs.n").write_text(
            "enum Color {\n"
            "    Red = 1, Green = 2, Blue = 3;\n"
            "}\n"
            "@ensures(result == 2)\n"
            "int label() {\n"
            "    Color c = Color.Green;\n"
            "    @assert(c == Color.Green);\n"
            "    return 2;\n"
            "}\n", encoding="utf8")
        policy("Int32 label()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 4. A local array created with int[n], written per element and
        #    read back proves its sum and its length. RED (v0.16.33):
        #    "reference and array storage is unsupported" at the decl.
        (root / "refs.n").write_text(
            "@ensures(result == 14)\n"
            "int built() {\n"
            "    int[] a = int[2];\n"
            "    a[0] = 5;\n"
            "    a[1] = 7;\n"
            "    return a.length() + a[0] + a[1];\n"
            "}\n", encoding="utf8")
        policy("Int32 built()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 5. A deliberately wrong clause on the same body is refuted.
        (root / "refs.n").write_text(
            "@ensures(result == 13)\n"
            "int built() {\n"
            "    int[] a = int[2];\n"
            "    a[0] = 5;\n"
            "    a[1] = 7;\n"
            "    return a[0] + a[1];\n"
            "}\n", encoding="utf8")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 6. A bracket literal pins its element values.
        (root / "refs.n").write_text(
            "@ensures(result == 14)\n"
            "int pinned() {\n"
            "    int[] e = [2, 4, 6, 8];\n"
            "    return e.length() + e[1] + e[2];\n"
            "}\n", encoding="utf8")
        policy("Int32 pinned()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 7. Out-of-bounds access on a local array still faults.
        (root / "refs.n").write_text(
            "@ensures(result == 1)\n"
            "int overruns() {\n"
            "    int[] a = int[2];\n"
            "    return a[2];\n"
            "}\n", encoding="utf8")
        policy("Int32 overruns()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

    print("check_refs: enums ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
