"""Check constructor, invariant restoration and cursor promises through ncc."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

SOURCE = """interface Cursor {
    @ensures(result >= 0)
    int remaining();
    @requires(n >= 0)
    @ensures(result == (n <= old(remaining())))
    @ensures(!result || remaining() == old(remaining()) - n)
    @ensures(result || remaining() == old(remaining()))
    bool skip(int n);
}
@invariant(0 <= pos && pos <= size)
class Buffer implements Cursor {
    private int size;
    private int pos;
    private int marker;
    @requires(capacity >= 0)
    @ensures(remaining() == capacity)
    public Buffer(int capacity) { this.size = capacity; this.pos = 0; }
    public override int remaining() { return this.size - this.pos; }
    public override bool skip(int n) {
        if (n > this.size - this.pos) { return false; }
        @assert(pos + n <= size);
        this.pos = this.pos + n;
        return true;
    }
}
"""


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        def check(source, failed=None, strict=False):
            path = Path(tmp) / "cursor.n"
            path.write_text(source, encoding="utf8")
            flags = []
            if strict:
                policy = Path(tmp) / "policy.xml"
                (Path(tmp) / "accepted.n").write_text(SOURCE, encoding="utf8")
                policy.write_text('<verification baseline="accepted.n"><target name="Buffer.Bool skip(Int32 n)"/></verification>')
                flags = ["--strict", "--policy", policy]
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, *flags, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (failed is None), report
            if failed:
                assert any(c["property"] == failed and c["status"] == "Failed"
                           for c in report_checks(report)), report
            return {c["property"] for c in report_checks(report) if c["status"] == "Verified"}

        assert {"class_invariant", "assertion", "normal_return"} <= check(SOURCE)
        check(SOURCE.replace("pos = 0", "pos = 1"), "class_invariant")
        check(SOURCE, strict=True)
        check(SOURCE.replace("return true;", "this.marker = 1; return true;"), "write_scope", True)
        check(SOURCE.replace("return true;", "Buffer other = this; other.marker = 1; return true;"),
              "write_scope", True)
        check(SOURCE.replace("this.pos = this.pos + n;", "Buffer other = this; other.pos = this.pos + n;"))
        check(SOURCE.replace("n > this.size", "n >= this.size"), "normal_return")
        check(SOURCE.replace("return false;", "this.pos = this.size; return false;"), "normal_return")

        inherited = """@invariant(value >= 0)
class Base {
    public int value;
    public Base() { this.value = 0; }
    public int reset() { this.value = 0; return 0; }
}
class Derived : Base {
    public Derived() { this.value = 1; }
    public int update() { this.value = 2; return 0; }
}
"""
        check(inherited)
        check(inherited.replace("value = 2", "value = -1"), "class_invariant")
        check(inherited.replace("class Derived", "@invariant(value > 0) class Derived"), "class_invariant")


if __name__ == "__main__":
    main()
