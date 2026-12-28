"""Exercise the conditional io.hasInput proof with real NVM deployment files."""
from report_support import report_checks
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from check_boundaries import SOURCE as SCHEDULER

CALL = "bool ready = io.hasInput();"
SOURCE = SCHEDULER.replace("import thread;", "import io;").replace("thread.yield();", CALL)


def main():
    ncc, solver, nvm, native, stdlib = [Path(arg).resolve() for arg in sys.argv[1:]]
    repo = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory(dir=repo / "temp") as tmp:
        base = Path(tmp)
        ref, root = base / "reference", base / "project"
        ref.mkdir()
        root.mkdir()
        source = root / "probe.n"
        library = base / native.name
        shutil.copyfile(native, library)
        for name, path in (("nvm", nvm), ("nlang_io", library),
                           ("io.n", stdlib / "io.n"), ("io.npkg", stdlib / "io.npkg")):
            shutil.copyfile(path, ref / name)
        flags = ["--assume-nvm-boundaries", "--nvm", nvm, "--io-native", library,
                 "--io-reference", ref]

        # The selected library and package are first on the VM search path.
        runtime_source, artifact = base / "host.n", base / "host.ncu"
        runtime_source.write_text(
            'import io; int main() { if (io.hasInput()) return 7; return 0; }', encoding="utf8")
        subprocess.run([ncc, "build", runtime_source, "-o", artifact], check=True, timeout=60)
        shutil.copyfile(stdlib / "io.npkg", base / "io.npkg")
        for data, expected in ((b"", 0), (b"input", 7)):
            run = subprocess.run([nvm, "-I", base, artifact], input=data, capture_output=True, timeout=15)
            assert run.returncode == expected, (run.returncode, run.stderr)

        def check(program, status, options=flags, compiler=ncc):
            source.write_text(program, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver,
                                  *options, source], capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (status == "Verified"), report
            assert any(c["status"] == status for c in report_checks(report)), report
            return report

        check(SOURCE, "Unsupported", [])
        check(SOURCE, "Unsupported", flags[:1])
        report = check(SOURCE, "Verified")
        event, = report["assumptions"]
        assert event["symbol"] == "io.hasInput" and event["model"] == "nvm-io-v1"
        assert event["invalidated"] == ["this.value"] and event["maySuspend"]
        assert event["registration"] == "regBlocking" and event["requiresTrustedHost"]
        assert event["result"] == "fresh-bool" and event["runtimeChecks"] == "preserved"
        check(SOURCE.replace(CALL, "io.hasInput();"), "Verified")
        for assertion in ("value == 7", "ready", "!ready"):
            check(SOURCE.replace("saved == 7", assertion), "Failed")
        twice = SOURCE.replace(CALL, CALL + " bool second = io.hasInput();")
        assert len(check(twice.replace("saved == 7", "ready == second"), "Failed")["assumptions"]) == 2
        for nested in ("if (io.hasInput()) { return 1; }",
                       "bool both = io.hasInput() && io.hasInput();"):
            check(SOURCE.replace(CALL, nested), "Unsupported")
        # Without any receiver fields the generic invocation path must still reject natives.
        plain = """import io;
@ensures(result == 0)
int query() { if (io.hasInput()) { return 0; } return 0; }
"""
        blocked = check(plain, "Unsupported")
        assert any("direct call to a local function" in c["message"] for c in report_checks(blocked)), blocked
        shadow = SOURCE.replace("import io;", "native bool hasInput();").replace("io.hasInput", "hasInput")
        check(shadow, "Unsupported")
        other = root / "io.n"
        other.write_text("native bool hasInput();", encoding="utf8")
        check(SOURCE, "Error", [*flags, "--dependency", other])
        other.unlink()
        check(SOURCE.replace(CALL, "bool ready; ready = io.hasInput();"), "Verified")
        alias = SOURCE.replace(CALL, "Sample other = this; " + CALL + " int observed = other.value;")
        check(alias.replace("saved == 7", "observed == 7"), "Failed")
        check(SOURCE.replace(CALL, "while (false) { io.hasInput(); }"), "Unsupported")
        check(SOURCE.replace(CALL, "try { io.hasInput(); } finally { value = 1; }"), "Unsupported")
        # Isolate the compiler's stdlib search without touching the installed tree.
        isolated = base / "isolated"
        local = isolated / "stdlib"
        local.mkdir(parents=True)
        shutil.copyfile(ncc, isolated / ncc.name)
        shutil.copymode(ncc, isolated / ncc.name)
        for name in ("io.n", "io.npkg"):
            shutil.copyfile(stdlib / name, local / name)
        (local / "io.ncu").touch()
        rejected = check(SOURCE, "Error", compiler=isolated / ncc.name)
        assert "io.ncu" in report_checks(rejected)[0]["message"]
        for bad in (flags[1:], flags[:-2], [*flags, "--strict"], [*flags, "--policy", "p.xml"]):
            check(SOURCE, "Error", bad)

        def project(mode, ok):
            run = subprocess.run([sys.executable, repo / "tools/verify_project.py", mode,
                                  "--root", root, "--entry", source.name, "--ncc", ncc,
                                  "--z3", solver, "--summary", base / "summary.json", *flags],
                                 capture_output=True, timeout=120)
            assert (run.returncode == 0) == ok, (run.stdout, run.stderr)
            if not ok:
                assert b"stale verification summary" in run.stderr, run.stderr

        project("record", True)
        project("check", True)
        summary = base / "summary.json"
        evidence = json.loads(summary.read_text(encoding="utf8"))
        assert evidence["inputs"]["schema"] == 8
        evidence["evidence"]["assumptions"][0]["requiresTrustedHost"] = False
        summary.write_text(json.dumps(evidence), encoding="utf8")
        project("check", False)
        project("record", True)
        for path in (library, ref / "nlang_io", ref / "io.n", ref / "io.npkg", ref / "nvm"):
            size = path.stat().st_size
            with path.open("ab") as stream:
                stream.write(b"changed")
            check(SOURCE, "Error")
            project("check", False)
            with path.open("rb+") as stream:
                stream.truncate(size)
        slot = ref / "nlang_io"
        with slot.open("ab") as approved, library.open("ab") as selected:
            approved.write(b"changed")
            selected.write(b"changed")
        project("check", False)
        slot.unlink()
        check(SOURCE, "Error")
        slot.hardlink_to(library)
        check(SOURCE, "Error")
    print("io.hasInput host and evidence checks passed")


if __name__ == "__main__":
    main()
