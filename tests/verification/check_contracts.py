"""Compile contract examples and check their absence from executable code."""
from pathlib import Path
import re
import sys
import tempfile

from check_runtime import ROOT, run

VALID = """@requires(x >= 0)
@requires(x < 10)
@ensures(result == x + 1)
int next(int x) {
    int y = x + 1;
    if (x > 0) { @assert(y > x); }
    @assert(false);
    return y;
    @assert(y == x + 1);
}
int main() { return next(2); }
"""
INVALID = [
    "@requires(z > 0) int f(int x){return x;}",
    "@requires(result > 0) int f(int x){return x;}",
    "@ensures(result > 0) int f(int result){return result;}",
    "@ensures(result) void f(){}",
    "@ensures(result) int f(){return 1;}",
    "@requires(x) int f(int x){return x;}",
    "@requires(x + true == 1) int f(int x){return x;}",
    "int g = 0; @requires(g == 0) int f(){return 0;}",
    "int f(){@assert(y > 0); int y = 1; return y;}",
    "int f(){{int y = 1;} @assert(y > 0); return 1;}",
    "int f(){if (true) @assert(true); return 0;}",
    "int f(){while (false) @assert(true); return 0;}",
    "int f(){@assert(true) return 1;}",
    "int f(){@assume(true); return 1;}",
    "@ensures(y == 0) int f(){int y = 0; return y;}",
    "int f(int x){@assert(x = 1); return x;}",
    "int f(int x){@assert((x as byte) == 1); return x;}",
    "@requires(true); int f(){return 0;}",
    "@requires(1.5 < 2.0) int f(){return 0;}",
    "class C { @requires(true) int field; }",
    "@requires(x > 0) int f(int[] x){return 1;}",
    "int f(int x){@assert(result == x); return x;}",
    "@unknown(true) int f(){return 0;}",
]


def main():
    ncc, nvm, disasm = map(Path, sys.argv[1:])
    (ROOT / "temp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "temp") as folder:
        source = Path(folder) / "contracts.n"
        artifact = source.with_suffix(".ncu")

        def build(code, status=0, *flags):
            source.write_text(code, encoding="utf-8")
            try:
                run(ncc, "build", source, "-o", artifact, *flags, status=status)
            except SystemExit as error:
                raise SystemExit(f"{code}\n{error}") from error

        plain = "\n".join(line.split("@")[0] + ("}" if "}" in line else "")
                          if "@" in line else line for line in VALID.split("\n"))
        for flags in [(), ("--no-debug-info",)]:
            build(VALID, 0, *flags)
            run(nvm, artifact, status=3)
            annotated = run(disasm, artifact)
            build(plain, 0, *flags)
            if annotated != run(disasm, artifact):
                raise SystemExit(f"contract affected disassembly: {flags}")
        build(re.sub(r"\bx\b", "input", VALID))
        run(nvm, artifact, status=3)
        build("int main(){assert(false); return 0;}")
        run(nvm, artifact, status=101, diagnostics=("AssertionException",))
        build("@requires(result > 0) int f(int result){"
              "{@assert(result > 0);} return result;} int main(){return f(1);}")
        run(nvm, artifact, status=1)
        #v0.16.34 sec2: multiplication, division and modulo compute in
        #clauses — a scaled precondition compiles, verifies and holds.
        build("@requires(x * 2 > 0) int f(int x){return x;} "
              "int main(){return f(3) - 3;}")
        run(nvm, artifact)
        #v0.16.34 sec2: calls in clauses are legal, including the
        #enclosing function's own name — clauses are static artifacts
        #(identical disassembly), so the self-reference never executes.
        build("@requires(f(1) > 0) int f(int x){return x;} "
              "int main(){return f(5) - 5;}")
        run(nvm, artifact)
        #v0.16.34 sec1: references compare as whole values, and the null
        #literal is one — the degenerate equality compiles and holds.
        build("@requires(null == null) int f(){return 0;} "
              "int main(){return f();}")
        run(nvm, artifact)
        build("class C { @requires(x >= 0) @ensures(result == x) "
              "public int identity(int x){@assert(x == x); return x;} } "
              "int main(){int result = 0; @assert(result == 0); return result;}")
        run(nvm, artifact)
        for code in INVALID:
            build(code + "\nint main(){return 0;}", 1)
    print(f"PASS: contracts, rename, disassembly and {len(INVALID)} rejections")


if __name__ == "__main__":
    main()
