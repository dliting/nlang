"""Target identity by full signature: policy targets, default targets, index keys."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    compiler, solver = (Path(arg).resolve() for arg in sys.argv[1:3])
    overloads = ("@requires(-1000 <= a && a <= 1000 && -1000 <= b && b <= 1000)\n"
                 "@ensures(result == a + b)\nint add(int a, int b) { return a + b; }\n"
                 "@requires(-1000 <= a && a <= 1000 && -1000 <= b && b <= 1000)\n"
                 "@ensures(result == a + b)\nlong add(long a, long b) { return a + b; }\n")
    INT = "Int32 add(Int32 a, Int32 b)"
    LONG = "Long add(Long a, Long b)"
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as d:
        root = Path(d)
        (root / "accepted.n").write_text(overloads, encoding="utf8")
        (root / "current.n").write_text(overloads, encoding="utf8")

        def policy(*targets, baseline="accepted.n"):
            row = "".join('<target name="%s"/>' % name for name in targets)
            (root / "policy.xml").write_text(
                '<verification baseline="%s">%s</verification>' % (baseline, row),
                encoding="utf8")

        def verify(*args):
            return subprocess.run([compiler, "--verify", "--format=json", "--policy",
                                   "policy.xml", "--z3", solver, *args, "current.n"],
                                  cwd=root, capture_output=True, timeout=90)

        # 1. A policy names ONE overload by full signature; only it is a target.
        policy(INT)
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert "checks" not in report and report["totals"]["Failed"] == 0
        assert [(g["function"], g["conclusion"]) for g in report["functions"]] == [(INT, "passed")]
        targets = sorted({item["target"] for item in report_checks(report)})
        assert targets == [INT], targets
        assert run.returncode == 0 and report["gate"] == "passed", report

        policy(LONG)
        run = verify("--strict")
        assert run.returncode == 0
        assert {c["target"] for c in report_checks(json.loads(run.stdout))} == {LONG}

        # 2. The bare name is ambiguous and is reported, not guessed.
        policy("add")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert any(item["status"] == "MissingTarget" for item in report_checks(report)), report
        assert run.returncode != 0

        # 3. Default mode (no policy): both overloads carry contracts, so both
        #    are targets, keyed by full signature.
        run = subprocess.run([compiler, "--verify", "--format=json", "--z3",
                              solver, "current.n"], cwd=root, capture_output=True, timeout=90)
        report = json.loads(run.stdout)
        targets = sorted({item["target"] for item in report_checks(report)})
        assert targets == [INT, LONG], targets

        # 4. The verification index keys functions by the same spelling.
        run = subprocess.run([compiler, "--verification-index", "current.n"],
                             cwd=root, capture_output=True, timeout=90)
        index = json.loads(run.stdout)
        keys = {row["name"] for row in index["functions"] if row["name"] in (INT, LONG)}
        assert keys == {INT, LONG}, keys
        for body, verdict, status in [
                ("@assert(false);", "defective", "Failed"),
                ("@assert(true);", "passed", "Verified"),
                ("return missing(x);", "incomplete", "Unsupported")]:
            (root / "current.n").write_text("native int missing(int x);\n@ensures(result == x)\n"
                "int probe(int x) { " + body + " return x; }", encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, "current.n"],
                                 cwd=root, capture_output=True, timeout=90)
            data = json.loads(run.stdout)
            assert data["functions"][0]["conclusion"] == verdict and data["totals"][status], data
            assert all(c["category"] and "message" in c for c in data["functions"][0]["checks"])
        # 5. A contract on a bodyless native declaration makes it a trusted
        #    face, not a target: nothing to prove inside, so the report
        #    carries no rows for the face and the index flags it opaque.
        #    The caller still consumes the face — requires checked, ensures
        #    assumed — exactly as for an imported stub.
        (root / "current.n").write_text(
            "@ensures(result >= 0)\nnative int abs(int x);\n"
            "@ensures(result == 0)\n"
            "int probe(int x) { int a = abs(x); if (a < 0) return 1; return 0; }",
            encoding="utf8")
        run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver,
                              "current.n"], cwd=root, capture_output=True, timeout=90)
        data = json.loads(run.stdout)
        targets = sorted({c["target"] for c in report_checks(data)})
        assert targets == ["Int32 probe(Int32 x)"], targets
        assert data["gate"] == "passed" and run.returncode == 0, (data["gate"], run.returncode)
        run = subprocess.run([compiler, "--verification-index", "current.n"],
                             cwd=root, capture_output=True, timeout=90)
        faces = {f["name"]: f for f in json.loads(run.stdout)["functions"]}
        assert faces["Int32 abs(Int32 x)"]["target"] is False, faces["Int32 abs(Int32 x)"]
        assert faces["Int32 abs(Int32 x)"]["opaque"] is True, faces["Int32 abs(Int32 x)"]
        assert faces["Int32 probe(Int32 x)"]["target"] is True, faces["Int32 probe(Int32 x)"]
        # 6. An uncontracted callee with a body is proved through its body,
        #    not assumed: the caller inlines it, so a true assertion about
        #    the call's value verifies, a contradiction fails, and no
        #    trusted dependency is recorded for the call (nothing was
        #    assumed — the callee's own statements were checked).
        (root / "current.n").write_text(
            "int id(int x) { return x; }\n"
            "@ensures(result == 0)\n"
            "int probe() { int n = id(-7); if (n != -7) return 1; return 0; }\n"
            "@ensures(result == 0)\n"
            "int probe_bad() { int n = id(-7); if (n == -7) return 1; return 0; }\n",
            encoding="utf8")
        run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver,
                              "current.n"], cwd=root, capture_output=True, timeout=90)
        data = json.loads(run.stdout)
        rows = report_checks(data)
        good = [c for c in rows if c["target"] == "Int32 probe()"]
        bad = [c for c in rows if c["target"] == "Int32 probe_bad()"]
        assert all(c["status"] in ("Verified", "Feasible", "Unreachable")
                   for c in good), good
        assert any(c["status"] == "Failed" for c in bad), bad
        assert data["gate"] == "blocked" and run.returncode != 0, (data["gate"], run.returncode)
        assert data.get("trustedCount") == 0, data.get("trustedCount")
        assert not any(c["callee"] == "Int32 id(Int32 x)" for c in data.get("trusted", []))
        tour = Path(__file__).resolve().parents[2] / "examples/tensor_tour.n"
        run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, tour],
                             capture_output=True, timeout=90)
        #v0.16.32 sec2: the sweep makes main() a target even in a
        #class-only tour; its opaque tensor statements leave it 未能检查完 —
        #incomplete (exit 2), and no gate since main makes no claims.
        data = json.loads(run.stdout)
        rows = report_checks(data)
        assert run.returncode == 2 and data["gate"] == "passed", (run.returncode, data["gate"])
        assert [(c["function"], c["property"], c["status"]) for c in rows] == [
            ("Int32 main()", "entry", "Feasible"), ("Int32 main()", "statement", "Unsupported")], rows
        # 7. The corpus crash shape: delegates_tour walks func values
        #    (bound refs, out delegates, containers of func) — beyond the
        #    current model, so every swept function lands 未能检查完 or
        #    proves clean. The point of the pin: the tool REPORTS instead
        #    of segfaulting — the default sweep crashed the whole process
        #    here before the v0.16.32 Invoke null-callee guard fix.
        tour = Path(__file__).resolve().parents[2] / "examples/delegates_tour.n"
        run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, tour],
                             capture_output=True, timeout=90)
        data = json.loads(run.stdout)
        rows = report_checks(data)
        assert run.returncode == 2 and data["gate"] == "passed", (run.returncode, data["gate"])
        conclusions = {f["function"]: f["conclusion"] for f in data["functions"]}
        assert conclusions["Int32 bar(Int32 x)"] == "passed", conclusions
        assert conclusions["Int32 main()"] == "incomplete", conclusions
        assert ("statement", "Unsupported") in [(c["property"], c["status"])
                                                for c in rows
                                                if c["function"] == "Int32 main()"], rows
        # 8. pending="true" marks a target whose examples and contracts are
        #    an AI draft without independent grounding (v0.16.33 sec4): a
        #    draft cannot be what a strict pass stands on, so --strict
        #    refuses it with a MissingProperty row and a blocked gate.
        #    Without --strict the attribute is inert — ordinary policy
        #    verification neither knows nor cares about the marker — and
        #    the attribute value itself is true or false, nothing else.
        (root / "accepted.n").write_text(overloads, encoding="utf8")
        (root / "current.n").write_text(overloads, encoding="utf8")
        def pending_policy(value):
            (root / "policy.xml").write_text(
                '<verification baseline="accepted.n">'
                '<target name="%s" pending="%s"/></verification>' % (INT, value),
                encoding="utf8")
        pending_policy("true")
        run = verify("--strict")
        report = json.loads(run.stdout)
        rows = [c for c in report_checks(report) if c["target"] == INT]
        assert any(c["property"] == "scope" and c["status"] == "MissingProperty"
                   and c["message"] == "pending example needs confirmation"
                   for c in rows), rows
        assert report["gate"] == "blocked" and run.returncode == 2, (report["gate"], run.returncode)
        pending_policy("maybe")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert run.returncode == 1 and report["gate"] == "blocked", (run.returncode, report["gate"])
        assert any(c["property"] == "configuration" and c["status"] == "Error"
                   for c in report_checks(report)), report
        pending_policy("true")
        run = verify()
        report = json.loads(run.stdout)
        assert report["gate"] == "passed" and run.returncode == 0, (report["gate"], run.returncode)
        assert not any(c["property"] == "scope" and c["status"] == "MissingProperty"
                       for c in report_checks(report)), report
        print("target identity checks passed")


if __name__ == "__main__":
    main()
