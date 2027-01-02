"""Loop induction and optional progress checks through the actual CLI."""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

SOURCE = """@requires(n >= 0)
@ensures(result == n)
int countTo(int n) {
    int i = 0;
    @invariant(0 <= i && i <= n)
    @decreases(n - i)
    while (i < n) { i += 1; }
    return i;
}
"""


def main():
    compiler, solver = [Path(x).resolve() for x in sys.argv[1:]]
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2] / "temp") as tmp:
        def check(source, failed=None):
            path = Path(tmp) / "loop.n"
            path.write_text(source, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert (run.returncode == 0) == (failed is None), report
            checks = report_checks(report)
            if failed:
                assert any(c["property"] == failed and c["status"] == "Failed" for c in checks), report
            return {c["property"] for c in checks if c["status"] == "Verified"}

        def check_unknown(source):
            path = Path(tmp) / "loop.n"
            path.write_text(source, encoding="utf8")
            run = subprocess.run([compiler, "--verify", "--format=json", "--z3", solver, path],
                                 capture_output=True, timeout=90)
            report = json.loads(run.stdout)
            assert run.returncode != 0, report
            checks = report_checks(report)
            assert any(c["status"] == "Unknown" for c in checks), report

        assert {"loop_entry", "loop_preservation", "measure_nonnegative", "measure_decrease",
                "normal_return"} <= check(SOURCE)
        check(SOURCE.replace("i = 0", "i = 1"), "loop_entry")
        check(SOURCE.replace("i += 1;", "i += 2;"), "loop_preservation")
        check(SOURCE.replace("n - i", "i - n"), "measure_nonnegative")
        check(SOURCE.replace("i += 1;", "break;"), "normal_return")
        assert "loop_preservation" in check(SOURCE.replace("i += 1;", "continue;"), "measure_decrease")
        check(SOURCE.replace("i += 1;", "i += 1; continue;"))
        check(SOURCE.replace("@decreases(n - i)", ""))
        check(SOURCE.replace("i += 1;", "if (i == 1) { continue; } i += 1;"),
              "measure_decrease")
        check(SOURCE.replace("i += 1;", "if (i == 1) { break; } i += 1;"),
              "normal_return")
        check(SOURCE.replace("0 <= i && i <= n", "0 <= i) @invariant(i <= n"))
        check(SOURCE.replace("i += 1;", "i += 1; if (i == n) { break; }"))

        # v0.16.34 sec3: statement and loop shapes beyond while.
        # A for loop carries the same annotation face as while (the
        # counter lives at function scope — a for-scoped init head is not
        # visible to a preceding annotation, by resolver scoping).
        # RED: "unsupported statement in verification".
        FOR = """@requires(n >= 0 && n <= 100)
@ensures(result == n * (n + 1) / 2)
int sumTo(int n) {
    int s = 0;
    int i = 0;
    @invariant(0 <= i && i <= n)
    @invariant(s == i * (i + 1) / 2)
    @decreases(n - i)
    for (i = 0; i < n; i += 1) {
        s += i + 1;
    }
    return s;
}
"""
        assert {"loop_entry", "loop_preservation", "measure_nonnegative",
                "measure_decrease", "normal_return"} <= check(FOR)
        check(FOR.replace("i = 0; i < n", "i = 1; i < n"), "loop_entry")
        check(FOR.replace("s += i + 1;", "s += i + 2;"), "loop_preservation")
        # An integer switch reasons per branch; a wrong branch body is
        # refuted. RED: "unsupported statement in verification".
        SWITCH = """@requires(x >= 1 && x <= 3)
@ensures(result == x * 10)
int pick(int x) {
    int r = 0;
    switch (x) {
        case 1: { r = 10; }
        case 2: { r = 20; }
        case 3: { r = 30; }
        default: { r = 0; }
    }
    return r;
}
"""
        assert "normal_return" in check(SWITCH)
        check(SWITCH.replace("case 2: { r = 20; }", "case 2: { r = 25; }"),
              "normal_return")
        # An enum-discriminated switch is outside the modeled face — the
        # obligations it feeds answer Unknown, never a silent pass.
        # RED: same unsupported-statement reject (stays true after sec3).
        ENUM_SWITCH = SWITCH.replace(
            "@requires(x >= 1 && x <= 3)", "enum Mark { A, B, C }").replace(
            "int pick(int x) {", "int pick(Mark m) {").replace(
            "switch (x)", "switch (m)").replace(
            "case 1:", "case Mark.A:").replace(
            "case 2:", "case Mark.B:").replace(
            "case 3:", "case Mark.C:").replace(
            "@ensures(result == x * 10)", "@ensures(result == 0)")
        check_unknown(ENUM_SWITCH)
        # Two nested annotated loops compose: the inner pair counter
        # folds into the outer's row invariant.
        # RED: "expected a non-nested annotated while loop".
        NESTED = """@requires(n >= 0 && n <= 20)
@ensures(result == n * n)
int grid(int n) {
    int c = 0;
    int i = 0;
    @invariant(0 <= i && i <= n)
    @invariant(c == i * n)
    @decreases(n - i)
    while (i < n) {
        int j = 0;
        @invariant(0 <= j && j <= n)
        @invariant(c == i * n + j)
        @decreases(n - j)
        while (j < n) {
            c += 1;
            j += 1;
        }
        i += 1;
    }
    return c;
}
"""
        assert "normal_return" in check(NESTED)
        check(NESTED.replace("c += 1;", "c += 2;"), "loop_preservation")
        # A contracted local callee composes inside a loop body: the
        # callee's ensures binds the successor state of s.
        # RED: unchecked — may already hold; the case pins the acceptance.
        CALLED = """@requires(v >= 0 && v < 1000000)
@ensures(result == v + 1)
int inc(int v) {
    return v + 1;
}
@requires(n >= 0 && n <= 50)
@ensures(result == n)
int countCalls(int n) {
    int s = 0;
    int i = 0;
    @invariant(0 <= i && i <= n)
    @invariant(s == i)
    @decreases(n - i)
    while (i < n) {
        s = inc(s);
        i += 1;
    }
    return s;
}
"""
        assert "normal_return" in check(CALLED)
        # foreach expands by its enumeration shape — index from zero, one
        # element per step, so the bracket literal folds exactly.
        # RED: "unsupported statement in verification".
        FOREACH = """@ensures(result == 7)
int total() {
    int[] a = [1, 2, 4];
    int s = 0;
    foreach (int x in a) {
        s += x;
    }
    return s;
}
"""
        assert "normal_return" in check(FOREACH)
        check(FOREACH.replace("result == 7", "result == 8"), "normal_return")


if __name__ == "__main__":
    main()
