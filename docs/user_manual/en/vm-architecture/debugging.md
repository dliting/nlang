# Debugging Support

NLang ships **ndb**, a command-line interface (CLI) debugger (`ndb <program.ncu|.npkg>`). It loads the
program in-process, runs it on the standard `VmExecutor`, and drives the
VM through two small interfaces — the same engine layer the nide
debugger reuses over a line protocol (the debugpy/dlv "engine + thin
front ends" model).

## Hook model

- `IDebugHooks` (src/vm/IDebugHooks.h) — the callback face. Two
  checkpoints:
  - `OnStatement` fires when execution reaches a statement position:
    every bytecode offset the function's line table has a record for.
    No instruction marks these spots; the dispatch loop tests arrival
    against the line table, and that test is compiled out of the
    dispatch path when no front end is installed.
  - `OnThrow` fires at every raise site (built-in failures in
    `RaiseNlangException`, user `throw` and `rethrow` at their opcodes)
    after the exception object exists but **before** unwinding starts —
    the full NLang call stack and every frame's locals are still alive.
- `IVmDebugView` — read-only queries over the frozen state: context
  enumeration (id, scheduling state, holding carrier, innermost frame
  location) and per-context frame queries — frame count, per-frame
  function name/source file/line/pc, and per-frame locals with display
  strings.

Installing hooks (`VmExecutor::SetDebugHooks`) is optional; with no
front end installed the dispatch loop runs the checkpoint-free path,
so the line table costs ordinary execution nothing. The line table is
emitted by `ncc` by default; a module compiled with `--no-debug-info`
carries empty tables — breakpoints and statement-level stepping are
unavailable on it (`ndb` warns at load).

## Stop semantics

The callback runs with the program frozen (the VM is a frame-stack
machine: the whole NLang call stack lives in the interpreter loop as a
sequence of call frames, so when `OnStatement` fires the entire stack is
present). Not returning keeps it frozen; returning resumes in place.
ndb's command loop runs inside the callback.

Concurrency semantics: hooks install on the executor and cover **every
context** — a breakpoint, throw or step arrival in main or in a
`thread.spawn`-derived context triggers an **all-stop**: the carrier
suspends its evaluation window — releasing the domain lock first when the
checkpoint landed inside a store segment — and arms a
reference-counted freeze gate that blocks every new dispatch, so each
in-flight dispatch segment finishes and then the carrier halts.
Debugger queries acquire the scheduler lock per query, serializing
against scheduler-state mutations; the freeze gate holds back every
dispatch for the rest of the pause, so no bytecode runs. Inspection is
per-context too: suspended contexts (waiting on a channel receive,
contending a mutex, or an unfinished `Future.get`) inspect in full,
while a context still held by a carrier keeps its frames on that
carrier's execution stack and reports none until it suspends or finishes.
While stopped, time freezes — a timer that falls due may already be
queued, but everything waits for the resume before it dispatches.

Statement granularity: one stop per statement. Two statements on the
same line stop twice; a statement spanning lines stops once.

A frame's reported position comes from the function's line table: the
lookup returns the start of the interval covering the current
instruction (`pc` in `DebugStopInfo` and `DebugFrameInfo`) and the
last line number recorded at that position (`line`). The two differ
only inside `line=0` intervals: those synthesized regions carry no
number of their own, `pc` names the instruction about to execute, and
`line` still reports the source position the region was generated
from, so a throw from such code lands on a real line. Recorded line
numbers are full 32-bit values, so a source file longer than 65535
lines keeps exact numbers.

## Loop heads hit every iteration

Loop heads are checked positions, so a breakpoint on a loop line — or
stepping — stops on **every** iteration, not only at loop entry (gdb
semantics): the condition entry for `while`/`for` — evaluated once per
iteration, including the final evaluation that ends the loop — and the
tail condition for `do-while`. `foreach` carries an entry position
plus a loop head checked once per round, so it stops on entry and at
the head of each following round, like the other loops. The loop
head's position records the header line the grammar binds to the
loop, so `b <file>:<loop line>` behaves the way line-oriented
debuggers have always behaved; a `for` header also carries its init
and increment positions on that line, and each of them stops under
the line's single breakpoint id. A line with no instructions of its
own — a bare `try {` — is not a position at all: stepping and
breakpoints act at the block's first statement instead.

## Session layering

Between the engine hooks and the front ends sits
`DebugSessionController` (src/vm/DebugSessionController.h, PRIVATE
include like the hooks): the front-end-agnostic session state — the
breakpoint table, function breakpoints, source-path matching and the
step-depth state machine. The executor calls it through `IDebugHooks`;
front ends implement `IDebugFrontEnd` (OnStopped / WaitUntilResume /
OnExited / OnRuntimeError) and are driven through `StopInfo` payloads.
Two adapters ship: ndb's interactive CLI and `--machine`. The frozen
window opens at `OnStopped` and closes when `WaitUntilResume` returns;
resume commands and the debug view outside that window are a front-end
programming error (`std::logic_error`).

Breakpoint identity is **one id per source line**: a line carrying
several positions (two statements written on one line, a loop head, or
a `finally` body compiled for both paths) binds them all under a
single breakpoint id, so set/delete/list are unambiguous and identical
across both front ends. Statement-level granularity is unchanged —
every position under the id still stops; the stop reports the shared
id. A breakpoint set while the session is already stopped on that line
does not stop again at the same place: the first arrival after the
resume is exempted exactly once, at the position the stop reported.

## Machine mode

`ndb --machine <program.ncu|.npkg>` speaks a line protocol on stdin/stdout
(documented in full in src/tools/ndb/MachineFrontEnd.h): events are
tab-joined lines with escaped fields
(`hello`/`bp`/`stopped`/`frame`/`local`/`context`/`done`/`output`/`exited`/
`error`/`err`), commands are plain space-separated tokens
(`b`/`bfunc`/`d`/`breakthrow`/`bt`/`frame`/`locals`/`contexts`/`context`/`run`/`c`/`s`/
`n`/`f`). One data command rides the same channel: `stdin<TAB><payload>`
(payload escaped like any field) delivers one program input line —
recognized on the raw wire text so payload spaces survive, accepted at
every read site (queued as type-ahead before `run`, queued without
breaking a frozen stop, consumed live while the program is suspended in
`io.readLine`), and never answers; the program's next read is the
response. The session opens with a prelude in which breakpoints are
preset; `run` ends the prelude and starts execution — before it,
window-bound commands answer `err` (nothing is frozen yet). A resume
command answers with the next stop or exit event; other commands answer
in place. Response shapes follow one grammar: query commands stream
their data events then `done` (`bt` → `frame`* + `done`, `locals` →
`local`* + `done`, `contexts` → `context`* + `done`); breakpoint-set commands answer with their `bp`
receipt, and the remaining selection and mutation commands answer
`done` alone — `frame` events never appear outside a `bt` response, so a
consumer can append one stack row per `frame` event without duplication.
The line inside a `bp` receipt is the position the breakpoint actually
bound to, not the requested one: a requested line with no instruction
of its own binds to the next position, and the echo names that line; a
request that bound to nothing echoes the request as-is with the
`unbound` flag. One stop can satisfy several breakpoint ids at once,
and `stopped` names the smallest of the hit ids.
Frame numbering: `stopped`'s depth is 1-based and always
equals the frame count (a stop freezes the innermost frame), while
`bt`/`frame` index 0-based, innermost = 0. Multiple contexts: the last
field of `stopped` and `frame` messages is the owning context's
contextId; the inspection commands (`bt`/`frame`/`locals`) address the
selected context — the stopped one on a stop, reselectable with
`context <id>` (`contexts` lists one row per context: id, scheduling
state, holding carrier, innermost frame location).

## Host I/O seam

`IHostIo` (src/vm/IHostIo.h) decouples the executor's input/output (I/O) from the
process console: output bytes arrive verbatim through `OnOutput`, and
input is opt-in and tri-state — `ReadInputLine` answers Line, Eof or
NoChannel while the program is suspended in an input read (blocking is
allowed); a host that does not override it answers NoChannel, which
makes the input reads raise a catchable IOException instead of silently
consuming the embedder's stream. `HasInputLine` is the non-blocking
probe behind `io.hasInput` (a host without a probe keeps the default
"input may exist"). Machine mode implements the seam to route program
output into `output` events and to feed the input reads from `stdin`
data commands (its probe reports only lines already delivered to the channel); with no host
installed (nvm, ncc, the CLI front ends) behavior is unchanged. All
three callbacks must not throw: they run on the execution thread, inside
the same freeze-time discipline as the hooks.

## Freeze-time discipline

Inside a callback:

- never execute NLang code (no `toString` dispatch — formatters are
  shallow, one level of fields/elements with short tags for nested
  references);
- never allocate on the NLang heap (the heap is consistent at freeze
  time and must stay that way — C++ allocation is fine, the collector
  only runs at safepoints during execution);
- never let C++ exceptions escape into the VM (they would cross the
  NLang try/catch boundary) — ndb's command loop catches everything.

Reference-typed values are discriminated like the garbage collection (GC) marker does:
declared kind prunes primitives; array-typed fields carry the
declaration-side `RTK_Array` in `.ncu`, so the
declared kind is the reliable array detector and the runtime slot kind
corroborates it. Only Class/Struct/Func declared kinds fall through to
the runtime slot kind; Int32/Float/String/Array render directly from
the declared kind, so a plain int never reaches the ref-tag path.

## Breakpoint addressing

Each function records the path of the translation unit it was compiled
from (`CompiledFunction::sourceFile`) and carries a line table of its
positions. `b file.n:LINE` suffix-matches recorded paths and binds
every position the line holds; a line without positions of its own
binds to the file's next position, and the set echo and the later
stops report that position's line. `b LINE` resolves in the selected
frame's file, `b funcName` stops at the function's first statement.
The load-time linker merges each unit with its `sourceFile`, `locals`
and line-table records (remapping the table's offsets with the
bytecode), so imported functions are breakpoint-addressable and their
frames inspectable.

## Known limits

No conditional breakpoints or watchpoints; empty-bodied `b func` never
hits; function names render bare (no `Class.method` qualification); the
exception object is not exposed as a pseudo-variable at the throw stop;
no attach to running processes;
native calls step through transparently;
pc values are
16-bit bytecode offsets (the executor's existing `uint16_t opPc` — a
function with >64 KiB of
bytecode would wrap; a pre-existing VM bound, not a debugger limit); a
shared `.ncu` may carry stale source paths (ndb falls back to the
`.ncu`'s directory, then degrades `l` to numbers-only). The integrated development environment (IDE)
session inherits these and adds user-facing ones — per-session
line-number snapshots (no mid-session edit/rebuild), hard-terminate
stop — documented in the Getting Started guide,
[debugging in nide](../getting-started/debugging.md).
