"""Generation continues past unsupported constructs (v0.16.24).

The poison is a float local: v0.16.34 sec1 moved string locals to
abstract support, so the deliberately unmodeled construct changed."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]

PROBE = """int probe(int a, int b) {
    @assert(a >= 0);
    int q = a / b;
    float scale = 0.5;
    return q;
}
"""

BEFORE = """int before(int a) {
    float scale = 0.5;
    @assert(a >= 0);
    return 0;
}
"""

AFTER = """int after(int a) {
    @assert(a >= 0);
    float scale = 0.5;
    return 0;
}
"""


def verify(ncc, z3, source):
    run = subprocess.run([str(ncc), "--verify", "--format=json", "--z3", str(z3), str(source)],
                         capture_output=True, text=True, encoding="utf8", timeout=120)
    assert run.stdout.strip(), (run.returncode, run.stderr)
    return run.returncode, json.loads(run.stdout)


def rows(report):
    return [check for function in report["functions"] for check in function["checks"]]


def one(report, prop, status=None):
    found = [check for check in rows(report)
             if check["property"] == prop and (status is None or check["status"] == status)]
    assert found, (prop, status, rows(report))
    return found[0]


def conclusion(report):
    return report["functions"][0]["conclusion"]


def main():
    ncc, z3 = [Path(value).resolve() for value in sys.argv[1:3]]
    with tempfile.TemporaryDirectory(dir=ROOT / "temp") as tmp:
        root = Path(tmp)
        (root / "probe.n").write_text(PROBE, encoding="utf8")
        (root / "before.n").write_text(BEFORE, encoding="utf8")
        (root / "after.n").write_text(AFTER, encoding="utf8")

        # Acceptance 1: the two failures before the unsupported construct
        # survive, and the construct itself is reported once by location.
        code, report = verify(ncc, z3, root / "probe.n")
        assert code != 0
        assertion = one(report, "assertion", "Failed")
        assert assertion["location"]["line"] == 2
        assert int(assertion["values"]["a"]) < 0
        divisor = one(report, "nonzero_divisor", "Failed")
        assert divisor["location"]["line"] == 3
        assert int(divisor["values"]["b"]) == 0
        statement = one(report, "statement", "Unsupported")
        assert statement["location"]["line"] == 4
        assert conclusion(report) == "defective"
        assert report["totals"]["Unsupported"] == 1

        # Acceptance 2: an assertion after the unsupported construct is
        # Unknown, not Failed or Verified, and carries no counterexample.
        code, report = verify(ncc, z3, root / "before.n")
        unknown = one(report, "assertion", "Unknown")
        assert unknown["location"]["line"] == 3
        assert unknown["values"] == {}
        assert one(report, "statement", "Unsupported")["location"]["line"] == 2
        assert conclusion(report) == "incomplete"
        assert report["totals"]["Failed"] == 0

        # Acceptance 3: an assertion before the unsupported construct is
        # still a defect; the unsupported construct does not hide it.
        code, report = verify(ncc, z3, root / "after.n")
        assert one(report, "assertion", "Failed")["location"]["line"] == 2
        assert one(report, "statement", "Unsupported")["location"]["line"] == 3
        assert conclusion(report) == "defective"

    print("PASS generation continues past unsupported constructs")


if __name__ == "__main__":
    main()
