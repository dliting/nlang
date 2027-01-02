# 8. Exceptions

Exception handling is structured: a raised exception is an
ordinary object, an enclosing `try` statement may handle it, and
an unhandled exception ends the program. The syntax of `throw`
statements and `try` statements is §2.5.

## 8.1 Throw and Propagation

`throw e;` evaluates `e`. The value must be an instance of
`Exception` or of a subclass of it (§8.3, §8.4); any other type is
a compile-time error. A thrown exception is an ordinary class
instance (§4.8), so the throwing form is a constructor call:
`throw Exception("message");`. `throw` takes a value, not a class
name.

`throw;` re-throws the exception currently being handled. It is
valid only lexically inside the body of a `catch` clause; anywhere
else it is a compile-time error. A re-throw propagates the same
exception object: its class, its `message` and its `backtrace` are
unchanged (§8.3).

A throw transfers control out of the running function to the
nearest enclosing `try` statement with a matching `catch` clause,
in the caller and further up the call chain (§8.2); the `finally`
bodies along the path run as §8.2 defines, and any `defer` statements
crossed on the path run their deferred calls as §8.2 defines. If no
handler matches, the host reports the uncaught exception and the
program terminates with exit code 101 (chapter 9). The report walks
the cause chain one link per line: a top line naming the exception's
class and message, followed by one `Caused by:` line per cause link
(§8.3). An exception that crossed a task boundary before escaping is
followed by one `Async cause:` line per recorded link, explaining the
cross-task step (§8.3, §10.9).

```
Runtime error: Exception: save failed
Caused by: Exception: disk full
Async cause:
  via awaited by worker.run (app.n:12) from task 3
Backtrace:
  at app.save (app.n:3)
  at app.main (app.n:8)
```

An unobserved failure in a spawned task is reported the same way
at run end (§10.9).

The language, the standard library and the VM raise the built-in
exceptions of §8.3 for the errors they report, and those are
catchable: access through a `null` reference (§4.8, §5.6, §5.7),
division or remainder by zero and an out-of-range shift count
(§5.2), an out-of-range subscript (§5.7), a failed assertion
(§6.5), a failed `as` downcast or unboxing (§5.5), and the library
errors of chapter 20.

A *host-level* run-time error (§7.1) is not an exception: no
`catch` clause handles it and the program ends. The sections that
define host-level failures name their sites — the call-depth
bound (§7.1), a missing native function (§7.5), a native function
returning a null or invalid `string` handle (§7.5), the
`null`-downcast failure of §5.5, an enumeration `toString()`
beyond its member table (§4.6), the `toString` nesting bound of
§11.2, the stream failures of §14.6, and the concurrency
failures of chapter 10.

```nlang
throw Exception("error message");   // throw a new exception
throw;                              // re-throw current exception (only inside catch)
```

*Informative:* the expression form is checked at compile time —
`throw 42` is a compile error. Run-time errors raised by the VM are
ordinary exceptions and are caught by `try`/`catch`:

```nlang
try {
    int x = 0;
    int y = 1 / x;           // throws DivByZeroException
} catch (DivByZeroException e) {
    // caught
}

try {
    List<int> lst = {};
    return lst.get(999);      // throws IndexOutOfBoundsException
} catch (IndexOutOfBoundsException e) {
    // caught
}
```

A failed `as` downcast likewise raises `InvalidCastException`,
catchable like any other exception; its `message` carries the
expected and actual class names (§4.5). A failed unboxing — a
`null` receiver or a boxed value of the wrong type under `o as T`
(§4.5, §5.5) — raises the same class with the unified wording
`NLang VM: invalid unbox - expected X, got Y`.

## 8.2 try / catch / finally

The grammar (§2.5) permits an empty catch list, but a `try`
statement with neither a `catch` clause nor a `finally` clause is
a compile-time error; `try { } finally { }` with no `catch` is
legal.

The type of a `catch` clause must be `Throwable` or a subclass of
it; any other type is a compile-time error. The clauses of a `try`
statement are matched in declaration order. The first clause whose
type is the raised exception's class or an ancestor of that class
runs its body; the remaining clauses are skipped.
`catch (Throwable e)` therefore matches every throwable, and a
clause for a more specific class listed after it is unreachable;
`catch (Exception e)` matches ordinary exceptions but not a
cancellation (§10.5.1).
The `catch` parameter is a regular local variable of the `catch`
body (§3.5): it may be read and assigned.

