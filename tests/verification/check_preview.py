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

        def check(hits, ok=True):
            result = session.check()
            assert "gate" not in result
            assert result["reused"] == hits, (result["reason"], result["reused"])
            assert result["state"] == ("complete" if ok else "blocked"), result["state"]
            cold = call("--verify")
            assert cold.returncode == int(not ok)
            full = portable(json.loads(cold.stdout), root, library(cc))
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
        assert check([])["cache"] == "recursive project"
        lib.write_text(source, encoding="utf8")
        session = Session(project, capacity=1)
        check([])
        assert session.cache is None
        session = Session(project, capacity=0)
        check([])
        assert session.cache is None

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
