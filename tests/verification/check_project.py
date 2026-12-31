"""Project proof invalidation on dependency edits and new dispatch targets."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        root = Path(tmp)
        entry, lib, extra = [root / n for n in ("entry.n", "lib.n", "extra.n")]
        entry.write_text("""interface Identity {
    @ensures(result == x)
    int read(int x);
}
@ensures(result == x)
int top(int x) { return helper(x); }
""")
        good = """@ensures(result == x)
int helper(int x) { return x; }
class Direct implements Identity { public override int read(int x) { return x; } }
"""
        lib.write_text(good)

        def run(mode, ok, reason=""):
            result = subprocess.run([sys.executable, "tools/verify_project.py", mode,
                                     "--root", root, "--entry", entry.name, "--ncc", compiler,
                                     "--z3", solver, "--summary", root / "proof.json"],
                                    capture_output=True, text=True, timeout=120)
            assert (result.returncode == 0) == ok, result
            assert reason in result.stderr + result.stdout, result

        run("record", True)
        run("check", True)
        proof = root / "proof.json"
        original = proof.read_text(encoding="utf8")
        for key, value in (("gate", "blocked"), ("functions", [])):
            altered = json.loads(original)
            altered["evidence"][key] = value
            proof.write_text(json.dumps(altered), encoding="utf8")
            run("check", False, "stale")
        proof.write_text(original, encoding="utf8")
        graph = json.loads((root / "proof.json").read_text())["evidence"]["summary"]
        assert any(x["class"] == "Direct" and x["interface"] == "Identity"
                   for x in graph["implementations"])
        assert any(x["name"] == "helper" and x["contracts"] for x in graph["declarations"])
        lib.write_text(good.replace("return x;", "return 0;", 1))
        run("check", False, "stale")
        run("record", False, "Failed")
        lib.write_text(good)
        extra.write_text("class Added implements Identity { public override int read(int x) { return 0; } }")
        run("check", False, "stale")
        run("record", False, "Failed")
        extra.write_text(extra.read_text().replace("return 0", "return x"))
        run("record", True)
        run("check", True)

        entry.write_text("import lib;\n@ensures(result == x)\nint top(int x){return lib.helper(x);}")
        extra.unlink()
        lib.write_text(good.split("class Direct")[0])
        run("record", True)
        proof = root / "proof.json"
        data = json.loads(proof.read_text())
        graph = data["evidence"]["summary"]
        assert any(edge["caller"] == "top" and edge["callee"] == "helper"
                   for edge in graph["calls"]), graph
        run("check", True)
        graph["calls"].clear()
        proof.write_text(json.dumps(data))
        run("check", False, "stale")

        # Pack artifacts are verification inputs: swapping the .ncu under
        # unchanged sources voids the record (0.16.31 design §3 T6). The
        # record carries the artifact fingerprints, so a byte flip is
        # caught before any verification runs.
        (root / "face.n").write_text(
            "@requires(x >= 0)\n@ensures(result <= x)\n"
            "public int shield(int x) { if (x > 100) return 100; return x; }\n",
            encoding="utf8")
        subprocess.run([compiler, "build", "face.n", "-o", "face.ncu"],
                       check=True, capture_output=True, timeout=60, cwd=root)
        (root / "face.n").unlink()
        entry.write_text("import face;\n"
                         "@requires(x >= 0)\n@ensures(result == 0)\n"
                         "int top(int x) { int r = face.shield(x);"
                         " if (r > x) return 1; return 0; }\n",
                         encoding="utf8")
        run("record", True)
        inputs = json.loads(proof.read_text())["inputs"]
        assert inputs.get("artifacts", {}).get("face.ncu"), inputs
        run("check", True)
        blob = bytearray((root / "face.ncu").read_bytes())
        original = bytes(blob)
        blob[len(blob) // 2] ^= 0xFF
        (root / "face.ncu").write_bytes(blob)
        run("check", False, "stale")
        (root / "face.ncu").write_bytes(original)
        run("check", True)


if __name__ == "__main__":
    main()
