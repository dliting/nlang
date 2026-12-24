"""Exercise transitive effects with resolved code, recursion and dispatch."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

LIB = """import io;
bool poll() { bool ready = io.hasInput(); return ready; }
bool relay() { return poll(); }
bool a(int n) { if (n == 0) return relay(); return b(n - 1); }
bool b(int n) { return a(n); }
int apply(func<int, int> f, int x) { return f(x); }
int dispatch(int x) { return apply((v) -> v, x); }
class Box {
    private int count;
    public void change() { this.count = 5; }
}
"""
ENTRY = """@ensures(result == x)
int pure(int x) { return x; }
bool top() { return relay(); }
"""


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        root = Path(tmp)
        lib, entry, proof = (root / name for name in ("lib.n", "entry.n", "proof.json"))
        entry.write_text(ENTRY)
        lib.write_text(LIB)

        def run(mode, ok=True):
            result = subprocess.run([sys.executable, "tools/verify_project.py", mode,
                                     "--root", root, "--entry", entry.name, "--ncc", compiler,
                                     "--z3", solver, "--summary", proof], capture_output=True, timeout=90)
            assert (result.returncode == 0) == ok, (result.stdout, result.stderr)
            if not ok:
                assert b"stale" in result.stderr
            return json.loads(proof.read_text(encoding="utf8"))

        def effects(record):
            return {e["name"]: e for e in record["evidence"]["summary"]["effects"]}

        record = run("record")
        before = effects(record)
        for name in ("poll", "relay", "top", "a", "b", "dispatch", "apply"):
            assert before[name]["maySuspend"] and before[name]["writes"] == ["*"], before[name]
        assert not before["pure"]["maySuspend"] and not before["pure"]["writes"]
        assert before["Box.change"]["writes"] == ["this.count"]
        run("check")
        before["top"]["maySuspend"] = False
        proof.write_text(json.dumps(record), encoding="utf8")
        run("check", False)
        run("record")
        lib.write_text(LIB.replace("(v) -> v", "(v) -> { poll(); return v; }"))
        run("check", False)
        assert effects(run("record"))["pure"] == before["pure"]
    print("Transitive effect checks passed")


if __name__ == "__main__":
    main()
