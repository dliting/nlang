# ncc — Compile and Execute

ncc compiles source into a bytecode artifact and can run it immediately.
It is the everyday entry point: `ncc <file>` for a quick look at a single
source's result, the `build` form to produce a module for nvm or ndb, and
`-p` for multi-source projects. Build scripts and automation pipelines
use it too. Artifacts come in two forms: single-source builds produce a
`.ncu` unit image, project builds a `.npkg` program archive (see
"Artifacts and load-time linking").

## Invocation forms

| Form | Command | Behavior |
|---|---|---|
| Compile and execute | `ncc <source.n> [-o out.ncu] [-I <dir>...]` | Compiles, then runs immediately |
| Compile only | `ncc build <source.n> [-o out.ncu] [-I <dir>...]` | Produces a .ncu |
| Project: compile and execute | `ncc -p <project.nproj> [-o out.npkg] [-I <dir>...]` | Compiles the whole project, then runs |
| Project: compile only | `ncc build -p <project.nproj> [-o out.npkg]` | Produces a .npkg |
| Execute only | `ncc run <program.ncu\|.npkg> [-I <dir>...] [--lock <nlang.lock>]` | Same as nvm; extra arguments besides `-I`, `--lock` and `--verbose`/`-v` are an error |

## Flags

| Flag | Forms | Meaning |
|---|---|---|
| `-o <path>` | 1-4 | Output path — a `.ncu` for single-source forms, a `.npkg` for project forms; giving it twice is an error |
| `-p <nproj>` | project forms | Cannot be combined with a source positional; giving it twice is an error |
| `--no-warn` | 1-4 | Suppresses the implicit-conversion precision-loss warnings (the `loses precision` family); other warnings — e.g. `Empty statement will be ignored.` — are still reported |
| `--no-debug-info` | 1-4 | Produces a module whose per-function line tables are empty: a smaller artifact, but no backtrace line numbers and no breakpoints/stepping (see [Debugging in nide](../getting-started/debugging.md)) |
| `-I <dir>` (or `-I<dir>` glued) | 1-5 | Library search path, may be given repeatedly: at compile time it locates imported `.n` files and external `.ncu`/`.npkg`; at run time it locates all dependency members and native dynamic libraries |
| `--lock <path>` | 5 | Names the project's `nlang.lock`: its store directories enter the `project packages` search layer, and every store file is validated before execution (see [npkg](npkg.md)) |
| `--verbose` / `-v` | 1-5 | Prints the resolved import search path — one directory per line, annotated with the layer it came from — then proceeds normally (the listing shape is the same as nvm's) |

Form 5 (`ncc run`) does not take `--no-warn` or `--no-debug-info`; like
`-o` and `-p`, they are rejected as an unexpected extra argument.
Errors and diagnostics go to stderr; the `Compiled successfully:` line
goes to stdout. Common error forms:

```text
Error: option -o given more than once.
Error: option -o requires a value.
Error: unexpected extra argument 'extra.n'.
Error: 'examples/hello_project/hello_project.nproj' looks like a project file; use -p examples/hello_project/hello_project.nproj
```

(When a .nproj is passed as a source positional, ncc suggests the `-p`
form directly.)

## Artifacts and load-time linking

NLang artifacts **do not embed library code**: every participating source
file yields its own **unit image**, and cross-package symbols
(`io.printLine`, `utils.helper.answer`) are recorded in the image as **import
references**. At load time the loader discovers every dependency along the
library search path — library archives such as the standard library's
domain packages (`io.npkg`, `math.npkg`), external `.ncu` files — and
links them with the artifact into one runtime module.
nvm, `ncc run`, and ncc's compile-and-execute all go through this same
load-and-link path and behave identically.

- **`.ncu` (unit image)** — the artifact of a single-source build,
  carrying the entry unit. To run it, any external module it imports
  must still be locatable on the search path (the standard library ships
  with the toolchain and is found automatically; third-party libraries
  need `-I` or `NLANG_PATH`).
- **`.npkg` (package archive)** — the artifact of a project build: one
  member per project unit (the member name is the module path), plus an
  entry record. A library package uses the same container without an
  entry record; its member table is its compile-time import surface. A
  program package is executable and is not a compile-time import
  provider. The standard library's thirteen packages are
  `concurrent.npkg` (`thread` and `concurrent`), followed by
  `io.npkg`, `math.npkg`, `fs.npkg`, `tensor.npkg`, `net.npkg`,
  `http.npkg`, `url.npkg`, `system.npkg`, `gzip.npkg`, `regex.npkg`,
  `json.npkg` and `web.npkg`, each built around a module of the
  package's own name — `http.npkg` also carries the submodule
  `http.client`, and `web.npkg` also carries the eleven submodules
  listed in §3.9.4.

A missing dependency is reported in one shot, listing every directory
searched:

```text
Runtime error: nloader failed:
  module 'lib' not found (searched: <dir>, ...)
```

Check first whether `-I` and `NLANG_PATH` cover the directory holding
the dependency.

## Default output locations

Without `-o`, the artifact location depends on the form:

- **Single-file forms** (`ncc <source.n>` / `ncc build <source.n>`):
  written to the **current working directory**, named after the source
  file stem — not next to the source. Think of this first when the
  artifact seems missing.
- **`-p` forms** (`ncc -p <nproj>` / `ncc build -p <nproj>`): written
  **next to the .nproj**, the archive named after the project (the
  artifact is a `.npkg`); the success line shows the artifact's full
  path in this case.

The .nproj's `outputDir` attribute redirects the artifact: a relative
path resolves against the project file, an absolute path replaces the
output directory outright.

## Multi-source projects (.nproj)

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Project name="hello_project">
  <Sources>
    <File path="main.n"/>
    <File path="utils.n"/>
  </Sources>
</Project>
```

`name` is the output module name (defaults to the file stem),
`outputDir` optionally redirects the `.npkg` (relative to the project
file), and `File` paths are relative to the project file's directory.
See `examples/hello_project/` for a complete example.

## Project dependencies and the lock

A `.nproj` can declare a version and dependencies, leaving resolution
to [npkg](npkg.md):

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Project name="app" version="1.0.0">
  <Sources><File path="main.n"/></Sources>
  <Dependencies>
    <Dep name="libfoo" range="^1.0.0"/>
  </Dependencies>
</Project>
```

A project that declares `version` gets an identity manifest embedded
into its `.npkg` as the `package.manifest` member (the format is
chapter [29](../specification/formats/29-npkg.md)). A project that
declares `<Dependencies>` must compile against the `nlang.lock` written
by `npkg install`: ncc consumes the lock, it never resolves and never
touches a registry. A missing lock, a lock whose recorded dependency
hash does not match the current `.nproj`, or a missing store file all
fail before compilation starts, with the error pointing at
`npkg install`. Once the lock validates, each package's store directory
enters the `project packages` import-search layer, and imported
dependencies resolve from the store.

A project without `<Dependencies>` ignores any stale lock beside it.

## Library search paths

Imported modules are looked up across an ordered set of directories.
At compile time, all source matches are considered first; when no source
supplies the module, ncc searches loose `.ncu` images and library-package
member tables. The directory order is: `-I` entries, the `.nproj`'s
`<ImportPaths>`, the locked packages' store directories (the
`project packages` layer, filled by lock validation), the source or
project directory, `NLANG_PATH` (`;` on Windows and `:` on POSIX), and
finally system defaults such as the standard-library directory.
Duplicate directories keep their first occurrence. Within the artifact
arm, earlier directories win; source still has priority over artifacts
across the whole path. A store package outranking a same-named
standard-library package is deliberate: the lock holds exactly the
resolved closure, so it should shadow what ships with the toolchain.
The same directory set keeps serving the run time for dependency
loading (`.ncu` files and `.npkg` members) and native dynamic-library
loading. `--verbose` (short form `-v`) makes ncc print this resolved
ordering (each line annotated with its layer, e.g. `(-I)`,
`(project import paths)`, `(project packages)`, `(local directory)`,
`(NLANG_PATH)`, `(system)`) before compiling.

