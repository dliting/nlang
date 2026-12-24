# 6. Statements

NLang's control-flow statements share the rules this chapter fixes. The
usage detail of `if`, `switch` and `assert` is on
[Control Flow](control-flow.md), the loop forms — `for`, `while`,
`do-while` and `foreach` — are on [Loops](loops.md), and
`try`/`catch`/`throw`/`finally` is on
[Exceptions](../08-exceptions/index.md).

## 6.1 Blocks and Local Declarations

The syntax of statements is §2.5. A paragraph `{ ... }` is a
statement whose declarations have block scope (§3.5); a paragraph
constrains visibility only, and the storage of a redeclared name
follows the sharing rule of §3.5.

A local declaration `T x;` binds `x` to the default value of `T`
(§4). A declaration with an initializer `T x = e;`
evaluates `e` and stores the value into `x`; the value must be
assignable to `T` (§4.4). Binding and evaluation happen at the
declaration statement, in statement order (§3.5). A declaration
with several declarators declares each name in turn; the
evaluation order of the initializers is unspecified (§0.4).

`const T x = e;` requires an initializer. After the declaration
`x` cannot be assigned to, by simple or compound assignment
(§6.2): a compile-time error. The constraint is shallow — storing
into an element of a `const` array, or writing a field through a
`const` class reference, is allowed. `const` applies to local
declarations, formal parameters and module variables (§3.1); a
parameter takes its value from the argument and declares no
initializer. On a field `const` is a syntax error.

A lone `;` is the empty statement: it does nothing, and an
implementation SHOULD warn that it is ignored. An expression is
not a statement: only a call may stand alone as a statement
(§2.5), so `5;` is a syntax error.

### Const local

```nlang
const int X = 5;
const string Greeting = "hello";
```

Local variables marked `const` must be initialized at declaration and cannot
subsequently be assigned or compound-assigned. Function parameters may
carry `const` too (the callee may not reassign them); `const` on a
class/struct field is a syntax error. See
[Variable Declaration](../03-program-structure/declarations.md) for the general form.

**Const is shallow (Java-`final`-style)**: `const` prevents rebinding the *name*
but does not freeze the referenced object's state. Member mutation through a
const local is allowed:

```nlang
const Foo f = Foo();
f.x = 5;            // OK — f itself is not reassigned
f = Foo();      // ERROR — cannot reassign const local
const Point p = q;
p.x = 5;            // OK — only p's binding is const
```

For class fields and array elements this means: a `const` reference still
permits writing through it. Deep/immutability-style const is not supported.

To make a whole aggregate immutable, use **type-level** const — the `const
class` / `const struct` declarations (§4.7.8, §4.8.12): instance fields
become read-only after construction, and container field reads return
copies. The two are orthogonal: a variable of a const type can still be
rebound, while a const local on this page cannot. A `const` on a field
declaration (say `const int x;` as a field) remains a syntax error —
immutability is granted wholesale by the type-level marker, never "half a
class".

### Static local

```nlang
int nextId() {
    static int last = 100;   // one slot, initialized on the first call
    last = last + 1;
    return last;
}
```

`static T x = e;` declares a local whose name has the usual block
scope but whose storage is one slot for the declaration site,
shared by every call: the initializer runs on the first execution
of the declaration statement — exactly once — and later
executions, and later calls, read the kept value. A static local
declared in a loop body initializes on the first iteration and
keeps its value across iterations and across calls. The
declaration may appear in a function or method body; inside a
top-level paragraph it is a compile-time error, and so is one
inside a generic class or method (§4.12). At file scope a `static`
variable declaration is a module variable, not a static local
(§3.1).

`static const T x = e;` adds the constant constraint: it requires
an initializer, and assigning to `x` afterwards is a compile-time
error. A constant-foldable initializer folds at compile time, like
a class static constant (§4.8.8); any other expression runs lazily
on the first execution.

The interaction of a static local with a lambda (§7.4): a `static`
local is not captured — a reference to it in a lambda body addresses
the static slot directly, and both reads and writes land on the one
storage shared by all calls; the same lambda, in different calls and
different iterations, sees the same static local.

A static local of a struct type follows the struct value model:
the slot owns one record for life — the first store establishes it
(a declaration without an initializer starts at the struct's
zeroed record), and every later store updates it in place
(§4.7.4). Re-entering the initializer before it stores — a
recursive call that reads its own static local — raises
`InitializationException` (§8.3) at the reading site, catchable
like every exception, and the slot's initialization resets: the
next call runs the initializer again.

