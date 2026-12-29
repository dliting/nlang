"""Reviewed, fixed verification inputs. External reports never supply programs."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STRICT = "@requires(x >= 0)\n@ensures(result == x)\nint identity(int x) { return x; }\n"
POLICY = ('<verification baseline="accepted.n"><target name="Int32 identity(Int32 x)">'
          '<example name="zero" inputs="0" expected="0"/></target></verification>')


def source(path):
    return (ROOT / path).read_text(encoding="utf8")


def samples():
    cases = {}

    def add(name, origin, program, obligation, *, mode="standard", extra=None, run=False, event=None):
        cases[name] = {"origin": origin, "files": {"entry.n": program, **(extra or {})},
                       "expected": {"mode": mode, "checks": obligations(name, *obligation), "event": event,
                                    "exit": 0 if run else None}}

    for expr, status in [("true", "Verified"), ("false", "Failed")]:
        add("assert-" + expr, "verification-only assertion",
            "int probe() { @assert(" + expr + "); return 0; }\nint main() { return probe(); }\n",
            ["probe", "assertion", status], run=True)

    origin = "examples/class_basic.n"
    original = source(origin)
    prefix = original[original.index("class Point {"):original.index("    public override string toString()")]
    if "return x + y;" not in prefix:
        raise ValueError("review the changed Point implementation")
    for bounded, status in [(True, "Verified"), (False, "Failed")]:
        guard = "if (0 <= x && x <= 100 && 0 <= y && y <= 100) " if bounded else ""
        body = "int sum = x + y; " + guard + "{ @assert(sum == x + y); } return sum;"
        program = "@invariant(true)\n" + prefix.replace("return x + y;", body) + "}\n"
        add("point-bounded" if bounded else "point-overflow", origin, program,
            ["Point.manhattan", "assertion", status])

    origin = "examples/array_initlist.n"
    init = next((line.strip() for line in source(origin).splitlines() if "int[] evens =" in line), None)
    if not init:
        raise ValueError("review the changed array example")
    for op, status in [("<", "Verified"), ("<=", "Failed")]:
        program = """@ensures(result == 0 || result == 1)
int probe(int[] a, int i) {
    if (a != null && i >= 0 && i OP a.length() && a[i] == 2) { return 1; }
    return 0;
}
int main() { INIT return probe(evens, 0) - 1; }
""".replace("OP", op).replace("INIT", init)
        add("array-safe" if op == "<" else "array-bounds", origin, program,
            ["probe", "array_bounds", status], run=True)

    if "native bool hasInput();" not in source("stdlib/io.n"):
        raise ValueError("review the changed io.hasInput declaration")
    add("untrusted-io", "stdlib/io.n", """import io;
@ensures(result == 0)
int probe() { bool ready = io.hasInput(); return 0; }
""", ["probe", "entry", "Unsupported"])

    for value, status in [("x", "Verified"), ("0", "Failed")]:
        add("project-" + value, "tests/verification/check_project.py",
            "@ensures(result == x)\nint top(int x) { return helper(x); }\n",
            ["helper", "normal_return", status],
            extra={"lib.n": "@ensures(result == x)\nint helper(int x) { return " + value + "; }\n"})

    add("yield", "tests/verification/check_boundaries.py", """import thread;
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
""", ["Sample.read", "assertion", "Verified"], mode="conditional",
        event=["thread.yield", ["this.value"]])
    add("strict", "tests/verification/check_cli.py", STRICT,
        ["identity", "normal_return", "Verified"], mode="strict",
        extra={"accepted.n": STRICT, "policy.xml": POLICY})
    return cases


def obligations(name, fn, prop, status):
    """Require the complete multiset, including calls proved on behalf of another target."""
    checks = []

    def expect(function, kind="entry", outcome="Feasible", target=None):
        signatures = {
            "probe": "Int32 probe(Int32[] a, Int32 i)" if name.startswith("array-") else "Int32 probe()",
            "Point.Point": "Point(Int32 x, Int32 y)", "Point.manhattan": "Point.Int32 manhattan()",
            "Sample.Sample": "Sample()", "Sample.read": "Sample.Int32 read()",
            "helper": "Int32 helper(Int32 x)", "top": "Int32 top(Int32 x)",
            "identity": "Int32 identity(Int32 x)",
        }
        checks.append([signatures[target or function], signatures[function], kind, outcome])

    if name == "untrusted-io":
        #The generator now keeps the entry feasible, reports the native call
        #as an unsupported expression and leaves the postcondition Unknown.
        expect("probe")
        expect("probe", "expression", "Unsupported")
        expect("probe", "normal_return", "Unknown")
        return sorted(checks)
    if prop != "entry":
        expect(fn)
    expect(fn, prop, status)
    if name.startswith("point-") or name == "yield":
        constructor = "Sample.Sample" if name == "yield" else "Point.Point"
        expect(constructor)
        expect(constructor, "class_invariant", "Verified")
        # Only the guarded and yield variants split the return paths.
        expect(fn, "class_invariant", "Verified")
        if name != "point-overflow":
            expect(fn, "class_invariant", "Verified")
        if name != "yield":
            expect(fn, "machine_range", "MayWrap")
    if name.startswith("array-"):
        for _ in range(2):
            expect(fn, "array_nonnull", "Verified")
            expect(fn, "normal_return", "Verified")
    if name.startswith("project-"):
        expect(fn, target="top")
        expect(fn, prop, status, "top")
        if status == "Failed":
            #The caller's own entry stays feasible; the previously swallowed
            #unsupported call and its tainted postcondition are reported.
            expect("top")
            expect("top", "expression", "Unsupported")
            expect("top", "normal_return", "Unknown")
        else:
            expect("top")
            expect("top", prop, "Verified")
    if name == "strict":
        for kind in ("baseline_entry", "candidate_entry"):
            expect(fn, kind)
        for kind in ("input_domain", "return_guarantee", "example:zero"):
            expect(fn, kind, "Verified")
    return sorted(checks)
