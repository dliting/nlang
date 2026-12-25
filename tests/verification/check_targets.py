"""Target identity by full signature: policy targets, default targets, index keys."""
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
        targets = sorted({item["target"] for item in report["checks"]})
        assert targets == [INT], targets
        assert run.returncode == 0 and report["gate"] == "passed", report

        # 2. The bare name is ambiguous and is reported, not guessed.
        policy("add")
        run = verify("--strict")
        report = json.loads(run.stdout)
        assert any(item["status"] == "MissingTarget" for item in report["checks"]), report
        assert run.returncode != 0

        # 3. Default mode (no policy): both overloads carry contracts, so both
        #    are targets, keyed by full signature.
        run = subprocess.run([compiler, "--verify", "--format=json", "--z3",
                              solver, "current.n"], cwd=root, capture_output=True, timeout=90)
        report = json.loads(run.stdout)
        targets = sorted({item["target"] for item in report["checks"]})
        assert targets == [INT, LONG], targets

        # 4. The verification index keys functions by the same spelling.
        run = subprocess.run([compiler, "--verification-index", "current.n"],
                             cwd=root, capture_output=True, timeout=90)
        index = json.loads(run.stdout)
        keys = {row["name"] for row in index["functions"] if row["name"] in (INT, LONG)}
        assert keys == {INT, LONG}, keys
        print("target identity checks passed")


if __name__ == "__main__":
    main()