## 6.2 Assignment

The target of an assignment — the lvalue — is a local variable or
parameter, a field selected by a member expression (§4.7, §4.8),
an array subscript, or a `List` or `Dict` subscript (§5.7).
Parameters are assignable like local variables.

Simple assignment `x = e;` evaluates `e` and stores the value into
the lvalue; the value must be assignable to the type of the lvalue
(§4.4). The store follows the value model of chapter 4: an lvalue
of struct type stores a copy (§4.7), while an array-typed, class or
interface lvalue stores a reference (§4.10, §4.8).

Compound assignment `x op= e;` with `op` one of `+ - * / % << >> & | ^`
(§2.5) is equivalent to `x = x op e;` (§5.2, §5.3) except that the
lvalue is evaluated exactly once. Two differences from the binary
operator:

- for `<<=` and `>>=`, the shift count is checked against the
  declared type of the lvalue and the result is stored in that
  type: the lvalue is not promoted (§5.2);
- for a `string` lvalue only `+=` is defined; the other compound
  operators are compile-time errors (§5.3).

A compound assignment is a compile-time error when either operand is
a `struct` value: struct values have no arithmetic operators — §5.2
fixes the operand types of `+ - * / %` to the numeric types — so
`s += t` has no expanded form `s = s + t` to fall back on. The plain
assignment `s = s + t` is rejected too, since its `s + t` is itself a
compile-time error.

A compound assignment whose lvalue is a `Dict` subscript raises a
catchable run-time error at the read of the current value when the
key is absent (§4.12, chapter 8).

Compound assignment is a statement, not an expression: it has no
value, and `(x += 1)` in an expression is a syntax error.
Assignment to a `const` local is a compile-time error (§6.1).

### Compound assignment

```nlang
x += y ;  x -= y ;  x *= y ;  x /= y ;  x %= y ;  x <<= y ;  x >>= y ;
x &= y ;  x |= y ;  x ^= y ;
```

Read-modify-write shorthand for `x = x op y`. Supported left-values: local
variables, class fields (`this.f += y`), struct fields (`pt.x += y`), and
subscript elements (`arr[i] += y`, `li[i] += y`, `d[k] += y`). The
left-value is evaluated **only once**: the receiver of a member left-value
and the base/index of a subscript left-value are not re-evaluated —
`make().x += 5` calls `make()` once, and the read and the write land on the
same object (the expansion `make().x = make().x + 5` would call `make()`
twice and store into a different object); `arr[f()] += 1` calls `f()` once.

The shift pair `<<=` / `>>=` fixes the result type to the left value's
declared type (no promotion to int) and follows the same count-argument
rules as the binary shift — see [Operators](../05-expressions/operators.md) "Shift".

For string elements only `+=` (concat) is legal; the other six operators
are rejected with `operator not supported on string`. A string base is not
supported (`string does not support subscript access`, see [Common
Errors](../reference/common-errors.md) "Assignment targets"). `d[k] += v` throws when
the key is missing (same as reading `d[k]`).

## 6.3 Selection

The condition of an `if` is a `bool` expression (§5.1). The
`else` of an `if` binds to the nearest enclosing `if` that has no
`else` yet (§2.7); an `else if` chain is a nested `if`, and there
is no `elseif` keyword. A local declaration as the unbraced body
of a control-flow statement is a compile-time error: wrap it in a
paragraph (§6.1).

`switch` evaluates its discriminant once. The discriminant type
must be an integer type, a floating-point type, `char`, `string`,
or an enumeration (§4.2, §4.3, §4.6); a `bool`, class, struct,
array, or `null` discriminant is a compile-time error.

The syntax of `switch` is §2.5: case clauses first, then an
optional `default` clause last; a `default` clause in any other
position is a syntax error. A case clause carries one or more
comma-separated labels; each label is an expression. At run time
the labels are evaluated in clause order, top to bottom, and
within a clause left to right; the first label that equals the
discriminant under the equality of §5.2 runs its clause, and the
remaining labels of that clause and of later clauses are not
evaluated. For a floating-point discriminant, `NaN` matches no
label and `−0.0` matches a label of `0.0` (§5.2). A case label's
type must belong to the same family as the discriminant's type;
the families are the integer types with enumerations and `char`,
the floating-point types, and `string`. There is no conversion
between families: an integer label on a floating-point
discriminant is a compile-time error. A `null` label is a
compile-time error. A constant label outside the value range of
the discriminant type is a
compile-time error. Two labels with the same constant value, in
the same clause or in different clauses, are a compile-time
error; non-constant labels may repeat, and the first match wins.

