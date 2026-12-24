"""NVM suspension boundaries: require proof of local snapshots, refute stale state."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

SOURCE = """import thread;
@invariant(true)
class Sample {
    private int value;
    public Sample() { this.value = 7; }
    public int read() {
        if (this.value == 7) {
            int saved = this.value;
            thread.yield();
            @assert(saved == 7);
            return saved;
        }
        return 0;
    }
}
"""


def main():
    ncc, solver, nvm = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        source = Path(tmp) / "probe.n"

        def check(program, status, enabled=True, prop="assertion"):
            source.write_text(program, encoding="utf8")
            flags = ["--assume-nvm-boundaries"] if enabled else []
            run = subprocess.run([ncc, "--verify", "--format=json", "--z3", solver, *flags, source],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (status == "Verified"), report
            assert any(c["status"] == status and
                       (status == "Unsupported" or c["property"] == prop)
                       for c in report["checks"]), report
            return report

        check(SOURCE, "Unsupported", False)
        report = check(SOURCE, "Verified")
        event, = report["assumptions"]
        assert event["symbol"] == "thread.yield" and event["caller"] == "Sample.read", event
        assert event["invalidated"] == ["this.value"] and event["line"] == 9, event
        assert event["backend"] == "NVM" and event["model"] == "nvm-scheduler-v1"
        assert event["maySuspend"] and not event["assumesLockStability"]
        assert event["runtimeChecks"] == "preserved"
        stale = SOURCE.replace("saved == 7", "value == 7")
        failed = check(stale, "Failed")
        violation, = [c for c in failed["checks"] if c["status"] == "Failed"]
        assert violation["values"]["this.value"] == "7", violation
        assert violation["values"]["this.value@resume"] != "7", violation
        check(stale.replace("thread.yield();", "thread.yield(); this.value = 7;"), "Verified")
        check(stale.replace("thread.yield();", "thread.yield(); this.value = 7; thread.yield();"), "Failed")
        check(stale.replace("public int read()", "public int read(bool wait)")
              .replace("thread.yield();", "if (wait) { thread.yield(); return saved; }"), "Verified")
        check(SOURCE.replace("@invariant(true)", "@invariant(value == 7)"), "Failed", prop="class_invariant")
        check(SOURCE.replace("public int read()", "public int peek() { return this.value; }\n"
                             "    @ensures(result == old(peek())) public int read()")
              .replace("return 0;", "return this.value;"), "Verified", prop="normal_return")
        check(stale.replace("thread.yield();", "thread.sleep(1);"), "Failed")
        check(stale.replace("thread.yield();", ""), "Verified")
        check(stale.replace("@assert(value == 7);",
                            "if (this.value == 7) { @assert(value == 7); }"), "Verified")
        check(stale.replace("thread.yield();", "Sample alias = this; thread.yield();")
                   .replace("@assert(value", "int observed = alias.value; @assert(observed"), "Failed")
        shadow = check(SOURCE.replace("public int read()",
                                      "public void yield() { this.value = 9; } public int read()")
                       .replace("thread.yield();", "Sample thread = this; thread.yield();"), "Unsupported")
        assert not shadow.get("assumptions") and any(
            c["function"] == "Sample.read" and c["status"] == "Unsupported"
            for c in shadow["checks"]), shadow
        check(SOURCE.replace("import thread;", "import concurrent;")
              .replace("private int value;", "private int value; private Mutex guard;")
              .replace("thread.yield();", "guard.unlock();"), "Unsupported")
        check(SOURCE.replace("thread.yield();", "thread.sleep(-1);"), "Unsupported")
        check(SOURCE.replace("import thread;", "import io;")
                    .replace("thread.yield();", "io.readLine();"), "Unsupported")
        check(SOURCE.replace("import thread;", "native void yield();")
                    .replace("thread.yield();", "yield();"), "Unsupported")

        source.write_text(SOURCE, encoding="utf8")
        strict = subprocess.run([ncc, "--verify", "--strict", "--format=json",
                                 "--assume-nvm-boundaries", "--policy", "unused.xml", source],
                                capture_output=True, timeout=20)
        assert strict.returncode and "cannot override" in strict.stdout.decode(), strict
        check_project(source, ncc, solver, nvm)


def check_project(source, ncc, solver, nvm):
    proof = source.with_suffix(".json")
    args = ["--root", source.parent, "--entry", source.name, "--summary", proof,
            "--ncc", ncc, "--z3", solver, "--assume-nvm-boundaries"]

    def run(mode, backend, ok):
        r = subprocess.run([sys.executable, "tools/verify_project.py", mode, *args, "--nvm", backend],
                           capture_output=True, timeout=90)
        assert (r.returncode == 0) == ok, r
        if not ok:
            assert b"stale" in r.stderr, r

    run("record", nvm, True)
    run("check", nvm, True)
    run("check", ncc, False)
    record = json.loads(proof.read_text())
    record["evidence"]["assumptions"].clear()
    proof.write_text(json.dumps(record))
    run("check", nvm, False)


if __name__ == "__main__":
    main()
