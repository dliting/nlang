"""Shadow invalidation must agree with real ncc results after project edits."""
from report_support import report_checks
from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools/verify_impact.py"
sys.path.insert(0, str(TOOL.parent))
from verification_graph import digest, predict

ENTRY = """import lib;
@ensures(result == x)
int top(int x) { return lib.helper(x); }
@ensures(result == x)
int independent(int x) { return x; }
"""
LIB = """@ensures(result == x)
int helper(int x) { /* } 中文 */ return x; }
int a(int x) { if (x == 0) return 0; return b(x-1); }
int b(int x) { return a(x); }
int apply(func<int, int> f, int x) { return f(x); }
"""


def main():
    ncc, solver = [Path(arg).resolve() for arg in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=ROOT / "temp") as tmp:
        root = Path(tmp)
        entry, lib = root / "entry.n", root / "lib.n"
        entry.write_text(ENTRY, encoding="utf8")
        lib.write_text(LIB, encoding="utf8")
        index = subprocess.run([ncc, "--verification-index", "--dependency", lib, entry],
                               timeout=60, capture_output=True)
        assert index.returncode == 0, (index.stderr, index.stdout[:300])
        assert "gate" not in json.loads(index.stdout)

        def run(name, old=None, ok=True, mismatch=False):
            path = root / (name + ".json")
            command = [sys.executable, TOOL, "--ncc", ncc, "--z3", solver, "--root", root,
                       "--entry", entry.name, "--output", path]
            if old:
                command += ["--against", root / (old + ".json")]
            proc = subprocess.run(command, timeout=150, capture_output=True)
            assert proc.returncode == (0 if ok and not mismatch else 1), (name, proc.stderr, proc.stdout[:300])
            report = json.loads(path.read_text(encoding="utf8"))
            assert report["full"]["gate"] == ("passed" if ok else "blocked")
            assert report_checks(report["full"]) and bool(report["disagreements"]) == mismatch, name
            return report

        base = run("base")
        assert not base["prediction"]["candidates"]
        same = run("same", "base")
        assert set(same["prediction"]["candidates"]) == {"Int32 helper(Int32 x)", "Int32 top(Int32 x)",
                                                                   "Int32 independent(Int32 x)"}, same["prediction"]
        assert any(len(group) == 2 for group in same["groups"])
        keys = {n["name"]: k for k, n in base["nodes"].items()}
        apply = next(k for name, k in keys.items() if "apply(" in name)
        assert same["prediction"]["invalidated"][apply] == "opaque"
        for field in ("solver", "compiler", "platform", "stdlib", "budget"):
            altered = deepcopy(base)
            altered["inputs"][field] = None
            try:
                predict(altered, same)
            except ValueError as exc:
                assert "environment" in str(exc)
            else:
                raise AssertionError(field)

        # Even internally consistent, edited disk evidence cannot replace fresh checks.
        forged = deepcopy(base)
        row = next(c for c in report_checks(forged["full"]) if c["target"] == "Int32 top(Int32 x)" and c["function"] == "Int32 top(Int32 x)"
                   and c["property"] == "normal_return")
        row["location"]["column"] += 1
        del forged["checksum"]
        forged["checksum"] = digest(forged)
        (root / "forged.json").write_text(json.dumps(forged), encoding="utf8")
        assert run("mismatch", "forged", mismatch=True)["disagreements"] == ["Int32 top(Int32 x)"]
        entry.write_text(ENTRY.replace("return lib.helper(x);", "\n return x;"), encoding="utf8")
        redirected = run("redirect", "base")
        assert set(redirected["prediction"]["candidates"]) == {"Int32 independent(Int32 x)", "Int32 helper(Int32 x)"}
        top_key = next(k for name, k in keys.items() if name.endswith("Int32 top(Int32 x)"))
        assert not redirected["nodes"][top_key]["calls"]
        entry.write_text(ENTRY, encoding="utf8")
        lib.write_text(LIB.replace("return x;", "return 0;"), encoding="utf8")
        bad = run("bad", "base", False)
        assert base["full"]["summary"] == bad["full"]["summary"]
        assert bad["prediction"]["candidates"] == ["Int32 independent(Int32 x)"], bad["prediction"]
        assert any(c["status"] == "Failed" for c in report_checks(bad["full"]))
        lib.write_text(LIB.replace("return x;", "\n return x + 0;"), encoding="utf8")
        edited = run("edit", "base")
        assert edited["prediction"]["candidates"] == ["Int32 independent(Int32 x)"]
        lib.write_text(LIB.replace("return a(x);", "return x;"), encoding="utf8")
        split = run("split", "base")
        invalidated = split["prediction"]["invalidated"]
        b_key = next(k for name, k in keys.items() if " b(" in name)
        a_key = next(k for name, k in keys.items() if " a(" in name)
        assert invalidated[b_key] == "body" and invalidated[a_key] == "calls " + b_key
        assert not any(len(group) > 1 for group in split["groups"])
        lib.write_text(LIB.replace("result == x", "result == x + 0"), encoding="utf8")
        assert not run("contract", "base")["prediction"]["candidates"]
        lib.write_text(LIB, encoding="utf8")
        (root / "broken.json").write_text('{"version":1}', encoding="utf8")
        assert not run("fallback", "broken")["prediction"]["candidates"]
        original = (root / "base.json").read_bytes()
        duplicate = subprocess.run([sys.executable, TOOL, "--ncc", ncc, "--z3", solver,
                                    "--root", root, "--entry", entry.name, "--output", root / "base.json"],
                                   timeout=10, capture_output=True)
        assert duplicate.returncode == 1 and (root / "base.json").read_bytes() == original

        entry.write_text("int f(int x){return x;} bool f(bool x){return x;} int take(int x){return f(x);}")
        result = subprocess.run([ncc, "--verification-index", entry], timeout=60, capture_output=True, check=True)
        functions = json.loads(result.stdout)["functions"]
        take = next(f for f in functions if f["name"] == "Int32 take(Int32 x)")
        assert len(take["calls"]) == 1 and functions[take["calls"][0]]["signature"] == "Int32 f(Int32 x)"
        print("Impact checks passed")


if __name__ == "__main__":
    main()
