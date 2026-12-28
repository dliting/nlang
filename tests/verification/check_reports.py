"""Cross-check strict, conditional and blocked evidence with the actual CLI."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from check_boundaries import SOURCE


def main():
    ncc, solver, nvm = [Path(x).resolve() for x in sys.argv[1:4]]
    editor = Path(sys.argv[4]).resolve() if len(sys.argv) > 4 else None
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as d:
        root = Path(d) / "project"
        root.mkdir()
        src = root / "entry.n"
        proof = root.parent / "report.json"
        policy = root.parent / "policy.xml"
        baseline = root.parent / "accepted.n"
        code = "@requires(x >= 0)\n@ensures(result == x)\nint identity(int x) { return x; }\n"
        src.write_text(code)
        baseline.write_text(code)
        policy.write_text('<verification baseline="accepted.n"><target name="Int32 identity(Int32 x)">'
                          '<example name="zero" inputs="0" expected="0"/></target></verification>')
        strict = ["--strict", "--policy", policy]
        conditional = ["--assume-nvm-boundaries"]

        def inspect(report, kind):
            if editor:
                path = root.parent / (kind + ".json")
                path.write_text(json.dumps(report), encoding="utf8")
                subprocess.run([editor, "verificationReportFile"], timeout=60, check=True,
                               env=dict(os.environ, NLANG_TEST_REPORT=str(path), NLANG_TEST_SOURCE=str(src),
                                        NLANG_TEST_EXPECT=kind))

        def cli(flags, mode, gate="passed"):
            run = subprocess.run([ncc, "--verify", "--format=json", "--z3", solver, *flags, src],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert report["gate"] == gate and (run.returncode == 0) == (gate == "passed")
            assert report["mode"] == mode and report["assumptionCount"] == len(report["assumptions"])
            return report

        def project(action, flags, ok=True, tool=solver):
            run = subprocess.run([sys.executable, "tools/verify_project.py", action, "--root", root,
                                  "--entry", src.name, "--ncc", ncc, "--z3", tool, "--summary", proof,
                                  *flags], capture_output=True, timeout=120)
            assert (run.returncode == 0) == ok, (run.stdout, run.stderr)
            return json.loads(proof.read_text(encoding="utf8")) if ok else None

        verified = cli(strict, "strict")
        assert not verified["assumptions"]
        inspect(verified, "strict")
        record = project("record", strict)
        assert record["evidence"] == verified
        inspect(record, "strict")
        project("check", strict)
        for path in (baseline, policy):
            before = path.read_bytes()
            path.write_bytes(before + b" ")
            project("check", strict, False)
            path.write_bytes(before)
        changed = root.parent / solver.name
        shutil.copyfile(solver, changed)
        with changed.open("ab") as stream:
            stream.write(b"changed")
        project("check", strict, False, changed)
        project("check", [], False)
        cli([*strict, *conditional], "invalid", "blocked")
        src.write_text(code.replace("return x;", "return 0;"))
        failed = cli(strict, "strict", "blocked")
        inspect(failed, "blocked")
        src.write_text(SOURCE)
        report = cli(conditional, "conditional")
        assert report["assumptions"][0]["line"] == 9
        inspect(report, "conditional")
        flags = [*conditional, "--nvm", nvm]
        record = project("record", flags)
        assert record["evidence"] == report
        inspect(record, "conditional")
        for key, value in (("mode", "strict"), ("assumptions", []), ("assumptionCount", 0)):
            altered = dict(report, **{key: value})
            inspect(altered, "invalid")
            proof.write_text(json.dumps(dict(record, evidence=altered)))
            project("check", flags, False)
        inspect(dict(record, inputs=dict(record["inputs"], runtime="")), "invalid")
        for key in ("functions", "totals", "mode", "assumptions", "summary"):
            inspect({k: v for k, v in verified.items() if k != key}, "invalid")
        for field, value in (("conclusion", "passed"), ("function", "other")):
            altered = json.loads(json.dumps(failed))
            group = next(g for g in altered["functions"] if g["conclusion"] != "passed")
            group[field] = value
            inspect(altered, "invalid")
        inspect(dict(verified, checks=[]), "invalid")
        inspect(dict(verified, totals={}), "invalid")
        # Normal compilation and VM execution do not require a solver.
        src.write_text("int main() { return 0; }")
        artifact = root / "entry.ncu"
        env = dict(os.environ, PATH=str(ncc.parent) + os.pathsep + os.environ["SystemRoot"] + "/System32"
                   if os.name == "nt" else str(ncc.parent))
        assert not shutil.which("z3", path=env["PATH"])
        subprocess.run([ncc, "build", src, "-o", artifact], check=True, timeout=30, env=env)
        subprocess.run([nvm, artifact], check=True, timeout=30, env=env)
    print("Verification report consistency passed")


if __name__ == "__main__":
    main()
