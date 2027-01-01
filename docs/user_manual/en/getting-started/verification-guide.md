# Verification Guide

`ncc --verify` checks the promises in your code before the program runs: function pre- and postconditions, loop invariants, the bounds of array reads, and where exceptions go. The checks are driven by the Z3 solver and analyze source only; they never execute your program. By default every top-level function with a body in the analyzed sources is checked, with or without contracts; class methods are handled separately by the interface and class checks and do not join the default sweep yet. Multi-file projects can be verified as a whole in nide via the project manifest; the command forms and all fields of the JSON report are documented in [ncc](../cli-tools/ncc.md).

## Your first contract

A contract sits before the function signature. `@requires` states what the caller must establish; it is checked at every call site. `@ensures` states what holds when the function returns, with `result` referring to the return value. A plain build only checks names and types — contracts are neither validated nor turned into code, and no Z3 is needed.

```nlang
@requires(x >= 0 && x <= 1000)
@ensures(result == x + x)
int twice(int x) {
    return x * 2;
}

int main() {
    return twice(21);
}
```

Running verification on this source gives `passed` for both `twice` and `main`. Change `@ensures` to `result == x * 3` and run again: the report produces an input that breaks the promise. That is counterexample-driven checking — the tool searches for a call that falsifies a clause, and only concedes the clause when none exists.

State the constraints that are actually true. The example narrows the input domain to a thousand; calling `twice(5000)` reports a precondition failure at the call site instead of a wrong result found inside the body.

## Loop invariants

A `while` loop is described with `@invariant`, written before the loop statement: a condition that holds on every iteration. The verifier checks it before the first test and checks that it is preserved on every path back to the loop head (including `continue`). `@decreases` supplies a termination measure that must be non-negative when the body is entered and strictly smaller each iteration. Like contracts, neither annotation generates runtime code.

```nlang
@requires(n >= 0)
@ensures(result == n)
int countTo(int n) {
    int i = 0;
    @invariant(0 <= i && i <= n)
    @decreases(n - i)
    while (i < n) { i += 1; }
    return i;
}

int main() {
    return countTo(7);
}
```

Without `@decreases`, termination is not checked. Nested loops, `for` loops and calls inside loop bodies reason from invariants the same way; missing invariants report their obligations as undecided ("incomplete").

## Reading a diagnostic

This code has no contracts at all. The default sweep still checks it and finds a real defect at the division:

```nlang
int broken(int x) {
    return 10 / x;
}

int main() {
    return broken(2);
}
```

The key lines of the JSON report:

```json
{
  "function": "Int32 broken(Int32 x)",
  "conclusion": "defective",
  "checks": [
    {
      "property": "nonzero_divisor",
      "status": "Failed",
      "category": "nonzero_divisor",
      "message": "…",
      "values": {"x": "0"},
      "location": {"file": "demo.n", "line": 2, "column": 12}
    }
  ]
}
```

`Failed` means a counterexample was found: with `x` at `0`, the division fails. `values` is that counterexample input and `location` points at the offending statement. Every check row carries these three fields; read the report by looking at `conclusion` first, then the counterexample on each `Failed` row.

Function-level conclusions come in three kinds: `passed` — fully checked and holding; `defective` — at least one check failed; `incomplete` — no failures but the check did not finish, reported as "incomplete". The overall verdict is the `gate` field, and the exit code follows it:

| Exit code | Meaning |
|---|---|
| 0 | Verification passed |
| 1 | A defect was found, or the configuration was rejected |
| 2 | Incomplete — checks did not finish |
| 3 | Tool error, for example a solver failure |

These statuses also appear on check rows: `Verified` — the property holds; `Unknown` — undecided, either because the construct is beyond the verifier's expressiveness or because an earlier undecided construct taints the path; `Feasible` — the entry path is reachable (the normal state of the entry check); `MayWrap` — machine-integer wraparound is possible; `Unreachable` — the path cannot happen. Obligations after an `Unknown` are no longer judged hard; that is where "incomplete" comes from — it is neither a defect nor silence.

## Idioms are not defects

Some failures are part of the design. Explicitly thrown exceptions and runtime assertions that may fail do not mark the function defective; they land in two lists — possible exceptions and possible assertion failures:

```nlang
int risky(int x) {
    if (x == 0) { throw Exception("zero"); }
    assert(x >= 0);
    return x;
}

int main() {
    return 0;
}
```

This source verifies cleanly with exit code 0. In the JSON, `possibleExceptions` lists the positions of `throw` and `possibleAssertFailures` lists the positions of `assert`. The lists only tell callers what to handle; they do not change the gate.

When an exception is caught, the fault is proven away along the normal path. `safe` below divides in a way that fails at `x == 0`, but the `catch` handles it and verification reports `passed`:

```nlang
int safe(int x) {
    try {
        return 10 / x;
    } catch (Exception e) {
        return 0;
    }
}

int main() {
    return 0;
}
```

A `catch` whose type does not match the fault still reports: divide-by-zero requires `DivByZeroException` or an ancestor; array bounds failures correspond to `IndexOutOfBoundsException`, and null references to `NullPointerException`.

## Boundaries and known limits

The verifier currently covers: scalar computation and control flow, reads from stable one-dimensional integer arrays (null references and index bounds), interface promises and class invariants within the same source unit, exception paths, `while` loops with `@invariant`, and contracted calls (at a call to a contracted callee the caller checks the precondition and trusts the postcondition; without a contract the callee body is inlined into the proof).

Constructs beyond the verifier's expressiveness produce "incomplete" — not a defect, and never silent; the row status is `Unknown`, and the common categories are `unbound_scalar`, `unsupported_construct`, and `unsupported_statement`. Known limits: array writes are modeled for locally created arrays only — writes through parameters and content claims across an interference point report as undecided; `switch` reasons on integer discriminators, string and float discriminators report as undecided; class method bodies join the default sweep with the object model. The current boundaries per face are in [ncc](../cli-tools/ncc.md).

## What an AI assistant may change

Contracts are factual claims about code behavior; a verification report is evidence that confirms or refutes them. An artificial intelligence (AI) assistant may: modify the implementation so existing contracts hold; add or strengthen contracts, invariants, and guards to match real constraints; rewrite "incomplete" constructs into equivalent forms the verifier understands.

It may not: weaken or delete existing contracts to turn the report green; change the verification target list to route around protected properties; treat "incomplete" as passing; declare the code correct while a counterexample still stands. On a `Failed` row, first decide whether the implementation or the contract is wrong: if the counterexample cannot occur in real calls, add `@requires`; if it can, fix the implementation. The reason for changing a contract must stand independently of "making the report green".