A `.nproj` can persist search dirs under `<ImportPaths>` (paths stored
relative to the project file):

```xml
<Project name="app">
  <Sources><File path="main.n"/></Sources>
  <ImportPaths><Dir path="../libs"/></ImportPaths>
</Project>
```

A mixed library's native host library (§7.5) packs into the archive
under `<Natives>`:

```xml
<Project name="mylib">
  <Sources><File path="mylib.n"/></Sources>
  <Natives><Native path="nlang_mylib.dll"/></Natives>
</Project>
```

`Native` paths resolve relative to the project file's directory,
like `File` paths. The library rides the `.npkg` as a native member
(§28.3): no import resolves to it — imports see the unit members
only — and at run time it is extracted to the package cache before
loading (§28.5), so consumers need neither the library file nor a
search-dir entry for it.

For the full six-level order, `native` libraries and graphical
configuration in nide, see
["Packages and Import Search"](../specification/03-program-structure/packages.md).

Run `ncc --verify main.n` to check function contracts and assertions. Use `--strict --policy checks.xml --format=json` to check protected targets during continuous integration.

## Verifying functions

Verification requires Z3. Supply the executable path with `--z3` or put its directory on PATH. Ordinary compilation does not require Z3. Use `--timeout-ms` to set the per-query timeout in milliseconds, which defaults to 5000. Verification analyzes source without running the user program.

