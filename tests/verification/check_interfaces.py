"""Interface substitution checks using ncc and a real solver."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

SOURCE = """interface Identity {
    @requires(x >= 0)
    @ensures(result == x)
    int read(int x);
}
class Direct implements Identity {
    public override int read(int y) { return y; }
}
"""


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        def check(source, expected):
            path = Path(tmp) / "interfaces.n"
            path.write_text(source, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (expected == "Verified"), report
            assert any(c["status"] == expected for c in report_checks(report)), report

        check(SOURCE, "Verified")
        check(SOURCE.replace("return y;", "return 0;"), "Failed")
        full = SOURCE.replace("public override int", "@requires(y >= 0) @ensures(result == y) public override int")
        check(full, "Verified")
        check(full.replace("y >= 0", "y > 0"), "Failed")
        check(full.replace("result == y", "result >= 0"), "Failed")

        check(SOURCE.split("class Direct")[0], "MissingTarget")
        check(SOURCE + "class Other implements Identity { public override int read(int x) { return 0; } }",
              "Failed")
        other = "interface Second { @requires(x >= 0) @ensures(result == 0) int read(int x); }\n"
        multi = other + SOURCE.replace("implements Identity", "implements Identity, Second")
        check(multi, "Failed")
        check(multi.replace("result == 0", "result == x"), "Verified")

        observed = """interface Cursor {
    int remaining();
    @ensures(result == old(remaining()) && remaining() == old(remaining()))
    int inspect();
}
class Reader implements Cursor {
    public int amount = 0;
    public override int remaining() { return this.amount; }
    public override int inspect() { return this.amount; }
}
"""
        check(observed, "Verified")
        reset = observed.replace("remaining() == old(remaining())", "remaining() == 0").replace(
            "inspect() { return this.amount;", "inspect() { int was = this.amount; this.amount = 0; return was;")
        check(reset, "Verified")
        check(reset.replace("return was;", "return this.amount;"), "Failed")
        check(reset.replace("this.amount = 0;", "this.amount = 1;"), "Failed")
        check(observed.replace("inspect() { return this.amount;", "inspect() { return 0;"), "Failed")
        check(observed.replace("remaining() { return", "remaining() { this.amount = 0; return"),
              "Unsupported")


if __name__ == "__main__":
    main()
