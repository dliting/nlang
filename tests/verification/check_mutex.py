"""Single Mutex protocol"""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def cases(check):
    body = "guard.lock(); value = 7; thread.yield(); @assert(value == 7); guard.unlock();"
    src = """import concurrent;
import thread;
@invariant(true)
class Sample {
    private Mutex guard;
    private int value;
    public Sample() { guard = Mutex(); value = 7; }
    public int read() { BODY return 1; }
}
""".replace("BODY", body)
    # Even the reader alone must not advertise stability with a hidden, unlocked writer.
    bad = src.replace("public int read", "private void bad() { value = 1; } public int read")
    assert not any(e.get("heldMutex") for e in check(bad, "Unsupported"))
    multi = src.replace("private int value;", "private int value; private int count;").replace(
        "public int read", "private void bump() { guard.lock(); count += 1; guard.unlock(); } public int read")
    records = next(e for e in check(multi, "Verified") if e["symbol"] == "thread.yield")
    fields = {item["name"]: item for item in records["protectedFields"]}
    assert set(fields) == {"this.value", "this.count"}
    assert len(fields["this.value"]["constructors"]) == 1
    assert not fields["this.count"]["constructors"]
    assert len(fields["this.count"]["writers"]) == 1 and "bump(" in fields["this.count"]["writers"][0]
    assert len(fields["this.value"]["writers"]) == 1 and "read(" in fields["this.value"]["writers"][0]
    escaped = multi.replace("count += 1; guard.unlock();", "guard.unlock(); count += 1;")
    assert not any(e.get("heldMutex") for e in check(escaped, "Unsupported"))
    events = check(src, "Verified")
    assert [e["symbol"] for e in events] == ["concurrent.Mutex.lock", "thread.yield",
                                             "concurrent.Mutex.unlock"], events
    assert events[0]["invalidated"] == ["this.value"] and not events[0]["assumesLockStability"]
    check(src.replace(body, "if (value == 7) { guard.lock(); @assert(value == 7); guard.unlock(); }"),
          "Failed")
    assert events[1]["heldMutex"] == "this.guard" and not events[1]["invalidated"]
    assert events[2]["invalidated"] == ["this.value"]
    check(src, "Unsupported", False)
    guarded = src.replace(body, body.replace("guard.lock();", "guard.lock(); try {")
                         .replace("guard.unlock();", "} finally { guard.unlock(); }"))
    check(guarded, "Verified")
    check(guarded.replace("thread.yield();", "return 1;"), "Verified")
    cleanup = 'try { try { throw Exception("bad"); } finally { guard.unlock(); } } catch (Exception e) { }'
    check(src.replace(body, "guard.lock(); " + cleanup), "Verified")
    check(src.replace(body, "guard.lock(); " + cleanup.replace("guard.unlock();", "")), "Unsupported")
    wrong = src.replace("private int value;", "private int value; private Mutex other;").replace(
        "guard = Mutex();", "guard = Mutex(); other = Mutex();").replace("guard.unlock();", "other.unlock();")
    check(wrong, "Unsupported")
    check(src.replace("guard.lock();", "guard.lock(); guard.lock();"), "Unsupported")
    check(src.replace("guard.unlock();", ""), "Unsupported")
    check(src.replace("guard.lock(); value = 7;", "value = 7; guard.lock();"), "Unsupported")
    check(src.replace("private int value;", "public int value;"), "Unsupported")
    check(src.replace("thread.yield();", "guard.unlock(); guard.lock();"), "Failed")
    check(src.replace("thread.yield();", "guard = Mutex();"), "Unsupported")
    check(src.replace("thread.yield();", "@invariant(true) while (false) { }"), "Unsupported")
    check(src.replace("public int read", "public void bad() { value = 1; } public int read"), "Unsupported")


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        path = Path(tmp) / "probe.n"

        def check(source, expected, enabled=True):
            path.write_text(source, encoding="utf8")
            options = ["--assume-nvm-boundaries"] if enabled else []
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver,
                                  *options, path], capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            reasons = [(c["status"], c["message"]) for c in report_checks(report)
                       if c["status"] not in ("Verified", "Feasible", "Unreachable", "MayWrap")]
            assert (run.returncode == 0) == (expected == "Verified"), (reasons, run.stderr, source)
            assert any(c["status"] == expected for c in report_checks(report)), (reasons, source)
            return report.get("assumptions", [])

        cases(check)
    print(__doc__, "passed")


if __name__ == "__main__":
    main()
