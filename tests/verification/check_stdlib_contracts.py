"""Stdlib contract faces (0.16.31 design §4, batch 1): a caller consumes
the math faces' clauses — requires checked at the call site, ensures
assumed — and the report's trusted section names the faces. Array
length and subscript properties ride the array model; an unguarded
subscript stays blocked, and the runtime raise is pinned by the
existing e2e samples."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def verify(ncc, solver, root, name):
    run = subprocess.run([str(ncc), "--verify", "--format=json", "--z3",
                          str(solver), name], cwd=root, capture_output=True,
                         timeout=120)
    return run, json.loads(run.stdout)


def main():
    ncc, solver = (Path(arg).resolve() for arg in sys.argv[1:3])
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as d:
        root = Path(d)
        # 1. Trusted consumption of the math faces: satisfied requires
        #    verify, ensures are assumed, main's own postcondition is
        #    proved from them, and the trusted section names all three
        #    faces with their clauses. The faces themselves are not
        #    targets and carry no report rows.
        (root / "prove.n").write_text(
            "import math;\n"
            "@ensures(result >= 0 && result <= 9)\n"
            "int main() {\n"
            "    int c = math.clampi(15, 0, 9);\n"
            "    int a = math.absi(-7);\n"
            "    int r = math.randomi(2, 8);\n"
            "    int m = math.mini(3, 8);\n"
            "    int x = math.maxi(3, 8);\n"
            "    if (c < 0 || c > 9) return 1;\n"
            "    if (a < 0) return 2;\n"
            "    if (r < 2 || r > 8) return 3;\n"
            "    if (m > 3 || x < 8) return 4;\n"
            "    return 0;\n"
            "}\n", encoding="utf8")
        run, report = verify(ncc, solver, root, "prove.n")
        assert report["gate"] == "passed" and run.returncode == 0, (report["gate"], run.returncode)
        assert [(f["function"], f["conclusion"]) for f in report["functions"]] == \
            [("Int32 main()", "passed")], report["functions"]
        pre = [c for c in report_checks(report) if c["property"] == "call_precondition"]
        assert {c["status"] for c in pre} == {"Verified"} and len(pre) == 2, pre
        trusted = {t["callee"]: (tuple(t["requires"]), tuple(t["ensures"]))
                   for t in report["trusted"]}
        assert report["trustedCount"] == 5 and len(trusted) == 5, report.get("trusted")
        assert trusted["Int32 clampi(Int32 value, Int32 lo, Int32 hi)"] == \
            (("@requires(lo <= hi)",), ("@ensures(result >= lo && result <= hi)",)), trusted
        assert trusted["Int32 absi(Int32 x)"] == ((), ("@ensures(result >= 0)",)), trusted
        assert trusted["Int32 randomi(Int32 min, Int32 max)"] == \
            (("@requires(min <= max)",), ("@ensures(result >= min && result <= max)",)), trusted
        assert trusted["Int32 mini(Int32 a, Int32 b)"] == \
            ((), ("@ensures(result <= a && result <= b)",)), trusted
        assert trusted["Int32 maxi(Int32 a, Int32 b)"] == \
            ((), ("@ensures(result >= a && result >= b)",)), trusted
        # randomBytes stays out of the consumption set: its byte[] result is
        # outside the batch-1 storage model (a bare call hits the receiver
        # arm, a bound call the array-storage arm), so its @requires is a
        # declaration of record until batch-2 models array results.

        # 2. A violated face precondition fails at the call site with the
        #    counterexample values, and the gate blocks.
        (root / "violate.n").write_text(
            "import math;\n"
            "@ensures(result == 0)\n"
            "int main() {\n"
            "    return math.clampi(5, 9, 0);\n"
            "}\n", encoding="utf8")
        run, report = verify(ncc, solver, root, "violate.n")
        failed = [c for c in report_checks(report) if c["property"] == "call_precondition"]
        assert len(failed) == 1 and failed[0]["status"] == "Failed", failed
        # Literal arguments make the violation concrete: no free inputs, so
        # the row names the violated clause instead of counterexample values.
        assert failed[0]["related_lines"], failed[0]
        assert report["gate"] == "blocked" and run.returncode != 0, (report["gate"], run.returncode)

        # 3. Array length and subscript: a guarded access proves its bounds
        #    goal; an unguarded one stays blocked. The proofs ride the
        #    array model — length calls are not clause terms in the batch-1
        #    subset — so the trusted section stays empty here.
        (root / "arrays.n").write_text(
            "int first(int[] a) {\n"
            "    if (a == null || a.length() < 1) return -1;\n"
            "    @assert(true);\n"
            "    return a[0];\n"
            "}\n"
            "int raw(int[] a) {\n"
            "    @assert(true);\n"
            "    return a[0];\n"
            "}\n", encoding="utf8")
        run, report = verify(ncc, solver, root, "arrays.n")
        rows = report_checks(report)
        first = [c for c in rows if c["target"] == "Int32 first(Int32[] a)"]
        assert first and all(c["status"] in ("Verified", "Feasible", "Unreachable")
                             for c in first), first
        bounds = [c for c in first if c["property"] == "array_bounds"]
        assert bounds and bounds[0]["status"] == "Verified", bounds
        raw = [c for c in rows if c["target"] == "Int32 raw(Int32[] a)"]
        unguarded = [c for c in raw if c["property"] in ("array_bounds", "array_nonnull")
                     and c["status"] not in ("Verified", "Feasible", "Unreachable")]
        assert unguarded, raw
        assert report["gate"] == "blocked" and run.returncode != 0, (report["gate"], run.returncode)
        assert report["trustedCount"] == 0, report.get("trusted")
        print("stdlib contract face checks passed")


if __name__ == "__main__":
    main()
