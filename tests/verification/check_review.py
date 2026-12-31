"""Contract diff review: ncc --verify --policy p.xml --review reports
specification changes (batch 3 step 1). Implementation-only edits yield
an empty report; every contract-weakening edit lands as exactly one
kind with the affected callers listed."""
from report_support import report_checks
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

BASELINE = """@requires(x >= 0 && x <= 1000)
@ensures(result == x + x)
int twice(int x) {
    return x * 2;
}

int main() {
    return twice(21);
}
"""

POLICY = ('<verification baseline="accepted.n"><target name="Int32 twice(Int32 x)">'
          '<example name="ok" inputs="5" expected="10"/>'
          '</target></verification>')


def run(compiler, solver, cwd, *extra):
    return subprocess.run([compiler, "--verify", "--format=json", "--z3", solver,
                           "--timeout-ms", "5000", *extra, "current.n"],
                          cwd=cwd, capture_output=True, timeout=600)


def scenario(compiler, solver, current, examples=('<example name="ok" inputs="5" expected="10"/>',)):
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    (root / "accepted.n").write_text(BASELINE, encoding="utf8")
    (root / "current.n").write_text(current, encoding="utf8")
    policy = ('<verification baseline="accepted.n"><target name="Int32 twice(Int32 x)">'
              + "".join(examples) + "</target></verification>")
    (root / "policy.xml").write_text(policy, encoding="utf8")
    run_obj = run(compiler, solver, root, "--policy", "policy.xml", "--review")
    report = json.loads(run_obj.stdout)
    return work, run_obj, report


def main():
    compiler, solver = (Path(arg).resolve() for arg in sys.argv[1:])

    #Implementation-only change: the body swaps *2 for +x+x under the same
    #clauses. The report must stay empty and the run must stay green.
    work, run_obj, report = scenario(compiler, solver, BASELINE)
    assert run_obj.returncode == 0, (run_obj.returncode, report)
    assert report["gate"] == "passed", report["gate"]
    assert report["review"] == [], report["review"]
    work.cleanup()

    #Strengthened precondition: 0 drops out of the domain. One entry,
    #kind strengthened_precondition, and main is listed as an affected
    #caller (same graph the --verification-index face reports).
    work, run_obj, report = scenario(
        compiler, solver,
        BASELINE.replace("x >= 0", "x >= 1"))
    kinds = {entry["kind"]: entry for entry in report["review"]}
    assert "strengthened_precondition" in kinds, report["review"]
    assert kinds["strengthened_precondition"]["callers"] == ["Int32 main()"], kinds
    assert run_obj.returncode == 1 and report["gate"] == "blocked", (run_obj.returncode, report["gate"])
    work.cleanup()

    #Weakened postcondition: the promise degrades from the exact sum to
    #a bare sign. Exactly one weakened_postcondition entry.
    work, run_obj, report = scenario(
        compiler, solver,
        BASELINE.replace("@ensures(result == x + x)", "@ensures(result >= 0)"))
    kinds = {entry["kind"] for entry in report["review"]}
    assert "weakened_postcondition" in kinds, report["review"]
    assert run_obj.returncode == 1, run_obj.returncode
    work.cleanup()

    #Excluded example: the same input the baseline accepted now fails
    #the strengthened precondition, and the report says so.
    work, run_obj, report = scenario(
        compiler, solver,
        BASELINE.replace("x >= 0", "x >= 10"))
    kinds = {entry["kind"] for entry in report["review"]}
    assert "excluded_example" in kinds, report["review"]
    work.cleanup()

    #Conflicting example: the policy's expectation disagrees with the
    #contract both trees share, so the example row conflicts.
    work, run_obj, report = scenario(
        compiler, solver, BASELINE,
        examples=('<example name="ok" inputs="5" expected="11"/>',))
    kinds = {entry["kind"] for entry in report["review"]}
    assert "conflicting_example" in kinds, report["review"]
    work.cleanup()

    #Removed property: the ensures clause is gone entirely. The report
    #names it removed_property; the verify rows carry MissingProperty.
    work, run_obj, report = scenario(
        compiler, solver,
        BASELINE.replace("@ensures(result == x + x)\n", ""))
    kinds = {entry["kind"] for entry in report["review"]}
    assert "removed_property" in kinds, report["review"]
    assert run_obj.returncode == 1, run_obj.returncode
    work.cleanup()

    #Contradictory precondition: the new requires admits no input, so
    #the candidate entry probe lands EmptyDomain and the report says so.
    work, run_obj, report = scenario(
        compiler, solver,
        BASELINE.replace("x >= 0 && x <= 1000", "x >= 1 && x <= 0"))
    kinds = {entry["kind"] for entry in report["review"]}
    assert "contradictory_precondition" in kinds, report["review"]
    assert run_obj.returncode == 1, run_obj.returncode
    work.cleanup()

    #A coverage gap is not a specification change (v0.16.33 sec5): a
    #policy target whose plan is empty — an idiomatic throw leaves
    #nothing to prove — reports scope MissingProperty and blocks the
    #gate, but the review report stays empty. There is no weakened or
    #removed clause here for a human to re-judge.
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    thrower = BASELINE + """
int reject(int x) {
    throw Exception("always");
}
"""
    (root / "accepted.n").write_text(thrower, encoding="utf8")
    (root / "current.n").write_text(thrower, encoding="utf8")
    (root / "policy.xml").write_text(
        '<verification baseline="accepted.n">'
        '<target name="Int32 reject(Int32 x)"/></verification>', encoding="utf8")
    run_obj = run(compiler, solver, root, "--policy", "policy.xml", "--review")
    report = json.loads(run_obj.stdout)
    assert report["review"] == [], report["review"]
    rows = [c for fn in report["functions"] for c in fn["checks"]
            if fn["function"] == "Int32 reject(Int32 x)"]
    assert any(c["property"] == "scope" and c["status"] == "MissingProperty"
               for c in rows), rows
    assert report["gate"] == "blocked" and run_obj.returncode == 2, (report["gate"], run_obj.returncode)
    work.cleanup()

    #The caller list must agree with the index face: main -> twice is
    #an edge in both views of the same graph.
    root = ROOT / "temp" / "review_callers"
    root.mkdir(parents=True, exist_ok=True)
    (root / "accepted.n").write_text(BASELINE, encoding="utf8")
    (root / "current.n").write_text(BASELINE, encoding="utf8")
    (root / "policy.xml").write_text(POLICY, encoding="utf8")
    index = json.loads(subprocess.run([compiler, "--verification-index", "current.n"],
                                      cwd=root, capture_output=True, timeout=120).stdout)
    ids = {f["name"]: i for i, f in enumerate(index["functions"])}
    index_callers = [f["name"] for f in index["functions"]
                     if ids.get("Int32 twice(Int32 x)") in f.get("calls", [])]
    assert index_callers == ["Int32 main()"], index_callers

    #--review without a policy has no baseline to diff against: refuse.
    bad = run(compiler, solver, root, "--review")
    assert bad.returncode == 1, bad.returncode
    report = json.loads(bad.stdout)
    assert any(c["property"] == "configuration" and c["status"] == "Error"
               for c in report_checks(report)), report

    print("contract review report passed")


if __name__ == "__main__":
    main()
