"""Project manifests drive verification: ncc -p <x.nproj> --verify."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
#v0.16.32 sec3: the manifest is the source list — no hand-passed
#dependencies. Three multi-file examples with different shapes: a
#direct cross-file call (hello_project), an import-linked pair
#(libdemo), a three-module import project (mnist_mlp). Each pin names
#one target per manifest file, so the run proves the whole project was
#in scope. Tensor/native shapes stay 未能检查完: gate passed, exit 2.
PROJECTS = {
    "examples/hello_project/hello_project.nproj": (
        "Int32 main()",
        "Int32 addBoth(Int32 a, Int32 b)",
    ),
    "examples/libdemo/libdemo.nproj": (
        "Int32 main()",
        "Int32 square(Int32 x)",
        "Int32 sum(Int32[] values)",
    ),
    "examples/mnist_mlp/mnist_mlp.nproj": (
        "Int32 main()",
        "Dataset loadDataset(String imageFile, String labelFile, Int32 count, Int32 pixels)",
        "Forward forward(Params p, Float[,] x)",
    ),
}


def main():
    compiler, solver = (Path(arg).resolve() for arg in sys.argv[1:])
    for project, expected in PROJECTS.items():
        run = subprocess.run([compiler, "-p", str(ROOT / project), "--verify",
                              "--format=json", "--z3", solver,
                              "--timeout-ms", "5000"],
                             cwd=ROOT, capture_output=True, timeout=600)
        assert run.returncode in (0, 1, 2), (project, run.stderr[:300])
        report = json.loads(run.stdout)
        assert report["mode"] == "standard", report["mode"]
        assert report["gate"] == "passed", (project, report["gate"], report["totals"])
        assert run.returncode in (0, 2), (project, run.returncode)
        rows = report_checks(report)
        assert rows, (project, run.stdout[:300])
        targets = {c["target"] for c in rows}
        assert set(expected) <= targets, (project, sorted(targets))
        assert report["assumptionCount"] == len(report["assumptions"])
        print(Path(project).stem, report["gate"], run.returncode, len(targets), "targets")

    #The index sees the manifest scope too, so edit-reuse sessions over a
    #project enumerate the same target universe as the verify run.
    root = ROOT / "examples/hello_project"
    run = subprocess.run([compiler, "-p", str(root / "hello_project.nproj"),
                          "--verification-index"], cwd=ROOT,
                         capture_output=True, timeout=120)
    index = json.loads(run.stdout)
    names = {f["name"] for f in index["functions"]}
    assert "Int32 main()" in names and "Int32 addBoth(Int32 a, Int32 b)" in names, sorted(names)
    files = {Path(f["at"]["file"]).name for f in index["functions"] if f["at"]}
    assert {"main.n", "utils.n"} <= files, sorted(files)

    #Combining the manifest with a hand-passed source or dependency is a
    #refusal, not a silent override; so is an unreadable manifest.
    def refuse(*extra):
        run = subprocess.run([compiler, "-p", str(root / "hello_project.nproj"),
                              "--verify", "--format=json", "--z3", solver, *extra],
                             cwd=ROOT, capture_output=True, timeout=60)
        report = json.loads(run.stdout)
        assert run.returncode == 1 and report["gate"] == "blocked", (run.returncode, report)
        assert any(c["property"] == "configuration" and c["status"] == "Error"
                   for c in report_checks(report)), report
    refuse("main.n")
    refuse("--dependency", str(root / "utils.n"))
    run = subprocess.run([compiler, "-p", str(root / "missing.nproj"), "--verify",
                          "--format=json", "--z3", solver], cwd=ROOT,
                         capture_output=True, timeout=60)
    assert run.returncode == 1 and json.loads(run.stdout)["gate"] == "blocked"
    print("project manifest verification passed")


if __name__ == "__main__":
    main()