Keep the accepted source and independent examples in a trusted location. This policy protects a function named identity that returns its input. The baseline path is relative to the policy file.

```xml
<verification baseline="accepted.n">
  <target name="Int32 identity(Int32 x)">
    <example name="zero" inputs="0" expected="0"/>
  </target>
</verification>
```

Run `ncc --verify --strict --policy checks.xml --format=json main.n`. Separate example arguments with spaces in parameter order. Omit expected for an input that should be rejected. Strict comparisons require a scalar return value. Copy the exact target name from `ncc --verification-index main.n`, including the parameter names and types. Overloads have distinct signatures. For example, `Int32 identity(Int32 x)` and `Long identity(Long x)` select different functions.

A policy target drafted by an artificial intelligence (AI) assistant can carry `pending="true"` to mark contracts and examples that nobody has independently confirmed yet. Strict mode reports such a target as a `MissingProperty` check and blocks the merge gate; it never counts as a pass. Without strict mode the attribute has no effect. The only accepted values are `true` and `false`.

The JSON report groups observations under `functions`. Each group has a `function` signature, a `conclusion` and a `checks` array. A failed check makes the conclusion `defective`. Other blocking results make it `incomplete`. Otherwise it is `passed`. An unsupported construct no longer stops the function: its check is reported as `Unknown` with the construct named, later obligations stay `Unknown`, and a failure already found still makes the conclusion `defective`. Each check identifies the initiating `target`, the checked `function`, a stable `category`, a readable `message` and the source location. A callee may appear under more than one target. `totals` counts checks by status, including repeats. Use `gate` for the overall result.

When the verifier consumes a contracted function, it reasons from the contract: `requires` is checked at the call site, and `ensures` is assumed along the path when the callee has no body to walk. The JSON report lists such trusted dependencies per call site in the `trusted` array, with the caller, the callee, the location and the consumed clause texts; `trustedCount` holds the total, and the text format prints `Trusted` lines only when the list is non-empty. A function with a body and no contract does not appear there, because its body is inlined and proved at the call. The math scalar faces and the containers' `length` faces carry the first contract batch, and packaged modules (format 2.38) ship these contracts in their summaries to consumers without the source files.

In the JSON report, gate gives the overall decision. Each item in checks identifies the target, function, property, location, path and candidate values. Integer values are decimal strings. MayWrap indicates possible machine integer wraparound. Missing targets, removed properties, contradictory preconditions, unsupported operations, timeouts and tool errors cause a nonzero exit code.

In the NLang editor, right-click to fold contracts or open a verification report.

Run the following command from the source directory. Save the report beside the source so relative paths resolve correctly.

```sh
ncc --verify --format=json main.n > checks.json
```