When the statement list of a clause completes, control passes to
the end of the `switch`: execution never falls through from one
clause to the next. A `break` in a clause body exits the `switch`
immediately (§6.4); a `continue` in a clause body applies to the
innermost enclosing loop and is a compile-time error when there is
none.

### Condition typing

`if`/`while`/`do-while`/`for`/`assert` conditions must be **`bool`** —
comparisons and predicates already produce bool (see
[Operators](../05-expressions/operators.md), [Primitive Types](../04-types/primitives.md)). int, string,
float, char, class, struct, and array conditions are compile errors
(`if condition must be bool, not "Int32"`). NLang is a strict-bool
language with no C-style "non-zero is true": `if (1)` and `if (count)`
are both illegal — write `if (count != 0)`; likewise `if (s != "")`,
`if (obj != null)`.

### Unbraced body

A control-flow statement's unbraced (bare) body cannot be a variable
declaration — `if (c) int x = 1;` reports `a local declaration cannot be the
unbraced body of a control-flow statement`. Use a braced body instead.

## 6.4 Iteration

The conditions of `while`, `do-while` and `for` are `bool`
expressions (§5.1). A `while` tests its condition before each
iteration; a `do-while` runs its body once before the first test.
A `for` runs its initialization clause once before the loop, tests
its condition before each iteration, and runs its step clause
after each completion of the body; the condition clause is
required, and the initialization and step clauses may be empty
(§2.5). A declaration in the initialization clause is a local
declaration in the enclosing scope (§6.1). The step clause is
restricted to the forms of §2.5.

`break` terminates the innermost enclosing loop or `switch`
immediately; in a `for`, the step clause does not run. `continue`
jumps to the condition test of the innermost enclosing loop; in a
`for`, the step clause runs first. A `break` outside a loop or
`switch`, and a `continue` outside a loop, are compile-time
errors.

`foreach (T x in src) body` iterates the elements of `src`. The
source must be an array, a `List`, a `Dict` or a `string` (§4.10,
§4.3, §4.12): any other type is a compile-time error. The source
is evaluated exactly once, before the first iteration. The
declared type of the loop variable must match the element type of
the source exactly, including array dimensions (§4.10). The
iteration order is:

- an array: its elements in index order;
- a `List`: its elements in insertion order;
- a `Dict`: its keys in insertion order — storing a value under a
  key already present does not move the key;
- a `string`: its code points in order, and the loop variable must
  be `char` (§4.2).

The loop variable is a local declaration in the enclosing scope
(§6.1): it is visible after the loop, holding the value of the
last element stored, or the default value of its type when the
body never ran. An element of struct type is copied into the
variable at each iteration (§4.7). Mutating the source container
while iterating it is unspecified: the element count is captured
at loop entry (§0.4). A `null` source raises a catchable
null-dereference error (§4.8, chapter 8).

## 6.5 Assertions

`assert(c);` requires a `bool` expression (§5.1). When the value
is `false`, the statement raises a catchable `AssertionException`
whose message reads `assertion failed` (chapter 8). An assertion
is evaluated on every execution of the statement: no build mode
strips it. An uncaught `AssertionException` terminates the program
with exit code 101 (chapter 9).

### Function contracts and local assertions

Place `@requires` before the signature to describe a precondition and `@ensures` to describe a normal return. Neither takes a semicolon. Repeated clauses of the same kind form a left-to-right short-circuit conjunction. Both refer to parameter values at entry. In postconditions, `result` names the return value of a non-void function. A function with a postcondition cannot have a parameter named `result`. Elsewhere it remains an ordinary name.

```n
@requires(x >= 0)
@ensures(result == x)
int identity(int x) {
    int y = x;
    @assert(y == x);
    return y;
}
```

A local `@assert` reads parameters and locals visible at that point. It is a separate statement ending in a semicolon, even at the end of a block. Use braces in branches and loops.

Conditions must be bool. Use integers, booleans, parentheses, integer addition, subtraction and negation, comparisons, logical negation, and short-circuit conjunction and disjunction. Contract integers denote mathematical values without machine-width folding. Calls, writes, global reads and casts are forbidden. Even `@assert(false);` does not interrupt execution in an ordinary build.