A `catch` head may list several exception types separated by `|`:
`catch (IOException | TimeoutException e)` (§2.5). The arms are
matched as one clause: the clause runs when the raised exception
matches any listed type, and the parameter `e` is bound to the
least common ancestor of the listed classes along their
superclass chains — the most specific type every arm accepts. The
arms of one head must name distinct, non-overlapping classes: a
duplicated arm is a compile error, and an arm the dispatch order
already covers is reported as unreachable.

A clause may carry a filter, `when (b)`, checked after the type
match and before any unwinding: the filter expression `b` must be
of type `bool` (§2.5). A filter that evaluates to `true` enters
the clause; a filter that evaluates to `false` skips the clause as
if the type had not matched, and the search continues with the
next clause. A clause's filter is evaluated at most once per
exception per propagation — a skipped clause never re-runs its
filter for the same exception, and a sibling clause of the same
`try` statement stays a candidate. If the filter itself throws,
the filter's exception replaces the propagating one and the
exception it was filtering becomes its cause. The replacement
excludes the whole `try` group whose filter threw: neither the
clause whose filter threw nor a sibling clause of the same `try`
statement can catch it. Only enclosing `try` statements stay
candidates.

```nlang
try {
    loadConfig();
} catch (IOException | TimeoutException e) when (retriable(e)) {
    retry(e);          // reached only when retriable(e) is true
}
```

A closed generic instantiation may appear in the `catch` type
position: `catch (Boxed<int> e)` catches only `Boxed<int>` values —
dispatch compares by instantiation identity, so other
instantiations of the same template (`Boxed<string>`) are not
caught by it and keep propagating to outer `try` statements. The
`const class Boxed<T> : Exception` template row still compiles
once; the identity comparison reads the instantiation information
the thrown object carries at run time (§4.12.9).

Open leaves — the type parameter itself, or an instantiation with a
type-parameter argument (`catch (Boxed<R> e)` inside a generic
method) — stay compile-time errors: the `catch` match table is
built at compile time, and an open leaf has no instantiation to
compare against (`catch on a generic instantiation type ...
cannot tell instantiations apart`).

The `finally` body runs whenever control leaves the `try` region,
by every path:

- the `try` body completes normally;
- a matched `catch` body completes;
- an exception unwinds through: the deferred calls registered in
  the region run first (innermost block first, last-registered
  first — the `defer` rule below), then the `finally` body runs
  and the exception continues to propagate — including an
  exception thrown from a `catch` body;
- a `break` or `continue` transfers out of the region: the
  `finally` body runs before the jump, innermost first for nested
  `try` statements;
- a `return`: the return expression is evaluated first, then the
  `finally` body runs, then the function returns.

Each `finally` body runs exactly once per control-flow pass.
Nested `finally` bodies run innermost first; after they run, an
enclosing `catch` sees the in-flight exception.

Inside a `finally` body, `break`, `continue`, `return` and `throw`
are compile-time errors: the body must not displace the control
flow in flight.

### Deferred calls (`defer`)

`defer call();` registers `call()` to run when the innermost block
containing the statement is exited (§2.5). The operand must be a
call — a named call, a member call, a call through a value, or a
call with explicit type arguments; deferring a value or a member
access is a compile error. The arguments are evaluated once, at the
`defer` statement, and the registered call runs with those
snapshotted values.

The block runs its deferred calls in reverse registration order
(last deferred, first run) at every exit from the block:

- the block completes normally;
- a `return`: the return expression is evaluated first, then the
  deferred calls of every block between the `return` and the
  function's end run, innermost block first;
- a `break` or `continue`: the deferred calls of the blocks being
  exited run before the jump;
- an exception unwinds through: the deferred calls run during the
  unwinding, before the enclosing `try`'s `finally` body and
  before its `catch` clauses are considered.

Deferred calls always run before the `finally` body of the same
region. A `defer` inside a loop body runs at the end of each
iteration — the loop body is a block. A `defer` inside a lambda
belongs to the lambda's own frame and runs at the lambda's block
exits, not the enclosing function's. Suspending the running
context (`join`, `sleep`, a contended `lock`) is not a block exit:
the deferred calls run when the block is actually left.

A deferred call that throws replaces the flow it interrupts. On a
normal block exit the deferred call's exception propagates from
the block as an ordinary throw. During unwinding the deferred
call's exception replaces the propagating one, and the exception
it replaced becomes its cause (`Caused by:` chain, §8.1); the
remaining not-yet-run deferred calls of the block keep running as
the replacement unwinds through the same region. A `defer` whose
registered call escapes as an uncaught exception follows §8.1:
the program ends with exit code 101.

*Informative:* the statement shapes follow the Java/C# style familiar
from other languages:

