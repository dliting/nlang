"""NVM suspension boundaries: require proof of local snapshots, refute stale state."""
from report_support import report_checks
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


def check_loops(check):
    loop = """int i = 0;
            @invariant(0 <= i && i <= 1)
            while (i < 1) { i += 1; }"""
    program = SOURCE.replace("thread.yield();", loop)
    stale = program.replace("saved == 7", "value == 7")
    report = check(stale, "Failed")
    failed, = [c for c in report_checks(report) if c["status"] == "Failed"]
    assert failed["values"]["this.value"] == "7" and failed["values"]["this.value@loopHead"] != "7", failed
    event, = report["assumptions"]
    assert event["symbol"] == "nvm.loop.backedge" and event["line"] == 11, event
    assert event["invalidated"] == ["this.value"] and event["maySuspend"], event
    assert not check(stale, "Verified", False).get("assumptions")
    # The field set comes from the class, including fields first read in the body.
    unused = program.replace("private int value;", "private int value; private int other;")
    first_read = check(unused.replace("i += 1;", "int x = this.other; i += 1;"), "Verified")
    event, = first_read["assumptions"]
    assert event["invalidated"] == ["this.other", "this.value"], event
    check(program, "Verified")
    check(stale.replace("int i = 0;", "Sample alias = this; int i = 0;")
          .replace("@assert(value", "int observed = alias.value; @assert(observed"), "Failed")
    check(stale.replace("@assert(value == 7);",
                        "if (value == 7) { @assert(value == 7); }"), "Verified")
    observed = program.replace("public int read()", "public int peek() { return this.value; } public int read()")
    preserved = observed.replace("i <= 1", "i <= 1 && peek() == 7")
    for body in ("i += 1;", "i += 1; continue;",
                 "try { i += 1; continue; } finally { value = 7; }"):
        check(preserved.replace("i += 1;", body), "Failed", prop="loop_preservation")
    check(observed.replace(loop, "@invariant(true) @decreases(peek()) while (value > 0) { value -= 1; }"),
          "Failed", prop="measure_decrease")
    check(stale.replace(loop, "@invariant(true) while (true) { value = 7; break; }"), "Verified")
    check(SOURCE.replace("thread.yield();", 'try { throw Exception("x"); } catch (Exception e) { }'),
          "Unsupported")
    helper = SOURCE.replace("thread.yield();", "int ignored = helper();").replace(
        "import thread;", "@ensures(result == 1) int helper() { return 1; }")
    rejected = check(helper, "Unsupported")
    assert any("NVM call entry" in c["message"] for c in report_checks(rejected)), rejected
    scalar = """@ensures(result == 1)
int count() {
    int i = 0;
    @invariant(0 <= i && i <= 1)
    while (i < 1) { i += 1; }
    return i;
}
"""
    assert not check(scalar, "Verified", prop="normal_return").get("assumptions")
    check(scalar.replace("count()", "count(int[] a)"), "Verified", prop="normal_return")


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
                       for c in report_checks(report)), report
            return report

        check_loops(check)
        check(SOURCE, "Unsupported", False)
        report = check(SOURCE, "Verified")
        event, = report["assumptions"]
        assert event["symbol"] == "thread.yield" and event["caller"] == "Sample.Int32 read()", event
        assert event["invalidated"] == ["this.value"] and event["line"] == 9, event
        assert event["backend"] == "NVM" and event["model"] == "nvm-scheduler-v2"
        assert event["maySuspend"] and not event["assumesLockStability"]
        assert event["runtimeChecks"] == "preserved"
        stale = SOURCE.replace("saved == 7", "value == 7")
        failed = check(stale, "Failed")
        violation, = [c for c in report_checks(failed) if c["status"] == "Failed"]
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
            c["function"] == "Sample.Int32 read()" and c["status"] == "Unsupported"
            for c in report_checks(shadow)), shadow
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
    assert record["inputs"]["boundary_model"] == "nvm-scheduler-v2"
    old = dict(record, inputs=dict(record["inputs"], boundary_model="nvm-scheduler-v1"))
    proof.write_text(json.dumps(old))
    run("check", nvm, False)
    record["evidence"]["assumptions"].clear()
    proof.write_text(json.dumps(record))
    run("check", nvm, False)


if __name__ == "__main__":
    main()
