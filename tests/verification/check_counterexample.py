"""Verify that model witnesses stay blocked even after successful replay."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools/verify_counterexample.py"
BRANCH = """@requires(x > 0)
@ensures(result == x)
int wrong(int x) {
    if (x > 2) { return 0; }
    return x;
}
"""


def main():
    cc, vm, solver = (Path(arg).resolve() for arg in sys.argv[1:])
    with tempfile.TemporaryDirectory(dir=ROOT / "temp") as tmp:
        folder = Path(tmp)
        source = folder / "probe.n"

        def case(name, code, replay=True, ok=False):
            source.write_text(code, encoding="utf8")
            output = folder / (name + ".json")
            args = [sys.executable, TOOL, "--source", source, "--ncc", cc, "--z3", solver,
                    "--output", output]
            if replay:
                args.extend(["--replay", "--nvm", vm])
            result = subprocess.run(args, capture_output=True, timeout=125)
            #v0.16.32 sec2: ok cases exit 0; a refusal or defect can exit
            #1 (defective) or 2 (incomplete, e.g. the unresolved native
            #call in the unknown case) — all of them gate-blocked.
            assert (result.returncode == 0) == ok and output.exists(), (name, result.stderr[:500])
            report = json.loads(output.read_text(encoding="utf8"))
            assert report["full"]["gate"] == ("passed" if ok else "blocked")
            assert source.read_text(encoding="utf8") == code
            return report["findings"]

        model = case("model", BRANCH, False)[0]
        assert model["state"] == "model_only" and model["path"] == [{"line": 4, "truth": True}]
        witness = case("branch", BRANCH)[0]
        assert witness["state"] == "reproduced" and witness["actual"] == 0, witness
        assert int(witness["values"]["x"]) > 2
        witness = case("negative", BRANCH.replace("x > 0", "x == -3").replace("x > 2", "x < 0"))[0]
        assert witness["state"] == "reproduced" and witness["input"] == -3
        wrap = case("wrap", "@requires(x == 2147483647)\n@ensures(result == x + 1)\n"
                    "int plus(int x) { return x + 1; }\n")
        assert any(f["state"] == "reproduced" and f["actual"] == -2147483648 for f in wrap), wrap
        other = case("other", BRANCH + "int extra() { return 1; }\n")[0]
        assert other["state"] == "model_only" and other["reason"]
        missing = case("unknown", "native int f(int x);\n@ensures(result == x)\n"
                       "int g(int x) { return f(x); }\n")
        assert any(f["state"] == "unresolved" for f in missing)
        assert not case("good", BRANCH.replace("return 0;", "return x;"), ok=True)
        saved = (folder / "good.json").read_bytes()
        result = subprocess.run([sys.executable, TOOL, "--source", source, "--ncc", cc,
                                 "--z3", solver, "--output", folder / "good.json"], capture_output=True)
        assert result.returncode and (folder / "good.json").read_bytes() == saved
        sys.path.insert(0, str(TOOL.parent))
        from verify_counterexample import prepare
        model["path"][0]["truth"] = False
        try:
            prepare(BRANCH, model)
        except ValueError as error:
            assert "path" in str(error)
        else:
            raise AssertionError("accepted a different path")
        print("Counterexample evidence and replay passed")


if __name__ == "__main__":
    main()