```nlang
try {
    // code that may throw
} catch (DivByZeroException e) {
    // handle division by zero
} catch (Exception e) {
    // handle any other exception
}

try {
    riskyWork();
} catch (Exception e) {
    handle(e);
} finally {
    cleanup();     // always runs
}
```

## 8.3 Built-in Exceptions

`Throwable` is the root of the exception hierarchy and extends
`Object` (§4.11); its two direct subclasses are `Exception` and
`Cancelled` (§10.5.1). The built-in exception
classes are `Exception` and its eight direct subclasses:

| Class | Raised by |
| --- | --- |
| `Exception` | a user `throw` of `Exception` itself; a `Dict` read for an absent key (§4.12); VM sites with no class of their own: an out-of-range shift count (§5.2), a `char` conversion outside the Unicode scalar values (§5.5), a `Channel` constructed with a negative capacity (§10.4) |
| `NullPointerException` | a member access, method call or call through a `null` class, interface or function reference (§4.8, §5.6, §5.7) |
| `DivByZeroException` | division or remainder by zero, at any numeric width (§5.2) |
| `DomainException` | a numeric literal mixed into a `number`-constrained type parameter's operation that does not fit the instantiation kind's domain (§4.12.12) |
| `IndexOutOfBoundsException` | an array or `List` subscript outside its bounds — the bounds include the from-end half of the range (§5.7, §4.10.6); a sized array creation with a negative length or an element count past the bound (§4.10); a `string` `substring` or `charAt` out of range (§17.2) |
| `AssertionException` | a failed `assert` (§6.5) |
| `InvalidCastException` | a failed `as` downcast or unboxing (§4.5, §5.5) |
| `IOException` | a failed `io` or `fs` operation (chapter 14, chapter 16) |
| `InitializationException` | a static initializer failing through the initialization protocol, wrapping the thrown object as its cause (§4.8.8); a read of an initializer-bearing static — class, interface, module variable or static local — from inside the initialization it awaits (§4.8.8, §6.1) |

The `concurrent` package (§3.9.4) declares one further direct
subclass, `ChannelClosedException`, raised by operations on a
closed channel (§10.4; chapter 27's server-sent-events push
after the client left is one such site); it reaches scope through
`import concurrent;` like any package class, and `catch` treats
it like every other subclass. The `net` package (§3.9.4) declares
two subclasses of `IOException`, `SocketException` and
`TimeoutException`, raised by the socket operations of chapter 21;
they reach scope through `import net;` like any package class, and
`catch` treats them like every other subclass. The `url` package
(§3.9.4) declares `UrlException`, a subclass of `IOException`
raised by the operations of chapter 22, and the `system` package
declares `DateTimeException`, a direct subclass of `Exception`
raised by `DateTime.parse` (§15.2); both reach scope through their
`import` like any package class, and `catch` treats them like
every other subclass. The `http` package (§3.9.4) declares
`HttpException`, a subclass of `IOException` raised by the
operations of chapters 23 and 27, and the `gzip` package (§3.9.4) declares
`GzipException`, a subclass of `IOException` raised by the
operations of chapter 24, the `regex` package (§3.9.4)
declares `RegexException`, a subclass of `IOException` raised by
pattern compilation and group access in chapter 25, and the
`json` package (§3.9.4) declares `JsonException`, a direct
subclass of `Exception` raised by the operations of chapter 26;
all four reach scope through their `import` like any package
class, and `catch` treats them like every other subclass.

Every built-in exception class is a const class (§4.8.12), and
every constructor has the same shape:
`XxxException(string message, Throwable cause = null)` — the
second argument is optional and wraps the causing exception.
`HttpException` is the one library exception class carrying more
than the inherited three: its `status` field names the HTTP status
the failure answers with, `0` when the failure has none, and its
constructor takes that status between the message and the cause
(§23.8).

Every exception instance carries three read-only fields,
inherited from `Throwable`; the classes are const, so a write
outside a constructor is a compile-time error (§4.8.12):

- `message` (`string`) — set by the constructor call that creates
  the instance, or by the site that raises a VM exception. Where a
  section fixes the text (§6.5), that text is normative;
  otherwise the message describes the error in words chosen by the
  implementation. User code may read the field.
- `cause` (`Exception`) — the wrapped causing exception, passed
  through the second constructor argument; `null` when nothing is
  wrapped. Each link points to the previous one at construction
  time only, so the chain can never form a cycle; there is no
  after-the-fact setter.
