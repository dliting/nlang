"""String and container contract faces (v0.16.34 sec4): substring and
charAt consume their clauses — requires checked at the call site,
ensures assumed — and the runtime range faults stay model facts bound
by the receiver's length row. A created list carries a length row and
add advances it by one. Unmodeled string operations keep the sec1
abstraction and answer Unknown, never a silent pass.
"""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    ncc, solver = (Path(x).resolve() for x in sys.argv[1:3])
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as d:
        root = Path(d)

        def verify(name):
            run = subprocess.run([str(ncc), "--verify", "--format=json", "--z3",
                                  str(solver), name], cwd=root, capture_output=True,
                                 timeout=120)
            return run, json.loads(run.stdout)

        def rows(report, target):
            return [c for c in report_checks(report) if c["target"] == target]

        def by_prop(checks):
            return {c["property"]: c["status"] for c in checks}

        def check_unknown(name, source):
            (root / name).write_text(source, encoding="utf8")
            run, report = verify(name)
            assert run.returncode != 0, (name, report)
            assert any(c["status"] == "Unknown"
                       for c in report_checks(report)), report

        # 1. substring in-bounds proves; the ensured length relation binds
        #    the fresh result's row, and the trusted section names the face.
        (root / "mid.n").write_text(
            "@requires(i >= 0 && s.length() >= i + 2)\n"
            "@ensures(result.length() == 2)\n"
            "string mid(string s, int i) {\n"
            "    return s.substring(i, i + 2);\n"
            "}\n", encoding="utf8")
        run, report = verify("mid.n")
        assert report["gate"] == "passed" and run.returncode == 0, \
            (report["gate"], run.returncode, report["functions"])
        status = by_prop(rows(report, "String mid(String s, Int32 i)"))
        assert status.get("call_precondition") == "Verified", status
        assert status.get("string_range") == "Verified", status
        assert status.get("normal_return") == "Verified", status
        assert any("substring" in t["callee"] for t in report["trusted"]), \
            report["trusted"]

        # 2. The receiver-bound violation still reports: without the length
        #    guard the range fault fails on a short-string counterexample.
        #    The upper bound owes the i+2 machine range (the wrap is the
        #    caller's own obligation, reported by machine_range, not the
        #    face fault) so this case isolates the length relation.
        (root / "mid_bad.n").write_text(
            "@requires(i >= 0 && i <= 1000000)\n"
            "@ensures(result.length() == 2)\n"
            "string mid(string s, int i) {\n"
            "    return s.substring(i, i + 2);\n"
            "}\n", encoding="utf8")
        run, report = verify("mid_bad.n")
        bad = rows(report, "String mid(String s, Int32 i)")
        assert any(c["property"] == "string_range" and c["status"] == "Failed"
                   for c in bad), bad
        assert report["gate"] == "blocked" and run.returncode != 0, \
            (report["gate"], run.returncode)

        # 3. An inverted range fails the face precondition at the call site.
        (root / "mid_inv.n").write_text(
            "@ensures(result.length() == 0)\n"
            "string mid(string s) {\n"
            "    return s.substring(5, 2);\n"
            "}\n", encoding="utf8")
        run, report = verify("mid_inv.n")
        inv = rows(report, "String mid(String s)")
        assert any(c["property"] == "call_precondition" and c["status"] == "Failed"
                   for c in inv), inv
        assert report["gate"] == "blocked", report["gate"]

        # 4. A literal receiver's length row is the byte count, so the
        #    bounds and the ensured relation prove without guards.
        (root / "two.n").write_text(
            "@ensures(result.length() == 2)\n"
            "string two() {\n"
            "    return \"hello\".substring(1, 3);\n"
            "}\n"
            "@ensures(result == 5)\n"
            "int five() {\n"
            "    return \"hello\".length();\n"
            "}\n", encoding="utf8")
        run, report = verify("two.n")
        assert report["gate"] == "passed" and run.returncode == 0, \
            (report["gate"], run.returncode, report["functions"])
        assert by_prop(rows(report, "String two()")).get("normal_return") == "Verified"
        assert by_prop(rows(report, "Int32 five()")).get("normal_return") == "Verified"

        # 5. The one-argument form lowers end to the receiver's length (the
        #    codegen staged-arg shape), so the tail length proves exactly.
        (root / "tail.n").write_text(
            "@requires(2 <= s.length())\n"
            "@ensures(result.length() == s.length() - 2)\n"
            "string tail(string s) {\n"
            "    return s.substring(2);\n"
            "}\n", encoding="utf8")
        run, report = verify("tail.n")
        assert report["gate"] == "passed" and run.returncode == 0, \
            (report["gate"], run.returncode, report["functions"])
        assert by_prop(rows(report, "String tail(String s)")).get("string_range") == "Verified"

        # 6. charAt's index range proves from the caller's guard and fails
        #    without it.
        (root / "at.n").write_text(
            "@requires(s.length() >= 1)\n"
            "int first(string s) {\n"
            "    char c = s.charAt(0);\n"
            "    return 0;\n"
            "}\n"
            "@requires(s.length() >= 1)\n"
            "int late(string s) {\n"
            "    char c = s.charAt(5);\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        run, report = verify("at.n")
        at = by_prop(rows(report, "Int32 first(String s)"))
        assert at.get("string_range") == "Verified", at
        late = rows(report, "Int32 late(String s)")
        assert any(c["property"] == "string_range" and c["status"] == "Failed"
                   for c in late), late
        assert report["gate"] == "blocked", report["gate"]

        # 7. A created list carries a length row; add advances it by one.
        (root / "list.n").write_text(
            "@ensures(result == 1)\n"
            "int first() {\n"
            "    List<int> xs = List<int>();\n"
            "    xs.add(7);\n"
            "    return xs.length();\n"
            "}\n", encoding="utf8")
        run, report = verify("list.n")
        assert report["gate"] == "passed" and run.returncode == 0, \
            (report["gate"], run.returncode, report["functions"])
        assert by_prop(rows(report, "Int32 first()")).get("normal_return") == "Verified"

        (root / "list_bad.n").write_text(
            "@ensures(result == 2)\n"
            "int first() {\n"
            "    List<int> xs = List<int>();\n"
            "    xs.add(7);\n"
            "    return xs.length();\n"
            "}\n", encoding="utf8")
        run, report = verify("list_bad.n")
        bad = rows(report, "Int32 first()")
        assert any(c["property"] == "normal_return" and c["status"] == "Failed"
                   for c in bad), bad
        assert report["gate"] == "blocked" and run.returncode != 0, \
            (report["gate"], run.returncode)

        # 8. Unmodeled string operations keep the sec1 abstraction: the
        #    obligations they feed answer Unknown, never a silent pass.
        check_unknown("where.n",
                      "@ensures(result >= 0)\n"
                      "int where(string s) {\n"
                      "    return s.indexOf(\"x\");\n"
                      "}\n")

        print("string and container contract face checks passed")


if __name__ == "__main__":
    main()
