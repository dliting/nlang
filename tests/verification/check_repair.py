"""Repair tasks: ncc --verify --repair-task turns each Failed row into
a written repair assignment (batch 3 step 2): function, failing input,
expectation, location, the freeze clause and the exact rerun line.
Fixing the body makes the rerun green; changing a contract makes the
same rerun report the spec diff instead of passing."""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

BROKEN = """int broken(int x) {
    return 10 / x;
}

int main() {
    return broken(2);
}
"""

REPAIRED = """@requires(x >= 1)
int broken(int x) {
    return 10 / x;
}

int main() {
    return broken(2);
}
"""

RISKY = """int risky(int x) {
    if (x == 0) { throw Exception("zero"); }
    assert(x >= 0);
    return x;
}

int main() {
    return 0;
}
"""


def run(compiler, solver, cwd, source, *extra):
    (cwd / "current.n").write_text(source, encoding="utf8")
    return subprocess.run([compiler, "--verify", "--format=json", "--z3", solver,
                           "--timeout-ms", "5000", *extra, "current.n"],
                          cwd=cwd, capture_output=True, timeout=600)


def main():
    compiler, solver = (Path(arg).resolve() for arg in sys.argv[1:])

    #A default-sweep defect with the flag: one task, every field the
    #written assignment needs, including the rerun line.
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    run_obj = run(compiler, solver, root, BROKEN, "--repair-task")
    report = json.loads(run_obj.stdout)
    assert run_obj.returncode == 1 and report["gate"] == "blocked", (run_obj.returncode, report)
    tasks = report["repairTasks"]
    assert len(tasks) == 1, tasks
    task = tasks[0]
    assert task["function"] == "Int32 broken(Int32 x)", task
    assert task["property"] == "nonzero_divisor", task
    assert task["values"] == {"x": "0"}, task
    assert task["location"]["line"] == 2 and task["location"]["file"].endswith("current.n"), task
    assert "--verify" in task["reverify"], task["reverify"]
    work.cleanup()

    #Without the flag the report shape is unchanged: no key, no tasks.
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    run_obj = run(compiler, solver, root, BROKEN)
    report = json.loads(run_obj.stdout)
    assert "repairTasks" not in report, list(report)
    work.cleanup()

    #The repaired source reruns green. The repair states the real
    #constraint as a contract (the guide's own first advice): the caller
    #checks the precondition at the call site, so both functions prove.
    #A throw-guard repair is deliberately not used here — inlining a
    #try-bearing callee leaves the caller 未能检查完, a documented
    #expressiveness limit, not a pass.
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    run_obj = run(compiler, solver, root, REPAIRED, "--repair-task")
    report = json.loads(run_obj.stdout)
    assert run_obj.returncode == 0 and report["gate"] == "passed", (run_obj.returncode, report)
    assert report["repairTasks"] == [], report["repairTasks"]
    work.cleanup()

    #Idiomatic failures are not defects: a may-fail assert and a throw
    #produce no repair task at all.
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    run_obj = run(compiler, solver, root, RISKY, "--repair-task")
    report = json.loads(run_obj.stdout)
    assert run_obj.returncode == 0 and report["repairTasks"] == [], (run_obj.returncode, report)
    work.cleanup()

    #A repair that touched a contract cannot pass quietly: the same
    #command re-run against the policy baseline reports the weakened
    #postcondition and blocks the gate.
    baseline = """@requires(x >= 0 && x <= 1000)
@ensures(result == x + x)
int twice(int x) {
    return x * 2;
}

int main() {
    return twice(21);
}
"""
    weakened = baseline.replace("@ensures(result == x + x)", "@ensures(result >= 0)")
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    (root / "accepted.n").write_text(baseline, encoding="utf8")
    (root / "policy.xml").write_text(
        '<verification baseline="accepted.n">'
        '<target name="Int32 twice(Int32 x)"/></verification>', encoding="utf8")
    run_obj = run(compiler, solver, root, weakened, "--repair-task", "--policy", "policy.xml")
    report = json.loads(run_obj.stdout)
    assert run_obj.returncode == 1 and report["gate"] == "blocked", (run_obj.returncode, report["gate"])
    assert any(row["property"] == "return_guarantee" and row["status"] == "Failed"
               for fn in report["functions"] for row in fn["checks"]), report
    work.cleanup()

    print("repair task face passed")


if __name__ == "__main__":
    main()