- `backtrace` (`List<string>`, §4.12) — for an exception raised by
  the VM, a snapshot of the call stack taken at the raise: one
  entry per frame, innermost first, each entry
  `funcName (file:line)`. A free function is named by its
  module-qualified name; a method is named by its bare method
  name. `file` is the source path recorded when the module was
  compiled; a frame whose line is unknown renders `?`, and a
  module with no recorded source path renders its module name with
  a `.n` suffix. An exception created by user code starts with an
  empty backtrace; the first time the object is thrown, the VM
  snapshots the throw-site call stack into the field exactly as
  for a VM-raised exception, and every later rethrow (`throw;`,
  `throw e;`) leaves that first snapshot untouched. The snapshot
  names the throwing context's call stack — frames of other
  contexts do not appear (§10.1). Reading the field returns a
  copy (§4.8.12): `add` or subscript writes on the copy never
  touch the exception, and two reads yield distinct copies.
- `asyncBacktrace` (`List<string>`, §4.12) — the cross-task causal
  chain, appended by the VM when the exception crosses a task
  boundary; user code never writes it. Each entry is stable text
  such as `awaited by worker.run (app.n:12) from task 3` — where
  some context `join`ed or `get`-waited, or where a task domain
  collected which child task; the same text appears only once. The
  synchronous `backtrace` still describes only the throwing
  context; the two records are never merged. Reads also return a
  copy. The report prints these entries as `Async cause:` lines
  (§8.1); `Cancelled` and `ExceptionGroup` instances carry the same
  chain and rethrow with it.

*Informative:* the fields are read-only outside the constructors:

```nlang
try {
    int x = 0;
    int y = 1 / x;
} catch (DivByZeroException e) {
    int n = e.message.length();        // > 0 — VM sets the message
    int frames = e.backtrace.length(); // >= 1 — VM snapshots the stack
}

// Cause chain: wrap the underlying failure in a higher-level exception.
Exception root = Exception("disk full");
Exception wrap = Exception("save failed", root);
if (wrap.cause != null) {
    string rootMsg = wrap.cause.message;   // "disk full"
}
```

`Cancelled` inherits the same fields and adds a read-only `reason` (`string`) naming the cancellation source; its constructor is private and only the VM creates instances (§10.5.1).

`Throwable` also carries a read-only `suppressed: List<Throwable>`: when a cleanup region or `when` filter replaces an in-flight exception, the displaced object is recorded there (it also stays in the cause chain; the report lists only out-of-chain entries under `Suppressed:`). Several task-domain failures aggregate into `ExceptionGroup` (an `Exception` subclass with `exceptions: List<Exception>`; a single failure stays raw), constructible as `ExceptionGroup(message, exceptions)`.

## 8.4 User Exception Classes

A user class may extend `Exception` (§4.8.5) to carry additional
state. The Exception family is const, so a user exception class
must be declared `const class`: a const class can only be
extended by another const class (§4.8.12). Its constructor
forwards the message with `super(msg)` or `super(msg, cause)`
(§4.8.6); with no declared constructor, the synthesized
zero-argument constructor leaves the inherited fields at their
defaults (§4.8.3, §4.8.6). The class's own fields follow the
inherited ones in the object layout (§4.8.5) and may be assigned
only inside the subclass's own constructor (§4.8.12).

A user exception is raised and handled exactly like a built-in
one: `catch (MyException e)` matches `MyException` and its
subclasses under the rule of §8.2, and `catch (Exception e)`
matches it as well.

```nlang
const class MyException : Exception {
    int code;
    public MyException(string msg, int c) {
        super(msg);          // forward to Exception(message, cause = null)
        this.code = c;       // own fields are assigned in the ctor
    }
}
```

The exception-statement forms carry their own compile-time checks
(§8.2): a `defer` on a non-call reports `only a call can be
deferred`; a catch alternative that is not `Exception` or a
subclass reports `catch alternative "X" must be Exception or a
subclass.`, a repeated arm `duplicate catch alternative "X".`,
and an arm the dispatch order already covers `catch alternative
"X" is unreachable after "Y".`; a `when` filter that is not a
`bool` expression is rejected as a condition of the `when` filter.

### Debugging exceptions

*Informative:* press F5 in nide to start a debug session and turn on
the Break on exceptions toggle to pause at the throw point (see
[Debugging in nide](../../getting-started/debugging.md)); on the
command line, `ndb`'s `catch on` breaks at the throw point as well
(see [command-line ndb](../../cli-tools/ndb.md)). A throw raised
while another exception is already unwinding — inside a deferred
call or a `when` filter (§8.2) — does not pause the session: the
debugger stays silent through the unwinding window, and the next
stop is wherever the replacement exception lands. When the paused
exception carries a cross-task causal chain, the stop printout adds
`Async cause:` lines after the `Throw:` block.
