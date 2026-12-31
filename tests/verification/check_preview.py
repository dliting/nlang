"""Compare every interactive edit with a fresh verification process."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from check_impact import ENTRY, LIB, ROOT

sys.path.insert(0, str(ROOT / "tools"))
from verification_audit import portable, library


def main():
    cc, z3 = (Path(p).resolve() for p in sys.argv[1:])
    with tempfile.TemporaryDirectory(dir=ROOT / "temp") as tmp:
        root = Path(tmp)
        entry, lib = root / "entry.n", root / "lib.n"
        # The session's project must be fully provable: only stored
        # all-success evidence is reusable, so the fixture stops before
        # the recursive a/b pair (which the full LIB exercises in the
        # recursive-rejection check below).
        source = LIB.split("int a(")[0]
        entry.write_text(ENTRY, encoding="utf8")
        lib.write_text(source, encoding="utf8")
        args = ["--dependency", lib, entry]

        def call(*flags):
            return subprocess.run([cc, *flags, "--format=json", "--z3", z3, *args],
                                  capture_output=True, timeout=90)

        # Target spellings are qualified signatures, so int f(int x) is
        # "Int32 f(Int32 x)". The fixtures all use that one shape.
        def sig(name):
            return "Int32 %s(Int32 x)" % name

        TOP, HELPER, INDEPENDENT = sig("top"), sig("helper"), sig("independent")
        assert call("--verify", "--defer", TOP).returncode
        part = call("--verification-preview", "--defer", INDEPENDENT)
        assert not part.returncode, (part.stderr, part.stdout[:200])
        data = json.loads(part.stdout)
        assert "gate" not in data and data["deferred"] == [INDEPENDENT]
        assert {c["target"] for c in report_checks(data)} == {TOP, HELPER}
        assert call("--verification-preview", "--defer", "missing").returncode
        assert call("--verification-preview", "--strict", "--policy", "unused").returncode
        assert call("--verification-preview", "--assume-nvm-boundaries").returncode

        from verify_preview import Session
        from verify_impact import Project
        project = Project(root, entry, cc, z3)
        session = Session(project)
        all_names = [HELPER, INDEPENDENT, TOP]

        def check(hits, ok=True, exit_code=None):
            result = session.check()
            assert "gate" not in result
            assert result["reused"] == hits, (result["reason"], result["reused"])
            assert result["state"] == ("complete" if ok else "blocked"), result["state"]
            cold = call("--verify")
            #v0.16.32 sec2: the gate is the merge verdict, the exit the
            #conclusion — the recursive LIB below is gate-passed yet
            #exits 2 (its sweep functions stay 未能检查完).
            assert cold.returncode == (exit_code if exit_code is not None else int(not ok))
            full = portable(json.loads(cold.stdout), root, library(cc))
            assert full["gate"] == ("passed" if ok else "blocked")
            assert result["assumptions"] == full["assumptions"] == []
            assert set(result["fresh"]) == {c["target"] for c in report_checks(full)} - set(hits)

            def normalize(rows):
                return sorted(json.dumps({k: v for k, v in row.items() if k != "values"},
                                         sort_keys=True) for row in rows)
            assert normalize(report_checks(result)) == normalize(report_checks(full))
            return result

        check([])
        check(all_names)
        lib.write_text(source.replace("中文", "示例"), encoding="utf8")
        check([INDEPENDENT])
        check(all_names)
        lib.write_text(source.replace("return x;", "return 0;").replace("中文", "示例"), encoding="utf8")
        check([INDEPENDENT], False)
        lib.write_text(source, encoding="utf8")
        check([])
        session.cache["checks"].clear()
        assert "damaged" in check([])["reason"]
        entry.write_text(ENTRY.replace("return lib", "\nreturn lib"), encoding="utf8")
        assert "location" in check([])["reason"]
        # Interrupt after a real child finishes but before its result is published.
        class Interrupted(Project):
            def verify(self, *args):
                super().verify(*args)
                raise KeyboardInterrupt

        class ConcurrentEdit(Project):
            def verify(self, *args):
                result = super().verify(*args)
                lib.write_text(source + "\n", encoding="utf8")
                return result

        for kind, expected in ((Interrupted, KeyboardInterrupt), (ConcurrentEdit, ValueError)):
            session.project = kind(root, entry, cc, z3)
            try:
                session.check()
            except expected as exc:
                if expected is ValueError:
                    assert "inputs changed" in str(exc)
            else:
                raise AssertionError("unexpected publication")
            assert session.cache is None
            session.project = project
            lib.write_text(source, encoding="utf8")
            check([])

        session.clear()
        check([])
        lib.write_text(LIB, encoding="utf8")
        assert check([], exit_code=2)["cache"] == "recursive project"
        lib.write_text(source, encoding="utf8")
        session = Session(project, capacity=1)
        check([])
        assert session.cache is None
        session = Session(project, capacity=0)
        check([])
        assert session.cache is None

        # v0.16.22: reuse follows edits. Only the reused candidates' own
        # positions matter; edits elsewhere no longer void the session.
        # The targets live in entry.n (top line 3, independent line 5);
        # helper lives in lib.n and any helper edit invalidates top.
        session = Session(project)
        lib.write_text(source, encoding="utf8")
        entry.write_text(ENTRY, encoding="utf8")
        check([])
        # An edit inside helper: helper is fresh and its caller top is
        # invalidated by the dependency graph; independent keeps reusing.
        lib.write_text(source.replace("return x;", "int extra = 1;\n int more = 2;\n return x;"),
                       encoding="utf8")
        shifted = check([INDEPENDENT])
        assert shifted["fresh"] == [HELPER, TOP]
        lib.write_text(source, encoding="utf8")
        # Restoring the library makes helper's body differ from the cached
        # (edited) body, so helper re-verifies and top with it; independent
        # keeps its reusable identity.
        check([INDEPENDENT])
        # Lines added between the import and the targets: the project
        # context net (the hash over the text between functions) sees the
        # insertion the dependency graph cannot, and voids the session —
        # cached rows never ride over a graph-invisible edit.
        entry.write_text(ENTRY.replace("import lib;\n",
                                        "import lib;\nint pad1() { return 1; }\nint pad2() { return 2; }\n"),
                         encoding="utf8")
        padded = check([])
        assert "context" in padded["reason"]
        entry.write_text(ENTRY, encoding="utf8")
        # An edited candidate cannot ride anything: the edit invalidates it.
        entry.write_text("\n\n" + ENTRY.replace("return x;", "return x + 1;"), encoding="utf8")
        edited = check([], False)
        entry.write_text(ENTRY, encoding="utf8")
        check([])

        cli = [sys.executable, ROOT / "tools/verify_preview.py", "--ncc", cc, "--z3", z3,
               "--root", root, "--entry", entry.name]
        for commands in ("check\ncheck\nclear\ncheck\nquit\n", "check\nquit\n"):
            proc = subprocess.run(cli, input=commands.encode(), capture_output=True, timeout=100, check=True)
            rows = [json.loads(line) for line in proc.stdout.splitlines()]
            assert rows[0]["reused"] == []
            if "clear" in commands:
                assert rows[1]["reused"] == all_names and rows[-1]["reused"] == []
        print("Preview and cold verification agree")


if __name__ == "__main__":
    main()