In NIDE, save the project and its sources. Keep ncc beside NIDE and make Z3 available on PATH. Right-click the entry file and select **Verify Saved Project**. The editor runs standard verification for the project files in the background. For a standalone file it checks only that file and the standard library. Double-click a diagnostic to open its source. Close the window to cancel. If an input changes, save or reload and verify again. Run strict checks separately.

To inspect an offline report, open the saved source in the editor. Right-click and choose **Open Verification Report**, then select a check, related clause or branch. Each row shows the property, status, reason, input values and path when available. A jump expands hidden contracts. Missing locations and references to other files cannot navigate in the active tab. Regenerate the report after edits because line numbers refer to the verified revision.

Open either ncc JSON or a project record. Each row includes the gate and mode. Select a conditional assumption to inspect its location and invalidated fields. NIDE checks report structure and consistency. It cannot authenticate the report or detect source edits. Run project check again after changes.

**Fold Contracts** hides single-line `@requires` and `@ensures` declarations on separate lines. **Expand Contracts** restores them. Editing also restores hidden lines. Viewing a report does not invoke Z3.

Verification checks null references and bounds on reads from stable one-dimensional integer arrays.

Use short-circuit guards before calling `length()` or reading an element. For example, `a != null && i >= 0 && i < a.length() && a[i] == 7` checks the receiver before the length and the index before the read. Replacing `<` with `<=` admits the invalid index `a.length()`.

The bounds check matches the runtime index domain: negative indexes count from the end, so the valid range is `-a.length()` through `a.length() - 1`. A guard such as `i >= -a.length() && i < a.length()` therefore verifies as well.

For an `int[]` parameter, the report uses `array_nonnull` and `array_bounds` for these checks. Model values include `a.present`, `a.length` and observed elements. In standard mode, only direct reads in the function body are supported. Array writes, local array aliases and calls that could change the contents block verification.

The verifier checks interface promises against implementations in the same source unit.

Run `ncc --verify` on the source containing the interface and its implementations. Each implementation must meet every applicable interface contract. A method without annotations inherits the promise. An explicit scalar contract must accept all inputs permitted by the interface and preserve its guarantees. The verifier also checks the body. Incompatible promises from two interfaces can therefore fail at the same method.

A parameterless observation such as `remaining()` must return a read-only scalar expression. In an inherited postcondition, `old(remaining())` reads its entry value and `remaining()` reads its value at return. A getter that writes state, calls another function or has multiple statements blocks verification. The check covers the implementation set in this source unit. It cannot certify unknown implementations loaded later.

Class verification checks construction, invariant restoration and changes to field writes.

Place `@invariant(0 <= pos && pos <= size)` immediately before a top-level class. The constructor must establish the condition without assuming it. Verification assumes it at method entry and checks it at each normal return. A subclass must preserve the inherited condition. Verification also checks inherited method bodies against the stronger subclass condition.

An observation can return a scalar field or an expression using field addition and subtraction. In a postcondition, `old(remaining())` uses the field values at entry. A local alias initialized from `this` shares the receiver state. Other alias sources and calls with unknown effects block verification.

Use a qualified method name such as `<target name="Buffer.Bool skip(Int32 n)"/>` in a strict policy with an accepted baseline. The verifier compares the fields written by the two bodies, including writes through a receiver alias. Writing an additional field fails the `write_scope` check even if all return values still satisfy the interface. This comparison requires an explicit class invariant and a method body. Changes to protected clauses require review.

Verification follows concrete generic returns and known expression callbacks. Project checks invalidate stale evidence when sources or tools change.

Use `ncc --verify --dependency lib.n --format=json main.n` to analyze source units together. Repeat `--dependency` for additional units. Public contracts are checked against the implementations in this set. The verifier can follow a concrete generic function with a single expression return and a known expression lambda passed as a callback. Captured scalars use their values at the call. Unknown targets, recursive callbacks and block lambdas are unsupported.

From the repository root, record evidence for a dedicated directory of source files with the following command.

```sh
python tools/verify_project.py record --root sample --entry main.n --ncc path/to/ncc --z3 path/to/z3 --summary proof.json
```

