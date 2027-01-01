"""Shared array contents and loop interference"""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def point_updates(check):
    source = """@ensures(result == 0)
int update(int[] a, int i, int j) {
    if (a != null && 0 <= i && i < a.length() && 0 <= j && j < a.length() && i != j) {
        int[] alias = a;
        int old = a[i];
        alias[j] = 7;
        int after = a[i];
        int written = a[j];
        @assert(after == old);
        @assert(written == 7);
    }
    return 0;
}
"""
    check(source, "Verified")
    check(source.replace(" && i != j", ""), "Failed")
    check(source.replace("i != j", "i == j").replace("after == old", "after == 7"), "Verified")
    check(source.replace("i != j", "i == j"), "Failed")
    check(source.replace("alias[j] = 7;", "a[j] = 8; alias[j] = 7;"), "Verified")
    check(source.replace("alias[j] = 7;", "if (i == 0) { alias[j] = 7; }")
          .replace("@assert(written == 7);", ""), "Verified")
    check(source.replace("alias[j] = 7;", "if (i == 0) { alias[i] = 7; }")
          .replace("@assert(written == 7);", ""), "Failed")
    check(source.replace("alias[j] = 7;", "alias[a.length()] = 7;"), "Failed")


def cases(check):
    source = """import thread;
@ensures(result == 0)
int probe(int[] a) {
    if (a != null && a.length() > 0) {
        int[] alias = a;
        alias[0] = 7;
        @assert(a[0] == 7);
        int saved = alias[0];
        thread.yield();
        @assert(saved == 7);
        int observed = a[0];
    }
    return 0;
}
"""
    events = check(source, "Verified")
    assert events[0]["invalidated"] == ["a[*]"], events
    #v0.16.34 sec1: a content claim across an interference point (a call,
    #a loop backedge, a store through a possibly-aliased parameter) reads
    #a generation with no evidence behind it. The honest answer is
    #Unknown — 无法判定 — not the false counterexample the old
    #unconstrained select manufactured. A store through the same root
    #(alias[0] = 8) chains evidence and still refutes genuinely.
    check(source.replace("saved == 7", "a[0] == 7"), "Unknown")
    check(source.replace("int observed = a[0];", "int size = alias.length(); @assert(size > 0);"), "Verified")
    check(source.replace("thread.yield();", "alias[0] = 8;").replace("saved == 7", "a[0] == 7"), "Failed")
    check(source.replace("alias[0] = 7;", "alias[1] = 7;"), "Failed")
    check(source.replace("a != null && ", ""), "Failed")
    check(source.replace("thread.yield();", "alias = a;"), "Unsupported")
    check(source.replace("int[] a", "int[] a, int[] b", 1).replace(
        "thread.yield();", "if (b != null && b.length() > 0) { b[0] = 3; @assert(a[0] == 7); }"), "Unknown")

    loop = """int i = 0;
        @invariant(0 <= i && i <= 1)
        while (i < 1) { alias[0] = 7; i += 1; }"""
    program = source.replace("thread.yield();", loop)
    assert check(program, "Verified")[0]["symbol"] == "nvm.loop.backedge"
    check(program.replace("saved == 7", "a[0] == 7"), "Unknown")
    check(program.replace("while (i", "@invariant(a[0] == 7) while (i"), "Unknown")
    check(program.replace("int observed = a[0];", "int size = alias.length(); @assert(size > 0);"), "Verified")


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

        point_updates(check)
        cases(check)
    print(__doc__, "passed")


if __name__ == "__main__":
    main()