Use `@requires` and `@ensures` before a function signature and `@assert(condition);` in a block. Ordinary builds check names and types without proving conditions, emitting checks or requiring Z3. Use `assert` for a runtime check.

Tool authors can use `nlang::verification::Generate` from `<nlang/compiler/Verification.h>` to inspect proof obligations for a resolved function. Each path to an assertion retains its own branch conditions and variable values. An early return checks the postconditions at that exit and skips subsequent assertions. Generation neither proves the goals nor assumes earlier assertions hold. Unsupported statements such as loops produce a diagnostic and no partial results.

Tool authors can pass a Z3 executable path to `nlang::verification::Verify` in `<nlang/compiler/Solver.h>` to check one function. Ordinary builds do not require Z3.

Tool authors can use `nlang::verification::VerifyCalls` for acyclic direct calls between scalar functions. The caller must satisfy the callee’s preconditions. For example, passing −1 as an offset that must be nonnegative produces a counterexample at the call site. A caller can use return guarantees only after the callee passes verification. Each verification session rechecks dependencies. Recursion, dynamic dispatch and external functions without analyzable bodies prevent success.

Use `CaptureBaseline` to retain an accepted function contract and `AuditContracts` to check a new contract against it and independent examples. Capture the baseline before analyzing another source. Supply decimal integers or booleans for example inputs and expected results. Omit the expected result for inputs that must be rejected. The audit reports inputs that are no longer accepted and results previously forbidden. For example, a promise that every successful read is valid still allows rejecting a valid request. Keep acceptance examples separate from the implementation and verify the function body independently.

Run `ncc --verify main.n` to check function contracts and assertions. Use `--strict --policy checks.xml --format=json` to check protected targets during continuous integration.

Pass the output of `Generate` and a `SolverOptions` object to `Verify`. Check input feasibility first, then inspect the results in the same order as the goals and arithmetic range checks. Program integers wrap at the target width. Contract addition and subtraction use exact integers. For example, adding two nonnegative integers can wrap to a negative value. The range check reports both values. Replay candidate inputs against the actual program. Contradictory preconditions, unreachable paths, timeouts, unsupported operations and tool errors do not constitute proof.

In NIDE, place the cursor on a parameter or its use. F12 jumps to its declaration, Shift+F12 lists references, and F2 renames it. The current file must pass parsing and semantic checks on its own.

## 6.6 Return

`return e;` ends the function and yields `e`; `e` must be
assignable to the return type (§4.4). The brace form
`return { ... };` is an initializer whose target is the return
type (§5.8). `return;` is defined only for a `void` function: a
value in a `void` function, and a missing value in a function with
a return type, are compile-time errors.

Reaching the end of a `void` function returns without a value.
Reaching the end of a function with a return type returns the
default value of that type (§4).

## Loop verification

Place one or more boolean `@invariant` clauses immediately before a `while` statement in a block. An optional final `@decreases` clause takes an integer expression. Neither annotation generates runtime code.

The verifier checks the invariant before the first test and on every path back to the loop head, including `continue`. It checks the measure separately for nonnegativity on entry to the body and strict decrease on each back edge. Replacing the increment below with `continue;` preserves the invariant but fails the decrease check. A `break` exits with its current state and cannot assume the condition is false. Without a measure, termination is unchecked. Nested loops and calls inside the loop are currently unsupported.

```csharp
@requires(n >= 0)
@ensures(result == n)
int countTo(int n) {
    int i = 0;
    @invariant(0 <= i && i <= n)
    @decreases(n - i)
    while (i < n) { i += 1; }
    return i;
}
```

## Cleanup and recursion

A return expression is evaluated before `finally`. The verifier checks the saved result and the visible state after cleanup. A direct `throw Exception("message")` flows through enclosing cleanup blocks to a matching handler. An uncaught exception fails the `exception_escape` check. Catch filters, rethrows and other exception constructors currently block verification. The compiler rejects control transfers out of a finally block.

For direct or mutual recursion, annotate every function in the recursive group with one integer measure such as `@decreases(n)`. On each recursive edge the verifier checks the entry measure for nonnegativity, the new measure for strict decrease and the arguments against the callee preconditions. For example, a call with `n - 1` guarded by `n > 0` can establish progress. Passing `n` unchanged fails the decrease check.