Replace `record` with `check` to compare the source inventory and tool fingerprints, then verify again. Adding a new implementation, editing a dependency or removing a source invalidates the previous summary. Review changes and record a new summary only after verification passes. The tool uses all NLang source files under the root as one compilation unit set. It does not certify dynamically loaded code or consume contracts from compiled imports.
For multiple sources, the JSON `summary` lists declarations, contracts, call sites and implementation relationships. Use `import lib;` and `lib.helper(x)` to call a free function in lib.n in the same source set. Indirect calls may have a null static target. Checking regenerates and compares this summary. The summary alone cannot establish a proof.

### Conditional verification at NVM suspension points

```sh
ncc --verify --assume-nvm-boundaries --format=json main.n
```

The default verifier rejects unmodeled external calls. This option recognizes standalone calls bound to the NVM intrinsics `thread.yield();` and `thread.sleep(1);`. Sleep requires a nonnegative int literal. A matching user function name is insufficient. The option cannot be combined with `--policy` or `--strict`.

Suppose a receiver field equals 7 and you copy it to a local scalar before suspension. The copy still equals 7 after resumption. Read and check the field again before using its current value, even through an alias. Entry snapshots retain their meaning. Reacquiring a lock does not restore the field.

An annotated `while` can hand off control on a back edge even without an explicit yield. For methods with modeled receiver fields, `nvm.loop.backedge` marks the loop site, not an observed scheduling event. Fields receive fresh values at the arbitrary iteration head. After cleanup on a normal or `continue` back edge, the verifier refreshes them again before checking preservation and decrease. This conservative abstraction can lose entry facts even for zero iterations. A `break` or `return` does not add a back edge.

When receiver fields are in scope, unmodeled ordinary calls and unprotected exception construction produce `Unknown`. Recheck shared fields after the loop or save a local scalar copy beforehand.

Each entry in `assumptions` identifies the caller, site, symbol, backend, model version and invalidated fields. Proofs assume normal return, isolated scalar locals and interference only at the modeled suspension points and loop back edges. Do not rely on a proof if other scheduling points can interfere. The verifier does not prove correctness under arbitrary interleavings, infer lock protocols or trust arbitrary host native functions. Runtime checks stay enabled.

For `tools/verify_project.py`, pass `--assume-nvm-boundaries --nvm path/to/nvm` to both record and check. The tool compares the specified NVM file fingerprint and regenerated assumptions. It does not run the file or attest which runtime a deployment will use.

#### Checking the host files for io.hasInput

```sh
ncc --verify --assume-nvm-boundaries --nvm path/to/nvm --io-native path/to/nlang_io.dll --io-reference reviewed --format=json main.n
```

Independently review NVM, the native io library with its original registration and host callback, and the matching standard library. Keep separate read-only copies as `reviewed/nvm`, `reviewed/nlang_io`, `reviewed/io.n` and `reviewed/io.npkg`. Only the first two reference names omit platform extensions. Use actual platform filenames on the command line. Before and after verification, ncc compares the selected files and its standard library with the copies. Missing, empty, identical by file identity (including hard links), or byte-mismatched pairs block verification, as does a shadowing `io.ncu`.

With an explicit `import io;`, use a standalone `io.hasInput();` or assign directly to a local as in `bool ready = io.hasInput();`. The reported `nvm-io-v1` assumption allows scheduling during this `regBlocking` call. Each normal return produces a fresh unknown boolean. Saved local scalars survive, but recheck receiver fields through every alias. A positive observation cannot guarantee the next read. Calls in conditions, compound expressions, loops and exception handlers remain unsupported.

Pass the same four options to `tools/verify_project.py` for both record and check. It reruns verification and compares host and reference fingerprints. Keep files and paths immutable throughout verification and deploy the same combination with the original callback. The verifier cannot attest the reference origin or the library actually loaded at deployment.

#### Call effects, locks and arrays

`summary.effects` reports each function’s signature, location, `maySuspend` flag and possible shared writes. A call entry can suspend. Unknown dispatch and native targets allow arbitrary writes (`*`). Project checks recompute the graph, including recursive groups. Empty writes alone cannot authorize a call.

