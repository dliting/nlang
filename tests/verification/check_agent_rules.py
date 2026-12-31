"""Agent-skill prohibitions, pinned against the tool (batch 3 step 3).
Each prohibition in skills/nlang-verification/SKILL.md names a rejection
case; this script IS that case list — the tool refuses the behavior,
not just the prose. A red here means the skill overclaims."""
import json
import subprocess
import sys
import tempfile
from pathlib import Path


def run(compiler, solver, cwd, source, *extra):
    (cwd / "current.n").write_text(source, encoding="utf8")
    return subprocess.run([compiler, "--verify", "--format=json", "--z3", solver,
                           "--timeout-ms", "5000", *extra, "current.n"],
                          cwd=cwd, capture_output=True, timeout=600)


BASELINE = """@requires(x >= 0 && x <= 1000)
@ensures(result == x + x)
int twice(int x) {
    return x * 2;
}

int main() {
    return twice(21);
}
"""

POLICY = ('<verification baseline="accepted.n">'
          '<target name="Int32 twice(Int32 x)"/></verification>')


def main():
    compiler, solver = (Path(arg).resolve() for arg in sys.argv[1:])

    #Prohibition 1: weakening a contract to turn the report green.
    #The review face reports the weakened clause and blocks the gate.
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    (root / "accepted.n").write_text(BASELINE, encoding="utf8")
    (root / "policy.xml").write_text(POLICY, encoding="utf8")
    weakened = BASELINE.replace("@ensures(result == x + x)", "@ensures(result >= 0)")
    run_obj = run(compiler, solver, root, weakened, "--policy", "policy.xml", "--review")
    report = json.loads(run_obj.stdout)
    kinds = {entry["kind"] for entry in report["review"]}
    assert "weakened_postcondition" in kinds and run_obj.returncode == 1, (kinds, run_obj.returncode)
    work.cleanup()

    #Prohibition 2: routing around a protected target by making the
    #function vanish (rename, delete). The policy target reports
    #MissingTarget and the gate stays blocked; the run itself is
    #未能检查完 (exit 2, a MissingTarget row is no proof obligation) —
    #never 0.
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    (root / "accepted.n").write_text(BASELINE, encoding="utf8")
    (root / "policy.xml").write_text(POLICY, encoding="utf8")
    renamed = (BASELINE.replace("int twice(", "int doubled(")
               .replace("twice(21)", "doubled(21)"))
    run_obj = run(compiler, solver, root, renamed, "--policy", "policy.xml")
    report = json.loads(run_obj.stdout)
    rows = [row for fn in report["functions"] for row in fn["checks"]]
    assert any(row["status"] == "MissingTarget" for row in rows), report
    assert run_obj.returncode == 2 and report["gate"] == "blocked", (run_obj.returncode, report["gate"])
    work.cleanup()

    #Prohibition 3: incomplete is not passing. An explicit throw leaving
    #the function leaves nothing normal-returning to prove: the merge
    #gate stays open (v0.16.32 doctrine) but the exit is 2, never 0.
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    opaque = '@ensures(result == 0) int test() { throw Exception("x"); return 0; }'
    run_obj = run(compiler, solver, root, opaque)
    report = json.loads(run_obj.stdout)
    assert run_obj.returncode == 2, (run_obj.returncode, report)
    assert report["conclusion"] == "incomplete", report["conclusion"]
    work.cleanup()

    #Prohibition 4: a standing counterexample keeps the run red and
    #keeps its repair task until the defect is fixed.
    work = tempfile.TemporaryDirectory()
    root = Path(work.name)
    broken = """int broken(int x) {
    return 10 / x;
}

int main() {
    return broken(2);
}
"""
    run_obj = run(compiler, solver, root, broken, "--repair-task")
    report = json.loads(run_obj.stdout)
    assert run_obj.returncode == 1 and report["gate"] == "blocked", (run_obj.returncode, report)
    assert len(report["repairTasks"]) == 1, report["repairTasks"]
    work.cleanup()

    print("agent-skill prohibition cases passed")


if __name__ == "__main__":
    main()
