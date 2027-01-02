"""Reference values participate in reasoning as wholes: enums, arrays,
strings, created objects and reference parameters (v0.16.34 sec1)."""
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

        # 8. A rank-2 local array proves its writes, reads and total cell
        #    count. RED (v0.16.33): "expected a one-dimensional int array"
        #    at the decl.
        (root / "refs.n").write_text(
            "@ensures(result == 7)\n"
            "int grid() {\n"
            "    int[,] g = int[2, 3];\n"
            "    g[0, 0] = 1;\n"
            "    g[1, 2] = 6;\n"
            "    return g[1, 2] + g[0, 0];\n"
            "}\n", encoding="utf8")
        policy("Int32 grid()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 9. A deliberately wrong clause on the same body is refuted.
        (root / "refs.n").write_text(
            "@ensures(result == 8)\n"
            "int grid() {\n"
            "    int[,] g = int[2, 3];\n"
            "    g[0, 0] = 1;\n"
            "    g[1, 2] = 6;\n"
            "    return g[1, 2] + g[0, 0];\n"
            "}\n", encoding="utf8")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 10. A rectangular bracket literal pins row-major and its length
        #     counts every cell.
        (root / "refs.n").write_text(
            "@ensures(result == 12)\n"
            "int pinned2() {\n"
            "    int[,] lit = [[1, 2, 3], [4, 5, 6]];\n"
            "    return lit.length() + lit[1, 2];\n"
            "}\n", encoding="utf8")
        policy("Int32 pinned2()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 11. Out-of-bounds in one dimension faults even though the other
        #     dimension is fine.
        (root / "refs.n").write_text(
            "@ensures(result == 1)\n"
            "int overrun2() {\n"
            "    int[,] g = int[2, 3];\n"
            "    g[0, 3] = 1;\n"
            "    return g[0, 0];\n"
            "}\n", encoding="utf8")
        policy("Int32 overrun2()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 12. A negative subscript wraps per dimension onto the same flat
        #     cell as its positive twin (VM per-dim wrap, v0.14.22 D-2).
        (root / "refs.n").write_text(
            "@ensures(result == 9)\n"
            "int wraps() {\n"
            "    int[,] g = int[2, 3];\n"
            "    g[1, -1] = 9;\n"
            "    int v = g[1, 2];\n"
            "    @assert(v == 9);\n"
            "    return v;\n"
            "}\n", encoding="utf8")
        policy("Int32 wraps()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 13. A rank-2 parameter bounds its cells through the product: the
        #     length > 0 guard forces both dimensions non-empty.
        (root / "refs.n").write_text(
            "@ensures(result == 0)\n"
            "int first(int[,] m) {\n"
            "    if (m != null && m.length() > 0) {\n"
            "        return m[0, 0] - m[0, 0];\n"
            "    }\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        policy("Int32 first(Int32[,] m)")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 14. A string parameter binds as an abstract whole; equality
        #     against a literal carries the branch. RED (v0.16.33): hard
        #     contract error "contract expressions require integer or bool
        #     values" on both clause operands.
        (root / "refs.n").write_text(
            "@requires(name == \"ready\")\n"
            "@ensures(result == 1)\n"
            "int gate(string name) {\n"
            "    if (name == \"ready\") {\n"
            "        return 1;\n"
            "    }\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        policy("Int32 gate(String name)")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 15. A deliberately wrong clause on the same body is refuted.
        (root / "refs.n").write_text(
            "@requires(name == \"ready\")\n"
            "@ensures(result == 2)\n"
            "int gate(string name) {\n"
            "    if (name == \"ready\") {\n"
            "        return 1;\n"
            "    }\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 16. A string local proves equality against its literal, and
        #     distinct contents compare as distinct constants.
        (root / "refs.n").write_text(
            "@ensures(result == 1)\n"
            "int local() {\n"
            "    string t = \"go\";\n"
            "    @assert(t == \"go\");\n"
            "    @assert(\"a\" != \"b\");\n"
            "    return 1;\n"
            "}\n", encoding="utf8")
        policy("Int32 local()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 17. An unmodeled string operation (concatenation) answers
        #     abstract: the dependent assertion and postcondition report
        #     Unknown — not Unsupported — and the Unknown claim blocks the
        #     gate with an incomplete conclusion (v0.16.32 sec2 doctrine).
        (root / "refs.n").write_text(
            "@ensures(result == 0)\n"
            "int joined() {\n"
            "    string s = \"x\";\n"
            "    string r = s + \"!\";\n"
            "    @assert(r == \"x!\");\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        policy("Int32 joined()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks
        assert any(c["status"] == "Unknown" for c in checks), checks
        assert report["gate"] == "blocked" and run.returncode == 2, (report["gate"], run.returncode)

        # 18. A created local object proves its field equalities through
        #     field reads. RED (v0.16.33): "expected a bound integer or
        #     bool" at the declaration and the creation call unsupported.
        (root / "refs.n").write_text(
            "class Point {\n"
            "    public int x;\n"
            "    public int y;\n"
            "    public Point(int px, int py) {\n"
            "        this.x = px;\n"
            "        this.y = py;\n"
            "    }\n"
            "}\n"
            "@ensures(result == 7)\n"
            "int tour() {\n"
            "    Point p = Point(3, 4);\n"
            "    @assert(p.x == 3);\n"
            "    @assert(p.y == 4);\n"
            "    return p.x + p.y;\n"
            "}\n", encoding="utf8")
        policy("Int32 tour()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 19. A deliberately wrong clause on the same body is refuted.
        (root / "refs.n").write_text(
            "class Point {\n"
            "    public int x;\n"
            "    public int y;\n"
            "    public Point(int px, int py) {\n"
            "        this.x = px;\n"
            "        this.y = py;\n"
            "    }\n"
            "}\n"
            "@ensures(result == 8)\n"
            "int tour() {\n"
            "    Point p = Point(3, 4);\n"
            "    return p.x + p.y;\n"
            "}\n", encoding="utf8")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 20. A field store lands on the object's row: the read-back is
        #     proven and the untouched field keeps its constructor value.
        (root / "refs.n").write_text(
            "class Point {\n"
            "    public int x;\n"
            "    public int y;\n"
            "    public Point(int px, int py) {\n"
            "        this.x = px;\n"
            "        this.y = py;\n"
            "    }\n"
            "}\n"
            "@ensures(result == 14)\n"
            "int tour() {\n"
            "    Point p = Point(3, 4);\n"
            "    p.x = 10;\n"
            "    @assert(p.x == 10);\n"
            "    @assert(p.y == 4);\n"
            "    return p.x + p.y;\n"
            "}\n", encoding="utf8")
        policy("Int32 tour()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 21. Asserting the wrong field is refuted — the counterexample is
        #     a real defect, not an unsupported shape.
        (root / "refs.n").write_text(
            "class Point {\n"
            "    public int x;\n"
            "    public int y;\n"
            "    public Point(int px, int py) {\n"
            "        this.x = px;\n"
            "        this.y = py;\n"
            "    }\n"
            "}\n"
            "@ensures(result == 14)\n"
            "int tour() {\n"
            "    Point p = Point(3, 4);\n"
            "    p.x = 10;\n"
            "    @assert(p.y == 10);\n"
            "    return p.x + p.y;\n"
            "}\n", encoding="utf8")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 22. A second name for the same object is the same row: stores
        #     through the alias are visible through the creator.
        (root / "refs.n").write_text(
            "class Point {\n"
            "    public int x;\n"
            "    public int y;\n"
            "    public Point(int px, int py) {\n"
            "        this.x = px;\n"
            "        this.y = py;\n"
            "    }\n"
            "}\n"
            "@ensures(result == 34)\n"
            "int tour() {\n"
            "    Point a = Point(3, 4);\n"
            "    Point c = a;\n"
            "    c.x = 30;\n"
            "    @assert(a.x == 30);\n"
            "    return c.x + a.y;\n"
            "}\n", encoding="utf8")
        policy("Int32 tour()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks

        # 23. Two creations with equal contents are distinct references —
        #     identity follows creation points, nothing else.
        (root / "refs.n").write_text(
            "class Point {\n"
            "    public int x;\n"
            "    public int y;\n"
            "    public Point(int px, int py) {\n"
            "        this.x = px;\n"
            "        this.y = py;\n"
            "    }\n"
            "}\n"
            "@ensures(result == 7)\n"
            "int tour() {\n"
            "    Point a = Point(3, 4);\n"
            "    Point b = Point(3, 4);\n"
            "    @assert(a == b);\n"
            "    return a.x + b.y;\n"
            "}\n", encoding="utf8")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 24. A field access through a bare-declared (null) reference is a
        #     null-receiver fault, the same defect the VM raises.
        (root / "refs.n").write_text(
            "class Point {\n"
            "    public int x;\n"
            "    public Point(int px) {\n"
            "        this.x = px;\n"
            "    }\n"
            "}\n"
            "@ensures(result == 3)\n"
            "int tour() {\n"
            "    Point p;\n"
            "    return p.x;\n"
            "}\n", encoding="utf8")
        policy("Int32 tour()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 25. A call conservatively invalidates observed field rows: the
        #     postcondition cannot be claimed across it, and the honest
        #     answer is Unknown — not a false proof, not Unsupported
        #     (v0.16.32 sec2 doctrine).
        (root / "refs.n").write_text(
            "class Point {\n"
            "    public int x;\n"
            "    public int y;\n"
            "    public Point(int px, int py) {\n"
            "        this.x = px;\n"
            "        this.y = py;\n"
            "    }\n"
            "}\n"
            "int touch() {\n"
            "    return 1;\n"
            "}\n"
            "@ensures(result == 7)\n"
            "int tour() {\n"
            "    Point p = Point(3, 4);\n"
            "    int t = touch();\n"
            "    return p.x + p.y + t - 1;\n"
            "}\n", encoding="utf8")
        policy("Int32 tour()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks
        assert any(c["status"] == "Unknown" for c in checks), checks
        assert report["gate"] == "blocked" and run.returncode == 2, (report["gate"], run.returncode)

        # 26. A reference parameter is an abstract input to its callee and a
        #     write-back to its caller. The callee proves its ensures about
        #     the formal from requires; the caller's claim on the passed
        #     variable rides the clause the proven face hands back.
        #     RED (v0.16.33 tree): "expected a function body with value
        #     semantics" on the callee, "unverified dependency" at the call.
        (root / "refs.n").write_text(
            "@requires(x == 5)\n"
            "@ensures(x == 6)\n"
            "@ensures(result == 0)\n"
            "int bump(int& x) {\n"
            "    x = x + 1;\n"
            "    return 0;\n"
            "}\n"
            "@ensures(result == 0)\n"
            "int caller() {\n"
            "    int v = 5;\n"
            "    bump(v);\n"
            "    @assert(v == 6);\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        policy("Int32 caller()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, report
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Unsupported"], checks
        assert not [c for c in checks if c["status"] == "Failed"], checks

        # 27. Without a clause constraining the formal, the post-call value
        #     of the passed variable has no evidence behind it: claims on it
        #     report Unknown — never a counterexample the callee could not
        #     have produced (the shared-arrays doctrine, now for refs).
        (root / "refs.n").write_text(
            "@ensures(result == 0)\n"
            "int bump(int& x) {\n"
            "    x = x + 1;\n"
            "    return 0;\n"
            "}\n"
            "@ensures(result == 0)\n"
            "int caller() {\n"
            "    int v = 5;\n"
            "    bump(v);\n"
            "    @assert(v == 6);\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        policy("Int32 caller()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Failed"], checks
        assert any(c["status"] == "Unknown" for c in checks), checks
        assert report["gate"] == "blocked" and run.returncode == 2, (report["gate"], run.returncode)

        # 28. A deliberately wrong ensures about the formal is refuted on
        #     the callee itself: requires pins the entry, the body adds one.
        (root / "refs.n").write_text(
            "@requires(x == 5)\n"
            "@ensures(x == 7)\n"
            "@ensures(result == 0)\n"
            "int bump(int& x) {\n"
            "    x = x + 1;\n"
            "    return 0;\n"
            "}\n"
            "@ensures(result == 0)\n"
            "int caller() {\n"
            "    int v = 5;\n"
            "    bump(v);\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        policy("Int32 caller()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 29. A call that violates the callee's requires is refuted at the
        #     call site — the precondition obligation the caller owes.
        (root / "refs.n").write_text(
            "@requires(x == 5)\n"
            "@ensures(result == 0)\n"
            "int bump(int& x) {\n"
            "    x = x + 1;\n"
            "    return 0;\n"
            "}\n"
            "@ensures(result == 0)\n"
            "int caller() {\n"
            "    int v = 4;\n"
            "    bump(v);\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        policy("Int32 caller()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        failed = [c for c in report_checks(report) if c["status"] == "Failed"]
        assert failed and run.returncode == 1 and report["gate"] == "blocked", report

        # 30. A contractless body cannot carry a reference argument yet —
        #     write-back through an inlined expression needs storage this
        #     version does not model. The call site refuses honestly: the
        #     caller's obligations turn Unknown, the gate blocks, and no
        #     false proof or counterexample is manufactured.
        (root / "refs.n").write_text(
            "int bump(int& x) {\n"
            "    return x + 1;\n"
            "}\n"
            "@ensures(result == 0)\n"
            "int caller() {\n"
            "    int v = 5;\n"
            "    int w = bump(v);\n"
            "    @assert(w == 6);\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        policy("Int32 caller()")
        run = verify("--strict")
        report = json.loads(run.stdout)
        checks = report_checks(report)
        assert not [c for c in checks if c["status"] == "Failed"], checks
        assert any(c["status"] == "Unknown" for c in checks), checks
        assert report["gate"] == "blocked" and run.returncode == 2, (report["gate"], run.returncode)

    print("check_refs: enums ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