With `--assume-nvm-boundaries`, a closed class with an invariant can protect private scalar fields with one private `concurrent.Mutex`. Construct it once before publication, call `guard.lock()` before writing and release on every modeled exit, including `finally`. A recognized yield while holding the lock preserves protected observations. Acquisition and release discard them. The proof assumes the standard exclusive lock and checked writers. For a yield under the lock, inspect `protectedFields` in the JSON event. Each field lists the constructors and locked methods that write it. An unprotected write in any method, even an unused private method, prevents this stability claim. Loops in these classes, extra locks, deadlock and implicit runtime exceptions are outside this model.

`@assert` and loop `@invariant` can read an `int[]` parameter at a literal `int` index, for example `@assert(a[0] == 7)`. Establish non-nullness and bounds first. The NVM model accepts a single local alias binding outside loops and direct element writes. After writing `a[j]`, a read of `a[i]` sees the new value if i equals j and keeps the previous value if the indices are known to differ. If equality is unknown, both outcomes must be considered. Other array parameters lose their element facts because they may alias the modified array. To check a variable index, read the element into a local before the assertion. A suspension or loop back edge discards element facts while keeping fixed lengths and local references.

For strict project verification, pass `--strict --policy path/to/checks.xml` to both `record` and `check`. Keep the baseline outside the project source root. The policy and baseline are fingerprinted alongside the compiler, solver and project. NVM assumptions cannot be combined with strict mode. JSON includes `mode`, `assumptions` and `assumptionCount`. NIDE labels conditional reports separately and rejects incomplete passing reports. Regenerate older records before use.

#### Auditing the verifier

From the repository root, run the fixed probes with Python 3.13. Use a new JSON filename for every report.

```sh
python tools/verification_audit.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --output first.json
python tools/verification_audit.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --against first.json --output second.json
```

Use matching ncc and nvm versions. Each run uses the local probes. A comparison never runs code from the previous report. Use `--allow-build-change` only with `--against` to compare different compiler and runtime builds while keeping the solver, library files, platform and budgets fixed. The audit checks expected failures as well as successes. Exit zero means the observed outcomes matched the expectations. A baseline cannot certify a project or establish which source built the binaries.

#### Replaying a differential test

Run a bounded scalar sample set with the same tools as the audit. Use the reported zero-based index to regenerate one case with the same generator version, Python version and seed.

```sh
python tools/verification_differential.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --seed 42 --count 16 --output run.json
python tools/verification_differential.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --seed 42 --index 10 --output replay.json
```

The first ten cases cover fixed boundaries, followed by seeded combinations. The tool compares an independent integer calculation, the observed NVM value and the verifier's decision on a true or deliberately false postcondition. It keeps the original case even if a discrepancy cannot be reduced. A mismatch, an inconclusive observation or a tool change causes a nonzero exit. A match covers only the generated input.

#### Predict the impact of an edit

Run the first command before editing the project and the second after saving. Use a new output file each time. The tool includes every `.n` file under the root.

```sh
python tools/verify_impact.py --ncc path/to/ncc --z3 path/to/z3 --root project --entry main.n --output before.json
python tools/verify_impact.py --ncc path/to/ncc --z3 path/to/z3 --root project --entry main.n --against before.json --output after.json
```

`prediction.candidates` lists ordinary verification targets expected to keep the same result. For example, changing a helper invalidates its callers while an independent function can remain a candidate. A change to a contract, the compiler or the solver discards the prediction for the entire project.

Each run invokes full standard verification. Read `full.gate` for its decision. A blocked run, a disagreement or a tool error returns a nonzero exit code. The baseline cannot skip checks. To inspect bindings alone, run `ncc --verification-index project/main.n --dependency project/lib.n`. Its JSON contains no verification decision.

#### Interactive verification preview

Keep the following process running while editing a project.

```sh
python tools/verify_preview.py --root project --entry main.n --ncc path/to/ncc --z3 path/to/z3
```

Enter `check`, save your edits and enter `check` again. Each line of JSON lists the targets checked this time in `fresh` and those reused from the previous run in `reused`. Read `reason` for the decision. Inspect `functions[].checks` for a blocked run and `reason` for an error. Preview results do not provide a verification gate. Run the project's required checks independently.

Enter `clear` to discard the record or `quit` to exit. Ctrl+C cancels and exits. The process keeps only the last eligible standard result, with a default limit of 128 targets and an 8 MiB serialized size limit. Use `--capacity 0` to disable reuse. Location changes, unresolved dependencies and recursion trigger rechecking.

#### Inspect and replay counterexamples

The first command verifies the current source. The second also permits compiling and running a replay program. Use it only with trusted source.

```sh
python tools/verify_counterexample.py --source example.n --ncc path/to/ncc --z3 path/to/z3 --output model.json
python tools/verify_counterexample.py --source example.n --ncc path/to/ncc --z3 path/to/z3 --output replay.json --replay --nvm path/to/nvm
```

Read `findings` for the target, location, branch decisions and values. A solver witness alone is `model_only`. An observed NVM return value that violates the postcondition is `reproduced`. An inconclusive check is `unresolved`. Replay cannot clear a blocked result. See `full.gate` for the decision.

Replay supports a single function taking and returning an int, with one simple result comparison, an optional argument comparison and an optional early return in an if block. Each run tries at most two witnesses. Inspect `reason` if replay is unavailable. Choose a new output file for each run.

#### Engineering pilot

From the repository root, run the fixed pilot with Python 3.13. It keeps the originals, writes traced contracts only into a temporary directory and refuses to overwrite a report.

```sh
python tools/verification_pilot.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --output pilot.json
```

Each run uses standard verification without boundary assumptions. The report lists every goal with its property, status and cost, and separates positive goals from mutually exclusive controls. Exit zero means all expected outcomes matched. Exit one means a goal expected to verify was blocked; exit two means a structural problem such as a missing target, changed inputs, an exception or a control that did not fail. Undecided goals stay listed and are not counted as detected counterexamples.

#### Acceptance benchmark

From the repository root, run the fixed acceptance benchmark with Python 3.13. It writes a new JSON report and never reuses an existing file.

```sh
python tools/verification_acceptance.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --output acceptance.json
```

The benchmark measures cold verification, unchanged reuse, a leaf edit, a contract edit and a tool replacement on a fixed sample, and checks strict verification separately. `decision.preview_default` is `on` only when the unchanged hit rate reaches 99%, the leaf-edit latency reduction reaches 90%, no stale success appears and strict verification passes. Otherwise reuse stays opt-in. `peak_memory_kb` is `null` when the environment cannot measure child-process memory.

## Trust boundary

How far a verification conclusion can be trusted is fixed by the
following boundaries.

Every verdict in the `checks` rows comes from the Z3 solver running on
the local machine; verification depends on no cloud service and never
sends the source anywhere. Function-level conclusions and the overall
`gate` merge those rows by fixed rules, documented in the
[verification guide](../getting-started/verification-guide.md).

Three kinds of content take no part in a proof; the report lists each
one:

- Standard-library units and declarations without a body (native,
  generic, bodyless) enter call sites as trusted dependencies, and the
  `trusted` list names the clause texts consumed at every call site.
  Imported modules carry fingerprint-checked contract summaries; on a
  fingerprint mismatch or corruption the call degrades to unknown
  rather than reusing an old verdict.
- The scheduler and io models introduced by `--assume-nvm-boundaries`
  are assumptions, not proofs; each appears in the `assumptions` list,
  and all runtime guards stay in place.
- Constructs the verifier does not know produce `Unknown`, with the
  construct and its site in the row's `category` and `message`; the
  obligations behind them are no longer judged hard and the overall
  conclusion is "incomplete" (exit code 2). The known expressiveness
  boundaries are in the [verification
  guide](../getting-started/verification-guide.md).

The default sweep reaches functions without contracts the same way;
"incomplete" is neither a defect nor a pass. Any specification change
to contracts, examples, or the verification target list is reported in
full by `--review`, and a non-empty report exits 1.
