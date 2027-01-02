## [0.17.6] - 2027-01-01

Merged the master line: the verification batches v0.16.31 to v0.16.35 (resident solver session, NCU contract summaries, default full sweep, AI review tools, contract expressiveness), npkg and the standard-library cleanup of v0.16.25 to v0.16.30, the tensor device line, the net fixes and the gate automation. Host ABI is 18 (device line 14 to 17 plus parkForIo return 2) and NCU format is 2.38 (Throwable class model plus contract summaries); images of older builds are refused. dev's exception and structured-concurrency line, async causal backtrace and negative-subscript unification are preserved.

## [0.17.5] - 2027-01-01

Throwable gains asyncBacktrace, the cross-task causal chain: spawn sites, join/get waiting sites and task-domain drain sites append stable entries when an exception crosses a task boundary, and FormatExceptionReport prints them as Async cause: lines after the cause chain. The chain travels on Cancelled and ExceptionGroup too, the embedding host exposes it as Exception::asyncTrace() and Cancelled::asyncTrace(), and ndb adds Async cause lines to its throw stop. Array and string subscripts now count from the end uniformly (-1 is the last element, -len-1 traps) across element access, references, List get/set and mixed slices, and the verifier checks a negative index against the same wrapped coordinate, so a write and a later read at -1 and len-1 are the same element.

## [0.17.4] - 2026-12-30

Added ExceptionGroup and Throwable.suppressed. Several unobserved task-domain failures now aggregate into an ExceptionGroup (a single failure stays raw); a parent that failed itself records child failures in its suppressed list, and a draining cancelled parent records them on the cancellation object. Cleanup-region and when-filter replacements keep the displaced exception in suppressed (and in the cause chain), and reports list only out-of-chain entries under Suppressed:.

## [0.17.3] - 2026-12-30

Spawn is structured by default: a child belongs to the task domain of its creating context, and a context — main included — drains its children before it ends. An unobserved child failure is adopted by the parent; a failing or cancelled parent first cancels its children and then ends with its original outcome; cancelling a draining parent cancels its subtree. thread.detach removes a child from the domain, and joining self or an ancestor is rejected.

## [0.17.2] - 2026-12-30

Cancellation now reaches parked synchronization primitives and IO. thread.cancel/Future.cancel accept a target parked on Mutex, Semaphore, Channel send/recv, or io.parkForIo; an uncommitted wait is cancelled, while an already committed handoff (mutex ownership, semaphore permit, channel value or close outcome, successful IO syscall) completes first and cancellation lands at the next safe point, so no lock, permit, value, or claim is lost. The native parkForIo ABI (version 14) gains return code 2 = cancelled/do not retry, handled by the io and net modules with claim cleanup.

## [0.17.1] - 2026-12-30

Introduced the Throwable root: Cancelled is a direct sibling of Exception, so catch (Exception) never swallows a cancellation while catch (Throwable) and catch (Cancelled) observe it. Cooperative cancellation delivers one Cancelled object at the target's entry and loop safe points and wakes timer/join parking; thread.cancel/isCancelled and Future.cancel/isCancelled expose it. An escaped Cancelled is a cancelled terminal, not a failure, and main exits 130. All exception constructors now take a Throwable cause.

## [0.16.35] - 2027-01-01

The verification theme closes with the pilot the master design reserved for this step: an AI agent wrote contracts, assertions and loop invariants for a fixed, digest-pinned batch of fifteen uncontracted functions across eight files - scalar arithmetic, foreach aggregation, all four switch families, object fields, string construction, container and path faces, a mutex counter and a web middleware - blind to any existing contract text, six verify attempts per sample at most, every claim measured and every stuck point classified into language-expressiveness versus agent-capability failures. Three of fifteen main goals verified (square with the overflow bound 46340 the agent had to find itself, classify branch mapping under a bounded requires, isAbsolute empty-path specialization), sum null precondition and extension loop-entry goal verified as obligation-level highlights, and twelve samples blocked - all twelve on the language side, none on agent capability, against a grammar that has no quantifiers or aggregation predicates, no old-value reference, no receiver fields or method calls (and instance methods are not file-level verification targets at all), no string element reads, switch discriminants modeled for integers only, and foreach limited to literal-length rank-1 iteration. Six reverse controls pin the discipline: the three verified goals refute under mutually exclusive postconditions while the blocked family keeps its undecided verdicts - a wrong contract behind an expressiveness wall is as invisible as a right one, which is exactly why the contract-diff review face exists. The evaluation standing question lands with recommendations: quantifiers (or specification-function aggregation) first, old-value reference second and cheap, lemmas deferred - no sample showed a proof-path wall expressiveness could not explain - and the direction caveat stands: the upper half of the ladder was chosen along known blockers by design, the executor knows the verifier from the inside, so the record claims only direction. The batch suite (check_ai_pilot.py) re-runs all fifteen samples and six controls against live ncc with every pinned digest asserted unchanged before and after.

## [0.16.34] - 2027-01-01

Verification's second batch closes: reference values and arrays became proof subjects, clauses gained expressive arithmetic and calls, statements and loops joined the obligation set, and the unmodeled surface settled into honest undecided verdicts. Objects, strings, enums and containers now reason as whole values — a created object's fields live in a per-field content map read and written like array elements with the minted reference as the row index (identity rides the creation numeral, two creations are distinct, an alias assignment shares one row, and a constructor body inlines with `this` routed to the new object), reference formals enter as abstract inputs their callers can assume but not invent facts about, strings compare and derive lengths through one staged contract while their insides stay opaque, and local array creation covers literals, `int[n]` and `int[,]` with element reads, writes and sum properties — while a reference of unknown origin keeps only its declared shape and every obligation depending on it reports undecided rather than manufacturing a counterexample. Clauses accept multiplication, division and modulo (total on the proof side; the divisor fault stays a body-level fact the exception model carries), array length relations with null comparison, and calls on pure expression functions, with the purity judgment living in one place — body, non-native, non-generic, no reference formals, one return, an expression that calls nothing — so an impure helper in a clause is a configuration error, never a per-site guess. Statements complete the shape: `for`, `foreach`, `switch` on integer discriminators, nested loops and calls inside loop bodies all generate obligations — invariant entry and preservation goals, measure nonnegativity and decrease, break and continue routed by the innermost loop's edge set, and the NVM receiver refreshed at the loop head and on every back edge — with string and float discriminators honestly undecided, and the standard library's string and container faces (`length`, `substring`, `charAt`, `indexOf`, `toInt`, `add`) carry contracts consumed as clause interfaces under the two-tier rule, so callers prove index ranges and length relations (`substring` in bounds, `add` grows the length by one) while out-of-bounds misuses still refute. One runtime defect the binding work exposed got its own fix before the features landed: the staged-slot reserve for `substring`/`indexOf`/`toInt` was gated on the invoke having no callee, so sec4's face-method binding silenced it while the emitter and the peak-depth walker kept it by name — a one-argument substring defaulted its end slot one past the claim area and clobbered the enclosing assignment's object slot; the reserve now mirrors its twin unconditionally and the three consumers share one staging predicate. The expressiveness push ends in a verdict-vocabulary change: a construct the verifier does not model — native and lock-protocol calls, float arithmetic, writes through array parameters — reports `Unknown` with the writing and its site on the row instead of `Unsupported`, later obligations stay undecided, `Unsupported` survives only for internal invariant breaks, the census retires its unsupported counter at zero (75 before, 131 undecided rows across named families now, crashes zero, errors unchanged at the corpus's inherent 14) while gaining the unknown family buckets, the merge gate is untouched (Unknown still blocks claiming, exit codes unchanged), the pilot tool maps the new status into its stable v0.16.33 vocabulary, and the manual and verification guide state the merged vocabulary and the true post-batch limits. The Release default-sweep timing recheck runs on the stamped tree against the 97-second ceiling pinned by v0.16.32.

## [0.16.33] - 2027-01-01

Verification gained the tooling an AI assistant needs to work on contracts without a human re-reading every report. `ncc --verify --policy p.xml --review` turns the policy-mode comparisons into one specification-diff report: a strengthened precondition, a weakened postcondition, an excluded or conflicting example, a removed protected property or a contradictory precondition each become a named review entry with the underlying evidence row and the callers affected (the same call graph the verification index exposes), a non-empty report blocks the merge gate and exits 1, and a coverage gap — a policy target whose plan stays empty — blocks the gate on its own without masquerading as a specification change. `--repair-task` derives a written repair assignment from every Failed row that is not an idiomatic may-fail assert: the function, the failing property, the counterexample values, the source location and the exact original command line to rerun, so a counterexample keeps the run red with its task attached until the defect is fixed, while a repair that edits a contract is re-judged by the same rerun through the policy diff instead of passing quietly. The policy schema gains `pending="true"`: a target whose contracts and examples are an AI draft without independent grounding is refused by strict mode with a MissingProperty row ("pending example needs confirmation") and never counts as a strict pass, the attribute is inert without --strict, and tools/acceptance_harvest.py harvests acceptance-example candidates from the verification check scripts and the e2e corpus into policy XML example rows, each carrying a file:line provenance comment the tool verifies against the real test line before writing (3180 files scanned, 4 rows, the e2e leg honestly empty — its assertions are runtime behavior, not example tables). The agent-facing surface is an entry-only skill file whose four prohibitions (never weaken a contract to green a report, never route around a protected target, never treat incomplete as passing, never declare success over a standing counterexample) are each pinned to a rejection case the tool itself enforces, and ncc.md gained a trust-boundary section stating what a verdict depends on: solver-local Z3 on the same machine, trusted dependencies listed per call site with fingerprint-checked summaries, NVM and io assumptions listed as assumptions with runtime guards preserved, Unsupported constructs exiting 2 rather than 0. Project manifests compose with the review face through the same source list with no second code path, and the standard library now answers for its own contracts: --review over the tracked corpus face (101 files, 67 with reviewable bodies) reports zero specification changes, with the six empty-plan coverage gaps counted as gaps, not changes. The Release default-sweep timing recheck holds at 18.1 seconds wall for the 101-file corpus against the 97-second ceiling pinned by v0.16.32, unchanged solver behavior, no new obligations.

## [0.16.32] - 2027-01-01

Verification stops being an opt-in discipline and becomes the default reading of a source file. The default sweep verifies every namespace-level function with an analyzable body in the analyzed sources — contracts still add obligations, but they no longer gate targeting, so an unwritten contract can no longer hide an unwritten defect; class methods stay on their receiver-aware paths (the class-invariant surface and interface conformance already check them) and join the sweep with the object model, while faces without an analyzable body — bodyless, generic, native declarations, imported stubs — remain trusted dependencies. The report learns two-axis verdicts: each function concludes passed, defective or incomplete (未能检查完, no failures but unfinished), the overall gate and the exit code follow it (0 passed, 1 defective or refused configuration, 2 incomplete, 3 tool error), and the same honesty rules govern the sweep as governed policy runs — Unsupported constructs report once per poisoned path and never hard-judge the obligations behind them, so "incomplete" is neither a defect nor silence. Idiomatic failure separates from defect: an explicitly thrown exception and a runtime assert that may fail land in the report's possibleExceptions and possibleAssertFailures lists instead of marking the function defective, while a caught fault is proven away along the normal path — divide-by-zero, index-bounds and null-dereference faults joined the exception path model in the same release, so a catch of the matching type discharges the fault and a catch that cannot hold it (an unrelated type) reports as before. Multi-file projects verify without hand-listed dependencies: `ncc -p x.nproj --verify` reads the manifest as the source list (first source the entry, the rest analyzed dependencies — identical semantics to listing them by hand, so scope, sweep and index see the whole project without a second code path), with hand sources or dependencies refused rather than silently splitting the view NIDE shows, and the mode flag sits anywhere on the command line because the project spelling puts -p first. The user manual gains a verification guide (Chinese and English) that walks contracts, loop invariants, diagnostic reading and the two idiom lists with audited examples, and states what an AI assistant may change and may not. The acceptance workload answers for the default sweep: 471 obligations over the tracked corpus in 17.7 seconds wall against the 97-second ceiling pinned before implementation, with the crash the measurement exposed (a call through a func-typed local or field dereferenced a null callee in Invoke) fixed to reject honestly — the same WSL gate also caught a header include cycle the MSVC permissive lookup had masked, both now pinned by unit and end-to-end tests.

## [0.16.31] - 2026-12-31

Verification's solver traffic moved into one long-lived session per run: the preamble (types, background axioms, contracts) asserts once, every obligation is fenced by push/pop so assertions cannot leak between goals, counterexample values come back through get-model inside the same session, and the per-goal five-second budget keeps its meaning; a session that dies mid-run marks the remaining obligations as tool errors instead of reusing any stale verdict. The release configuration answers for the change: on the acceptance workload the cold start fell from 991 ms to 730 ms, 33 percent under the 1094 ms v0.16.22 baseline, with one solver process per run where the old scheme spawned one per obligation; the Linux side also stopped silencing the child-side pipe descriptors, so an instant solver fault now surfaces as a tool error instead of burning the full timeout into an unknown. NCU modules (format 2.36 to 2.37) now carry a contract summary section: every public function's full signature, clauses, blocking marker and shared-state writes, stamped at save with an identity quadruple and a per-record fingerprint over module path, name, signature, bytecode and clause payload, recomputed by the loader, with any mismatch, corruption or swap degrading that call to an unknown rather than a guessed verdict; imported stubs attach the summaries, the two reasoning paths (source-inlined and packaged) answer identically, and project verification snapshots fingerprint the imported .ncu and .npkg artifacts so a swapped package voids the record like a source edit. The first contract batch lands on the pure-computation standard library surface: the six math faces and the four length faces carry scalar requires/ensures written in the source files both build paths share. Faces with clauses but nothing to prove inside (native declarations, imported stubs) leave the target set and bind call sites instead, with the report listing every trusted dependency per call site alongside the consumed clause texts; a body-carrying face with clauses stays a target proven on its own while its callers consume the clauses. The acceptance timing workload exposed a pre-existing defect, fixed here: a call to an uncontracted body-carrying function used to bind a fresh unconstrained result symbol, so correct callers proved defective; the expand gate now inlines such bodies through the existing single-expression path, and the rule is two-tier, contracted callees consumed by clauses, uncontracted callees proved by inlining. The census report ships with the record (74 unsupported obligations, unbound_scalar 45 the dominant gap) as the scheduling basis for the next batch's expressiveness work. The package extraction cache now outranks every same-named loose file on the native-module search path. The tool entry points hand the cache directories to the loader as pinned dirs scanned ahead of the layered search path: the cache holds the closure loader's fingerprint-verified copies, while a stray file in the working directory used to answer first on Linux, where the build tree's own probe artifact sits exactly where ctest runs. The pkg_artifact_imports corpus caught the build-tree copy winning on WSL, and a unit test pins the precedence in NativeLibraryLoader itself.

## [0.16.30] - 2026-12-30

Completed the standard library's naming and coverage plan. The output pair retires its abbreviation names through a compile-time named retirement table — io.print and io.eprint are now printLine and eprintLine, the first package rows of the table that already carried the out marker and the forced-trio arm, so a miss on the old name names its replacement at compile time while resolved user namesakes never reach it — and the container size verb unifies on length(): Dict, Set, JsonObject and HttpHeaders answer length() and retire count() the same way, with the arity audit preserved by the swap. thread.failure becomes thread.getFailure (the package-table row joins it), and the tensor scalar arms take their full names scatterIntoScalar/assignIntoScalar in declaration, registration and resolver hard keys in one lockstep. fs gains three families: the lexical path family moves join into the package's first .n body and adds basename, dirname, extension, normalize and isAbsolute under the Go filepath rules — the backslash an ordinary character on every platform, one answer everywhere — while the native face adds the attribute pair createdTimeMs/accessedTimeMs (Windows reads the real creation moment; POSIX answers the inode-change and access times, the os.stat precedent), the never-raising isReadOnly, copy (no silent overwrite), move (atomic rename with a cross-volume copy-then-remove fallback), removeTree (recursive, a missing path a no-op, the empty path raises), listDirs mirroring listFiles, and the cwd/absolute pair: cwd the one non-blocking native, absolute rooting by isAbsolute so drive-form paths normalize alone — the ops matrix caught the first join-based draft double-prefixing exactly there. web's static mime typing composes its key from fs.basename/extension (the dotfile gate preserved, every backslash divergence ending in a table miss on both sides) while FormFile.tailOf stays deliberately — sanitizing client input must count the backslash and answer empty after a trailing separator — and FileStream's source comment now matches the runtime: mode is "r", "w" or "a", matched exactly, with "a" appending. The manual's naming page documents the surface notes (timeoutMs relative, deadlineMs absolute; the fossils named as fossils, with a compiler probe showing delete/new/ref reserved nowhere) and 23-http's del rationale stops claiming a keyword the reserved-word table never held. Verification: per-family targeted manifests, the full serial corpus at 2894 entries, the docs gate's three faces, and the retirement-table miss diagnostics observed live.
## [0.16.29] - 2026-12-30

Removed the compiler's process-global syntax-tree singletons: TheAST, the per-class mirror guards and the LLVM-orphan header are gone. Each ModuleBuilder owns its syntax tree for its whole lifetime; a current-tree slot mediates the runtime reverse lookups (InstanceOf, SnLiteralExpr::EvalByRTTI) and every compile-time tree query through one Current() interface; a CurrentTreeGuard scopes each entrance, Debug asserts guards die in reverse construction order with a contract-naming abort, and Release degrades point-for-point per the design's residual table -- an older guard's death drops the slot to the process-level empty fallback (FindNode misses answer null, Root() empty, twice-stable), the younger's death restores the older tree. The four builder entry points carry scoped guards -- BuildArtifacts runs the same-tree double guard through BuildUnitImages on every full build -- and the overlap defect that motivated the work is pinned by a committed witness that aborted red before the fix and passes with the pointer-identity probe; compileCrossPair retires the library builder before the consumer's guard takes the slot, the consumer binding the import from the sealed .ncu artifact, so cross-project merges hand over through artifacts instead of live trees. The whole suite runs green under AddressSanitizer with leak detection on -- the lifetime rework answers LSan with zero blocks -- and the end-to-end corpus holds the serial verdict set (2885 entries, 0 hangs, 1 environment exemption) across the promoted eight-shard face.

The end-to-end runner's staleness guard now judges native modules. The locator mirrors the loader's own search order -- executable directory, then eight walk-up levels, config-leaf probe before the plain native dir at each level, first hit per module, so the judged file is the one the VM would actually load -- and judges each artifact against its module's sources with an include-closure walk, vcxproj-refined on MSVC layouts and glob-fallback on ninja layouts. The refusal remedy splits by bound: "rebuild the nlang_<module> target" where a plain rebuild can act, "ninja -t clean nlang_<module>" forced where an incremental rebuild provably cannot (a Windows-only source on a WSL tree gives the rebuild no work to do while the artifact stays stale). The package check's build root derives from the same locator now, replacing a fixed dirname count that landed one level above the WSL build root and silently skipped the check there. The restoration also returns a lost jurisdiction: the tool guard's non-tool-source exclusion (src/native, src/tools/nide) had been dropped by an earlier rewrite that kept the docstring's claim -- native edits belong to the native guard, IDE binaries to the IDE tree's batch gate, and each guard's bound again equals exactly what its remedy fixes.
## [0.16.28] - 2026-12-28

Removed the load-sensitive wall-clock signature from the end-to-end suite's verdict, and promoted sharded execution to the default run. The sharding tool now takes its default from the runner itself — the full default tour, families bundle plus examples pass, materialized pass by pass under scope names — a distinction the first promotion A/B caught when a families-only default silently judged 46 fewer rows; an ambient manifest override without --manifest is refused instead of silently narrowing that front door, both run modes collect red legs through one shared path, and macro argument-count mismatches are hard errors on MSVC now too (/we4002 /we4003) — the face that once warned and shipped them. The tool also gained a --config pass-through; its promotion A/B, run with the pre-rewrite tool on both acceptance faces, held the verdict sets equal at eight shards on Windows and four on the CI-shaped WSL face, the faces' live runs then exercised the shipped run mode, and the shipped ab mode itself later proved the same equality live on Windows — 2885 entries, serial full tour against eight shards. The GitHub Actions workflow's e2e step and the WSL check script now run through it. The ping stress corpus asserts on a native missed-wake counter instead of the load-sensitive wall-clock signature: for a ping that carries a deadline, the wait loop counts a waiter that reached a done record with no ack byte reaching it after its park ran to the deadline, while a broadcast-woken waiter that merely loses the drain race stays microseconds late and is not counted; a deadline-free ping (timeoutMs 0) has no anchor and counts every empty re-entry. The counter is exposed as net.pingWakeOverruns, with the machine-unhealthy arm leaving through the runner's skip sentinel. The last tool self-test registers under ctest, closing the registration ledger, and the net e2e Linux roadmap row settles on the recorded evidence of the v0.16.26 leg.

## [0.16.27] - 2026-12-27

Converted the compiler's internal memory management to smart pointers and closed the standard library large-file split by measurement. Parse trees and local descriptors, builder error paths and synthesis windows, the registries, the logger, the translation-unit list and the LLVM meta module are now unique_ptr-held, the tensor call plan leaves its factory owned, and the invoke parameter view handle dies with its node, under the doctrine that holders carry smart pointers and borrowers see raw pointers, with zero behavior change. The sanitizer census over the converted tree shows the conversion's target leak families gone with no new families, and the split closure measures regex.n and web.n as single strongly connected cores that stay undivided, leaving no unpinned standard library file over 500 lines. Verification fixtures follow the override rule with the CI-only test defects repaired and the array bounds goal following the VM wrap domain, the VM includes `<exception>` directly for std::terminate and std::current_exception, and the e2e failure-detail runner's transient probes are exempt from the registration guard. The deferred settlement then closes the four registered debts: the SSE2 tail overread on element counts that are not a multiple of four now loads one whole group and widens its upper half instead of a second load past the buffer, the same idiom repaired at both call sites with tail shapes regressed at every layer; the docs pytest gate stands on its own NLANG_DOCS_TESTS option so all four faces check spec anchors instead of one, its site-pipeline cases skipping on the pinned docs environment's absence rather than on the platform; the ASan tree runs the whole suite green with leak detection on after settling the scanner's union-punning delete, the throwing-factory synthesis windows and the executor's residual device-mirror sweep, closing the leak census with no surviving families; and six source-size debts are paid by extraction and split, leaving the size guard green on every face with its exemptions deleted and GitHub Actions running it again instead of excluding it.

## [0.16.26] - 2026-12-27

Cleared the package manager's five deferred items and added the Linux CI leg. npkg list's missing-lock error points at install, the reserved-key duplicate failure is bounded to versioned archives, ParseManifest rejects stray Manifest attributes and a second Dependencies block, non-ASCII bytes stay outside package names, and the narrowing docstring drops its stray equals sign. CPack builds a portable TGZ and a DEB from the same install rules, and a GitHub Actions workflow runs configure, build, ctest, the e2e corpus and packaging on every push, with the live ping e2e rows gated on the unprivileged DGRAM ICMP grant. Module-scope retired direct initializations now report the named retirement diagnostic, and the TCP connect verdict no longer misreads the in-progress sentinel as a failure.

## [0.16.25] - 2026-12-26

Added the package manager npkg: versioned projects embed an identity manifest in their .npkg, npkg publishes to directory-tree registries (immutable versions) and installs the greedy dependency closure into a per-project store with a lock. ncc project builds consume the lock through a new "project packages" search layer and refuse a stale or missing lock; nvm runs artifacts out of process with --lock. Container format 1.2 adds the manifest member kind.

## [0.16.21] - 2026-12-29

### Fixed

- A subscript over a base whose type never resolved rejects with the standard base-kind wording at the expression-resolution entry instead of crashing inside the element bind. A failed function signature (an unresolved return type) stops the signature, so the later parameters are never typed, and reading such a parameter through `[]` used to walk the null type into `ArrayInstantiationElem`'s unguarded kind read — the access violation behind the standalone compiles of `stdlib/regex/charset.n` and `stdlib/web/form/body.n` (`ncc build` and `ncc --verify` alike). The single-caller bind helpers' own null guards converge to the one entry judgment point. Regression: `tests/test_compiler/test_subscript_unresolved_base.cpp`; a 14-form mutation corpus and the full tracked-source scan (101 files) produce only diagnostics.

## [0.16.20] - 2026-12-25

Registered the remaining 23 verification check scripts as ctest entries, with Z3 lookup, explicit skip verdicts, Debug timings and slow-set classification.

## [0.16.19] - 2026-12-25

Added an integration acceptance benchmark that measures interactive verification reuse, confirms strict verification remains independent, and keeps reuse opt-in unless the measured hit rate and latency reduction meet the thresholds.

## [0.16.18] - 2026-12-25

Added an engineering pilot that applies fixed contracts to repository samples in temporary copies, reports verified, unsupported and control outcomes with costs, and rejects missing targets, changed inputs, timeouts and mismatched negative controls.

## [0.16.17] - 2026-12-25

NIDE can verify saved projects in the background, locate diagnostics and withdraw stale results when inputs change.

## [0.16.16] - 2026-12-25

Held-lock diagnostics now list constructor and locked writes for each protected field. An unchecked writer prevents a stability claim.

## [0.16.15] - 2026-12-25

Under explicit NVM assumptions, writes preserve known values at provably distinct indices of the same array.

## [0.16.14] - 2026-12-25

Added counterexample reports with model values, branch decisions and optional NVM replay for simple integer postconditions.

## [0.16.13] - 2026-12-25

Added an opt-in verification preview that reuses eligible results in one process. Standard and strict checks still run independently.

## [0.16.12] - 2026-12-25

Added a compiler dependency index and a tool that predicts which verification targets an edit affects. Every prediction is checked against a full run.

## [0.16.11] - 2026-12-25

Added bounded differential tests for integer programs, replay by seed and index, and reduction of reproducible mismatches.

## [0.16.10] - 2026-12-25

The verification audit runs fixed positive and negative probes and compares their obligations, assumptions and VM observations across builds.

## [0.16.9] - 2026-12-24

For strict project verification, pass `--strict --policy path/to/checks.xml` to both `record` and `check`. Keep the baseline outside the project source root. The policy and baseline are fingerprinted alongside the compiler, solver and project. NVM assumptions cannot be combined with strict mode. JSON includes `mode`, `assumptions` and `assumptionCount`. NIDE labels conditional reports separately and rejects incomplete passing reports. Regenerate older records before use.

## [0.16.8] - 2026-12-24

`@assert` and loop `@invariant` can read an `int[]` parameter at a literal `int` index, for example `@assert(a[0] == 7)`. Establish non-nullness and bounds first. The NVM model accepts a single local alias binding outside loops and direct element writes. A write forgets other elements and possible parameter aliases. A suspension or loop back edge discards element facts while keeping fixed lengths and local references.

## [0.16.7] - 2026-12-24

With `--assume-nvm-boundaries`, a closed class with an invariant can protect private scalar fields with one private `concurrent.Mutex`. Construct it once before publication, call `guard.lock()` before writing and release on every modeled exit, including `finally`. A recognized yield while holding the lock preserves protected observations. Acquisition and release discard them. The proof assumes the standard exclusive lock and checked writers. Loops in these classes, extra locks, deadlock and implicit runtime exceptions are outside this model.

## [0.16.6] - 2026-12-24

`summary.effects` reports each function’s signature, location, `maySuspend` flag and possible shared writes. A call entry can suspend. Unknown dispatch and native targets allow arbitrary writes (`*`). Project checks recompute the graph, including recursive groups. Empty writes alone cannot authorize a call.

## [0.16.5] - 2026-12-24

With a reviewed NVM and io library, the verifier can model io.hasInput as a possible suspension returning an unknown boolean. Project checks reject changed host evidence.

## [0.16.4] - 2026-12-24

The opt-in NVM verifier now invalidates receiver fields at loop back edges, including continue after cleanup. Project checks reject evidence from the older scheduler model.

## [0.16.3] - 2026-12-24

The compiler uses Bison GLR to resolve competing parses. Regression tests check nested generic types, shifts, declarations and diagnostic locations.

## [0.16.2] - 2026-12-24

The proof assistant evaluation found no recurring unresolved targets in the available cases. The verifier and its dependencies are unchanged.

## [0.16.1] - 2026-12-24

Verification can model explicit NVM suspension points. Reports list assumptions and the fields that require fresh proofs after resumption. Runtime checks remain in place.
## [0.16.0] - 2026-12-24

The seventh double-line merge into master. The dev line's verification work through v0.15.14 (independent examples and contract baselines, the verification CLI, NIDE contract folding and verification reports, loop invariants, interface promises, class invariants, exceptional exits, and dependency summaries) and the tensor-simd line's 278 commits (the 0.14.1–0.14.32 device and language-surface line: CUDA backend and device dispatch, tensor syntax and operations, interpolation expressions, direct-initialization retirement, value semantics and signature-based dispatch, plus the 0.15.0 stamps and their f1–f3 fixes) enter master as one release. Their per-section details stay under the [0.14.25]–[0.14.32], [0.15.0], [0.15.0.f1]–[0.15.0.f3] and [0.15.6]–[0.15.14] entries. The merged wire minor is 2.36, the host ABI is 17 and the device ABI is 3.

## [0.15.0.f3] - 2026-12-23

### Fixed

- **Device copy error checks** — both `CopyBytes` enqueues and the
  staging-ring bulk path check `cudaMemcpyAsync` and route a failure into
  the sticky `DEVICE_FAULT` register; the scatter/scatterAdd zero-index
  arms use the per-cell copy kernel and return its status instead of
  reporting success unconditionally.
- **Cross-backend message unification** — the CUDA scatter/scatterAdd/
  div/oneHot messages use the host-side qualified names
  (`tensor.index.scatter:`, `tensor.index.scatterAdd:`,
  `tensor.kernel.div:`, `tensor.kernel.oneHot:`); the shared scatter raise
  helper takes the op name, so scatterAdd no longer borrows scatter's
  prefix.
- **Conditional deferred release for the staging ring** —
  `StagingRingEnsure` frees a retired slot group immediately when no rent
  is in flight (the previous behavior) and parks it in a delay queue
  otherwise; the last returning rent (`StagingRingReturn`, called on every
  `CopyStaged` exit, with the stream synchronize as the observation point)
  frees the parked groups. No device-wide synchronize.
- **One source for the backend diagnostic name** — the CUDA plugin spells
  its fault text from its own `NLANG_CUDA_BACKEND_NAME` constant (the
  plugin cannot see the host registry's `g_backend`).

- **Class-body direct-initialization diagnostic** — the scanner's
  two-token probe (`RetiredInitParenthesis`) routes `class C { Vec
  p(base.x); }` to a dedicated member arm and reports the retirement
  instead of a bare syntax error, with the grammar's accepted
  conflicts unchanged (78 shift/reduce, 51 reduce/reduce). Method
  declarations, qualified formal types and expression calls are
  untouched; uncertain shapes keep the historical parse.
### Documentation

- The stale "first direct-init argument parsed as a type" entries are
  removed from `known-limitations`/`common-errors` in both languages;
  `common-errors` carries the direct-initialization retirement instead;
  the construction spelling drops `new T(args)`; the minimal contract
  compiler e2e family lands in family 56 and
  `tests/verification/README.md` gains the post-v0.15.0 baseline; the
  roadmap records the concurrency hardening, full verification mounting
  and class-body retirement diagnostic.

## [0.15.0.f2] - 2026-12-23

### Fixed

- **Enum member explicit values are compile-time constants** —
  `tryGetConstantLiteral` grew into an integer constant evaluator
  (literals, negation, and the `+ - * / % & | ^ << >>` plus parentheses
  subset) and enum member values ride it: a call, a variable, a floating
  value, a division by zero or an out-of-`int32` result fails the whole
  declaration with `the value of enum member "..." must be a constant
  expression.` — no more silent zero with a stalled auto-increment.
  Constant-field default extraction shares the same fold surface.
- **Compound-assignment enum gate** — `op=` is checked as the expansion
  `x = x op e`, so `c += 1`, `c += Color.Green` and `i += Color.Red` are
  all rejected in both directions, reusing the enum-arithmetic wording
  with the real operator spelling (unary minus no longer prints `'?'`).
- **Type-name instance access, same-module and qualified** — a struct
  instance field through the type name (`Point.x`, `lib.Point.x`) now
  reports the receiver-object guidance exactly like a class field; the
  same-module form used to die in the backend and the qualified form
  silently wrote 0. The qualified class form gains the same gate.
- **Backslash before the interpolation opener** — `\${` reports
  `is not a supported escape; write $$ for a literal $` instead of a bare
  syntax error.
- **Struct-body direct-initialization retirement** — `struct S { Vec
  p(base.x); }` reports `direct initialization is retired`.

### Documentation

- §4.6.1 (constant explicit values, compound-assignment rejection),
  §4.7.1 (struct field receiver rule), §4.8 static-members note
  (instance fields in both spellings), declarations (struct-body retired
  form) and the string escape page (`\${` boundary) are updated in both
  languages.
## [0.15.0.f1] - 2026-12-23

### Fixed

- **Tensor view write addressing** — the scatter/scatterAdd family now
  addresses view operands through the view's own offset and strides: the
  value-semantics copy reads the view's affine cells, and the in-place
  arms write through the view's offset/stride (the CPU backend used to
  write an offset rank-1 view to the owner's first cell and missed the
  stride entirely). The CUDA side replaces the flat block copy with the
  existing per-cell copy kernel and scales the rank-1 write address by
  the view stride.
- **Broadcast value materialization in slice assignment** — a
  broadcast-compatible dense `[1,N]`/`[N,1]` value is materialized at the
  view's shape before the device write; the previous flat read ran off
  the value's buffer. The host arm now keys the decision on the shape,
  not only on contiguity.
- **Manual and stdlib wording** — §19.5.4 (both languages) and the
  `assignInto` comment in `tensor.index` now state the
  broadcast-compatible contract, matching the compound-assignment
  paragraph on the same page.

### Tests

- The scatter/scatterAdd view probes are promoted to e2e (offset, stride,
  offset+stride, in-place write, in-place accumulate); the slice-assign
  corpus gains real `[1,3]`→`[2,3]` and `[3,1]`→`[3,2]` stretches. Both
  the CPU and CUDA backends are green.

## [0.15.14] - 2026-12-23

Verification follows concrete generic returns and known expression callbacks. Project checks invalidate stale evidence when sources or tools change.

## [0.15.13] - 2026-12-23

Verification follows cleanup paths and checks decreasing measures for recursive calls.

## [0.15.12] - 2026-12-23

Class verification checks construction, invariant restoration and changes to field writes.

## [0.15.11] - 2026-12-23

The verifier checks interface promises against implementations in the same source unit.

## [0.15.10] - 2026-12-23

The verifier checks while loop invariants and optional decreases clauses.

## [0.15.9] - 2026-12-23

Verification checks null references and bounds on reads from stable one-dimensional integer arrays.

## [0.15.0] - 2026-12-22

Merge release: the tensor line (through 0.14.32) now carries the master
line's 0.14.0 type-member candidate batch, its dev-line audit, the master
0.15.2 function-contract and local-assertion surface (`@requires`,
`@ensures`, `@assert(condition);`; ordinary builds check names and types
without a solver), and the NIDE parameter navigation. Signature virtual
dispatch and the `override` requirement stay in force across the merged
tree.

## [0.15.8] - 2026-12-22

In the NLang editor, right-click to fold contracts or open a verification report.

## [0.15.7] - 2026-12-22

Run `ncc --verify main.n` to check function contracts and assertions. Use `--strict --policy checks.xml --format=json` to check protected targets in CI.

## [0.15.6] - 2026-12-22

Use `CaptureBaseline` to retain an accepted function contract and `AuditContracts` to check a new contract against it and independent examples.

## [0.15.5] - 2026-12-22

Tool authors can use `nlang::verification::VerifyCalls` for acyclic direct calls between scalar functions.

## [0.15.4] - 2026-12-22

Tool authors can pass a Z3 executable path to `nlang::verification::Verify` in `<nlang/compiler/Solver.h>` to check one function. Ordinary builds do not require Z3.

## [0.15.3] - 2026-12-22

Tool authors can use `nlang::verification::Generate` from `<nlang/compiler/Verification.h>` to inspect proof obligations for a resolved function.

## [0.14.32] - 2026-12-21

### Added

- **Signature virtual slots** — virtual dispatch is keyed by method name
  plus parameter types (with `&`/`const` qualifiers) and the method's own
  type-parameter count, not by name alone. A subclass may now add a
  same-name overload beside an inherited virtual method, and interface
  implementations pair by signature.
- **`override` modifier** — replacing an inherited virtual or abstract
  method, or implementing an interface method, requires `override`.
  Omitting it is an error, as is `override` with no matching target.
  `override` stays open to further overriding; `virtual override` is
  rejected as redundant. `override` on a static method, constructor,
  field, formal parameter, interface member, enum method or struct method
  is rejected. A bodyless `override` re-opens an abstract obligation.

### Changed

- **`override` is a reserved word.**
- Virtual method references (delegates) now carry the method name, its
  signature descriptor and its own type-parameter count, so overloaded
  virtual methods resolve by signature.
- Protocol calls (`toString`, `equals`, `getHashCode`) look up their own
  fixed signature, so a same-name overload cannot capture them.
- Interface completeness checks and abstract-obligation resolution are
  signature-keyed; an inherited concrete implementation satisfies a
  contract without being redeclared.
- Existing code that overrides a virtual/abstract/interface method must
  add `override`; the standard library and bundled examples are migrated.

## [0.14.31] - 2026-12-21

### Added

- **Structs render their fields by default** — a struct value now takes
  part in string coercion: `p.toString()`, `"v=" + p`, a `string`
  parameter, `io.print`, an interpolated string and a container or array
  element all produce `Name{field=value, ...}` in declaration order.
  Strings are quoted, enum fields show their member name, nested structs
  recurse, and reference fields render by their own `toString`. The
  struct stays plain data: no methods, no override.
- **`is` type test** — `expr is T` yields `bool` and never converts.
  Value types match only their own type; references match their class,
  ancestor classes, implemented interfaces and array element type plus
  rank; `null` matches nothing. `!` composes with the result. A value of
  an open type parameter cannot be tested, nor can an open parameter be
  the target.

### Changed

- **`is` is a reserved word.**
- **References compare by value** — a comparison reads through `&`
  references, so two references that name equal values are equal even
  when they alias different storage. Class, array and function handles
  keep identity comparison. Struct keys in `Dict` already followed this
  rule and stay unchanged.

## [0.15.2] - 2026-12-21

Use `@requires` and `@ensures` before a function signature and `@assert(condition);` in a block. Ordinary builds check names and types without proving conditions, emitting checks or requiring Z3. Use `assert` for a runtime check.

## [0.14.0] - 2026-12-21

When the qualifier is a class or enum name and the member is missing, the compiler now has candidates to name. It searches the package's sub-modules for a same-named type declaring the member, and the diagnostic points at where the member actually lives: `"deepTotal" is a member of type 'Holder' in module 'tm.deep'; write 'tm.deep.Holder.deepTotal'`, with the import line for candidates not yet admitted. The candidate surface holds only members a qualified spelling can reach (class static fields and static methods, enum constants, interface static methods and constants) — instance members, constructors and visibility-refused types never appear in the note; a struct qualifier has no static member surface to name and takes a distinguishing wording instead. The release also carries the full audit of the dev-line merged code (v0.13.18–v0.13.24).

In NIDE, place the cursor on a parameter or its use. F12 jumps to its declaration, Shift+F12 lists references, and F2 renames it. The current file must pass parsing and semantic checks on its own.

## [0.14.30] - 2026-12-20

### Added

- **Interpolation carries its own lexer scope** — inside `${...}` the
  lexer now tracks brace depth and string boundaries, so a double-quoted
  string, a char literal, a comment, or a nested interpolated string all
  parse as ordinary expressions. `"${f("ab")}"`, `"${'a'}"`,
  `"${x /* } */}"` and `"${ "${inner}" }"` are valid.
  `$$` remains the literal-dollar escape (`$${name}` is the text
  `${name}`); `\${` is not a supported escape.
## [0.14.29] - 2026-12-20

### Changed

- **Direct initialization is retired** — the C++-style
  `T name(args);` / `T name();` declaration form (including the
  comma-continuation spelling) is no longer a declaration. Write
  `T name = T(args);` or `T name = T();`
  instead, matching C#/Java/Kotlin/Swift. The old spelling reports
  `direct initialization is retired; write 'T name = T(args);'.`
  Construction expressions themselves are unchanged. This also removes
  the top-level first-argument parsing ambiguity.
## [0.14.28] - 2026-12-20

### Added

- **String interpolation accepts expressions** — `${...}` now takes a
  member access, a call, an arithmetic or comparison expression, or a
  generic call (`${c.x}`, `${f(2)}`, `${a + b}`, `${id<int>(5)}`),
  replacing the identifier-only rule. The expression is parsed by the
  real parser with the normal type-argument reading; named arguments,
  `out` arguments and initializers are rejected. String and char
  literals inside `${...}` need the raw-text channel and land in the
  next stage.

### Fixed

- **`interp_invalid_ident` becomes a positive case** — `${123}` is a
  valid numeric-literal expression and now pins the length of its
  rendering.
## [0.14.27] - 2026-12-20

### Fixed

- **A subscript now requires a value with a subscript surface** — an
  array, `string`, `List` or `Dict`. Using a scalar, struct, class or
  enum value as the base (`x[0]`, `p[0]`, `c[0]`) is a compile-time
  error with the named diagnostic; it previously compiled and died at
  run time as a null array handle. The store and compound-store paths
  share the same gate, while arrays (including `Array<T>`), strings,
  `List`/`Dict` and slice views keep their existing behavior.

- **Declarator binding pinned** — `int a[3], b;` declares an `int[3]`
  and an `int` (C-family semantics), and `int a, b[3];` applies the
  size to `b` alone. The behavior already held; the regression corpora
  now pin it.
## [0.14.26] - 2026-12-20

### Fixed

- **Enumerations are distinct types, not `int` spellings** —
  arithmetic, shift and bitwise operators now reject enum operands
  (`Color.Red + Color.Green`, `Color.Red + 1`, `Color.Red << 1`,
  `Color.Red & Color.Green` are compile-time errors with a named
  diagnostic). Ordered comparisons and equality still compare the
  representation, string concatenation still renders the member name
  (§4.6.3), and inside an enumeration method `this` remains the
  underlying `int32`, so its arithmetic is unchanged. Cast to `int`
  first when the underlying value is wanted.
## [0.13.24] - 2026-12-19

The fifth merge of the master line into the dev line: the master
line's v0.13.20 (method-level type parameters) and v0.13.21
(user-defined generic structs, cell-granularity layout and the
constraint-surface polishing batch) enter the dev line as one
release. The two lines' colliding wire minors - 2.34/2.35 meant the
exception surface and the line table on one line, generic methods
and constraint conjunctions on the other - collapse into one stamp:
compiled artifacts carry NCU format v2.36; the host ABI is unchanged.

### Added

- **Language: generic methods.** A member method declares its own
  type parameters - the `map<R>` shape on `List<T>` (§4.12.13):
  call-site inference with all-or-nothing explicit spelling,
  `this`-receiver forwarding, instantiation-receiver static calls
  (`Tag<float>.echo<int>(5)`), the override and interface-method
  shape contract, and the method's own constraints judged at the
  call site; constructors ride the owner's table.

- **Language: user-defined generic structs.** `struct Pair<K, V>`
  mints a synthetic struct row per instantiation at compile time
  (§4.12.14): the row substitutes concrete kinds into every field
  and runs the layout engine, so serialization, deep value
  comparison, stabilization and the GC keep working off struct rows
  unchanged; nested struct fields with an open leaf stay refused.
  Structs tighten from the uniform 8-byte slot to cell-granularity
  compact layout - 8-byte kinds two cells, every other scalar and
  enum one - for plain and generic structs alike.

- **Language: constraint conjunctions.** A type parameter may
  declare several constraints joined with `&` - `T: Pred & number`
  (§4.12.12). Every conjunction is checked at the instantiation and
  each unsatisfied one reports its own message; an unsatisfiable
  conjunction is a legal declaration that simply accepts no argument.

- **Language: literal operands and the bitwise family under
  `T: number`.** A numeric literal against a number-constrained
  type parameter, either order, admits through a domain guard that
  re-encodes the literal into the instantiation kind's
  representation; an out-of-domain literal raises the catchable
  `DomainException` naming the value, the kind and the parameter
  (§4.12.12). The bitwise family `& ^ |` and the complement `~` join
  the kind-dispatched set with result `T`; shifts stay outside every
  family.

- **Language: constraint diagnostics anchor the use site.** A
  violated constraint now reports the misplaced argument's own line
  and appends the constraint's declaration position (§4.12.12),
  instead of the generic declaration's line.

- **Language: enums join the ordered family.** An
  `ordered`-constrained type parameter admits an enum argument, and
  the kind-dispatched relational arms compare by the underlying
  integer; `number` still refuses enums and `bool` stays outside
  both families (§4.12.12).

- **Language: `default(T)`.** The defined-but-unassigned default of
  a type parameter, spelled by name (§3.2); struct arguments follow
  the zero-record semantics.

- **Language: lambda annotations on user generics.** A lambda
  parameter may annotate a single-layer user generic instantiation
  (§2.6); a nested user generic head stays a known limitation.

- **Behavior: `catch` matches a closed generic instantiation.**
  `catch (Boxed<int> e)` catches only `Boxed<int>` values - dispatch
  compares the instantiation identity the thrown object carries, so
  other instantiations of the template keep propagating; open leaves
  (a bare type parameter, or an instantiation with one) stay
  compile-time errors (§8.2).

### Changed

- **Wire: NCU format version 2.36.** The merged minor carries both
  lines' additions in one stamp: the method-own type-parameter table
  and the call ops' own-descriptor word, the struct cell-layout
  table and the template-struct declaration tail, constraint blocks
  as per-parameter conjunction lists, and each try-block row's
  parallel arm-instantiation-descriptor vector (`0xFFFF` for plain
  classes). Images at either line's 2.34/2.35 - or any older minor -
  are refused with the recompile diagnosis rather than misread. The
  host ABI is unchanged.

## [0.13.21] - 2026-12-19

Generic structs: a struct may declare type parameters — `struct
Pair<K, V>` — and every instantiation point synthesizes its own
concrete struct row from the substituted argument kinds. Alongside,
the constraint surface grows: conjunction lists with `&`, mixed
literal operands and the bitwise family under `T: number`, and
enums joining the `ordered` family.

### Added

- **Language: generic structs.** A struct may declare type parameters with the same spelling, constraint (§4.12.12) and argument rules as generic classes (§4.12.14). Each instantiation — at a declaration, a field or an expression — synthesizes its own concrete struct row: every field's kind substituted for the arguments, the storage layout computed for those kinds on the cell granularity of §4.7. Synthesized rows dedup by the instantiation's canonical spelling, so `Pair<int, string>` names one row everywhere, across a module border included. The template's constructors are the instantiation's constructors: a constructor body compiles once and serves every synthesized layout, field access resolving through the row's layout table at runtime; the struct's type-parameter table joins the per-table 127 cap (§4.12.12). A struct instantiation's arguments must be closed — a type parameter cannot stand in a nested struct field's argument position (`struct Box<T> { Pair<T, int> pair; }` is rejected at the declaration), and the same holds one level out for a class field over its own parameter; a class field itself keeps the erased-slot face. A generic struct is constructed through its instantiation spelling (`Pair<int, string>(1, "a")`), positional arguments only; the bare template name does not construct. A consumer instantiating an imported template synthesizes its own rows, and identity rides the canonical spelling: the producer's and the consumer's rows of the same arguments merge into one (§4.12.8).
- **Language: constraint conjunctions.** A type parameter may declare several constraints joined with `&` — `T: Pred & number` (§4.12.12). Every conjunction is checked at the instantiation, and each unsatisfied one reports its own message; a same-form list (`T: number & number`) folds into one check; an unsatisfiable conjunction is a legal declaration — the arguments simply never satisfy it.
- **Language: literal operands and the bitwise family under `T: number`.** A numeric literal against a number-constrained type parameter, either order, admits through a domain guard that validates and re-encodes the literal into the instantiation kind's representation; an out-of-domain literal (a fraction against an integer kind, an out-of-range value) raises the catchable `DomainException` naming the value, the kind and the parameter (§4.12.12). The bitwise family `& ^ |` and the complement `~` join the kind-dispatched set with result `T`; float/double instantiations carry no bitwise rows — the concrete family's named error through the same catchable channel. Shifts stay outside every family.
- **Language: enums join the ordered family.** An ordered-constrained type parameter admits an enum argument, and the kind-dispatched relational arms compare by the underlying integer (§4.12.12). The number family still refuses enums, and bool stays outside both families.
- **Wire: NCU format version 2.35.** Constraint blocks become per-parameter conjunction lists on every row that carries constraints — function records, class and interface rows, and the struct template's new declaration tail — so multi-constraint declarations survive the wire; category 0 is refused as a corrupt image. Struct records carry the cell layout table (a u16 offset and a u8 width per field, run-sum validated). Every generic struct shell registers a template row under its canonical spelling, anchored by a new descriptor kind (`30`), so consumer-minted instantiations merge with the provider's own across units (§28.4, §28.5). Older images are refused with the recompile diagnosis; there is no migration.

### Changed

- **Language: cell-granularity struct layout.** A struct field takes whole heap cells — two for the 8-byte kinds (`long`, `ulong`, `double`), one for everything else (§4.7); a field's position is the running sum of the widths ahead of it, and byte-level packing is not performed. Field access rides the row's layout table: struct field operations carry the declaration ordinal and the VM resolves the cell offset through the table.
- **Language: constraint violations anchor at the use site.** The closed-argument constraint refusal — family and nominal alike — anchors at the spelled instantiation or the inferred call site, and its message appends the constraint's declaration position (`(the constraint is declared at <file>:<line>)`); internal canonicalizations keep the declaration anchor, and the open-position walk stays declaration-anchored by design.

## [0.14.25] - 2026-12-19

The dev line joins the tensor line. This integration carries dev's
v0.13.18 through v0.13.24 surface onto the device backend line and
keeps every 0.14.1 through 0.14.24 tensor delivery (the earliest 0.14.0 work version folded into the master line's v0.13.7; 0.14.0 stayed free and, per the 2026-12-21 ruling, is taken by the master line's current release). The merged sources
take dev's dotted stdlib module layout, dev's latest NCU minor (2.36),
host ABI 17 and device ABI 3.

### Added

- **The standard library ships as dotted module packages** — `http`,
  `regex`, `web`, `web.form`, `net`, `json` and `tensor` are split
  along their package seams, each module under the 500-line target
  (two allowlisted split leaves carry their pinned caps), with
  `protected` widened to the rest of the package. The tensor package
  grows to four modules for the device line's extra surface:
  `tensor.kernel` keeps the operation kernels, `tensor.index` carries
  the selection family (`gather1d`, `where`, `sort`, `argsort`,
  `takeAlongAxis`, `unique`, `scatter`, `assignInto`), and
  `tensor.device` carries the stream and residency census calls.
- **Generics complete the fourth, fifth and sixth waves** - nominal
  and kind constraints with `&` conjunctions, method-level type
  parameters, user-defined generic structs with per-instantiation
  compile-time row minting, and cell-granularity struct layout.
- **Exception and debugger surfaces from the dev line** - `defer`,
  `catch when` filters and `A | B` alternatives, catch by closed
  instantiation, a first-throw backtrace, exit code 101 for uncaught
  exceptions, and the line-table debugger position model that retires
  `OP_DebugInfo`.

### Fixed

- **One Windows package adapts to the machine's GPU** — the release
  install now ships `nlang_tensor_cuda.dll` beside `nlang_tensor.dll`.
  The default `auto` backend uses the GPU where a CUDA driver is
  available and silently runs on `cpu` where it is not (or where the
  plugin is absent), so a single installed artifact serves both
  machine classes; explicit `NLANG_TENSOR_BACKEND=cuda` keeps its
  fail-fast diagnosis.
- **Net and HTTP platform semantics carried together** — the named
  socket error constants, the cancellation close (`HttpConn.abort`)
  and the POSIX fixes the device line delivered now sit on the split
  modules without changing their diagnostics.

## [0.13.22] - 2026-12-18

Debug positions came off the instruction stream. Every function now
carries a line table between its bytecode and its try blocks, the
debug-only `OP_DebugInfo` opcode is gone, and the debugger, `ndisasm`
and `ndb x` resolve source lines from the table. Statement checkpoints
are arrival checks in the dispatch loop, so loop back-edges and empty
bodies are positions like any statement. Compiled artifacts carry NCU
format v2.35; the host ABI is unchanged.

### Changed

- **Source positions ride a per-function line table.** Each function
  record gained a line table - a sorted list of (bytecode offset,
  source line) records - right after its bytecode array, and
  `OP_DebugInfo` left the instruction set. Breakpoint binding,
  stepping, stop reports, backtraces, and the `; line N` comments in
  `ndisasm` and `ndb x` all resolve through that table. A
  `--no-debug-info` build now compiles the same instructions either
  way and carries an empty table (§28.3).
- **Breakpoint and step positions got exact.** One breakpoint on a
  line binds every stop position that line owns: a line declaring two
  variables stops twice under one id, and the two copies of a
  `finally` body share their line. A line with no code of its own (a
  `try {` header) binds the next position, and the echo and the stop
  report name that line. The `for` header contributes three positions
  under the header-line id; loop heads report every round, and
  `foreach` now stops on its head each iteration too. Stepping over a
  `try {` line lands on its first statement. A `return` handing
  control to a `finally` stops on the finally body's first statement.
  An uncaught exception unwinding through a `finally` reports the
  throwing statement's line in its backtrace, and a rethrow pause
  inside a `finally` reports that same throwing statement's line. A
  breakpoint set at the
  position the program is already stopped at is exempted once there
  after the resume and fires on the next arrival
  (getting-started/debugging, cli-tools/ndb, vm-architecture/debugging).
- **Statement checkpoints check arrival, not instructions.** The
  dispatch loop tests each landing offset against the line table, so
  loop back-edges and empty loop bodies are checkpoints like ordinary
  statements. The test is a compile-time variant of the dispatch loop
  selected per segment and entered only while a debug front end is
  installed; ordinary execution carries no position cost.
- **Line numbers past 65,535 stay exact.** The table's line field is
  a full u32. The removed debug anchor truncated line numbers to 16
  bits, so statements beyond that band reported wrong lines. The
  known-limits note that anchored a throw stop at a pc approximation
  is removed (vm-architecture/debugging).
- **Compiled artifacts stamped v2.35.** `.ncu`/`.npkg` format minor
  moved 34 → 35 to carry the line table; images at v2.34 or older are
  refused by the loader (`outdated; recompile with current ncc`)
  rather than misread. The host ABI is unchanged
  (reference/known-limitations).

### Fixed

- **Deferred calls skipped after an interrupted multi-boundary
  drain.** A `return`/`break`/`continue` crossing several `defer`
  regions, interrupted by a deferred call that throws, left the
  crossed regions' block marks on the stack. The handler's own
  one-boundary drain could let a stale mark absorb its only
  decrement and silently skip the enclosing region's deferred calls:
  a violation of `defer`'s exactly-once promise by omission (§2.5,
  §8.2).

## [0.13.20] - 2026-12-17

Method-level type parameters: a member method — instance or static —
may declare its own type parameters after its name — alongside, and
independent of, its owning class's — plus the polish batch: catch
matching on closed instantiations, the default(T) expression, and
single-level user-generic lambda parameter annotations.

### Added

- **Language: method-level type parameters.** Methods — instance and static — declare type parameters after the method name (`public R pick<R>(R a, R b)`); constructors keep the owning class's table; the method table and the class table are independent namespaces — a same name is a conflict, and the method's own parameters shadow outer same names inside its body. Calls infer the method's arguments from actuals by default (`pick(3, 9)` infers R = int, exact match) or spell them all (`c.pick<string>("a", "b")`); spelling is all-or-nothing with a named arity diagnostic, and a non-generic method under the same shape says so directly. Instance receivers, `this` receivers (forwarding the caller's own parameters as spelled heads), bare-class statics and instantiated-receiver statics (`Tag<float>.echo<int>(5)`) all work; `func` values cannot carry method type arguments. Constraints ride the same family/nominal mechanism and are checked at each call's argument; overrides and interface implementations require the same method-table shape. Inside the body the parameters behave exactly like class type parameters — kind-dispatched equality, concatenation, printing, `as` and `typeName` — and `default(R)` reads the same default-value table.
- **Language: catch on closed instantiations.** A `catch` clause may name a closed generic instantiation (`catch (Boxed<int> e)`) and matches by instantiation identity — other instantiations of the same template keep propagating. Open leaves (a type parameter itself, or an instantiation carrying one) stay compile-time errors.
- **Language: default(T).** `default` followed by a type in parentheses produces that type's default value — the same table zero-initialized declarations read. For a type parameter the value comes from the bound argument's kind at run time (a zero record for struct kinds, 0 for scalars, null for reference kinds); the expression dispatches by the frame's descriptor, so the method's own parameters and the class's read the same table.
- **Language: single-level user-generic lambda annotations.** A typed lambda parameter may name a user-generic instantiation (`(Box<int> b) -> b.get()`): the head first parses as a comparison chain and is rebuilt once the arrow confirms the parameter reading. Nested user-generic heads stay rejected (the scanner's glued-closer depth arms only for built-in template names) and remain a documented limitation; a `using` alias or a bare parameter covers them.
- **Wire: NCU format version 2.34.** Function records carry the method-own table — a gate flag, the declared own-parameter names, and the own constraint block — so the nvm can fill the frame's second descriptor cell and the consumer's import stub rebuild labels generic methods symmetrically across all three member arms (instance, constructor, static). Try-block rows carry the catch clause's instantiation descriptor row for the identity match. Older images are refused with the recompile diagnosis; there is no migration.

### Changed

- **Language: per-table type-parameter cap 127.** Every type-parameter table — class, interface, method, free function — declares at most 127 parameters (was 255 per declaration): the ordinal byte's top bit now selects the frame descriptor slot and its top value stays the no-ordinal marker; the over-limit diagnostic names the limit.
- **Language: unset struct-kind fields read the zero record.** A never-assigned T-typed field under a struct-kind instantiation reads a private zero record (the documented default, generics §4.12.5) instead of a bare 0 handle — aligned with default(T) and the static-known struct-field arm.
- **Language: explicit method type arguments on instantiated receivers.** `Tag<float>.echo<int>(5)` and its module-qualified twin (`lib.Tag<float>.echo<int>(5)`) work: the receiver's member-call boundary survives parsing and the method head carries only the method's own arguments.
- **Language: spelled heads bind by the caller's scope.** A spelled head naming the caller's own enclosing type parameters (`this.pick<T>(x)` inside Box<T>) resolves through the caller's lexical scope; a stray name keeps its named miss.

## [0.13.23] - 2026-12-14

The exception surface grew up: the language gained `defer` statements,
`catch` type alternatives with `when` filters, catchable unboxing
failures and a first-throw `backtrace` snapshot, uncaught failures now
exit with a dedicated code 101, and the debugger stays silent while an
exception unwinds. Compiled artifacts carry NCU format v2.34; the host
ABI is unchanged.

### Added

- **`defer` statement.** `defer call();` runs the call when the
  innermost block exits — arguments are snapshotted at the `defer`
  statement, the calls run last-in-first-out, and every exit path runs
  them: normal completion, `return`, `break`/`continue`, and an
  exception unwinding through (before the enclosing `try`'s `finally`
  and clause inspection). A deferred call that throws during unwinding
  replaces the propagating exception and links it as its cause; the
  rest of the block's deferred calls keep running under the
  replacement (§2.5, §8.2).
- **`catch` type alternatives.** `catch (IOException | TimeoutException e)`
  matches any listed type as one clause; the parameter binds to the
  least common ancestor of the listed classes. Duplicate alternatives
  are rejected, and an alternative already covered by an earlier arm
  is rejected as unreachable (§2.5, §8.2).
- **`when` catch filters.** `... when (b)` checks a `bool` condition
  after the type hits and before any unwinding; a false filter skips
  the clause as if the type had not matched, and each clause's filter
  evaluates at most once per exception per propagation. A filter that
  throws replaces the propagating exception with the filter's own as
  cause, and the whole `try` statement's clauses are excluded from the
  replacement's search (§2.5, §8.2).
- **First-throw `backtrace` snapshot.** An exception object created in
  user code takes the call-stack snapshot at the moment of its first
  throw, exactly as VM-raised exceptions do; every later rethrow leaves
  the first snapshot intact, and the snapshot names only the throwing
  context's frames — a failure awaited across a context boundary
  reports the task's own stack, not the waiter's (§8.3, §10.1, §10.9).
- **Dedicated exit code 101.** An uncaught nlang exception and a
  host-level run-time error now terminate with status 101 on `ncc run`,
  `nvm` and `nlang` alike, separating a dead run from a program's own
  `return 1;`; the report shape (`Runtime error: ...` plus backtrace)
  is unchanged (§9.3).
- **Debugger: throw pauses suppressed while unwinding.** A throw raised
  while another exception is already unwinding — inside a deferred call
  or a `when` filter — is not a stop event even with `catch on` or the
  nide break-on-exceptions toggle: the pause marks the original throw
  only, and the session stops where the replacement exception's own
  path reaches (§8.4, cli-tools/ndb, getting-started/debugging).

### Changed

- **Failed unboxing raises a catchable `InvalidCastException`.**
  `o as T` with a `null` receiver or a box holding another type —
  scalar, `string` and enumeration targets alike — previously died at
  the host level; it now raises the catchable `InvalidCastException`
  with the unified message `NLang VM: invalid unbox - expected X, got Y`.
  A `null` class downcast stays a host-level failure (§4.5, §4.11.4, §5.5, §8.1, §8.3).
- **Compiled artifacts stamped v2.34.** The `.ncu`/`.npkg` format
  minor moved 33 → 34 for the defer regions, the filter word and the
  catch-alternative rows; images stamped v2.33 are refused by the
  loader (`outdated; recompile with current ncc`) instead of
  misparsed. The host ABI is unchanged (reference/known-limitations).

## [0.13.18] - 2026-12-11

The fifth merge of the master line into the dev line, delivering a
planned wave at the same time: all seven oversized standard-library
sources became dot-separated multi-module packages, the language gained
the package-level `protected` tier the split required, and the master
line's v0.13.19 — type-parameter constraints — enters the dev line as
well. The v0.13.19 number and its release stay with the master line —
this release contains the same work face — and the section below carries
its full detail.

### Added

- **Package-level `protected` tier.** A top-level `protected` member is
  now reachable from the package's own sibling modules through any
  admitting import — the exact submodule, the package wildcard, or the
  ancestor wildcard — while consumers outside the package are still
  refused on all three spellings: qualified, bare under a wildcard, and
  bare under an exact submodule import. The bare-name refusal names the
  member and its access tier for an outside visitor instead of the
  generic add-an-import suggestion, which the tier made wrong (§4.8.2,
  §7.1, §3.9.3).
- **Tooling: layout checker and split census promoted to `tools/`.**
  `tools/stdlib_module_layout.py` judges a proposed package layout
  (no cycles, every module within the 500-line cap, no same-name
  shadowing) and checks it against the live tree;
  `tools/stdlib_split_census.py` enumerates the migration surface of a
  split — every file carrying an admitting import that still spells a
  moved name, plus the transitive-visibility and own-file mention
  review arms — reading the moved-name maps from
  `tools/stdlib_split_layouts.json` (§: dev tooling).

### Changed

- **All seven oversized standard-library sources became
  dot-separated multi-module packages.** `json` gained `json.parse`;
  `net` gained `net.tcp` and `net.udp`; `web` gained `web.router`,
  `web.session`, `web.app`, `web.pattern`, `web.media_type` and
  `web.multipart_scan` beside the existing `web.sse` and `web.static`;
  `web.form` split into the nested three-module package `web.form`,
  `web.form.body` and `web.form.multipart`; `regex` split into its root
  plus `charset`, `compile`, `error`, `nodes`, `parser` and `vm`; `http`
  split into its root plus `body`, `client`, `conn`, `conn_buffer`,
  `pool`, `server` and `wire`; `tensor` kept its creation wrappers and
  activation compositions at the package root and moved every kernel
  into `tensor.kernel` (§19.1, §21, §23, §25, §26, §27).
- **Qualified references to the moved members retarget to the declaring
  module.** The package-root spelling retires with the split —
  `tensor.add(a, b)` becomes `tensor.kernel.add(a, b)`,
  `http.HttpParser` becomes `http.wire.HttpParser`, and so on for every
  moved name — with the exact submodule import added where the call is
  written bare; the standard-library bootstrap table and every library
  chapter are rewritten for the new layout (§3.9.2, §3.9.4).
- **Tensor array operators ride the package-level gate.** `a + b`,
  `a - b`, `a * b`, `a / b` and unary `-` on `Array` operands lower
  through any import inside the `tensor` package — the root, the
  wildcard, or any submodule — and bind their kernel candidates from
  `tensor.kernel`, so programs that only write `import tensor;` keep
  compiling as before (§5.10, §19.1).
- **Standard-library packaging depth went recursive.** A package's
  module tree is packaged segment-by-segment along the module path
  instead of the previous fixed one-level layout: the two CMake copy
  lists and the two Python mirrors in the freshness guard and the e2e
  runner moved in the same step, so nested packages like `web.form`
  ship and stay guarded without per-depth wiring.
- **Tooling: the 500-line source-size guard covers stdlib sources with
  only-ever-downward caps.** Each oversized file entered the guard's
  allowlist at its measured pre-split value and the entry was deleted
  (or its cap lowered to the measured post-split value) in the same
  commit that split the file, so regrowth past the split value fails
  the guard from the day the split lands.

### Fixed

- **Submodule class bodies see their own unit's module scope, and
  multi-segment natives register against the package host.** A class
  body inside a submodule resolves the module-scope members of its own
  unit again, and a native function declared in a dotted module
  (`net.tcp._tcpAccept` and siblings) registers under the package host
  so admitting imports reach it from any unit of the package.
- **Package-level `protected` types resolve inside sibling signatures.**
  Function return types were resolved with the program root as the
  accessor — the root carries no unit identity, so return types were
  held to public classes while parameter types and bodies already
  reached the owning package's `protected` tier; return types now
  resolve with the declaring function as the accessor, and public
  members of reachable namespace-level types are admitted through the
  type's own access tier (§3.9.3).

## [0.13.19] - 2026-12-10

Type-parameter constraints: a generic class, interface or free
function may constrain each type parameter after its name —
`class Sum<T: number>` — with a family keyword (`number`,
`ordered`) or a class/interface name. The constraint gates the
instantiation (and the free function's call-site inference), and
inside the body it unlocks what the unconstrained parameter never
had: the family's operators and the target's members.

### Added

- **Language: family constraints.** `number` admits the ten numeric scalar kinds and unlocks `+ - * / %` and unary `-` on the `T op T` shape and the four relational arms `< <= > >=`; `ordered` admits those plus `char` and `string` and unlocks the same four relational arms. The result of `T op T` is `T`: the shared body compiles once, so the parameter itself is the only nameable result type. Wide kinds compute exactly like the concrete form; the narrow kinds (byte/ubyte/short/ushort) fold in their own domain where the concrete form promotes to int — `Sum<byte>(100, 28).add()` is -128, and the signed-minimum ÷ −1 point wraps alike. Mixed operands, cross-parameter forms and out-of-family operators keep their refusals, the latter with a new constraint wording (`operator "&" is not available for the type parameter "T" under its constraint.`); `ordered` does not unlock `+`, and concatenation and equality keep their existing channels untouched.
- **Language: nominal constraints.** A class or interface name bounds the parameter and unlocks member access — a method call resolves against the target's signatures and dispatches by name onto the argument's implementation, a field access compiles against the target's flattened-layout offset; the unlock works through parameters, fields and locals, instance and static bodies alike. An argument satisfies the target by reaching it: derived classes under a class target, implementing classes under an interface target; an interface argument never enters a class-chain walk; instantiated targets compare by substitution (`T: Comparable<int>`); the parameter may appear inside its own target (`class Ord<T: Comparable<T>>`); `T: Object` demands a class argument.
- **Language: the constraint target face.** The position names a class, an interface or a family keyword. A type keyword is refused with a named fix (`a type keyword cannot name a constraint; use "number"/"ordered" or a class or interface name.`); a struct, enum or another type parameter of the declaration is refused with the class-or-interface wording; a bare generic declaration name rides the provide-type-arguments family while the instantiated form is legal; the builtin face classes (`String`, `Array<int>`) cannot be named, `Object` excepted.
- **Language: open positions.** A template's own parameter may stand in for another template's constrained argument — base edges, implements clauses, forwarded calls — and the referencing declaration proves the requirement with its own constraint: a family promise proves a family requirement it sits inside (number proves ordered), a nominal promise proves a nominal requirement through the same reach an argument walks, and an unconstrained parameter satisfies nothing. The verdict names the owner's own parameter.
- **Wire: NCU format version 2.33.** All three template row kinds — free functions, classes, interfaces — carry a constraint block after their type-parameter names: a u8 entry count (0 = none, else equal to the parameter count, a mismatch rejected as a corrupt image) and one entry per parameter (a u8 category — 1 nominal with a length-prefixed type-descriptor target, 2 family with a u8 family byte). The consumer's stub rebuild replays the constraints, so an imported template's arguments are re-judged at the consumer's own instantiation throat. Older images are refused with the recompile diagnosis; there is no migration.

### Changed

- **Manual: generics chapter gains §4.12.12 and the format chapter reaches 2.33.** The new section covers the spelling, both families with their kind lists and operator faces, the T-op-T result-type ruling with the narrow-kind wrap semantics, the nominal lattice, the target face, open positions and the cross-module replay, in both language trees. Two stale statements left over from the 4-slot function records (0.13.10) are corrected in passing: a generic class's functions and a generic free function reference as `func` values (through the instantiation spelling, or through the bare name when the signature mentions every parameter), with a constraint violation refused at the binding exactly as at a call.
- **Behavior: `number` and `ordered` are reserved words.** They cannot be used as identifiers (§1.4); the constraint position is their only use site today.

## [0.13.17] - 2026-12-08

The fourth merge of the master line into the dev line: the master
line's v0.13.14, v0.13.15 and v0.13.16 — the generics completion
trilogy — enter the dev line as one release, together with the
`http` server-teardown fix and the `web` cookie-value check the dev
tree lacked, and the e2e suite's physical split into family files.
The three master sections below carry the trilogy's full detail;
this section records the merge itself. The v0.13.16 number and its
release stay with the master line — this release contains the same
work face — and the items this version had been scheduled to carry
move to v0.13.18.

### Added

- **Generic bases with an inheritance-cycle guard.** A class
  derives from a generic instantiation — closed (`class Sub :
  Box<int>`) or open (`class Wrap<T> : Box<T>`) — and it holds
  across modules: inherited members appear under the substituted
  arguments, `super(...)` calls the substituted base's constructor,
  and the upcast resolves against it; a base argument referring
  back to the owning template (`class Wrap<T> : Box<Wrap<T>>`) is
  an instantiation cycle, rejected at compile time (§4.8.5,
  §4.12.1).
- **Qualified generic spellings and cross-module type signatures.**
  A qualified name carries type arguments in every type and
  expression position — `lib.Box<int>(5)`, `lib.Box<int>.tag()`,
  `lib.identity<int>(7)` — a generic declared in one module is
  fully usable from another (construction, member calls, `as`
  checks, interface casts), and a generic call can spell its type
  arguments while a lambda argument to a `func<T, ...>` formal
  infers through it (§4.12, §3.9, §7.4).
- **Imported same-named types no longer vanish.** When an imported
  module declares a type whose name the consumer's scope already
  knows — a package root's namesake of a sub-module class, a
  sibling package's type — the imported type now rides the image
  owner-tagged and answers through its qualified spelling instead of
  being skipped; the dotted `p.<sub>.<Type>` spelling the
  qualified-miss note advises binds as well, so the note's remedy
  walks end to end (§3.9.3).
- **The argument-kind model v2.** Type arguments carry full runtime
  identity across casts, base edges and module boundaries:
  interface arguments compare by membership along the operand's
  implements walk, function arguments by full signature (leaf
  spellings, nested instantiation heads, per-position `&`
  qualifiers), enum, func and builtin-container arguments bind on
  generic base edges, and array arguments carry their element's
  full spelling so `Box<int[]>` and `Box<int[,]>` stay distinct
  (§4.5, §4.12.5, §4.12.9).
- **Struct, interface and function values in `Object` slots.** A
  struct value boxes as an independent copy; an interface reference
  and a function value pass by handle; `as` reads each back — by
  struct identity, interface membership or function signature — and
  boxes carry `equals`/`getHashCode`/`toString` with value
  semantics (§4.11, §4.5).
- **Sized allocation on type-argument heads.** `List<int>[2]`
  creates an array of two `List<int>` elements in expression
  position, any rank (`List<int>[1, 2]`), qualified import heads
  included (§4.10.2).
- **Tooling: the e2e manifest is physically split into family
  files.** `tests/e2e/manifest.txt` is gone; the suite lives in
  `tests/e2e/families/`, one file per family, and the gate tools
  address entries through the family set.

### Changed

- **Wire: the module format rises from NCU v2.23 to v2.32.** Nine
  in-version bumps across the trilogy: the generic-instantiation
  descriptor leaves, the class record's implements edge and the
  prelude-mirror marker, the generic-base edge, the boxing opcodes,
  the interface/function cast pair plus the TypeDesc constant pool,
  the enum argument kind, the widened interface-cast operand, and
  the qualified head spelling on instantiation arms. Older images
  are refused with the recompile diagnosis; there is no migration
  (§28).
- **web/http: server teardown cancels a parked streaming response,
  and `setCookie` validates its value.** `drain()` and `close()`
  close the body channel with the socket, so a pump parked on its
  producer wakes with the response already declared dead instead of
  hanging; a cookie value the Set-Cookie line cannot carry (`;`
  above all) is rejected instead of smuggling its own attributes
  (§23, §27).

### Fixed

- **Nested descriptor keys and the rank-2 split.** The descriptor
  channel's nested key space is unified — an instantiation's key
  rebuilds the same identity on both sides of a module boundary —
  and the argument splitter counts bracket groups, so a rank-2
  signature in a type argument (`func<void, int[,]>`) loads instead
  of aborting as a corrupted spelling.

## [0.13.16] - 2026-12-06

The descriptor argument-kind model: type arguments now carry their
full runtime identity through generic descriptors — interface,
function, enum, array and built-in-container arguments discriminate
instantiations in `as` casts, on base edges and across modules —
and generic heads gained the expression-position sized creation
form.

### Added

- **Language: interface type arguments discriminate.** An interface argument inside an instantiation is compared by membership and by its own arguments: `o as Pred<int>` walks the operand's implements edges — its own row and every ancestor's — and a `Pred<long>` edge is a different face. An argument instantiated on an implements edge resolves through the environment threaded from the binding site, unifying with the class's own instantiation context.
- **Language: function type arguments discriminate by signature.** A func argument in an instantiation compares by its full signature — leaf spellings leaf by leaf, an instantiated head (`func<Box<int>, Box<int>>`) recursing into its arguments, cross-module through the wire-carried qualified spellings. Arrays of functions gained as-targets: `o as func<int, int>[]` and `o as func<int, int>[,]` compare the element signatures; the jagged `[][]` form is rejected at every as-target.
- **Language: enum, func and built-in-container type arguments on generic base edges.** `class Sub : Box<Color>` is legal now — the edge converter carries the enum kind, and an enum leaf that appears only in a spelling still reaches the consumer's binding rows across units. Func, `List`, `Dict` and `Set` arguments bind on base edges alike; a `Box<func<int, int>>` base edge casts by the embedded signature.
- **Language: array type arguments carry the element's full spelling.** The class form once dropped an array argument's rank from its spelling — `Box<int[]>` and `Box<int[,]>` answered as one instantiation — and the interface form stamped no element identity, letting cross-instantiation forgeries pass. Both now carry the element's canonical spelling, and an interface-element array carries the same allocation stamp as a class-element array.
- **Language: sized allocations on generic receivers.** `List<int>[2]` creates an array of two `List<int>` elements in an expression, at any rank (`List<int>[1, 2]`), qualified imported heads alike (`lib.Box<int>[2]`). The declaration-only entry in Known Limitations is lifted.
- **Wire: qualified head spellings on instantiation descriptor arms.** A generic instantiation's descriptor row carries the instantiated template's qualified name — declared templates with their package prefix, built-in containers bare — as a u16 length-prefixed field between the argument count and the nested arguments. The class rows stay erasure-bare, so the wire is the only channel that can rebuild the qualified key; a consumer uses it to rebuild declared derivations and compare cast targets across units. The writer refuses to emit an empty spelling; the loader rejects a zero-length spelling as a corrupt image.

### Changed

- **Behavior: reference parameters are refused in type arguments.** `Caster<func<int, int&>>` was accepted before; it is a compile-time error now (`a type argument of "Caster" cannot contain a reference parameter.`). The `&` spelling survives only in a function type declared directly.
- **Behavior: enum type arguments are admitted on class bases.** `class Sub : Box<Color>` was refused at the declaration before; the serialized edge now carries the enum's row identity, so the derivation links and casts like any other argument kind.
- **Behavior: the as-T class arm demands positive proof for instantiated bindings.** A descriptor-less operand whose row reached the template once passed `o as T` while the direct channel `o as Box<int>` rejected the same operand — a `SubStr : Box<string>` instance passed `T = Box<int>`. The as-T leg now resolves the threaded superclass-edge environment and compares, so both channels answer the same verdict.
- **Wire: NCU format version 2.32.** Three in-version bumps: v2.30 adds the enum kind to the descriptor vocabulary (a u16 enum-table row per leaf, bounds-checked after load), v2.31 widens the OP_CheckCastInterface instruction with its second u16 (the target's instantiation descriptor row), and v2.32 adds the qualified head spelling to the generic-instantiation arms. A func-element array type row now names its element signature through the type-descriptor pool — the loader rejects the `0xFFFF` sentinel, a past-the-pool index, or a row that is not a func descriptor. Older images are refused with the recompile diagnosis; there is no migration.
- **Manual: casts, generics, inheritance, arrays, known limitations and the `.ncu` format synced.** The cast list (§4.5) describes the recursion of nested instantiation targets, the interface and function arms distinguishing by arguments, and the generic/function element array targets; generics (§4.12.5, §4.12.9) admit enum arguments, refuse the `&` shape everywhere in the argument position, and describe both array forms; class inheritance (§4.8.5) drops the stale enum refusal; the array chapter (§4.10.2) lists the generic creation head; the declaration-only entry leaves both Known Limitations trees; the format chapter (§28) documents the 2.32 layout, the enum kind, the head-spelling field and the func-row pool validation. Both language trees stay in sync.

### Fixed

- **Func-typed invoke results chain as calls.** A func value pulled out by subscript or `List.get` was parsed as a value, not a call site — `li[0](5)` reported a member-chain error; the receiver now parses as the invoked expression.
- **A field-pass type argument resolves in its owning class.** A type argument appearing in a field's declared type resolved against the pass site's context, mis-scoping templates declared elsewhere; the owning class is the resolve context now.
- **A base-edge argument mismatch no longer aborts the walk.** One edge's argument mismatch stopped the whole cast walk, rejecting derivations that a later edge proved; the walk continues through the remaining edges and the super chain.
- **Rank-2 array type arguments load.** The descriptor argument splitter counted brackets once, so a rank-2 signature (`func<void, int[,]>`) aborted at load as a corrupt descriptor spelling; bracket-group depth is counted now and the argument interns cleanly.
- **A row-0 subclass walks its whole super chain.** The OP_CheckCast row walk treated class row 0 as the sentinel and skipped the superclass chain for a subclass declared before the builtins — a plain cross-module downcast always rejected; the walk starts at row 0 now.
- **Func cast rejections render their signatures.** A func-cast rejection once spelled the operand as `?` and the expected signature in the wire's parameter-first order; both channels now render byte-exact messages in the user-facing return-first order (`invalid cast - expected \`func<string,int>\`, got \`func<int,int>\``).
- **Descriptor-argument providers record their imports.** An enum leaf or a class used only inside an instantiation spelling did not record the provider import its descriptor row needed, so a consumer module linked stale rows; the provider dependency rides the row and the enum placeholder rows stay in lockstep.

## [0.14.24] - 2026-12-04

### Fixed

- **Runtime-minted array shapes no longer need a spelling in your
  program** — the virtual machine now pre-registers its array-type row
  space when a run binds, covering every element kind that can travel
  a stream (the 12 scalar primitives and `string`) at every rank. Two
  crash families close: a rank-generic tensor result the program never
  spelled (an equality mask at rank 3, a broadcast view at rank 5) no
  longer dies at creation, and `io` streams read back any written array
  even when the reading program declared none of the writer's shapes —
  the cross-process read that previously failed with
  `NLang VM: no array type registered`. Arrays of `struct` or `class`
  elements still require the reader to declare the element type, and
  stream kinds outside that set keep their exact old diagnostics.

## [0.14.23] - 2026-12-03

### Added

- **`matmul` runs in batches** — a rank-3 or higher operand carries
  its matrices in the last two dimensions, and the dimensions before
  them form a batch grid; the two grids pair up by the right-aligned
  broadcasting rule (§19.3.1), so one rank-2 weight matrix serves a
  whole batch of inputs. Batch axes must be equal, or one of them 1;
  rank-1 operands raise a named `Exception` pointing back at `dot`.
- **Axis extrema for `int` and `long`** — `maxAxis`/`minAxis` and
  `argmax`/`argmin` are declared for all four element kinds (the
  `float`/`double` axis arms can also be spelled `max(a, axis)`).
- **The reduction family's fold law, documented** — an axis-extrema
  fold seeds with the axis's first cell and replaces it only on a
  strictly greater (less) cell: a leading NaN poisons the result and
  a later NaN never challenges it, and ties keep the earlier cell —
  the index arms return that cell's index. The law is the language's
  ordered-comparison rule, not numpy's propagate-NaN rule.

### Fixed

- `sum(v, 0)` on a rank-1 array now raises a named `Exception`
  pointing back at `sum(v)`, the same law the `max`/`min` axis
  arms follow with `max(a)`/`min(a)`; it had leaked the scalar
  sum through the array-typed declaration, and the value broke
  at first use.
- The rank-1 raise of an axis-extreme arm now names this arm's
  declared verb — `tensor.maxAxis: ...` instead of
  `tensor.max: ...` — whatever the spelling at the call site:
  `int` and `long` arrays reach the arm through the `maxAxis`
  spelling and read that verb back, and the message body points
  at the full-reduction spelling (`max(a)`) a rank-1 program
  should use.

## [0.14.22] - 2026-12-02

### Added

- **Negative subscript positions count from the end** — every
  subscript position of the language now accepts a negative
  index: `a[-1]` is the last element, `s[-1]` the last byte,
  `li[-1]` and `li.get(-1)` the last item, and a slice's scalar
  axis wraps the same way (`m[-1, 0:2]` is its last row). The
  valid range of a position is `-len` through one less than the
  length of its dimension; below that is still the catchable
  `IndexOutOfBoundsException`. Indices whose meaning is a data
  payload rather than a position keep their strict ranges:
  gather/scatter/takeAlongAxis cells, `List.removeAt`,
  `charAt`, `substring`, and a tensor function's `axis`
  argument do not wrap.

### Fixed

- A slice store whose coordinate or base is an already
  resolved expression no longer crashes the compiler:
  `m[1+1, 0:2] = row`, `h.m[1, 0:2] = row` and
  `makeGrid()[0, 0:2] = row` all compile — the store
  lowering's view read no longer re-resolves the base and
  indices the statement has already resolved.

## [0.14.21] - 2026-12-02

### Added

- **Positional selection in the subscript read** — with the
  tensor package imported, a single `int[]` item over a numeric
  array selects positions: `a[indices]` yields a fresh contiguous
  array with `out[i] = a[indices[i]]`, the read twin of the
  `a[indices] = values` write sugar. The selection resolves as
  the new `tensor.gather1d(a, indices)` primitive. Both forms
  read the index array as a position list — the comparison
  operators' 0/1 output included (`a[a > 0]` reads the cells at
  positions 0 and 1), so predicate selection keeps spelling
  through `where` or the scatter family, and an `argsort`
  permutation is the position list they want. Its result is
  a copy, so stores through it — chained (`a[indices][0] = v`)
  or through a reference bound to it — do not reach the base;
  out-of-range indices raise the gather family's
  `IndexOutOfBoundsException`; and the compound form
  (`a[indices] += v`) stays a compile error naming the expanded
  form. A non-int32 index-cell array and a non-numeric base are
  named rejections, and without the import the rejection names the
  missing `import tensor;` — the lowered form's real requirement.

### Fixed

- **Fancy stores that miss the tensor write path now answer** —
  a store whose subscript carries an array-valued item, in a
  shape the lowering cannot serve (no `import tensor`, a
  non-numeric base, non-int32 index cells, or a multi-item mix),
  compiled to a write at the index array's handle value: a
  silent mis-store. The store side now keeps the read side's
  named rejections on the same ladder.
- **Lambdas over lowered tensor sugar capture correctly** — the
  lowered nodes (array operators, fancy subscript reads and
  stores, slice stores and tensor compound assignments) are
  childless by design, and the capture analysis
  followed only children: an identifier adopted into a call
  plan was never classified, and the lambda died with the
  compiler's "identifier has no codegen binding" internal
  error.
- **Gather over `double` and `long` tensors no longer crashes
  the cuda backend** — with `NLANG_TENSOR_BACKEND=cuda`, a
  `tensor.gather`, `tensor.gather1d` or an `a[indices]` selection
  over a `double` or `long` tensor died with an access violation
  (inside `ncc`'s constant folding, or on the first `nvm` run)
  instead of computing the selection: the device backend's
  dispatch table bound the two 8-byte element kinds to their
  shared gather routine before that routine was installed,
  leaving them unbound. The routine itself is kind-generic, so
  the 4-byte kinds and the cpu and mirror backends never were.
- **The CUDA plugin builds in every configuration** — the plugin
  always links the CUDA static runtime, which ships built against
  the Release C runtime, yet a Debug configuration also asked its
  own sources for the debug C runtime, and the two refuse to
  share one DLL (LNK2038). The plugin now pins the Release C
  runtime in every configuration; Debug builds keep full debug
  info for their own code. Windows was the affected platform,
  and only when the plugin was configured — no Debug tree had
  ever built it, so the clash surfaced just now.

## [0.13.15] - 2026-12-02

Generics completion, part two: generic bases and the full Object
boxing face. A class can derive from a generic instantiation —
closed (`class Sub : Box<int>`) or open (`class Wrap<T> : Box<T>`)
— with inherited members appearing under the substituted
arguments, across modules. Struct, interface and function values
now enter `Object` slots: structs box as independent copies,
interfaces and functions pass through by handle, and `as` reads
each back — by struct identity, interface membership or function
signature.

### Added

- **Language: a generic instantiation as a class base.** `class Sub : Box<int>` pins the base at the declaration; `class Wrap<T> : Box<T>` follows the class's own parameters, so `Wrap<Dog>` bases on `Box<Dog>`. Inherited members appear under the substituted arguments, `super(...)` calls the substituted base's constructor, and the upcast `w as Box<Dog>` resolves against the substituted base. A bare template name in the base position stays rejected, and a base argument referring back to the owning template (`class Wrap<T> : Box<Wrap<T>>`) is an instantiation cycle, rejected at compile time. An enum argument is refused there too — the serialized base edge carries it as its integer value without the name.
- **Wire: the generic-base edge crosses the module boundary.** A class record serializes its base instantiation, so a derivation declared against an imported template (`class D : lib.Box<int>`) rebuilds in the consumer with inherited members, constructors and casts intact.
- **Language: struct, interface and function values in Object slots.** A struct value entering an `Object` position boxes as an independent copy — the box and the source no longer alias, and nested structs and string fields copy with the record. An interface reference and a function value enter by handle, no copy. `o as Point` checks the record's struct identity and copies the record out; a mismatched identity or a `null` operand raises a catchable `InvalidCastException` — a struct unbox has no null form.
- **Language: interface and function outbound casts.** `o as Greeter` walks the operand's class chain — its own implements row and every ancestor's — for the target face; `o as func<int, int>` compares the function record's signature against the target: parameter count, per-position `&` qualifiers, leaf spellings of every formal and the return. Both raise the catchable `InvalidCastException` for every wrong operand and let `null` pass.
- **Language: boxed values carry the Object protocol with value semantics.** `equals` compares the payload — struct boxes field by field, nested structs recursing, strings by content, boxes of different kinds never equal — `getHashCode` hashes the payload so equal boxes hash equal, and `toString` renders the payload: a struct box as `Name{field=value, ...}`, a string box as the content, a boxed scalar by the →string rules. Class, array and function values keep identity semantics.

### Changed

- **Behavior: boxed scalar `equals` compares by value.** Two boxes holding the same scalar compared identity before — two `5`-boxes were `equals` `0`; they compare `1` now, and `getHashCode` hashes the payload so the equals-implies-hash contract holds.
- **Behavior: a generic body's Object entry boxes struct bindings.** `Object o = tValue;` with `T` bound to a struct passed the record handle through before, so the box aliased the source; it now boxes as an independent copy, matching the scalar-bound entry on the same syntax face.
- **Wire: NCU format version 2.29.** Three in-version bumps: v2.27 adds the class record's generic-base edge, v2.28 the OP_UnboxStruct / OP_Box_ObjectTypeArg opcodes, v2.29 the OP_CheckCastInterface / OP_CheckCastFunc pair and the TypeDesc constant pool — a u32 row count plus one length-prefixed descriptor per row, written between the template table and the function section, its rows remapped by the linker on merge. Older images are refused with the recompile diagnosis; there is no migration.
- **Manual: Object, casts, inheritance, generics and the `.ncu` format synced.** The Object chapter (§4.11) gains the boxing and read-back faces and corrects two stale claims — an explicit `Object` base is legal, and array values are assignable to `Object`; the cast list (§4.5) grows struct unboxing, interface and function targets; class inheritance (§4.8.5) and generics (§4.12.1) describe instantiation bases; the format chapter (§28) documents the 2.29 layout, the new pool section and the base-edge row. Both language trees stay in sync.

## [0.14.20] - 2026-12-01

### Fixed

- **The CUDA plugin compiles again** — the 0.14.18 staging-ring
  rework cut three lines more than intended: the `CopyPeer`
  signature fell out together with the old thread-local bounce
  helper, leaving an orphaned `namespace {` and an unattached
  function body behind. Windows Debug never links the CUDA plugin
  and the bench tree was not rebuilt in 0.14.18 or 0.14.19, so the
  broken build survived until the acceptance-box re-verification;
  the fix is compile-verified on nvcc (bench Release) and on the
  box (CUDA 12.1).


## [0.13.14d] - 2026-12-01

The `http` package's client face moves into a submodule of its own:
the package ships two modules — the server and the wire format in
`http`, the client in `http.client` — and the standard-library build
collects a domain's submodule sources generically instead of one
hard-coded arm per package, so a library can organize itself into
dotted submodules without a build edit. A qualified call that stops
short of the module holding the member is now told which module that
is. The module format and the exit codes are unchanged.

### Added

- **A note naming the module behind a qualified miss.** When a
  package-qualified call asks for a member the package's root module
  does not have, the compiler searches the search path's module
  catalogue for a submodule under that prefix declaring the name, and
  a hit adds a note giving the module, the spelling that resolves and
  the import to add: `http.get(url)` under `import http;` reports that
  `get` is provided by module `'http.client'` and suggests
  `http.client.get` with `import http.client;` (or `import http.*;`).
  Several matching submodules are listed by name instead, and a unit
  already importing every one of them gets the spelling alone.

### Changed

- **The `http` client lives in `http.client`.** `HttpClient` and the
  free functions `defaultClient`, `get`, `post`, `put`, `del` and
  `request` moved out of the `http` root module into the new submodule
  `http.client` (§23.6, §23.7). `import http;` binds the root module
  alone, so a client call needs `import http.client;` — after which
  both the bare and the qualified spelling answer — or `import http.*;`,
  which loads the package module and every submodule, and there a free
  function answers under the qualified spelling only while a type name
  answers both ways (§3.9.3).
  No compatibility shim: the old `http.get(...)` spelling is the
  compile error quoted under the note above.
- **Domain packages collect their submodules generically.** The
  standard-library build appends one `<File path="<unit>/<name>.n"/>`
  entry — one archive member under the module path `<unit>.<name>` —
  for every source it finds under `stdlib/<unit>/`, replacing the
  per-package arm that had to be edited each time a package gained a
  submodule. The thirteen domain archives carry eighteen module members
  (`concurrent` also `thread`, `http` also `http.client`, `web` also
  `web.form`, `web.sse` and `web.static`), and an installed `stdlib\`
  holds one `.n` source per runtime library unit, a submodule's source
  in a subdirectory named after its module path (`http\client.n`).
- **`protected` at the top level still grants nothing extra.** Several
  modules can now share a package, so the manual's old reason for
  calling a top-level `protected` no different from `private` — one
  package, one module — no longer holds, while the rule itself is
  unchanged: a sibling module of the same package is a foreign unit
  there too, and only `public` members cross that boundary (§7.1,
  §3.9.3). Widening `protected` to the other modules of its package is
  future work.

## [0.13.13c] - 2026-12-01

Middleware scope and route branches for the `web` package: a
middleware can now attach to one route row or to one route table
instead of only to the whole app, and `group` registers a mount row
under a prefix and hands back the branch's own route table, so a
whole API branch — its routes, its middlewares, its `:id` paths —
is written relative to its prefix. The module format and the exit
codes are unchanged, and this release lifts none of the `web`
package's known limitations (§27.10).

### Added

- **Route-scoped middlewares and router groups.** `Route.use(func)`
  and `Route.use(Middleware)` wrap the handler of the row they are
  registered on, inside every wider layer; `Router.use(...)` wraps
  exactly the requests that table answers — routed through the
  `App` or called through `dispatch`/`serve` alike (§27.4).
  `Router.group(prefix)` and `App.group(prefix)` register a mount
  row under `prefix` and return the branch's own `Router`: rows
  inside read `ctx.path` relative to the prefix while the full
  requested path stays at `ctx.req.url.path`, and the branch's
  middlewares wrap every row under it and nothing else (§27.5.1).
- **Registrations hand back their row.** `on`, the verb shorthands
  and `mount` now return the `Route` row they created — the handle
  `Route.use` attaches a row-scoped middleware to (§27.5).

### Changed

- **Middleware chains are built at answer time.** The chain around
  a handler is expanded from the table that is answering and the
  row that was hit, not fixed when the app was assembled: one
  request entering the same table twice runs that table's
  middlewares twice, as two fresh segments, and a table closes its
  own registration face at its first answer — a 404 or 405 miss
  closes it too — before the chain expands, so a middleware that
  tries to grow the table it is already running on is refused on
  the spot (§27.5).

## [0.14.19] - 2026-11-30

### Changed

- **Slice assignment accepts broadcast-compatible values** — the
  value over `m[sel] = v` widens from exact shape to
  broadcast-compatible (per-dim equal-or-1, right-aligned; the rank
  stays exact and its rejection is named). The CPU walk reads the
  value through broadcast strides — a dense [1,N] value carries no
  zero stride of its own, and the shared odometer would have run off
  its buffer — and a non-dense host value densifies before the CUDA
  arm's flat staging path (which mis-reads any non-dense host value
  today). The compound op= family has run the same rule since
  0.14.17; assignment now matches, closing the 0.14.8 legacy.

## [0.14.18] - 2026-11-30

### Changed

- **The cross-device staging bounce is pinned and ring-allocated** —
  CopyStaged moves through a fixed-residency ring of eight pinned
  host slots rented round-robin with zero CUDA calls (grow-to-fit
  covers the request with one replacement allocation; the retired
  slot group frees on the stream's tail). Concurrent bounces stop
  sharing one slot and large transfers stop paying the host
  re-allocation; slot reuse stays under the existing sync-read
  contract. The rent path is capture-safe by construction,
  groundwork for the graph capture surface (deferred to 0.14.19
  after adversarial review).

## [0.13.14] - 2026-11-30

Generics completion, part one: cross-module type signatures and
qualified generic spellings. A generic declared in one module is now
fully usable from another — construction, member calls, type checks,
interface casts — and the spellings that name an imported template
(`lib.Box<int>`) work in every position a local one does. Call sites
can spell a generic function's type arguments (`pick<int>(3, 7)`),
and a lambda argument to a `func<T, ...>` formal receives its
expected type through inference.

### Added

- **Language: qualified generic spellings.** A qualified name can
  carry type arguments in every type position — declarations, `as`
  casts, `implements` clauses — and in the expression positions that
  name a type: construction (`lib.Box<int>(5)`), static access on an
  instantiation (`lib.Box<int>.tag()`), and generic calls with
  spelled type arguments (`lib.identity<int>(7)`). Naming a module
  this file does not import reports the import remedy instead of a
  resolution failure. A consumer may declare its own same-name
  template: the bare spelling binds its own, the qualified spelling
  names the imported one, and the two never convert (nominal
  identity).
- **Language: explicit type arguments on generic calls.**
  `pick<int>(3, 7)` binds `T` from the spelling; spelled arguments
  and inference coexist on one call (spelled first, the rest from
  the actuals). Wrong arity reports how many the function expects;
  the same shape on a non-generic function says so, and on a `func`
  value says the handle takes no type arguments at all.
- **Language: lambda arguments infer through generic formals.** A
  lambda passed to a `func<T, ...>` formal receives its expected
  type after the call binds the type arguments from its non-lambda
  actuals: `runTwice((x) -> x + 1, 20)` types the lambda against
  `func<int, int>`. A call whose every argument is a lambda (with no
  spelling) reports the named remedy instead of cascading lambda
  errors.
- **Language: a generic interface instantiation is a type.**
  `Pair<int, string>` works in every type position — fields,
  formals, returns, locals — and a class can implement a qualified
  instantiation (`class Impl implements lib.Pair<int, string>`).
  The bare template name is not a type: the diagnostic names the
  interface family and the fix.
- **Wire: implements edges cross the module boundary.** A class
  record serializes its `implements` clause — bare or instantiated —
  so an imported class's instances cast with `as` to the imported
  interface and dispatch through it, exactly as in the declaring
  unit.

### Changed

- **Wire: NCU format version 2.26.** Three in-version bumps:
  v2.24 adds the generic-instantiation descriptor leaves (class and
  interface families), v2.25 the class record's implements-edge
  tail, v2.26 the prelude-mirror marker on prelude-declared rows.
  Older images are refused with the recompile diagnosis; there is
  no migration.
- **Manual: generics and function-value chapters synced.** The
  generics chapter (§4.12), packages (§3.9), function values
  (§7.4), the known-limitations page and the `.ncu` format chapter
  (§28) describe the new spellings, the inference chain, the wire
  version and the one deferred shape — a typed lambda parameter
  still cannot spell a user generic instantiation (`(Box<int> b)`;
  the bare entry `(b) -> b.get()` covers it). Both language trees
  stay in sync.

### Fixed

- **Wire: a public generic class no longer poisons the import.**
  Importing a module that declared a public generic class corrupted
  the whole image read: the descriptor channel had no encoding for
  a user generic instantiation, so the consumer's stub synthesized
  a bare class name that tripped the bare-use guard. Instantiations
  now ride their own descriptor leaves, and signatures naming them
  (`Box<int>` parameters, returns, fields) carry across the
  boundary with the declaring unit's exact types.
- **Compiler: a struct's `func` field call is a delegate invoke.**
  Calling a function-typed field on a struct value silently dropped
  the invoke; the call now goes through the field's handle.
- **Compiler: a bare generic interface name is diagnosed.** The
  bare spelling used to slip through where a type was expected; it
  now reports that the interface is a generic declaration.
- **Compiler: the type-parameter cap covers interface declarations
  too.** `interface I<T1, ..., T256>` used to slip past the
  declaration-side cap that classes and generic free functions
  enforce; it now reports the same diagnostic (`The declaration "I"
  declares 256 type parameters; at most 255 are supported (the
  runtime reserves the top ordinal as a marker).`).
- **Compiler: same-pool module variable redefinition is reported.**
  Each unit of one build carries its own `$mod_` holder class, so
  the per-holder duplicate check never saw two same-named module
  variables whose units share an unqualified-name pool: the pair
  merged silently and a bare read bound whichever holder registered
  first. The build now reports the standard conflict wording
  (`"x" conflicts with an existing definition of the same name.`)
  for such variable pairs, alongside the existing
  module-variable-versus-function arm.

## [0.13.13b] - 2026-11-30

The language-gaps batch for the web framework line: a variable
written at file scope lives beside an explicit `main()` as a module
variable with exactly the visibility the unit's top-level functions
already follow; a call writes `f(null)` directly for a reference-
typed parameter; and a field initializer may use a `static const`
or an enum member of its own class. The module format and the exit
codes are unchanged.

### Added

- **Module variables.** A variable declared at file scope is a
  *module variable*: one storage owned by its compilation unit,
  read and written by bare name inside that unit (§3.1, §3.6). The
  `static` modifier is accepted and redundant on it; `const` gives
  the same constant constraint as a local `const` (§6.1). The
  unit's module variables initialize lazily once, in declaration
  order, on the unit's first touch — the static-field protocol
  (§4.8.8) — and a throwing initializer behaves as §8.3 says. An
  initializer may not directly read a module variable declared
  later in the same unit. Outside the unit the bare name follows
  the same import rules as the unit's top-level functions, and a
  qualified `p.x` names it like any other package member (§3.6).
- **`null` written at an argument position.** `f(null)` binds
  directly for a class-, interface-, `Object`-, function- or
  array-typed parameter — no intermediate null-valued local is
  required (§4.4).
  A `string` parameter still rejects it: null is not a string
  value (§4.3). Two equally specific reference overloads both
  claiming a `null` actual report the usual ambiguity.

### Changed

- **Foldable members in field initializers.** A field initializer
  may name a `static const` or an enum member of the same class —
  bare or qualified — where it formerly demanded a literal; the
  value folds at compile time, and only genuinely instance-
  dependent expressions stay rejected (§4.8.3).

## [0.14.17] - 2026-11-29

The tensor slice/duplicate l-value surface completes: mixed
slice+integer writes, in-place compound arithmetic over views, and
named gates on the shapes the language does not support. The release
also fixes a compiler crash that had hidden the whole slice
assignment surface from assertion-bearing builds.

### Added

- **Mixed slice+integer l-values** — `m[:, 1] = v` replaces one
  column, `m[1, :] += v` updates one row: an integer scalar item
  folds into the view the way a read does.
- **Compound assignment on views** — `a[sel] += v` and the other
  three arithmetic forms read the view, apply the operator cell by
  cell, and write back through it; base and items evaluate exactly
  once, and a broadcast-compatible value rides the operator's shape
  rule.
- **Named gates** — an array-valued subscript item (on reads and
  writes alike) is rejected instead of silently folding the array
  handle into a scalar offset; `tensor.gather` stays the explicit
  fancy surface.

### Fixed

- **Slice assignment crashed assertion-bearing builds** — the
  lowering re-resolved already-resolved subscript items through a
  fresh read node, tripping the slice item's resolved-flag
  assertion in every Debug/ASan build while Release replayed
  idempotently. The item early-returns when resolved; the 0.14.8
  slice-assignment corpora now register in the manifest and run
  green on Debug for the first time.

## [0.13.13a] - 2026-11-28

A function-value batch: a function reference or a lambda written
where a `func` type is expected — a parameter default or a
constructor argument — now binds against the type the declaration
gives it instead of being rejected; any expression that yields a
function value can be called directly; and a constructor parameter
default can name static members. Exported function-typed defaults
ride the `.ncu` across module boundaries. The standard library
gained the base container `Set<T>` and `Dict.getOrDefault`.

### Added

- **The `Set<T>` base container.** The `containers` prelude gained a
  third base container beside `List` and `Dict`: each element stored
  once, in insertion order, compared by the same kind-aware equality
  that decides `Dict` keys (§12.2). The method surface is `add`,
  `contains`, `remove`, `count`, `clear`, `copy`, `values()` and
  `toString()` (§12.3). Like its siblings it needs no import, and it
  lives as source in the prelude rather than in the VM.
- **`Dict.getOrDefault(key, defaultValue)`.** The value stored under
  `key`, or `defaultValue` on a miss — no entry is created and
  nothing is raised, where `get` raises (§12.2).

### Changed

- **Function references and lambdas as `func` parameter defaults.**
  A free function, a static method or a lambda can be written as a
  parameter default — `int apply(func<int, int> g = (x) -> x + 1)` —
  and a call that omits the argument takes it; the same spelling
  previously failed with the `requires an expected function type`
  error (§7.2, §7.4).
- **Function references and lambdas as constructor arguments.**
  `App(noop)`, `App((c) -> {})` and `Hold<func<int, int>>((x) -> x)`
  bind against the selected constructor's parameter type — bare,
  qualified and generic-instantiation spellings alike — where the
  same argument previously had to pass through a typed local first
  (§4.8.6).
- **Calls are a postfix operation on any function-typed value.**
  `mws[0](ctx)`, `funcs["one"](7)`, `obj.cb(2)` and `makeAdder(3)(4)`
  compile; the call suffix chains onto any callable expression, and
  a non-function receiver is a resolved expression reported as not
  callable instead of a syntax error (§5.6).
- **Static members in constructor parameter defaults.** A
  constructor default may name any static member resolvable from its
  declaration — `Store(int ttlMs = Config.DEFAULT_TTL_MS)` in bare,
  own-qualified or other-class spelling — because a constructor
  default never needs the instance under construction; explicit
  `this` and instance-member access stay rejected, and the
  diagnostic names the actual spelling instead of blaming `this` for
  a qualified constant (§4.8.6).
- **Function-typed defaults cross module boundaries.** An exported
  parameter default written as a function reference, a qualified
  static field read or a lambda is encoded in the `.ncu` and
  rebuilt at the consumer; a lambda default whose captures the
  consumer cannot see is rejected at its declaration (§28.6). The
  NCU format version stays 2.23 — the new default-value encodings
  ride the existing record — and the thirteen shipped `.npkg`
  packages are byte-unchanged.

### Fixed

- **Generic type parameters no longer lose their bare name to a
  global class.** Declaring a class with the same name as a type
  parameter (`class V` beside a generic that uses `V`) resolved the
  bare name to the global class inside the declaration, and a user
  `K` or `V` could break the prelude containers' own method bodies;
  a bare name in scope of a type parameter now resolves to the
  parameter (§4.12.2).
- **Private members of a generic class resolve across
  instantiations.** A private field or method of a generic class,
  accessed from another instantiation of the same class, failed with
  `Cannot resolve the field` while the same access on non-private
  members succeeded (§4.12.2).

## [0.14.16] - 2026-11-27

The acceptance-box leg of the 0.14.15 merge: the merged world is now
verified on Linux (GNU ld, GCC, CUDA sm_89) at build, unit, e2e and
device level. This release fixes everything the sweep surfaced —
runtime defects on the device and network paths, POSIX semantics in
the tool suite, and a timing-gate probe family that had never
actually run under a gate.

### Fixed

- **`tensor.viewSumI` under an active device backend** — the function
  dereferenced the raw payload pointer, which the D2 mint gate makes
  a device address; it segfaulted. Views are staged to host memory
  first, like every other native consumer.
- **TCP graceful-shutdown rebind on Linux** — a server that
  force-closed its keep-alive connections left TIME_WAIT endpoints
  and the immediate rebind failed with "address already in use";
  stream sockets now bind with SO_REUSEADDR (UDP keeps the strict
  duplicate-bind contract).
- **Exit codes beyond 255 in the e2e suite** — POSIX carries 8 exit
  bits, so corpora pricing composed full-width codes failed on every
  POSIX host with exact low-byte truncation. The runner compares in
  the OS-visible width; Windows keeps the full code.
- **The cuda double-run list** — it rode a retired positional filter
  argument the runner silently ignored, so the leg had been running
  the entire 2300-entry tour instead of its 223 entries. It moves to
  the manifest channel, gains the device-ABI row and the control
  surface the 0.13 merge added, and the runner refuses empty
  override manifests and extra positional arguments.
- **The timing-gate probes** — the run-phase environment snapshot
  starved the stub VM of its sleep variable (every kill-point probe
  measured a no-op pass), and the stub tools had lost the Windows
  spelling. The probes now pass on both hosts.
- **Package-native members** — the probe corpus hardcoded the
  Windows library name, so POSIX resolved the loader's request to
  the build tree's copy instead of the package cache; members keep
  the host spelling and the corpus runs from a neutral directory.
- **POSIX host support in the gate tooling** — interpreter paths,
  cygpath arms, stub executables and the bash probe are branched per
  host; the qtest offscreen property no longer evicts the per-tree
  scratch environment; the Linux box runs the gate selftests green.

## [0.14.15] - 2026-11-27

This release folds master's in-flight lines into the device branch.
The web framework and the package artifact consumption (F1) ship
together, the standard library gains the `json` and `web` packages
plus the binary-file and random-bytes helpers, and the NativeHost
ABI moves to 17 (the device selector). The device branch's own tensor
and device surface is unchanged; the new lines are described in the
manual's web chapter (27) and the format references (28/29/30).

### Added

- **The `web` package** — a self-contained web framework: the `App`
  facade, the route table and the middleware chain, sessions and the
  session store, static file serving, server-sent events and
  multipart form handling. Two self-terminating examples ship with
  it.
- **The `json` package** — `json.parse` builds a `JsonValue` tree from
  text; the full DOM (`JsonText`, the kind classes and the parser)
  and `JsonException` name every parse failure.
- **Package artifact consumption (F1)** — imports now resolve from
  compiled `.npkg` artifacts, not just source: third-party packages
  ship as artifacts (native library members included), and the import
  semantics — dotted and wildcard imports, source-before-artifact
  ordering, first-artifact-directory precedence — are documented.
- **`fs.writeBytes` and `fs.modifiedTimeMs`** — the binary write and
  the last-modified-time helpers.
- **`math.randomBytes`** — cryptographically secure random bytes from
  the operating system, raising a named `Exception` when the source
  is unavailable or the count is out of range.

### Changed

- **NativeHost ABI 17** — the ABI version stamp moves from 16 to 17
  for the device selector hook; the manual's ABI chapter (30) records
  the history entry.

## [0.14.14]

### Added

- **The NLang IDE (nide) builds and ships on Linux** — the Qt5 Widgets
  IDE joins the Linux build: solution tree, editors, build/run and the
  embedded terminal panel (libvterm over a pty), the embedded help
  browser (Qt WebEngine), the Chinese/English translations and the
  self-contained deploy layout (tools, Qt runtime closure, platform
  plugins, stdlib and native modules beside the executable, with a
  prefix-relative `qt.conf`). Linux packages ship as portable archives
  (`NLang-<version>-linux64.tar.gz`); the premise is a Qt 5.15 install
  with the `Core`, `Gui`, `Widgets` and `WebEngineWidgets` modules.
  Widget tests run headless through the offscreen QPA; the POSIX pty
  arm gained a real working directory, full-write input and a
  stale-pid guard. Windows builds are unchanged.

## [0.14.13]

### Added

- **`examples/mnist_mlp/mnist_ddp.n`** — data-parallel training as a
  shipped example: the same seeded two-layer perceptron as
  `mnist_mlp`, with each mini-batch split into one shard per device,
  parameters copied across by the device-spelled `tensor.toDevice`,
  and shard gradients allreduced by mean before the SGD step. On a
  machine below two devices the program reports a reasoned skip and
  exits 90; on `cuda` the loss curve follows the single-device run to
  float rounding.

### Fixed

- **The `tensor.streamCreate(0)` gloss** — the user manual (the
  0.14.11 entry included) glossed device `0` as "the main stream",
  which is not what it is on a device backend: `0` names the device,
  the created handle names a stream of its own on it, and the
  device's main stream keeps its own name — handle `0`, which
  `streamPush` routes a scope to without opening a side stream (on
  `cpu` and `mirror` every in-range creation returns that same `0`).
  The manual, the stdlib interface comments and the new `mnist_ddp`
  example now spell this out.

## [0.14.12]

### Added

- **`tensor.toDevice(a, device)`** — the device-spelled transfer: the
  copy lands on the named device; a host operand uploads, a device
  operand crosses devices — a direct peer copy where the hardware
  allows point-to-point access, staged through pinned memory
  otherwise. The id must stay below `tensor.deviceCount()`; a foreign
  one raises. Inside a stream scope the spelling that omits the
  device follows the scope's device.
- **Cross-device operand routing** — computation follows the operands:
  a kernel over operands living on one device runs on that device,
  including inside a pushed stream scope. The limitation recorded for
  0.14.11 lifts: a pushed-scope creation and a `toDevice` result now
  combine freely in one expression, and only genuinely foreign operands
  raise, naming both sides and the transfer that fixes it.

### Fixed

- **`tensor.concat` along an inner axis on the device** — the device
  kernel joined along axis 0 only and raised `Exception` for every other
  axis, where the host path had a result. A general join kernel folds
  any axis, so both paths agree at every rank.
- **`tensor.concat` of `double` and `long` arrays on `cuda` produced
  wrong values** — the 64-bit joins launched with the 32-bit element
  kind, so the copy moved half the bytes of each cell: results carried
  the wrong numbers with zeros at the tail.
- **Empty arrays faulted on the device** — operations that legitimately
  carry or mint an empty value (elementwise ops over empty operands,
  zero-cell joins, empty index sets, zero-size fills and copies)
  enqueued a grid of zero blocks — an invalid CUDA configuration — and
  faulted on `cuda`. A zero-cell launch now enqueues nothing and the
  already-correct empty result stands, matching the host path.

## [0.14.11]

### Added

- **`tensor.deviceCount()`** — reports how many devices the active
  backend has: none on `cpu`, exactly one on `mirror`, the CUDA count
  on `cuda`. It is also the bound for `tensor.streamCreate(device)`.
- **`tensor.streamCreate(device)`** — the device-spelled creation: it
  takes a stream-pool slot on the named device, and the handle keeps
  that device so pushing it routes the arrays the scope creates
  there; kernels and transfers still land on device 0, so such an
  array and a `toDevice` result fault when combined until
  cross-device routing lands. Device `0` — the main stream — is
  nameable everywhere; any other foreign device raises. Each
  device's stream pool, memory pool, staging buffers and peer-access
  enablement initialize lazily when the device is first used.

### Fixed

- **ndb displays a view over a device-resident array through a staged
  host copy** — `p`, `info locals` and the machine protocol behind the
  nide debugger printed the device owner's two descriptor cells as
  element values: the display showed pointer fragments instead of the
  elements, and a view reaching past those cells read beyond the
  record's end. The debugger now stages the owner's payload with one
  bulk device-to-host copy before reading — the same arm `toString`
  uses. The display of a device-resident record keeps its existing
  behaviour, now through that shared staging.

## [0.13.13] - 2026-11-26

This release absorbs both lines' in-flight versions: the master
line's package artifacts (F1) and the dev line's web framework
ship together under the [0.13.12] entry below, and the dev line's
library layering refactor is [0.13.12a] (no user-visible surface
change). Those entries sit below 0.13.13, dated by their own
lines' release days; read them together with this one.

### Changed

- **Manual: web framework chapter, formats renumbered.** The `web`
  package joins the specification's library reference as chapter
  27, and the format references on NCU, NPKG and ABI move to
  chapters 28/29/30. Both language trees stay in sync.
- **web: `setCookie` rejects a value a cookie cannot carry.** The
  value faces handler code, and one byte outside the range RFC 6265
  lets a cookie carry — a `;` above all — would smuggle its own
  attributes into the Set-Cookie line, so an unshippable value now
  throws a named exception at the call site instead of shipping a
  malformed line. The full printable-ASCII edge table and the
  double-quoted form ship as written.
- **web: error messages follow the package's naming convention.**
  `RequestContext.next` and `form.Form` now spell their diagnostics
  with the `web.<class>.<method>:` prefix the rest of the package
  already uses.

### Fixed

- **web: a failed chain no longer ships its half-open stream.** A
  middleware that opened a streaming answer and then threw left the
  body channel behind, so the writer shipped the orphan stream
  instead of the rebuilt error body. The error stage now closes the
  channel first — a producer parked on it wakes with
  `ChannelClosedException` — and the plain rebuilt body is what
  ships.
- **http: server teardown cancels a parked streaming response.**
  `drain()` and `close()` closed only the socket of a connection
  whose pump was parked on its body channel — the one shape a socket
  close cannot wake — so the producer kept pushing frames into a
  response already declared dead. The teardown now closes the channel
  with the socket, and the pump and the producer both wake with
  `ChannelClosedException`.

## [0.14.10]

The Linux port — the core toolchain (compiler, VM, debugger, the
ncc/nvm/ndb tools, the standard library and the tensor package with
the cpu backend and the CUDA device plugin) builds and runs on Linux
alongside Windows, verified end to end on a 2×RTX 4090 machine (unit
suites, the full e2e corpus, the tensor e2e subset on the CUDA
backend and single-GPU mnist training).

### Added

- **Linux support** — the core toolchain builds and runs on Linux
  (GCC, single-config CMake; flex/bison as on Windows).
- **Socket error constants** — `SocketException.AddrInUse` and
  `SocketException.HostNotFound` hold the running platform's OS
  error numbers (the Winsock codes on Windows, `EADDRINUSE` and the
  resolver's no-such-name code on POSIX), so an `errorCode`
  comparison stays correct on every operating system.

### Fixed

- **HTTP cancellation is prompt on every platform** — closing a
  body reader before the body ends (a cancel) now drops the
  connection immediately instead of lingering in an orderly drain
  for up to 200 ms, so a server-side streaming producer observes
  `ChannelClosedException` right away instead of possibly running
  to completion first.
- **Concurrent ping and resolve wakeups no longer stall to the
  deadline** — a co-waiter draining the shared wakeup pipe could
  swallow another waiter's ack, parking a deadline-bounded wait for
  its whole budget over a result that was already done; every job
  wait now re-checks on a 100 ms slice capped at the deadline.
- **Broken-stream writes surface as catchable errors on Linux** —
  SIGPIPE is ignored so a write to a dropped peer answers EPIPE
  through `SocketException` instead of terminating the process.

## [0.13.12a] - 2026-11-25

Library-layering refactor with no user-visible surface changes: a
new internal static library `nlang_core` carries the shared
compiled-module vocabulary — module wire format, bytecode
spelling, disassembler, loader and linker — and the bytecode
backend moves from `nlang_vm` into `nlang_compiler` under
`src/compiler/codegen`. The shared vocabulary's public headers now
live under `include/nlang/core`. This severs the former
`nlang_vm ↔ nlang_compiler` link-time cycle: the compiler builds
on `nlang_core` alone, and the VM stays pure execution.

Language, standard library, diagnostics, exit codes and the NCU
wire format are unchanged — byte-for-byte, verified by a
path-normalized diff over every stdlib and example artifact built
before and after the split.

## [0.14.9]

Stream orchestration — scoped multi-stream execution with event
join and deterministic per-chunk PRNG windows.

### Added

- **Stream primitives** — `tensor.streamCreate() → int`,
  `tensor.streamDestroy(int)`, `tensor.streamPush(int)`,
  `tensor.streamPop()`, `tensor.streamJoin(int)`. Everything
  enqueued between a `streamPush`/`streamPop` pair lands on the
  pushed stream (nesting like braces; the nesting bottom is the
  main stream; an unbalanced `streamPop` raises). `streamJoin`
  orders the handoff — the main stream's subsequent operations
  see everything the joined stream wrote.
- **Deterministic PRNG windows** — `tensor.uniform` inside a push
  scope takes a private, non-overlapping window of the global
  random sequence, fixed at enqueue time (program order), so
  concurrent chunks never draw each other's numbers. Main-stream
  draws ride the sequence directly.
- **`tensor.seed(s)`** — reseed the global random engine the
  creation family draws from. The engine starts from an arbitrary
  seed each run; after `tensor.seed(s)` the whole draw sequence —
  main-stream and per-stream windows alike — replays identically
  on every run (the seed also resets the chunk-window cursor).
  Negative seeds raise.
- **Backend neutrality** — on the `cpu` and `mirror` backends
  every stream call succeeds as a no-op: the same program text,
  draws and results on every backend, only the wall clock differs.
- **`examples/mc_streams`** — four-stream Monte Carlo π
  estimation (the embarrassment-of-parallel driver shape),
  deterministic by construction;
  `tests/bench/mc_streams_torch_bench.py` compares its
  whole-program wall time against a PyTorch spelling of the same
  workload (manual tool, intentionally not gated).

### Fixed

- The per-axis CPU walks (`tensor.sort`/`argsort`,
  `tensor.scatter`, `tensor.scatterAdd`, `tensor.unique`/
  `uniqueCounts`, `tensor.takeAlongAxis`) wrote their results
  through a landing view whose stride pointer pointed into a
  destroyed temporary — silently wrong output (all of a sorted
  line collapsing into its first cell) on builds where the freed
  memory was not reused benignly. The landing is now filled in
  place and the landing record can no longer be copied, so the
  defect class is a compile-time rejection.

Gate: Debug unit 145/145, ASan unit 145/145, full cpu e2e 2218
passed + 0 failed, CUDA double-run 206/206. mnist guardrail: acc
0.896.

## [0.13.12] - 2026-11-23

Package archives as a distribution unit: a third-party library can now
ship as one `.npkg` archive that the compiler and the runtime both
consume directly — imports resolve through its member table at compile
time, unit images link at load time, and a mixed library's native DLL
rides the same archive, extracted to the user package cache before
loading. The standard library itself is repackaged into thirteen
domain packages on the same container. Not backward compatible by
design.

Name resolution through library packages now matches its project-module
twin: `import p.*;` opens a library package's submodule subtree the way
it opens a project directory's, and a module-qualified chain reaches the
static methods, static fields and enum members of a library class at any
depth — spellings the compiler used to reject while accepting the same
shapes written against a project module.

Web framework on top of the `http` package: the `web` package brings
routing with `:name` captures and a trailing `*` catch-all, a
middleware chain, cookie-backed
sessions, mounted static-file serving with `ETag`/`Last-Modified`
revalidation, a server-sent events helper, and form parsing for both
browser encodings — with a `MultipartBody` builder and uploads saved
under sanitized names.

Lambda review-fix pass over 0.13.10: currying, catch-variable
capture and static-field lambda initializers arrive, and a
shadowed-capture misroute is fixed by resolving captured access
through the bound display-field descriptor instead of the field
name. Not backward compatible by design.

This release also absorbs the master-line releases 0.13.9 and
0.13.10: everything user-visible on that line lands here —
value-type references and the retired `out` parameter mechanism
(0.13.9), lambda closures and per-iteration loop-head capture
(0.13.10), NCU format v2.23 included. Those entries sit below
0.13.11, each dated by its own line's release day; read them
alongside this one.

### Added

- **Library archives as an import surface.** With no source supplying a
  module, the compiler checks `<name>.ncu` in a directory and then the
  member tables of its `.npkg` files in file-name order; the first
  directory with a provider wins. A matched artifact contributes
  declaration stubs, never bodies; source keeps priority over artifacts
  across the whole search path, so shipping sources next to an archive
  stays deterministic. A wildcard `import a.b.*;` takes the union of
  source modules and package members, and an artifact-only module feeds
  the unimported-name diagnosis the way a source module does: writing
  `tp.sub.Fn.f()` without an import still suggests `import tp.sub;`. A
  program package — one with an entry record — is an executable
  closure, not a compile-time import provider; at run time the entry
  archive's own members load first, then the search path serves the
  rest of the closure.
- **The standard library in thirteen domain packages.** The runtime
  standard library ships as `concurrent.npkg` (`thread` and
  `concurrent`) plus the single-module packages `io.npkg`, `math.npkg`,
  `fs.npkg`, `tensor.npkg`, `net.npkg`, `http.npkg`, `url.npkg`,
  `system.npkg`, `gzip.npkg`, `regex.npkg`, `json.npkg` and
  `web.npkg`. Archive file names describe distribution domains; imports
  resolve the member module paths. The preset modules `lang` and
  `containers` stay embedded at compile time with no runtime members.
- **Native members in a package archive.** A mixed library's host DLL
  packs into its archive through the project file's `<Natives>` block.
  The operating system cannot map a library straight out of an
  archive, so opening a package also extracts each native member to a
  per-package directory under the user package cache —
  `NLANG_PKG_CACHE_ROOT` relocates the root — and loading appends that
  directory to the native search path. A loose library beside the
  executable or on an earlier layer still outranks the packed copy; a
  cached copy matching the member is left alone, one that differs is
  replaced. A package whose declarations stay outside a program's
  closure is extracted but never loaded, and consumers need neither
  the library file itself nor a dedicated search-dir entry for it.
- **The `web` package.** An application layer over `http`: `App`
  owns the server and the middleware chain, routes register through
  `on` and its verb shorthands with `:name` captures and a trailing
  `*` catch-all, `mount` hands a prefix's subtree to a handler or a
  second route table, `useSessions` turns on cookie-backed sessions,
  and `setNotFound`/`onError` reshape misses and failures.
- **Static file serving.** `web.static.StaticFiles` serves a mounted
  directory: index file, `Cache-Control` max-age, `ETag` and
  `Last-Modified` revalidation, dot-file refusal.
- **Server-sent events.** `web.sse.Sse` writes framed SSE events
  onto a response held open — the SSE semantics chapter 23 leaves
  to the application.
- **Form parsing.** `web.form.Form.parse` decodes
  `application/x-www-form-urlencoded` and `multipart/form-data`
  bodies into `FormData` under `FormOptions` budgets: a foreign
  content type answers `415`, malformed grammar answers named `400`
  diagnostics, an exhausted budget answers a named `413`.
- **`web.form.MultipartBody`.** The client side of the same
  message: `addField` and `addFile` register parts — `addFile`
  copies its data at registration — and a registered `Content-Type`
  carrying CR or LF is refused.
- **Upload saving.** `FormFile.safeName()` cleans a client name for
  storage: the client path stripped, control bytes out, reserved
  device names prefixed, truncation at a UTF-8 boundary. `saveTo`
  writes under that name plus a random hex suffix, `saveAs` writes
  verbatim.
- **`math.randomBytes(count)`.** Fresh bytes from the operating
  system's cryptographically secure random source; a negative
  count, a count over the 16 MiB ceiling or an unavailable source
  answer named diagnostics. Session ids and multipart boundaries
  draw from it.
- **`fs.writeBytes(path, data)` and `fs.modifiedTimeMs(path)`.**
  Whole-file byte writes, and a file's last-modified time in
  milliseconds since the Unix epoch, on the clock `http.HttpDate`
  reads — the static-file revalidation feeds on it.
- **`net.TcpStream.isEof()`.** Whether the peer's end-of-stream has
  been observed: sticky, and never set by a timeout, so a caller
  separates "the peer is done" from "nothing has arrived yet".
- **`http.HttpServer.drain(graceMs)` and `isServing()`.** The
  graceful shutdown state machine: `drain` stops accepting, serves
  the in-flight requests within the grace window and reports the
  connections it forced closed; `isServing` reports whether the
  accept loop is up. `web.App` forwards `drain` and `close`.
- **Expression-body nesting (currying).** A lambda's expression
  body may itself be a lambda — `(x) -> (y) -> x + y` under
  `func<func<int, int>, int>` returns a closure that captures the
  outer parameter. Expression bodies are normalized to a
  single-return block before capture analysis, so every capture
  rule (value and `&` forms, loop-head freshness, shadowing)
  applies to both body shapes alike.
- **Catch-variable capture.** A lambda written inside a `catch`
  handler captures the handler's variable like any outer local —
  `func<string> msg = () -> e.message;` reads the exception object
  the clause bound.
- **Lambdas as static field initializers.** A static field of
  function type may be initialized with a lambda —
  `public static func<int, int> dbl = (x) -> x * 2;` — evaluated
  once by the class's static initializer at first use. Invoking it
  through the type name (`Cfg.dbl(21)`) is the receiverless call
  shape for a `func`-typed static field; instance field
  initializers remain constant-expression positions.

### Changed

- **Container format 1.1.** `.npkg` member-table rows now carry a kind —
  `0` a unit image, `1` a native host library — with native members
  keyed by file name (`nlang_<ns>.dll`) and no import ever resolving to
  them. Members are written sorted by name and the header records no
  timestamps, so packing the same set twice produces byte-identical
  archives. A reader accepts major `1` with a minor not above its own:
  an older tool rejects 1.1 archives, and the current reader still
  reads 1.0.
- **Two new diagnostics around packages.** Two library packages in the
  winning directory both containing the same module are a compile-time
  error naming both archives (`Duplicate package 'a.b.c':
  '<first>.npkg' and '<second>.npkg'.`), so a leftover package from a
  repackaging cannot silently shadow its replacement. The
  module-not-found diagnostic appends a note for every package that
  could not be opened during the scan, and a package whose member table
  names the module but whose member image is invalid is reported as a
  failed module load, not as missing.
- **`fs.readBytes` returns `byte[]`.** The whole-file read answered
  `int[]` with one octet per element; the octets now arrive as a
  `byte[]`, the shape `fs.writeBytes` takes. Not backward
  compatible by design: call sites that indexed the `int[]` re-read
  them as `byte[]`.
- **The default client read timeout is 30 seconds.** The `http`
  client's default `readTimeoutMs` grew from 10000 ms to 30000 ms,
  so a slow server-handler read on an otherwise healthy machine no
  longer raises a spurious `TimeoutException`. The budget stays
  bounded to catch hung connections, and each client still sets the
  field itself.

### Fixed

- **Shadowed captures resolve by identity.** A captured reference
  now walks the display chain by the bound display field's parent
  class, not by field name: a lambda capturing an outer `n` while
  an inner scope redeclares `n` reads and writes the declaring
  scope's storage for both value and `&` captures.
- **Qualified names and wildcard imports behave the same through
  library packages as through project modules.** A chain such as
  `http.HttpResponse.reasonPhraseFor(404)` — an opened module path,
  then a type, then its member — compiled when the class lived in a
  project module and failed when the very same class lived in a
  library package: the resolver's library arm claimed the whole
  chain as a module path (`Module 'http.HttpResponse' is not
  imported`), and every remedy it suggested the compiler itself then
  rejected — the class is not a module, and `import http.*;` was
  refused outright for library packages. Enum members worked one
  segment deep while class statics did not work at all. Both sides
  now walk the chain by one rule: after an opened module path, a
  segment that names a type hands the rest of the chain to that
  type's scope — static methods, static fields and enum members, at
  any depth — and `import p.*;` opens `p` with its whole submodule
  subtree for library packages as it does for project units, so a
  flat library package's wildcard is equivalent to its exact import.
  Only a name that genuinely is a module path is told `is not
  imported` now; a missing member of a reached type reads as a
  missing member.

## [0.13.10] - 2026-11-22

Lambda expressions and closures deliver the program of
`docs/dev/lambda_closure_design.md`: `->` writes a function value
in place wherever a `func` type is expected, captured outer locals
move to heap storage shared with the enclosing scope, loop heads
bind a fresh variable per iteration, and closures gain their own
identity surface. The module format rises to NCU v2.23; modules
compiled by earlier compilers are rejected with the
outdated-version diagnostic. Not backward compatible by design.

### Added

- **Lambda expressions.** `(params) -> body` produces a function
  value at the same consumer positions as a function reference —
  declarations, assignments, returns, call arguments, array
  elements, init-list entries. The parameter list takes bare
  identifiers (the type and `&` marker come from the expected
  type), typed identifiers (exact positional match, no variance)
  or the empty form; the body is an expression (its value is the
  return value) or a brace block (returning through `return`; a
  `func<void>` block needs no `return`). A lambda with no expected
  function type is a compile error, as are default-valued or
  generic parameter lists and a lambda as a field initializer.
- **Capture.** An outer local referenced in a lambda body is
  captured: its storage moves to the heap and is shared by the
  lambda and the enclosing code — writes on either side are
  visible to the other, and several lambdas capturing one variable
  share the single storage. `const` locals stay const, `static`
  locals are not captured (the body addresses the static slot
  directly), instance-member access captures the receiver, and an
  `&` reference captures the binding itself, writing through to
  the referent's storage.
- **Closure identity and rendering.** Two evaluations of one
  lambda literal within a single activation of its scope are equal
  under `==`; re-activating the scope — calling the containing
  function again, entering the next loop iteration — yields an
  unequal closure. `toString` renders `"lambda"` off the function
  record's lambda flag; `==`/`!=`/`null` otherwise follow the
  function-value rules.
- **Reference-form returns on closures.** A lambda under a
  `func<int&, int&>` expectation may declare `&` parameters and an
  `&` return: writes through a `&` parameter reach the caller's
  storage, and returning a reference to a captured variable is
  legal — its storage is already on the heap. A lambda recurses
  through the local it is bound to.
- **Lambdas in generic context.** A lambda inside a generic
  function or a generic class method captures type-parameter-typed
  variables with their real runtime instantiation: `typeName(T)`
  and `==` dispatch on the actual type argument, matching the
  behavior outside the generic body.
- **Zero-parameter lambdas spawn.** `thread.spawn` accepts a
  `func<void>` lambda written in place as the spawn target; a
  value-returning spawn with a lambda goes through the explicit
  delegate local, like the bound-method form.

### Changed

- **Loop heads bind per iteration.** A variable declared in a
  `for` or `foreach` head is a new variable on each iteration: a
  lambda captured in an iteration holds that iteration's value,
  not the loop's tail value. Without capture there is no
  observable difference; a single-statement loop body is exactly
  the braced form.
- **NCU v2.23.** Function records carry a lambda flag after the
  generic flag, and function-value handles pair their
  instantiation descriptor — `OP_MakeFunc` takes a `descIdx`
  operand beside `funcIdx` so a generic target's handle names its
  descriptor row. Modules from earlier toolchains must be
  recompiled.

## [0.14.8]

Slice assignment — the write half of the slice surface. The
subscript-assign statement accepts slice items and lowers to
tensor.assignInto over the slice view.

### Added

- **`tensor.assignInto(view, values)` / `tensor.assignIntoS(view,
  scalar)`** — the write half: the view's strides route each write
  to the owning record, so a slice view writes through to its base.
  The scalar arm covers every cell (the region-zeroing spelling);
  the array arm requires an exact shape match (v1 carries no
  broadcasting).
- **Slice assignment statements** — `m[0:2, 1:3] = v` lowers to
  `tensor.assignInto` over the slice view; the read path's
  normalization, gates and residency are the single source of the
  view's shape, strides and writability. A broadcast-axis view is
  read-only (the assignment raises); an empty selection writes
  nothing; a value whose shape misses the view's shape raises.
  Without the tensor package the statement is a compile-time
  rejection naming the missing import.
- **Device kernel** — one thread per view cell, each write routed
  stride-aware to the owner's buffer; the scalar arm carries the
  constant in the launch parameters (no values staging for a
  one-number broadcast).

Gate: Debug unit 145/145, ASan unit 144/145 (regex_redos_run
timed out under parallel leg load, 321s serial green), full cpu e2e
2214 passed + 0 failed, CUDA double-run 200/200. mnist guardrail:
acc 0.895.

## [0.13.9] - 2026-11-20

Value-type references complete the four-phase program of
`docs/dev/value_type_reference_design.md`: struct records become
stable in-place storage, `&` becomes the explicit reference notation
for locals, formals, returns and foreach variables, and the `out`
parameter mechanism retires in favor of reference formals. Phase 1
(deep value comparison, generic struct type arguments) shipped with
0.13.0; this release delivers phases 2-4. Not backward compatible by
design.

### Changed

- **Struct records are stable (phase 2).** Assigning a struct or
  storing into a field/element updates the destination record's cells
  in place instead of rebinding the slot to a fresh copy; List/Dict/Set
  element writes land in the stored record; a static slot holds one
  record for its lifetime; record access works at cell granularity
  (the whole-record lock is gone) and wide rows carry their hi cells
  through in-place copies. Writes through a reference and writes to a
  container element are the same storage — there is no copy-out/
  copy-in window left to observe.
- **The `&` reference notation (phase 3).** `&` marks locals, formals,
  returns and foreach variables as references; container getters
  expose stored records by reference; on class and other
  identity-reference types `&` reads as an equivalent mark. Value
  semantics remain the default for scalars, enums, structs and
  strings.
- **Reference formals replace `out` parameters (phase 4).** Every
  stdlib signature that used `out` now declares `&` (`net`'s
  `recvFrom(buf, string& peerAddress, int& peerPort, …)` and the ICMP
  variant, the http parser's consumed counter); the shipped example is
  renamed `reference_formals.n`. Each retired spelling gets a named
  migration diagnostic that points at the `&` form: `out parameters
  are retired; declare "x" as a reference formal instead.`, `the out
  argument marker is retired; pass "x" to a reference formal
  instead.`, `the out type marker is retired; use the reference mark
  instead.` `out` remains a reserved word.
- **Migration behavior differences** (design §3.10): when an exception
  interrupts a call, partial writes through a reference formal stay
  visible — the `out` write-back never fired after an unwind; when the
  same variable is both a reference argument and receives the call's
  result, the return value wins — the `out` write-back used to
  overwrite it after the call returned; reference formals accept
  fields and array elements as arguments, where `out` accepted only
  local variables (a capability gain, not a break).
- **Debugger front ends can surface pending stops.**
  `DebugSessionController::HasPendingStop(contextId)` is true while a
  context's stop is decided but not yet resumed (it holds the freeze
  token or waits in the freeze queue) — pending-stop indicators no
  longer need to bet on timing.

### Removed

- **The `out` wire format.** The module format rises to NCU v2.22:
  `OP_CallStaticOut`, `OP_CallMethodDirectOut` and `OP_CallDelegateOut`
  are gone together with the out-mask write-back channel and the
  `PTDF_Out` bit — bit 0 of the function-value qualifier byte and of
  the parameter-descriptor flags byte are freed (bit 1 marks `&`, bit
  2 marks `const`). Modules compiled by earlier compilers are rejected
  with the outdated-version diagnostic and must be recompiled.

## [0.14.7]

The indexing and scatter completion: the argsort consumer becomes a
first-class op, the dedup pair lands, and the scatter family gains
the accumulate semantics the gradient spellings need.

### Added

- **`tensor.takeAlongAxis(a, axis, indices)`** — per matched axis
  line, `out[line, k] = a[line, indices[line, k]]`; the indices
  share the source's shape and `argsort`'s output feeds it directly
  (the sorted array at every rank). Every index is bounds-checked —
  the gather discipline's named raise, no wrap (numpy's
  `take_along_axis` without the broadcast allowance).
- **`tensor.unique(a)` / `tensor.uniqueCounts(a)`** — the sorted
  unique values of the flattened array (any rank) and the aligned
  counts; a NaN run dedupes to one trailing NaN (modern numpy),
  an empty array yields the empty result.
- **`tensor.scatterAdd(a, axis, indices, values)` /
  `tensor.scatterAddInto(a, indices, values)`** — the accumulate
  twin of scatter: duplicate indices SUM (every contribution lands —
  the gradient spelling), by atomics on the device and serial adds
  on the walk. The into form accumulates in place on a rank-1
  array. Out-of-range indices raise the scatter discipline's named
  exception (not cupy's silent wrap).

Gate: Debug unit 134/135, ASan unit 134/135 (net_platform = known
environment failure), full cpu e2e 1997 passed + 2 known net-ping
environment failures, CUDA double-run 201/201. mnist guardrail:
acc 0.895.

## [0.14.6]

The stable sort pair for the tensor surface: `sort` and `argsort`
per axis line, in the numpy sense — ascending, stable, NaN to the
end — closing the gap between the argmax family (a winner per
line) and the full ordering.

### Added

- **`tensor.sort(a, axis)`** — each axis line sorts independently
  in ascending order and the result keeps the input's shape. The
  sort is stable (equal elements keep their original relative
  order); floats follow the numpy NaN rule — a NaN cell sorts to
  the end of the line.
- **`tensor.argsort(a, axis)`** — the int32 permutation that would
  sort each line (the argmax family's first-wins ordinal
  contract), same shape as the source. The rank-1 spelling
  round-trips through `gather`: `gather(a, 0, argsort(a, 0))` is
  the sorted array; higher-rank consumers read the permutation per
  line (element indexing — a take-along-axis surface is future
  work).
- **CPU walk + device kernel** — the CPU path runs
  `std::stable_sort` per line over (value, ordinal) pairs; the
  CUDA path runs one thread per line with an in-thread insertion
  sort. Lines above `kSortMaxLine` (4096) route to the host walk
  so the fixed device buffer cannot overflow. All four numeric
  element kinds on both paths.

Gate: Debug unit 133/135, ASan unit 133/135 (net_platform = known
environment failure; debugger freeze = load-timing flake, serial
green), full cpu e2e 1987 passed + 2 known net-ping environment
failures, CUDA double-run 191/191. mnist guardrail: acc 0.895.

## [0.14.5]

The stream-ordered memory and the compute/transfer overlap: the
hand-written device pool retires for CUDA's stream-ordered
allocator (`cudaMallocAsync`/`cudaFreeAsync`), and bulk transfers
run on a staging stream that overlaps the compute stream's
already-enqueued kernels. The zero-block pathologies of the
hand-written pool (the `cudaMalloc(0)` NULL misread as
out-of-memory) retire with it.

### Added

- **Stream-ordered device memory** — `PoolAlloc`/`PoolFree` are
  `cudaMallocAsync`/`cudaFreeAsync`: the allocation and the release
  are ordered inside the stream like any kernel, same-stream reuse
  is safe by the driver's own serialization, and the pool's release
  threshold keeps memory resident across synchronizations (the
  NVIDIA guidance for sync-heavy tensor loops). The zero-byte
  pathologies of the hand-written pool (a zero-byte scratch request
  reaching `cudaMalloc(0)`) retire — the stream-ordered allocator
  handles zero natively.
- **Compute/transfer overlap** — bulk transfers (whole-array
  staging, `toHost`/`toDevice` blocks above 64 KiB) run on a
  staging stream that overlaps the compute stream's
  already-enqueued kernels, with an event handshake keeping the two
  streams ordered (the compute stream waits for the staging copy
  before consuming the data). Element-level transfers and the
  observation-point contract are unchanged.

## [0.14.4]

The device status contract (ABI v14): every device hook returns a
vendor-neutral status record, and the virtual machine converts a
failed status into the language exception at the call site — the
category-to-family mapping lives in one place. Execution faults are
sticky: the backend parks a failure it cannot report through its
caller, and every observation point drains the register as data
before its own work, so a fault can no longer be lost.

### Added

- **The device status contract (ABI 13 → 14)** — `alloc`, `zero`,
  `free`, `copyH2D`, `copyD2H` and `sync` return a
  `TensorDeviceStatus` (ok / out-of-memory / bad-index /
  divide-by-zero / fault, the offending cell, the vendor's static
  detail text). No vendor error code enters the shared header; the
  mirror backend implements the same contract over host memory (the
  neutrality touchstone), and a host allocation failure surfaces as
  an out-of-memory status too.
- **Sticky device-fault register** — a failure the backend cannot
  hand to its caller (a GC release inside the sweep invariants, an
  execution fault surfacing at a sync whose slot has no error
  parameter) parks in the register; every observation point drains
  it as data first. The deferred-fault attribution note in §18.7 is
  now a contract: the fault cannot be lost.

### Fixed

- **The device out-of-memory gap** — an allocation failure on the
  device (and a zero-byte allocation's legitimate NULL, which the
  null check used to misread as out-of-memory) now raises the mapped
  exception at the allocation instead of silently minting a null
  payload.
- **The lost-copy-fault window** — a transfer failure detected at
  the next observation point used to be swallowed when the program
  only printed afterwards; under the status contract every
  observation point reports the drained failure by name.

## [0.14.3]

The device-path completion: `gather`, integer `clamp` and the whole
per-axis reduction family run on the CUDA backend for every element
kind and every axis — the §18.7 device known-limitations list
shrinks to the concat axis restriction and the deferred-fault
attribution note.

### Added

- **`tensor.gather` on the device for every element kind and every
  axis** — the take-per-position kernel (one thread per output
  element; the element's row-major ordinal over the non-axis dims
  decomposes onto the source address, the gather axis reads from the
  gathered index) replaces the host-walk staging. The index bounds
  are validated host-side over the staged indices (both bounds, the
  host path's wording verbatim), making the kernel a pure copy in
  the async group. Strided views (a `transpose` result) are ordinary
  operands.
- **Integer `clamp` on the device** — `max(a, bound)`/`min(a, bound)`
  with an `int`/`long` bound rides the exact int64 carrier (the
  0.14.2 discipline).
- **The full per-axis reduction family on the device** —
  `sum`/`max`/`min` with an axis arm and `argmax`/`argmin` now run
  for every element kind on every axis (a rank-3 middle axis
  included): one general per-output-element scan kernel whose
  odometer addressing mirrors the gather mapping; sum rides the CPU
  walk's carriers (double for the float kinds, int64 for the int
  kinds — the final narrow back to the element kind), max/min and
  the arg winners keep the first-wins tie rule. The specialized
  f32-only axis kernels are retired.

### Changed

- The device `gather` moved into the async group (the bounds ride
  the host-side validation; the kernel is a pure copy) and the
  host-walk staging under a device backend is retired — the
  bandwidth drops from src+out sized to indices-sized.

## [0.14.2]

The tensor indexing surface: the comparison operators become
elementwise mask producers, `where` and `scatter` close the
mask-select and write-twin gaps, and the fancy-index assignment
removes the last per-element write loops. Both backends (host and
CUDA) implement the full surface with matching exceptions.

### Added

- **Elementwise comparison operators** — on numeric arrays (`int`,
  `long`, `float`, `double`) `==`, `!=`, `>`, `>=`, `<`, `<=`
  compare cell by cell (§18.3.1 broadcasting; either side may be a
  scalar) and produce an int 0/1 mask — the mask idiom
  `tensor.sum(a > 0)` and the `where` feed. IEEE ordering on the
  float kinds: NaN is false in every ordered comparison and in
  `==`, true in `!=`. Non-numeric arrays keep the identity
  comparison for `==`/`!=`, and `a == null` stays the null check.
- **`tensor.where(mask, x, y)`** — per-element mask select (nonzero
  picks `x`, zero picks `y`; the relu idiom is
  `where(f > 0, f, 0)`). The mask is an `int`/`long` array (the
  comparison operators' output — a float mask is a compile-time
  type error); `x`/`y` are arrays of one shared kind or scalars;
  the three operands broadcast together.
- **`tensor.scatter(a, axis, indices, values)`** — the write twin
  of `gather`: per position
  `out[position][indices[i]] = values[i]`, value semantics (returns
  a new array, `a` unchanged), `values` an array or a broadcast
  scalar. Out-of-range indices (negative or past the end, either
  bound) raise `IndexOutOfBoundsException` naming the index —
  indices do not wrap.
- **Fancy-index assignment** — on a rank-1 numeric array,
  `a[indices] = values` (values an array or a scalar) mutates `a`'s
  own cells in place: the mask idiom `a[a > 0] = 0` is loop-free.
  The same out-of-range raise applies.

### Changed

- **`==`/`!=` on numeric arrays are elementwise.** The previous
  identity comparison (two names for one array compare true) is
  gone on the numeric kinds — a mask producer is the useful
  semantics, and the array-array identity spelling remains for
  non-numeric kinds. Code that relied on numeric-array identity
  comparison must compare elements or compare against null.

### Fixed

- **Exact int64 scalar operands.** An `int`-kind scalar riding into
  the compare-scalar, `where` or `scatter` kernels is carried as an
  exact int64; the previous double carrier silently corrupted
  values above 2^53 (9007199254740993 read as
  9007199254740992). Pinned end to end on long arrays through all
  three families, both backends.

## [0.14.1]

The tensor device-backend release: the whole tensor kernel table can now
run on an accelerator through a pluggable device backend, and a CUDA
plugin ships with the reference build. The language surface is
unchanged — same programs, same arrays, same results; the device is a
deployment detail, not a program detail.

### Added

- **CUDA device backend** — `nlang_tensor_cuda.dll` runs the whole
  TensorOps table (creation, elementwise, reductions, matmul) on the
  GPU; the `mnist_mlp` example trains to 0.895 test accuracy on the
  device. Deploy it by copying the plugin beside
  `nlang_tensor.dll`; the host runtime never links the GPU driver, so a
  build without the plugin runs on machines without a GPU with no
  configuration. The backend contract is device-agnostic: a future
  accelerator (ROCm/HIP) plugs in as another plugin DLL in the same
  directory with zero core changes.
- **Backend selection** — `nvm --tensor-backend=NAME` and the
  `NLANG_TENSOR_BACKEND` environment variable take `cpu`, `cuda`,
  `auto` or `mirror`; the flag overrides the variable. The default is
  `auto`: probe the installed device backends and use the first one
  whose driver starts, or fall back to `cpu` silently when none is
  present — one build, every machine. Naming `cuda` without the
  plugin is an error, not a fallback (the process exits before the
  program starts), and a misspelt name reports once on stderr and
  runs on `cpu`. `tensor.backend()` reports the active backend's name
  so a program can state its own device choice.
- **Residency model** — with a device backend active, language
  creation of the four numeric element kinds (`int`, `long`, `float`,
  `double`) is device-resident; `byte`/`ubyte` arrays never leave the
  host (I/O buffer domain). `tensor.toDevice(a)` and `tensor.toHost(a)`
  move explicit copies; a same-residency operand returns as-is, so
  both are safe to call unconditionally. A kernel call with
  mixed-residency operands raises `Exception` naming both sides and
  the fix.
- **Device array access** — subscripts a device array element by
  element: each access transfers that single element across the device
  boundary (the PyTorch/CuPy semantics), and printing or serializing
  moves the payload in one block.
- **Cross-backend agreement** — exception classes and diagnostic
  messages are word-for-word identical between the host and device
  paths; floating-point results may differ in the last digit
  (different reduction order), so an exact-equality assertion across
  backends asserts on an implementation detail.
- **`tensor.contiguous`** — the explicit dense materialization: a
  strided view (a `transpose` result, a step slice) returns a fresh
  dense row-major copy, and an already-contiguous source is returned
  as is (the copy keeps the source's residency). The kernels need no
  such call — they read strided operands directly; `contiguous` is
  for when a program wants its own dense array to keep or hand out.

### Changed

- **Asynchronous device execution** — the tensor operations enqueue
  their kernels on the device and return without waiting for them, so
  a chain of device operations pipelines instead of paying a
  synchronization wait per operation (the CuPy/PyTorch model). The
  results are guaranteed complete at every observation point —
  element access, print/serialize, `toHost`/`toDevice`, and the
  scalar reductions. The device errors the language raises (integer
  division by zero, a negative `gather` index, an out-of-range
  `oneHot` label) still raise at the operation itself, with the
  host path's classes and messages. The `mnist_mlp` training on the
  device drops from 10.7 s to 3.0 s (3.6×, measured back-to-back on
  the same machine); the host path is bit-for-bit unchanged
  (1.52 s both). Kernel scratch buffers ride the device pool instead
  of a `cudaMalloc`/`cudaFree` pair per launch. Empty-array
  reductions compute their identities without a launch (a
  zero-block scratch request can never reach the allocator, whose
  zero-byte `cudaMalloc` succeeds with a NULL pointer).
- The e2e suite pins the tensor backend to `cpu` by default so its
  results are hardware-independent; `NLANG_E2E_TENSOR_BACKEND=cuda|mirror`
  selects a device double-run leg, and a per-test `.env` sidecar
  layers environment-driven behavior over the pin.
- **Strided views are first-class operands on the device.** The
  reduction family (`sum`, `max`/`min`, `mean`, `dot`, `reduce`,
  `argmax`/`argmin`), `matmul` and `concat` now read a strided
  operand (a `transpose` result, a step slice, a dense view with an
  offset) through its recorded strides on the CUDA backend, with no
  materialization — previously the CUDA reduction kernels read a
  strided source as a dense span (wrong elements) and `matmul`/
  `concat` materialized a strided operand first. The host CPU table
  was already stride-aware for the reduction family; host-resident
  `matmul`/`concat` operands still materialize (the host kernels
  keep flat dense addressing). Device `concat` implements the
  outermost axis only; any other axis raises `Exception` (it was
  silently wrong before). The per-axis `reduce` and `argmax`/
  `argmin` keep their pre-existing device scope (float, specific
  axes — see the tensor Known limitations); the strided-awareness
  applies to the cases they already supported.
- **Host ABI 12 → 13.** `nlang_native_init` now takes the executor's
  `NativeHost*` as a fourth argument — per-executor hook registration:
  each executor's loader runs the module's init once, with its own
  host. Device backends register the tensor's device hooks through
  `setTensorDeviceHooks`; residency-aware array mints go through
  `newArrayResident`; `snapshotRngForDevice` snapshots the shared
  MT19937 stream atomically for device-side random fills.

### Fixed

- **Scalar reverse division by a zero cell crashed.** `2 / a` with a
  zero cell in `a` crashed on both backends — a hardware division
  fault on the host (the scalar walk never checked the divisor cell)
  and a wild pointer write on the device (the slot passed a null
  error cell). It now raises `DivByZeroException` per cell,
  mirroring the array/array walk's contract.
- **`0 / a` raised a false division-by-zero.** The scalar reverse
  division gated on the scalar being zero — the wrong operand: the
  scalar is the dividend, the array cells are the divisors. `0 / a`
  is now legal unless an array cell is zero, matching the
  elementwise semantics of the mainstream array stacks.
- **`tensor.oneHot` crashed on an out-of-range label on the device.**
  A label outside `[0, n)` took the kernel's error-flag path into a
  null error cell — the process died with an access violation. It
  now raises `IndexOutOfBoundsException` with the host path's
  message.
- **The stdlib symbol-count pins lagged the surface** (library index
  and language service both pinned 324 against an actual 328 after
  the recent stdlib additions); refreshed to 328.

### Known limitations

- Device residency is limited to the tensor package's numeric four
  kinds; a hot loop over a device array must be written as tensor
  kernels — an element-level subscript pays a transfer per access.
- Single-stream pipeline: kernels execute on one stream in enqueue
  order; multi-stream overlap, event orchestration and CUDA Graphs
  stay on the backlog. Faults detected while the device runs its
  kernels are reported at the next observation point (deferred
  attribution, the mainstream tradeoff); in the narrow case where
  such a fault is followed only by output with no further tensor
  operation, the output can be wrong instead of raising.
- The CUDA plugin needs the CUDA 12.6 toolchain at build time and a
  compatible driver at run time; the host runtime itself has no GPU
  dependency.
## [0.13.11] - 2026-11-15

The JSON library: a `json` package that reads, edits and writes JSON
text, written in NLang itself and shipped in the preset package. This
release also settles two language-surface items the library needed and
fixes four defects it uncovered.

### Added

- **The `json` package** — `json.parse(text)` turns one JSON document
  into a tree of `JsonValue` nodes; `serialize()` writes a tree back as
  compact one-line text and `serialize(spaces)` renders the indented
  form (spaces per level, a value of 0 or less stays compact).
  `toString()` shows the same text as `serialize()`.
- **Reading a document** — `kind()` answers which of `JsonKind`'s six
  kinds a node holds, and the typed accessors (`getString`, `getBool`,
  `getLong`, `getInt`, `getDouble`, `getObject`, `getArray`) answer for
  the kind that is there and raise `JsonException` naming the kind when
  asked for another. `JsonArray` gives `add` (six value types), `get`,
  `set`, `removeAt` and `length`; `JsonObject` gives `put` (six value
  types), `get`, `has`, `remove`, `names` and `count`.
- **Building a document** — the scalars are constructible directly
  (`JsonNull()`, `JsonBool(true)`, `JsonNumber(7)`, `JsonString("s")`),
  so a tree can be assembled without parsing anything first.
- **A strict grammar with located errors** — the grammar is RFC 8259
  read strictly: no comments, no trailing commas, no leading `+` or
  leading-zero integers, no `NaN` or `Infinity`, and the literals
  `true`, `false` and `null` only in lower case. Every violation raises
  a catchable `JsonException` whose message carries the byte offset of
  the offending byte, so the position still holds after re-reading the
  file.
- **Numbers keep their source text** — a number parsed from text
  serializes back with the exact characters it was written with (`1.0`,
  `1e3`, `-0`, a 30-digit integer); `getLong` and `getInt` answer exact
  whole values inside their own range, and the `JsonException` they
  raise names what failed — a value outside the range or a value with a
  fraction — while `getDouble` answers for every number. An
  exponent past `double` range (`1e999`) is rejected where it is found.
  A `JsonNumber` built from a non-finite `double` refuses to serialize:
  JSON has no such literal.
- **Text round-trips through escapes** — `parse` composes a `\uXXXX`
  surrogate pair into the character it names and turns a lone half
  surrogate into the replacement character U+FFFD; `serialize()` escapes
  only the double quote, the backslash and bytes below `0x20`, so every
  other byte, UTF-8 sequences included, passes through as it came.
- **A duplicate key keeps one place** — the last value written wins, and
  the key keeps the position where it first appeared, so re-serializing
  a document preserves the original key order.
- **Depth is a catchable error in both directions** — `JsonText.MAX_DEPTH`
  (200) bounds nesting while parsing and while serializing, so a
  pathologically deep document fails as `JsonException` instead of
  exhausting the VM's frames, which is a host-level error no `catch`
  reaches.
- **A tour example** — `examples/json_tour.n` parses a document, reads a
  node by kind, edits the tree and writes it back in both the compact
  and the indented form; §26.1 shows the same program with the output it
  prints.

### Changed

- **`as` now spells widenings as well as narrowings.** An explicit cast
  between scalar primitives used to be accepted only when it narrowed,
  so a `long` → `double` conversion a program genuinely intended had no
  spelling that silenced the precision-loss warning. `as` now takes any
  pair of scalar types whose conversion the implicit rules already
  allow — the conversion is the same one, the cast only says it is
  meant. An `enum` member on the left of `as` collapses to the `int` it
  already is at runtime, so `Colour.Red as double` needs no detour
  through an `int` variable.
- **A native extension receives its strings by byte length (the native
  ABI moves to 13).** Every string parameter now arrives with an
  `int64_t` content length beside it and every string result leaves
  with an `int64_t*` out length, and a NUL byte is ordinary string
  content on both sides: `io.toBytes`/`io.fromBytes` and
  `TcpStream.readLine` round-trip a string that contains a NUL, where
  the NUL used to cut the text short. A returned buffer stays
  NUL-terminated as a convenience only; the length is the content
  boundary. The C++ wrappers keep taking and returning `std::string`,
  but all native modules must be rebuilt for ABI 13. Extensions that
  read the host function table directly must also update their callback
  signatures; the ABI chapter lists them.
- **An internal type name is no longer a type spelling.** The runtime's
  internal type names — `Int32`, `UInt32`, `ULong`, `Float`, `String`,
  `Void`, `Type` among them — are the display spellings the rendered
  signatures print; a program could
  also use them as types, because the mirror the compiler
  builds of the runtime's builtin types indexed those names in the
  global namespace. Some of them compiled into something that then
  failed at load: `Void v;` named a type with no value representation,
  and `Type t;` reached the generic instantiation layer, which defines
  no spelling for a metaclass, so the module was refused only once it
  was running. Those names now resolve like any undeclared name
  (`Cannot resolve the field: Void.`), because the types of the language
  are its keywords and numeric aliases (§1.4) together with the names a
  program declares: write `int` or `int32`, write `string`, and write
  the declared class, interface, struct or enum name. The preset
  package's own face classes keep the messages they already had —
  `"String" is a builtin face class; it cannot be used as a type. Use
  the string keyword instead.` — because those names come from
  declarations, not from the mirror.

### Fixed

- **Constructor arguments of a widened type carry the right value.** An
  `int` actual for a `long` or `double` formal (and a `long` actual for
  a `double` formal) was staged into the call slot at the argument's own
  width, so the rest of the slot kept whatever the previous expression
  left there: a `Box(42)` written just after a call returning a `double`
  received a stale high half. Bare constructor calls, direct
  initialization, struct spellings, `super(...)` and module-qualified
  construction now stage every actual at the formal's declared width.
- **A class method declared after an abstract member links again.** A
  consumer that reads a class from source — which is how every shipped
  package arrives — numbered the class's methods without counting its
  abstract members, so each method declared after one came out one row
  short: `nlink` refused the call with "provides no member with that
  signature", and where a name and an arity coincidentally matched it
  silently bound the wrong method. An abstract member now occupies its
  method-table row in the consumer's count as it does in the provider's.
- **A function type with no return value inside a type argument
  loads.** `List<func<void, Ctx>>` — a list of functions taking a `Ctx`
  and returning no value — compiled, and then the whole module was
  refused at start-up with "corrupt descriptor spelling: unresolved
  link key '?'": a type argument has to be spelled into the
  instantiation record, and the compiler and the
  virtual machine each kept their own list of the spellings, with
  `void` on neither. The compiler wrote the placeholder `?` for the
  `void` it could not name and the loader, which had never seen `?`,
  rejected the image. The two now read one shared table, so a type
  argument the compiler cannot spell is a compile-time contract
  violation instead of a record the virtual machine can only refuse
  after the image is written.
- **An interface-typed field or local keeps its object alive.** A class
  field, local or parameter declared with an interface type reached the
  collector as an integer rather than as an object reference: the
  classifier mapping a declared type to a runtime type kind answered for
  class, struct and enum declarations and had no answer for `interface`,
  so it fell back to the integer. The collector skipped the slot and
  freed the receiver as soon as a collection ran, and the program then
  died on the next call with `method not found: …` — the slot named a
  record the allocator had already handed out again. An interface-typed
  slot now classifies as an object reference (an interface value is an
  instance of a class that implements it), and a declared type with no
  answer in that classifier fails the build naming the kind instead of
  degrading to an integer and losing the object.

## [0.13.8] - 2026-11-15

Terminology pass over the generic machinery, per
`docs/dev/generic_term_reference.md`: the runtime record that spells a
canonical instantiation name is now consistently called a *composition
record* (`composition` in code), replacing the previous "recipe"
wording, and the "mint" wording is replaced by the create/creation/
instantiation families.

### Changed

- **Disassembly and loader diagnostics use the new term.** `ndisasm`
  (and the debugger's disassembly view) print descriptor rows as
  `desc=composition#N` and the `OP_TypeNameCompose` operands as
  `dst=%u composition=%u`; the loader and linker diagnostics read
  "truncated/malformed composition record" and "unknown composition
  record tag". Scripts that grep the old `recipe` spellings must be
  updated. Code identifiers follow the same rename (`compositionIdx`,
  `compositionLen`, `AppendArgComposition`); the `.ncu` byte layout is
  unchanged and existing modules load as before.
- **"Mint" identifiers and comments renamed by semantics.** Object
  creation follows `Create*` (`CreateHostString`, `CreateShell`,
  `CreateThreadObject`), the generic instantiation machinery follows
  `*Instantiation*` (`ExprResolverGenericInstantiation`,
  `InstantiationDepthClaim`; three source files renamed), and
  created-state gating follows `Created`/`CreationGate`
  (`NativeCreationGate`, `creationGate`). User-visible: the
  native-array binding diagnostics now read "element kind is not a
  creatable scalar" (previously "mintable"). No behavior change.
- **"Bare name" unified to "unqualified name"** in source comments and
  test identifiers for the name-resolution sense (the package-prefix
  concept). The generic-construction diagnostic keeps its established
  wording "cannot be constructed by bare name"; comments and tests
  only, no behavior change.
- **The manual's generic chapters use the unified terms** —
  composition record, canonical name, unqualified name — across the
  Chinese and English specification and VM-architecture pages
  (wording unification, no semantic change).

### Added

- **Cross-module access control for top-level functions and types.**
  `private`/`protected`/`public` prefixes are accepted on top-level
  functions, classes, structs, interfaces, and enums and enforced at
  compile time: `private` and `protected` admit a member only inside
  its own unit (`protected`'s widening to the sibling units of the
  same package, spec D5.2, did not land and is registered as future
  work), and `public` — the default for bare declarations (D5.1:
  importable by default; encapsulation is expressed with explicit
  `private`/`protected`) — admits every unit past the import gate. A denied
  member is invisible to lookup rather than rejected after a hit: a
  foreign private type fails qualified-name resolution (`Type 'Vault'
  is not a member of package 'lib'.`), and a foreign private function
  reports the standard not-found diagnostic on both the qualified and
  the unqualified path. Inside its own unit every member is reachable
  regardless of access. The module image format rises to 2.20:
  function records and class/struct/interface records carry an access
  byte at the record tail, the enums section grows a type-level access
  table (three parallel tables become four), and the loader rejects an
  access byte of `0` or above `3` as a corrupt image; existing
  `.ncu`/`.npkg` files must be recompiled.
- **Qualified descriptor identity for generic spellings.** The
  canonical `typeName` spellings of user-unit generic instantiations
  carry the owning package path (`"demo.Box<int>"`, `"alib.Box<int>"`;
  root-unit types stay bare), implementing the D2 spelling rule of the
  0.13.1 design; class-record keys stay bare (registration keys and
  spelling keys are separate key spaces), and the loader accepts
  dotted template heads in spelling resolution and serialization
  round trips. Templates of the same name in different packages now
  have distinct identities: their `typeName` spellings differ, a
  cross-package cast through `Object` fails on the qualified spelling,
  and the static-field compensation pattern keys on the qualified
  name. Unqualified type names resolve own-unit first; a name shared
  by several visible packages is an ambiguity error naming every
  owner's package, and spelling-key interning hard-fails on a
  duplicate key.

## [0.13.3] - 2026-11-13

The abstract-and-generic-interfaces release: bodyless method
declarations become abstract methods, and interfaces join the
generic system.

### Added

- **Abstract methods.** A method declaration with no body — the
  parameter list followed by `;` — declares an abstract method.
  There is no `abstract` keyword; the missing body is the
  declaration, and abstract implies virtual: the method participates
  in dynamic dispatch like any virtual method, and an implementing
  method in a subclass follows the ordinary override rules. A class
  that declares or inherits an unimplemented abstract method is an
  abstract class; instantiating one is a compile-time error that
  names the first unmet obligation (`Cannot instantiate the abstract
  class "Shape": the abstract method "area" has no implementation.`).
  Constructors (`The constructor of "Rect" cannot be abstract`) and
  `static` methods (`The static method "lookup" cannot be abstract`)
  reject the abstract declaration; `native` declarations are never
  abstract.
- **Abstract methods across modules.** Abstract declarations cross
  compile units as signature-only records: a base class in an
  imported module may declare abstract methods, and a subclass in
  the importing unit must implement them under the same contract.
  The runtime additionally raises `NLang VM: abstract method ...
  has no implementation.` for artifacts outside the compiler
  invariant.
- **Generic interfaces.** An interface may declare type parameters
  (`interface Pair<T, U> { ... }`): instance members stay abstract
  signatures and may use the parameters in their types; static
  methods carry bodies and compile once against the parameters. A
  class implements an instantiation — `class Both implements
  Pair<int, string>` — with every signature checked against the
  substituted types; each instantiation is a distinct interface
  type, and one class may implement several. Statics are called
  through the instantiation spelling (`Pair<int, string>.echo(7)`),
  at cross-module call sites the same way. An interface constant
  cannot take a type parameter as its type, and a `T`-typed formal
  carries no default value.

### Changed

- **Numeric width aliases for every numeric primitive.** The fixed
  alias spellings cover the whole numeric family — `int8`/`uint8`,
  `int16`/`uint16`, `int32`/`uint32`, `int64`/`uint64`, `fp32`,
  `fp64` — each naming its primitive by width as a pure spelling
  layer; diagnostics and `typeName` always print the canonical name
  (`typeName(int32)` is `"int"`). The first cut within this release
  (`int32`, `int64`, `fp32`, `fp64`) was the examples, not the set;
  the family widened to every numeric primitive before shipping.
- **`elseif` and `state` are no longer reserved words.** The two
  words date from an abandoned syntax experiment and appeared in no
  grammar production; both lex as plain identifiers now.

### Fixed

- **Calls whose comparison arguments collide with the instantiation
  spelling.** `both(a < b, c > (d))` was misread as a generic
  construction; the misread creation's source bytes are now
  re-read as comparisons and spliced back into the call, and a
  comparison re-read that does not parse keeps the named 0.13.2
  diagnostic as the fallback.
- **Array creation over a type parameter is rejected at the
  creation site.** `new T[4]` in expression position slipped past
  the compile-time gate (the declaration position `T[] x;` was and
  stays legal); the creation form now reports the element-kind
  error.
- **Generic casts and instantiation serialization in a host that
  compiles and runs in one process.** `ncc program.n` (compile and
  run in-process) walked generic as-cast super chains and
  instantiation serialization through stale compile-time descriptor
  state — a correct cast was rejected (``invalid cast - expected `X.Base`, got `Dog```)
  or the run crashed. The compile backend
  now keys descriptor table rows by spelling without touching the
  runtime intern pool, so every run resolves its descriptors
  against the linked module. The same program through
  `ncc build` + `nvm` was unaffected.

### ABI

- `.ncu` minor bumped v2.17 → v2.19: every function record gains an
  abstract flag byte (v2.18), and every interface record gains a
  generic-declaration tail (v2.19). Modules compiled by older ncc
  are refused; every `.ncu` recompiles with the current ncc.

## [0.13.7] - 2026-11-12

This entry merges same-version work from two parallel development lines: the tensor vector-ops batch (array arithmetic operators, the SIMD kernel layer, index and comparison primitives) and the bitwise operators, compound bitwise assignment, the regex package and the dead-token scaffold removal; the subsections below are the union of both sides.

The tensor vector-ops release: numpy-style array arithmetic in the
language, a tier-dispatched SIMD kernel layer behind the tensor
package, and the activation/reduction surface that lets an MLP train
without a single element loop.

### Added

- **Array arithmetic operators** — `a + b`, `a - b`, `a * b`,
  `a / b` over numeric arrays (same element kind, right-aligned
  broadcasting), a scalar on either side (`2 * x`, and the reversed
  arms `tensor.rsubScalar` / `tensor.rdivScalar` backing `1 - x` and
  `1 / x`), and unary `-a`. Every spelling lowers to the tensor
  module's kind-dispatching primitives and rides the vectorized
  kernels. Requires `import tensor`; string concatenation, the null
  arithmetic guard and array identity comparison are unchanged.
  Compound assignment on arrays is not lowered (plain assignment is
  the supported spelling); the pre-existing `s += arr`
  string-append form is unchanged.
- **Whole-array random fill** — `uniform(dims, low, high)` mints
  the dims-shaped array and fills it row-major with
  `low + (high - low) * u`, one draw per element from the host PRNG
  (the same seeded stream `math.random` reads, so seeded runs stay
  reproducible); `float`/`double` element kinds, `[low, high)` range,
  `Exception` on `low > high`.
- **Tensor primitives** — `neg`, `rsubScalar`, `rdivScalar`, the
  axis arms of `max`/`min` (rank >= 2), `reluGrad(dOut, z)`, `tanh`,
  `sigmoid`, and the two-array `softmax(x, axis)` (rank-2 rows,
  rank-1 flat) composed loop-free in the stdlib.
- **Index and comparison primitives** — `gather(a, axis, indices)`
  takes one element per non-axis position (the label-gather spelling;
  a rank-1 source degenerates to fancy indexing), `argmax`/`argmin`
  along an axis (first-tie), `eq` (broadcast int 0/1 compare of
  same-kind arrays) and `oneHot(labels, n)`, plus the single-argument
  `arange(n)` index spelling. Out-of-range gather indices and oneHot
  labels raise `IndexOutOfBoundsException`; a gather whose gather
  axis is a zero dimension raises `Exception`, while a zero-size
  source with a nonzero gather axis gathers an empty result.
- **SIMD kernel layer** — runtime CPU tier detection (AVX2+FMA /
  SSE2 / scalar) behind the `KernelOps` backend table: matmul
  register-tiled micro-kernels, elementwise binary/unary/clamp lanes,
  double-accumulator sums, carrier dot, cmp-and-select extrema
  preserving the scalar NaN/tie rule, axis-0 accumulation, and
  vectorized exp (Cody-Waite + Taylor, measured 0.65 ulp vs libm)
  and tanh. Measured on the reference machine: matmul up to 52.6
  GFLOP/s at the MNIST layer shapes.
- **Compiler support** — the `ReplaceChildNode` protocol now covers
  every typed expression slot (per-class overrides + the in-place
  cell replacement primitive, so mid-traversal splices keep all
  iterators valid), a TU-end sweep verifies no tensor-flagged binary
  survives resolution, and the emitter asserts the same at codegen.
- **Bitwise operators `&`, `^`, `|`, `~`.** Integer operands only (enum
  member literals participate as `int`, enum-typed variables are
  rejected -- exactly how `<<` treats them); the result type follows
  the arithmetic promotion rules, both operands on equal footing --
  `-1 & 1099511627776` stays `long` and keeps the high bit. `~` is the
  bitwise complement (`~5` is `-6`, two's complement), promoting a
  narrow integer operand to `int` like the binary operators do.
  Precedence follows the C family: `&`/`^`/`|` sit between equality
  and the logical operators; `~` sits with the other unary operators.
  Compiled modules move to image format 2.14; recompile existing
  `.ncu`/`.npkg`.
- **Compound bitwise assignment `&=`, `|=`, `^=`.** Store-back follows
  the compound-assignment family: the result is written in the left-hand
  side's declared type with implicit narrowing.
- **`regex` package.** Regular expressions with the mainstream (RE2
  family) pattern syntax: literals and escapes, `.` and character
  classes (ranges, negation, POSIX names such as `[:alpha:]`),
  alternation, numbered and named capture groups, repetition
  (`* + ? {n,m}`, lazy variants), anchors (`^ $ \A \b \B \z`) and inline
  flags (`(?i)`, `(?s)`, `(?m)`); back references and look-around are
  rejected with explicit messages. `Regex(pattern)` compiles once and
  stays shareable across threads; `isMatch`/`match`/`matches`/`split`/
  `replaceFirst`/`replaceAll` answer about an input string, and each
  `Match` carries the group texts and byte offsets of one result.
  `regex.quoteMeta(text)` escapes every metacharacter so arbitrary
  text matches itself literally.

### Changed

- **mnist_mlp example** rewritten onto the operator surface: the
  training loop contains no element loops. End-to-end 9.60 s →
  1.71 s (~5.6×) against numpy's 0.96 s for the same training
  (1.78×); test accuracy 0.895 (gate 0.85). The printed losses
  shifted in the last digits (FMA + lane summation order) — see the
  example README.

### Known limitations

- Compound assignment on arrays is rejected (plain assignment is the
  supported spelling). `byte`/`ubyte` arrays take no arithmetic. A
  rank-1 array with an axis arm is rejected (use the full-reduction
  form). Floating-point subscripts in array stores are not converted
  (index through an `int`). The `tensor.n` shell overloads and the
  lowered operators reach the same kernels through different call
  depths. GPU (CUDA/ROCm) backends are future work — the KernelOps
  table is the extension seam.

### Removed

- **Dead token scaffolding: `++`, `--`, `~=`, and the reserved words
  `elseif` and `state`.** The lexer emitted them and the grammar
  declared them, but no valid construct ever consumed them — `i++` and
  `a ~= b` were syntax errors and stay syntax errors, and `elseif` /
  `state` were reserved without any syntax to parse. One visible
  consequence: `v--1` now reads as the valid expression `v - (-1)`
  where it used to be a syntax error; write parentheses if you mean
  something else.

## [0.13.6] - 2026-11-12

### Added

- **`TcpStream.peekFilled` and `consume`.** The raw receive window,
  for code that frames messages itself: `peekFilled(minBytes = 1,
  timeoutMs = 0)` waits until `minBytes` unconsumed bytes are
  buffered (the wait target is capped at the 8192-byte window
  capacity, and `timeoutMs = 0` means no deadline) and returns a
  view of the window; `consume(count)` discards the bytes already
  framed, making room for the next refill. An empty view means end
  of file, the same signal `read` gives. The view is invalidated by
  the next read or `consume`.

### Changed

- **`TcpStream` reads lose nothing.** `read`, `readLine` and
  `readExactly` now run over one lazy 8192-byte receive window:
  bytes `readExactly` takes beyond `count` stay in the window for
  later reads, so a fixed-size header read followed by a body read
  no longer consumes and drops the tail; `readLine` assembles a
  line across window refills, so line length stays unlimited.
- **Surplus HTTP connections are refused off the accept thread.**
  At `maxConnections`, a surplus connection now gets its 503 from a
  short-lived worker; while 64 such answers are already in flight,
  a surplus connection is closed with no answer, so the client
  reads an empty reply.
- **Deadline-free `net.ping` no longer postpones hostname
  resolution.** A ping with `timeoutMs = 0` keeps its wait off the
  high-priority native work queue, so a batch of open-ended pings
  cannot starve name resolution running at normal priority.

### Fixed

- **Timed network waits no longer round up to ~15 ms.** The VM
  registered deadline parking only at scheduler round boundaries,
  so a wait whose deadline landed on the OS clock tick slept a
  whole quantum: ready bytes, timeouts and idle keep-alive
  cutoffs all arrived ~15 ms late under load. Waits now park on
  their own deadline, and the p50 latency of the canned HTTP
  benchmark fell from ~15 ms to ~1 ms per request.

### Performance

- **HTTP serving throughput moved up an order of magnitude.** One
  lazy receive window per connection replaces the byte-at-a-time
  reads, the response head is pre-encoded with the `Date` header
  cached per second, and the head and body go out in one write.
  On the same-machine five-way benchmark (`tools/http_perf/`) the
  server now stays within one order of magnitude of Node.js on
  both the single-connection and the high-concurrency rung, the
  acceptance gate for this version.

## [0.13.2] - 2026-11-12

Deferred-polish pass on the 0.13.1a generic completion.

### Changed

- **Named diagnostics when a call collides with the instantiation
  spelling.** The spelling arms by shape — a balanced angle-bracket
  run closing before `.` or `(` — with no case test and no name
  lookup, so a call whose arguments are comparisons can still read
  as a spelling: `both(a < b, c > (d))` parses as `a<b, c>(d)`.
  0.13.1a rejected that with a bare "cannot resolve the type"; the
  compiler now names what happened — a head naming a value gets a
  diagnostic pointing at it and showing the parenthesized form
  `f((a < b), (c > d))`, a head naming a function learns that a
  call carries no type-argument spelling, and a plain type under
  the head name reports that it is not generic and takes no type
  arguments.
- **One canonical bare-`T` default message.** The free-function and
  generic-class paths now report the same rejection text
  (`default value for parameter "...": the type parameter "..." has
  no concrete kind, so no default value exists.`) instead of two
  divergent wordings.

### Fixed

- **Type parameters are capped at 255 per declaration.** A generic
  class or free function with more type parameters compiled even
  though type-parameter ordinals travel in one byte on two runtime
  channels, and the typeName/T-equality byte reserves its top value
  (0xFF) as the no-ordinal marker — the 256th parameter's ordinal
  silently collided with that marker, and deeper overflows drop the
  frame's dynamic boxing plan. The declaration is now rejected with
  a named diagnostic.

## [0.13.1a] - 2026-11-12

The generic-completion release: `static` members read the
instantiation through the call site, and free functions take type
parameters of their own.

### Added

- **Generic free functions.** A top-level function declares type
  parameters after its name — `T pick<T>(T a, T b)` — and every call
  infers them from its actuals (exact match; arrays, structs and
  nested instantiations supply their types). There is no call-site
  type-argument spelling; a type parameter mentioned only in the
  return type infers from the assignment target, and a discarded
  result reports the named error. Inside the body, `T` behaves
  as in a `static` member body: equality, concatenation, printing,
  `as` casts and `typeName` dispatch on the kind the call was
  inferred with. A native function cannot declare type parameters —
  the host ABI binds one fixed shape per function.
- **Generic functions call generic functions.** A generic function
  forwards its type parameters to other generic functions, including
  itself (recursion), and a `T`-typed result composes as an actual
  of an outer inference.
- **`static` member bodies read the call site's instantiation.** A
  call through the bare class name infers the type arguments from
  the actuals (`Pair.firstOf(4, "x")`); the explicit spelling fixes
  them outright (`Pair<int, string>.sig()`). Equality,
  concatenation, printing, `as` casts and `typeName` on `T` work in
  `static` bodies exactly as in instance bodies, and a `static` body
  may construct instantiations over its `T` (`Hold<T>(v)`).
- **Imported generic free functions.** A generic free function
  exported from a package is fully usable at the consumer:
  inference, type-parameter forwarding and `typeName` dispatch work
  through the imported signature exactly as within the declaring
  unit.

### Changed

- **Module format 2.16 → 2.17.** Function records carry a generic
  flag and the declared type-parameter names, so an imported stub
  rebuilds as a generic declaration at the consumer. Every `.ncu`
  recompiles.
- **Version strings may carry a letter tag** (`0.13.1a`); package
  file names use the full version.

### Fixed

- Unresolved-identifier diagnostics carry the identifier's own
  source position instead of a generic location.
- A generic invoke's return-type substitution no longer fails an
  assertion in Debug builds.

## [0.13.1] - 2026-11-10

The runtime generic-information release: every object constructed
from a generic instantiation carries its instantiation, and the
language reads it — `typeName`, kind-dispatched operators on `T`,
instantiation-distinguishing casts.

### Added

- **`typeName(typeExpr)` returns the canonical spelling of a
  type.** Concrete types fold at compile time (`typeName(int)` is
  `"int"`, `typeName(Box<int>)` is `"Box<int>"`, `typeName(int[,])`
  keeps the rank in brackets). Forms containing a type parameter
  resolve at runtime through the receiver object's instantiation
  information: a bare `T` reads the receiver's argument, and
  `Box<T>`/`T[]` compose level by level. `typeName` is a reserved
  word; the runtime forms require an instance context and are
  rejected in `static` members.
- **Operators on a type parameter dispatch by the argument's kind.**
  The compile-time rejection of `==`/`!=` on `T` (introduced in
  0.13.0) is lifted: `==`, `!=`, string concatenation (`"v=" + item`,
  both orders) and `print` now read the instantiation information the
  receiver carries and dispatch at runtime — scalars by value,
  `string` by content, structs by field value, classes and arrays by
  identity, enums by inline value. Relational and arithmetic
  operators remain compile-time rejections.
- **`as` casts with a type-parameter target distinguish
  instantiations.** `o as T` dispatches into the cast runtime of the
  receiver's argument kind (unbox, struct row-check, superclass walk
  with instantiation comparison, element kind, enum value); a
  mismatched target raises a catchable `InvalidCastException` naming
  the target spelling. An instance of `Box<int>` does not cast to
  `Box<string>`.
- **In-body construction over a type parameter carries its
  instantiation.** `List<T> items = {};` inside a generic method
  composes the descriptor recipe at the construction point; the
  object behaves, for equality, casts and `typeName`, exactly like
  one written with the concrete type.
- **`catch` rejects generic instantiations at compile time.**
  `catch (Box<int> e)` — the type parameter included — reports
  `cannot tell instantiations apart`: exception dispatch matches
  along template rows.
- **The `.ncu` image carries a template table** (format 2.15): one
  row per registered instantiation — the canonical spelling and its
  composition recipe. Linking merges rows across units, so a
  pre-compiled package shipped without sources mints new
  instantiations the same way.

### Changed

- **Host ABI 11 → 12.** Three new table-tail callbacks —
  `typeArgCount`, `typeArgKind`, `typeArgName` — report the runtime
  type arguments of the current native instance-method call's
  receiver. The receiver is located by a record flag (module format
  2.16 adds an instance-method flag byte after the static flag),
  never a name-shape guess. Native modules recompile against the new
  `NativeHost.h`; the `NLANG_DEFINE_NATIVE_INIT` macro emits the new
  probe automatically.

### Migration notes

- Module format minor moves 2.14 → 2.16 (the template table, then
  the instance-method flag): every `.ncu` recompiles, and the loader
  refuses 2.15-and-older images.
- `typeName` is now a reserved word — a program that uses it as an
  identifier must rename it.

## [0.13.5] - 2026-11-09

### Added

- **`http` package.** HTTP/1.1 in NLang source on top of `net`, with
  no native code of its own: the message model
  `HttpRequest`/`HttpResponse`/`HttpHeaders` and the hardened
  `HttpParser`, `HttpServer` (one thread per connection; the
  non-blocking `start()` for tests and the blocking `serve()` for a
  standalone server; hardened 400/408/413/417/431/500/503/505
  answers), `HttpClient` (a connection pool per origin, redirects,
  separate connect/read/call timeouts, default headers) with
  `request`/`open`/`close`, the requests-style free functions
  `get`/`post`/`put`/`del`/`request` and the shared `defaultClient()`
  they run on, and `HttpException` carrying the response `status`.
- **Streaming bodies.** `HttpBodyReader`
  (`read`/`readAll`/`bodyText`/`close`/`drain`) for a request body, a
  bounded `Channel<byte[]>` as `HttpResponse.bodyChannel` — a blocked
  `send` is backpressure — and `HttpClient.open()` to read a response
  chunk by chunk, whose `close` hands the connection back to the pool.
  A failed write closes the channel, so the producer's next `send`
  raises `ChannelClosedException` and a client that has gone away
  stops the work it was causing.
- **`gzip` package.** `compress`/`decompress` over a whole byte buffer
  (RFC 1952, carrying the DEFLATE codec of RFC 1951) and
  `GzipException`, served by the new `nlang_gzip` native module with
  the zlib codec compiled into it.
- **Examples.** `http_hello.n`, `http_conc_bench.n` (1000 concurrent
  workers sending 1000 requests through one client capped at 4 pooled
  keep-alive connections, so pool waiting is exercised too) and
  `http_sse.n` (server-sent events: chunked framing done by hand, and a
  handler that stops when the client goes).

### Fixed

- **`url` keeps an authority carried only by a port.** `toString` and
  the RFC 3986 §5.3 reassembly in `resolve` now share one authority
  predicate, so `http://:8080/p` and a `resolve("//:80")` base survive
  the round trip instead of losing the `//`.
- **`DateTime.parse` requires plain digits in every field.** `toInt`
  accepts a leading sign, and a parser that walks the string by position
  cannot lean on that: `T-1:00` used to normalize silently into the
  previous day, and a signed year was padded to text `parse` can never
  read back. Each field must now be all digits, or the parse raises
  `DateTimeException`.

## [0.13.4] - 2026-11-08

### Added

- **`system` package.** `wallMs`/`monoMs` clocks (served by the new
  `nlang_system` native module) and the `DateTime` UTC calendar type.
- **`String` methods.** `indexOf(sub, from)`, `toInt(radix)` and
  `equalsIgnoreCase(other)`.
- **`io` Base64 codecs.** `base64Encode`/`base64Decode`/
  `base64UrlEncode`/`base64UrlDecode`.
- **`url` package.** RFC 3986 `Url` (parse/resolve/toString/
  queryParams/encodeQuery) and the `percentEncode`/`percentDecode`/
  `formEncode`/`formDecode` component codecs.
- **`string.EMPTY`.** The named constant for the empty string `""`,
  declared on the `String` prelude class.

### Changed

- **`io.nowMs` moved to `system.monoMs`.** The clock face belongs to
  `system`, not `io`.
- **null is no longer a string value.** `string` is a builtin value
  type and its value domain excludes null (null remains the empty
  reference of the reference types). Writing the null literal in a
  string-typed position — initialization, assignment, argument
  passing, return, comparison, case label, concatenation, static
  const initializer — is now a compile error; it was previously
  accepted and read as the empty string everywhere. The empty string
  is `""` / `string.EMPTY`, and an uninitialized string defaults to
  `""`. A native function declared to return `string` that hands
  back a null handle now raises a host-level run-time error, and
  every string-typed slot — locals, fields, array elements —
  defaults to `""` instead of a null handle.

## [0.13.0] - 2026-11-08

The value-equality release: struct `==`/`!=`, container entries and
`Dict` keys now compare by value where the type carries value
semantics, user templates accept struct type arguments, and
const-prefixed functions land on one named diagnostic.

### Added

- **Struct equality compares by field value.** `==`/`!=` on two
  structs of the same type compare field by field (nested structs
  recurse, `string` fields compare content, reference-shaped fields
  compare identity) through the new `OP_Eq_struct`/`OP_Ne_struct`
  pair (module format 2.14). Ordering a struct, or comparing it with
  another struct type, a scalar or `null`, is a named compile error.
- **Struct type arguments for user templates.** `class Box<T>` now
  instantiates at struct types; every boundary (constructor
  formals, local binds, field stores, `foreach`) deep-copies the
  record through the substituted type.
- **Function container elements and `Dict` keys compare by content.**
  `List<func<...>>.contains`/`indexOf` and `Dict` keyed on a
  function type match the (target, receiver, form) triple, so two
  references to one function are one element and one key.

### Changed

- **`public const int f() {...}` no longer compiles.** const has no
  meaning on a function; every spelling (bare, public, semi form)
  now rejects with `const is not allowed on functions; declare it
  without const.`
- **Operators on a bare type parameter inside a generic body are
  named compile errors.** `==` on `T`-typed operands used to compile
  to a raw slot comparison — silently wrong for `string` and struct
  instantiations. Every operator now rejects with `operator '=='
  cannot be applied to a type parameter: the operand kind is not
  known until the instantiation.` — null checks included; a cast
  (`item as string == "a"`) restores a concrete kind. Storing,
  passing and returning `T` values stay legal. Kind-dispatched
  equality returns with the runtime generic-information milestone.

### Migration notes

- A `Dict` keyed on struct or function values no longer grows one
  entry per reference: storing through a second reference to the
  same key overwrites the first entry (the dedup-by-value idiom
  `d[p] = d[p] + 1` now works).
- Struct `==` flips from identity (always false between distinct
  records) to field-value comparison — recompile every module (the
  loader refuses 2.13-and-older images).
- Inside a generic class body, a `T`-to-`T` field move
  (`item = other.item`) aliases the record instead of copying it;
  this is the documented corner of the struct type argument.

## [0.12.9] - 2026-11-07

Consolidation release: merges the 0.12.8 `net` library into the
mainline, ships the 0.12.7 post-release fix pass, and lands the
adversarial-review fix pass over the network library.

### Added

- **`TcpListener.bind(host, port, backlog = 512)`.** The accept-queue
  depth is now a parameter — the hidden 512 default overflowed under
  the 10k-connection benchmark's own retry loop.
- **`SocketException.errorCode`.** The operating system's error number
  when the failure came from the OS (Windows: the Winsock code —
  `10061` refused, `10048` in use, `11001` host not found), `0` when
  there is none. Programs branch on the number; the message text
  follows the OS locale, and platform texts now end in a stable
  `(error N)` anchor.

### Fixed

- **A fresh write after a failed write restarts at byte zero.** The
  per-stream write-progress stash survived a write that ended at its
  deadline or on a broken pipe — the intended fresh-call reset was
  dead code (the claim flag it keyed on is always set) — so the next
  `write` on the stream resumed at the stale offset: a new payload
  silently skipped its first bytes, or the call returned a bogus byte
  count having sent nothing. A fresh entry now resets the stash
  (park re-entries within one call keep it, as before).
- **UDP receives truncate oversized datagrams as documented.** A
  datagram longer than the receive buffer raised `SocketException`
  and destroyed the datagram — on `recvFrom`, and on a connected
  socket's `recv` too, which mapped the same `WSAEMSGSIZE` to a
  failure; the buffer now receives the prefix and the excess is
  discarded on both paths — the sockets-interface behavior the
  manual always promised (POSIX already behaved).
- **One stale UDP query no longer eats the next reply.** Windows'
  connection-reset report is disabled at socket open (libuv's move):
  with the Windows default, a single `sendTo` to a dead port queued a
  reset that the socket's next `recvFrom` raised, destroying a real
  datagram — request/response UDP (the DNS shape) broke on one stale
  query.
- **`sendTo`'s `timeoutMs` bounds the whole call, and resolved
  addresses are tried in order.** Name resolution inside `sendTo`
  parked without a deadline while the manual promised the send (and
  the resolve) was bounded; `sendTo` and `IcmpSocket.sendTo` also
  fell back to the next resolved address on failure, as `connect` and
  `bind` always did.
- **Name-resolution failures name the cause.** A failed lookup
  produced an exception with an empty diagnostic tail ("failed: ").
  The resolver worker's failure phrase now reaches the caller:
  "host not found" and siblings, with the getaddrinfo code in
  `errorCode` — through `connect` and `resolveList`, and through
  `ping`, whose ICMP job family had no error channel at all.
- **A failed UDP or ICMP `bind` reports the operating system's
  verdict.** The error was read after the cleanup close — and a
  successful `closesocket` resets it — so binding a UDP socket to
  an in-use port raised "operation completed successfully" with
  `errorCode` `0`. Every bind path now captures the error before
  the close, the shape the TCP path already had.
- **An empty UDP receive buffer is an argument error, not data
  loss.** `recvFrom(byte[0])` consumed a queued datagram and raised a
  platform error; the argument guard now precedes the socket call,
  matching TCP `read`'s (zero is reserved for a genuine empty
  datagram) — and the ICMP socket's receive applies it too.
- **`count` past the array length is the net argument error.**
  `write`/`send`/`sendTo` raised `IndexOutOfBoundsException` for it —
  a different family than the same class of error everywhere else in
  the package; all three now raise `SocketException`.
- **The raw-ICMP administrator text surfaces at socket creation.**
  Non-admin `IcmpSocket.bind` failed at `socket()` before the
  promised "raw ICMP requires administrator privileges" text was
  armed; that path now sets it too.
- **Stores through length-one view axes are legal.** Both slice
  producers folded a count-≤1 axis's stride to 0 ("never spans"),
  and the store gate keyed on stride 0 alone — so a legal element
  store through a singleton slice (`a[1:2][0] = x`,
  `m[1:2, :][0, 0] = x`) or a size-1 broadcast axis raised the
  broadcast rejection. Slice folding and `tensor.slice` now record
  the axis's true affine step, and the gate derives the rejection
  from the record itself: an axis blocks stores only when it
  actually aliases (stride 0 *and* length > 1). A spanning
  broadcast axis rejects exactly as before; `tensor.slice` also
  now raises on an int32-overflowing span instead of silently
  truncating the stride.
- **Arrays held in `Object`-typed slots survive collection.** The
  garbage collector's field- and element-trace acceptance did not
  recognize array records (owned or view) under a declared
  `Object` kind, so an array stored in an `Object` field or an
  `Object[]` element was swept while still reachable — the next
  `as` read a reused slot: wrong data or a dangling handle. Both
  acceptance predicates now take the array kinds under `Object`.
- **Protocol calls on view receivers dispatch on the Array
  face.** `ReceiverClassIndex` had no arm for view records, so
  `Object o = a[1:3]; o.toString()` read the record's kind byte
  as a class index — an uncatchable invalid-class-index error at
  best, and in modules with enough classes a method dispatched
  through the wrong row with the view as `this`. Views now
  resolve to the same Array face row owning arrays use.
- **Oversized tensor shape lists are a catchable error.**
  `CollectIntCells` copied a shape list's cells into a fixed
  64-cell buffer before any length check — `tensor.reshape` with
  a 65-cell shape smashed the stack and killed the process. The
  walk is bounded by the buffer contract now; the same fix makes
  `tensor.full(dims, value)` read the dims cells through a
  strided view's logical content (a linear read used the owner's
  cells) and reject non-rank-1 dims.
- **`as` with a class target on array and boxed values is
  catchable.** `o as SomeClass` where `o` holds an array or a
  boxed primitive raised an uncatchable host error instead of
  the `InvalidCastException` the checked-cast error model
  promises. Both kinds now resolve their protocol rows (Array
  face / Object root) and walk the same super chain as class
  records — the Object root upcast succeeds, anything else
  raises the catchable failure.
- **Cycles through array records serialize.** Array records took
  no part in the back-reference table, so a struct whose array
  field pointed back at the containing array hit the uncatchable
  depth limit while class cycles round-tripped. Array records
  now share the object-id space: repeated references write the
  tag-2 back-reference and read back with identity restored.
- **`Object`-typed fields serialize their runtime value.**
  `writeObject` walked class-declared fields as class records
  unconditionally, so an `Object` field holding an array, a
  boxed primitive or a string crashed the VM (the value's header
  read as a class index). The class writer now routes by the
  runtime kind — arrays serialize as array records, boxed
  values in a new tagged form — and the reader accepts those
  forms in `Object`-typed positions only.

## [0.12.8] - 2026-11-06

### Added

- **The `net` package.** A general-purpose network library shipped
  as its own native module (`nlang_net.dll`), located and loaded on
  first use — the virtual machine itself stays network-free.
  `TcpListener` and `TcpStream` carry streams with per-call
  timeouts (a bounded write-all included), half-close
  (`shutdownWrite`) and option setters (`setNoDelay`,
  `setKeepAlive`, buffer sizes); `UdpSocket` carries datagrams with
  connect/send/recv, broadcast, multicast and buffer-size setters;
  `net.ping` retransmits echo requests until its deadline and
  `IcmpSocket` answers reachability and round-trip time. Host
  names resolve on a resolver pool — resolution parks the caller
  instead of occupying a carrier — and every resolved address is
  tried in turn. Every blocking method parks the calling virtual
  thread and releases its carrier, so thousands of concurrent
  connections can wait on sockets at once — even with a single
  carrier. Each socket direction carries one operation at a time:
  a second concurrent read or write on the same socket raises
  `SocketException` rather than racing the first for the bytes.
  Failures raise the package-declared `SocketException` and
  `TimeoutException`, subclasses of `IOException`.
- **Generic IO facilities in `io`.** `io.nowMs()` reads the
  monotonic millisecond clock; `io.parkForIo(fd, events,
  deadlineMs)` parks the calling virtual thread until a descriptor
  is ready or an absolute deadline passes — the parking primitive
  the `net` natives build on, generic to any descriptor-owning
  native library; `io.toBytes(s)` and `io.fromBytes(data)` convert
  between `string` and raw UTF-8 `byte[]`.
- **Network examples.** `examples/net_echo_server.n` and
  `net_echo_client.n` (a spawned-handler echo pair),
  `net_udp_echo.n`, `net_ping.n`, `net_http_mini.n` (a minimal
  HTTP/1.0 server built on the package) and `net_conc_bench.n` (a
  1000-connection concurrency benchmark).

## [0.12.7] - 2026-11-06

### Added

- **One array type: `Array<T>`.** Bracket spellings — `int[]`,
  `int[,]`, `Array<float>` — name a single type. The brackets are
  static rank annotations, a spelling promise: expressions of any
  bracket form interconvert freely, and the promise is checked where
  values cross a boundary (assignment, argument, return). A value
  whose dynamic rank breaks the annotation raises a catchable
  `InvalidCastException` naming both ranks; `as` (`m as int[,]`) is
  the explicit re-spelling. `rank()` reads the dynamic rank and
  `Array(dims)` constructs at run time on the same type.
- **O(1) views: reshape, transpose, slice.** `tensor.reshape` and
  `tensor.transpose` return views — new dimensions and strides over
  the same cells, so writing through the view writes the source; a
  reshape of elements not already in row-major order materializes a
  dense copy first. Slice subscripts (`m[1:3, :]`, `v[i, :]`) produce
  depth-one views: negative endpoints count from the end
  (`a[:-1]`), a negative step reverses the axis (`a[::-1]`), and
  mixing slices with scalar subscripts folds the scalar axis out of
  the view. Views alias — they are not copies.
- **Broadcasting.** The elementwise kernels broadcast right-aligned
  shapes: a `(3, 4)` operand pairs with a `(4,)` row but not a
  `(3,)` column, and a scalar second argument applies to every
  element. `tensor.broadcastTo(a, dims)` returns a zero-stride
  view; writing through it raises a catchable error naming the
  materialization path, and reshaping that view yields a writable
  dense copy.
- **Arrays in `Object`.** An array value is an `Object` with no
  boxing record in between: assignment to an `Object` variable,
  `List<Object>` cells and `Object` fields take it as is, protocol
  methods (`toString`, equality) dispatch on the array slot, and
  `as int[]` takes it back.
- **Array content in serialization and the debugger.**
  `writeObject`/`readObject` carry arrays: whole-array values,
  array fields inside object graphs, and views (a view serializes
  as its dense copy). Reading is self-describing through
  `io.readArray()`. `ndb` prints arrays, including views, in its
  object display.
- **`fs.readBytes` / `fs.readFloats`.** Whole-file binary reads:
  `readBytes` returns one `int` cell per byte (0 to 255);
  `readFloats` decodes little-endian `float32` — the encoding
  `FileStream.writeFloat` produces — one `float` cell per 4 bytes.
  Both share `io.readFile`'s 16 MiB bound. A `null` path raises
  `NullPointerException`; a failed open or read raises
  `IOException` naming the path; a byte count not divisible by
  four (`readFloats`) raises the base `Exception` with the count.
- **MNIST MLP example project.** `examples/mnist_mlp/`: a
  multi-module project — dataset loading over `fs.readFloats`,
  layer definitions, a training driver — that trains a 784-64-10
  MLP on a 2000/1000-record MNIST subset and gates on ≥ 0.85
  held-out accuracy (first measured run: 0.897). Training is
  deterministic: fixed file order and a seeded init.
  `tools/mnist_subset.py` regenerates the subset from the upstream
  mirrors with hash verification.
- **Unified tensor surface.** The rank axis moves to `Array<T>`:
  the static-rank legacy names (`reshape1`..`reshape8`) are gone,
  `full(dims, value)` joins the scalar form, `exp`/`log`, `max`/
  `min` clipping, generic `reshape` with `-1` inference,
  `concat(a, b, axis)`, and `sum(a, axis)` (sums along one axis
  and drops it) round out the kernel set on the single type.

### Changed

- **Explicit imports admit bare names.** A name brought in by
  `import p;` can now be used bare or qualified at the use site;
  wildcard imports stay qualified-only. Qualified names are
  absolute module paths; equal-distance ties break toward the own
  translation unit, and an import-versus-import tie is reported
  at the use site naming every provider.
- **Breaking**: the stream classes are `io` package members.
  `ByteStream` and `FileStream` are declared in the standard
  library's `io` source, so they require `import io;` (they were
  the last classes visible without an import). The frozen stream
  method surface is unchanged underneath.

### Fixed

- **`tensor.matmul` and `concat` read contiguous views at their
  offset.** A contiguous block view (`m[2:5, :]`) passed to
  `matmul` or `concat` was read from the owning array's element
  zero — exact at offset 0, wrong at any other offset. The
  flat-addressing kernels now fold the view offset into the base.
  Found by the MNIST acceptance program; no existing fixture used
  a nonzero-offset view.
- **Self-import is not an import-cycle edge.** A unit importing
  its own package no longer trips the acyclic-import-graph check
  of 0.12.6.
- **Concurrent static-initialization waiters race the wake path.**
  Two carriers parking on the same first use raced the waiter
  registration — an unguarded vector, so a concurrent park could
  reallocate under the waker: heap corruption, crashes, and in
  some interleavings a double initialization (two runs of one
  initializer). Registration and the parked-state store now share
  one critical section, and a Done/Fail that published first
  aborts the losing park. Found by a release e2e run, pinned
  under AddressSanitizer; latent since 0.12.6, with the 0.12.7
  interpreter timing widening the window enough to surface.

## [0.12.6] - 2026-11-03

### Added

- **Static members with lazy initialization.** Classes and interfaces
  declare `static` fields: one storage slot on the type itself,
  shared by every method, instance and importer. An initializer
  runs lazily — the first use of any static member (a read or
  write, a static method call, or instance construction) triggers
  the type's initializer exactly once; concurrent first uses let
  one context run it while the others wait. A failing initializer
  propagates its exception to the first-use site and resets, so
  the next use retries; a read of an initializer-bearing static
  from inside the initialization it awaits raises the new
  `InitializationException` (a direct `Exception` subclass) at
  the reading site.
- **`static const` fields.** A constant-foldable initializer folds
  at compile time — no storage, no run-time code. Any other
  expression initializes lazily like a static field and is
  read-only afterwards; this makes interface constants of any
  declared type a class static field takes — non-foldable
  initializers, struct, class, array, container and enum types —
  legal, on the same lazy channel, across modules too.
- **Static locals.** `static T x = e;` (and `static const`) inside
  a function or method body: the name keeps its block scope while
  the storage is one slot per declaration site — the initializer
  runs on the first execution of the declaration and the value
  survives across calls. Top-level and generic-context static
  locals are compile-time errors.
- **Struct-typed statics with value semantics.** A static field,
  constant or local of a struct type follows the struct value
  model: storing deep-copies the record, a declaration without an
  initializer starts at the struct's zero value, and a member
  write through the slot mutates the slot's own record.
- **Cross-module statics.** Static slots link across packages by
  qualified name with linker remapping; the same lazy rules apply
  through imports. The import graph must now be acyclic — a cycle
  (in the build or inside an imported artifact) is a compile-time
  error naming the packages along the cycle.
- Static slots are garbage-collection roots for their module's
  lifetime, and `ndb` gains an `i statics` view over a module's
  slots and their initialization phases.

### Fixed

- Fixed struct-typed instance field stores aliasing the source
  value: assigning a struct to a class field (`obj.s = s1`) and
  brace-initializer fills (`C{p: v}`) now deep-copy, as the
  manual's value-semantics clause always promised.
- Fixed type-qualified static access inside a class's own member
  bodies: the bare class name bound to the same-named constructor
  (a function value), so `Counter.total` failed with a
  void-receiver error; the qualifier now resolves to the type
  itself, matching the outside spelling.
- Fixed importing statics from a library whose `.n` source is on
  the compile search path (the standard-library flow): the inlined
  source path left the statics without a producer slot index and
  the compile failed; the index is now replayed from the
  compile-time registration archive, the same channel cross-unit
  calls use.

### Changed

- **Breaking**: the user manual's two reference trees are merged into
  one. The `language-spec/` tree is retired; its content (type
  semantics, grammar, GC behavior) now lives in the `specification/`
  tree — the single numbered language reference, 61 pages per
  language, covering the language, the standard library, the binary
  formats and the reference pages, with § clause numbers. nide's
  Help entry and the packaged docs site follow the new tree.
- The specification now documents user-defined generics in full:
  multi-parameter declaration (`class Pair<K, V>`), nesting,
  self- and mutual recursion, members with bodies, and use across
  compilation units — replacing the old "signature-only" note.
- Six specification/implementation drifts were adjudicated with the
  implementation and its tests as the source of truth, and the text
  rewritten to match: the concurrency execution model (category
  locks, no global lock), `Dict.keys()` ordering, exception
  backtrace format, `bool` conversions, user generic classes, and
  the `is`/`has` predicate naming rule for package functions versus
  built-in class methods.
- Assertion failures in debug builds of the compiler and VM print a
  stack dump before aborting; release builds are unchanged.

### Fixed

- Fixed a garbage-collection root gap for escaping exceptions. Between
  the unwinding of a failed task's frames and the publication of its
  failure state, the in-flight exception object was invisible to the
  collector; a collection in that window reclaimed it while it was
  still reachable, and reading it afterwards (for example
  `thread.failure(t).message`) failed with a field access error. The
  exception is now rooted as the context's failure handle at the moment
  it leaves the execution window, closing the gap for every escape
  path.
- Fixed a compiler crash on debug builds when a declared generic's
  member type is resolved inside its own completion window: a
  fixed-key self-reference such as `List<T> copy()` inside `List<T>`
  handed the same expression to the field resolver twice. Re-binding
  the same field is now an idempotent no-op at the resolution
  chokepoint.

## [0.12.5] - 2026-11-01

### Changed

- The prelude is two packages now. The language core lives in `lang`
  (`stdlib/lang.n`) — the exception family, the hierarchy root
  `Object`, and the `String`/`Array` declaration faces — and the base
  containers live in `containers` (`stdlib/containers.n`) — `List<T>`
  and `Dict<K,V>`. Every build imports both automatically, exactly as
  the single `builtins.n` was imported before: the names stay visible
  without an import statement, and an explicit `import lang;` or
  `import containers;` deduplicates. The `builtins.n` file is retired;
  `import builtins;` is an unknown package now, and a project source
  named `lang.n` or `containers.n` serves as that package's copy for
  the build. Internal reorganization otherwise — no user-facing
  behavior change beyond the package names.

## [0.12.4] - 2026-11-01

### Added

- `const class` / `const struct` declarations: type-level immutability.
  Instance fields are writable only inside the declaring type's own
  constructors and field initializers; writes anywhere else — method
  bodies, other classes, across modules — are compile errors naming the
  field and its owner. A const class can only be extended by another
  const class — both directions: a mutable subclass of a const base and
  a const subclass of a mutable base are compile errors (the root
  `Object` is exempt). The field type surface is constrained (no arrays,
  no non-const class or interface fields, container element types
  immutable-faced too) so a mutable handle cannot pierce the seal, and
  reading a `List`/
  `Dict` field of a const aggregate returns a shallow copy.
- `Exception` gained a cause chain: the constructor is now
  `Exception(string message, Exception cause = null)` — the same shape
  for every built-in subclass — and a read-only `cause` field carries
  the wrapped exception. There is no `initCause`-style after-the-fact
  setter, and the chain cannot form a cycle.
- `List<T>` and `Dict<K,V>` gained `copy()` — a shallow copy (fresh
  container, element handles carried over).
- Failure reports walk the cause chain: an uncaught exception prints a
  `<Type>: <message>` top line followed by one
  `Caused by: <Type>: <message>` line per link, and an unobserved
  spawned-task failure reports the same chain at run end.

### Changed

- **Breaking**: the built-in exception family is now `const class` —
  writes to exception fields after construction (e.g. `e.message = "x"`)
  no longer compile, and user exception subclasses must be declared
  `const class MyError : Exception`. Set extra data in the subclass
  constructor and forward through `super(msg)` / `super(msg, cause)`.
- Uncaught-exception output gained the type prefix on the top line
  (`Runtime error: Exception: boom` instead of `Runtime error: boom`);
  the exception's own `message` field is unchanged.
- The `.ncu` format is v2.12: class and struct records carry a
  const-aggregate marker byte so consumer modules reject writes to
  imported const aggregates at compile time; v2.11 and older images are
  refused.

## [0.12.3] - 2026-10-31

### Changed

- **Breaking**: the concurrency classes now sit behind their package
  imports. `Mutex`, `ReentrantMutex`, `Semaphore`, `AtomicInt`,
  `Channel<T>`, `ChannelClosedException` and `WaitGroup` are declared
  by the `concurrent` package (`stdlib/concurrent.n`); `Thread`,
  `Future<T>`, `Promise<T>` and the `thread.*` functions by `thread`
  (`stdlib/thread.n`). The prelude keeps the language core and the
  base containers only — `Object`, the exception family, `String`,
  `Array`, `List<T>`, `Dict<K,V>` — plus the still import-free
  streams `ByteStream`/`FileStream`. Code using a concurrency name
  now needs `import thread;` / `import concurrent;`, and an unimported
  use names the declaring package in the diagnostic.
- The concurrency split is documented normatively: chapter 11 gains
  the two-package opening, the native-handle Semaphore, `ReentrantMutex`,
  `AtomicInt` and `Promise`/`selectAny` sections; §12.4 states the
  one-sentence rule (language core and base containers always visible,
  everything else imported); chapters 13, 17 and 19 follow.
- A bare call to a package free function now gets a note naming the
  qualified spelling (`spawn(work)` → "call it as 'thread.spawn'"):
  package functions stay qualified-only even once imported, so the
  "add import" advice alone would not fix the call.
- The type-alias clash rule reserves the indexed library package roots:
  `using concurrent = int;` is a compile error, including for a package
  whose file declares only classes (the library index reserves the name
  even when the scan extracts no function symbols from it).
- A root-level user class sharing a name with an imported package's
  class declaration is now a redefinition error instead of a silent
  shadow (`class Thread` next to `import thread;`) — explicitly
  imported names no longer yield to user declarations the way prelude
  names do.
- The retired `"X" is not a built-in generic type.` diagnostic
  (superseded by declared-template resolution) is gone from the
  compiler's message set.

## [0.12.2] - 2026-10-29

### Changed

- String and array method faces are now declared in the prelude
  (`builtins.n` classes `String` and `Array`); member resolution
  validates against those declarations. No runtime or representation
  change.
- `string.equals` now type-checks its argument (a `string` or null;
  previously any single argument compiled).
- A null argument now matches string formals and reads as the empty
  string (consistent with the null-string model); previously it was a
  compile error on the table methods.

### Added

- Clear diagnostics for using the face-holder classes `String`/`Array`
  in type positions: declarations, array elements, base classes,
  constructors, `as`-cast targets, and generic type arguments.

## [0.12.1] - 2026-10-29

### Fixed

- The glued closer inside a declared generic's type arguments now
  splits: nested instantiations such as `Box<Box<int>>` parse in every
  type position (local declarations, parameters, fields). The split
  rule already covered the built-in generic names, whose openers are
  scan-time known; the parser now feeds the declared-generic openers
  into the same nesting depth.

### Changed

- Statement-level syntax-error recovery clears the type-argument
  nesting depth, so a malformed declaration no longer leaves a later
  `>>` in the same file mis-split.

## [0.12.0] - 2026-10-28

This version starts the 0.12 line, which focuses on completing the
declaration truth-sourcing (class-based array and string entering the
prelude) and user-defined generics.

### Added

- The manual's built-in generic classes page documents the bare-name
  constructor form (`List<int> l = List();`) beside the brace
  initializer, and points at the Channel capacity constructor.

### Changed

- The VM derives generic method boxing plans under the same
  overload-intersection rule the compiler's resolver applies: a
  position boxes only when every same-name template method puts the
  same type parameter there. The stdlib templates declare no method
  overloads, so compiled output is unchanged from 0.11.11 — modules
  compiled by either version are interchangeable.
- The roadmap now tracks the 0.12.x series direction and the queued
  scanner closing-bracket pairing fix (the nested-generic `>>`
  limitation the regression probe pins today).

## [0.11.11] - 2026-10-28

### Added

- **Declared generic prelude classes** — List, Dict, Channel and
  Future are real template declarations in the stdlib prelude
  (stdlib/builtins.n) instead of compiler-minted synthetic classes.
  What this makes possible in programs:
  - Reserved type names: `Channel` and `Future` join `List`, `Dict`
    and `func` — declaring a variable of the same name is a compile
    error ("names a type").
  - Named arguments on container methods: `l.add(item = 5)`,
    `d.set(key = "a", value = 1)`.
  - The Object inheritance face: `equals`, `getHashCode` and
    `toString` are inherited from `Object`, and instances upcast to
    `Object` like every user class.
  - The bare-name constructor form: `List<int> l = List();` — the
    same contract as a user `class C<T>`.

### Changed

- Constructor diagnostics for the generic classes read as ordinary
  overload matching now (`no constructor of class "Channel" matches
  the argument list`).
- Modules and stdlib packages compiled by earlier versions must be
  recompiled: the declared prelude shape changes the compiled
  artifacts. There is no backward compatibility.
## [0.11.10] - 2026-10-28

### Changed

- **Suspension inside re-entrant evaluation** — a `toString` override
  called while a collection is formatted for output, or a host
  callback firing mid-run, may now use the wait points anywhere else
  can: `yield`, `sleep`, `join`, `Future.get`, a contended `lock`, a
  zero-permit `acquire`, an empty-channel `recv` and a full bounded
  `send` all park the window, other contexts run on the same carrier
  while it waits, and the window resumes in place and returns its
  value; `thread.spawn` inside such a window schedules at once. A
  deadlock reached from a window is reported like any other deadlock.
  The one surviving rejection is an embedding host's `call()` window
  with no active carrier (outside a run), which fails fast with
  "cannot suspend inside a host call window with no active carrier".
  The manual's suspension, mutex, limitations and embedding pages were
  rewritten accordingly.
## [0.11.9] - 2026-10-28

### Added

- **Spawn-failure observability probes** — `thread.isFailed(t)` reads
  `true` once a spawned task finished with an uncaught exception
  (false while running and after a clean finish), and
  `thread.failure(t)` hands back the task's original exception object —
  the same instance `join` rethrows — or `null` when it has not failed.
  Both are non-blocking, safe inside polling loops, and validate the
  handle like `join`. Retrieving through `failure` marks the failure
  observed, exempting the task from the run-end "never joined" report;
  `isFailed` is a pure read.

### Changed

- The known-limitations entry on spawned-thread failure now describes
  the four observation channels (join, `Future.get`, the two probes)
  instead of "only through join"; the run-end report covers failures
  nobody waited for **or** retrieved.

## [0.11.8] - 2026-10-28

### Added

- **dev line merged into master** — the full 0.11.1-0.11.7 union:
  multi-dimensional arrays (stages 1-2, `OP_AssembleArrayN`, shaped
  host allocation, ABI v8/v9, rank cap 64), the tensor package
  (elementwise kernels, reductions, `matmul`, `transpose`, `flatten`,
  `reshape1`-`reshape8`, stage-3 benchmarks), cross-module imports
  over external `.ncu` v2.9, the builtin-declaration prelude package
  (spec section 6.8), the language specification Part I in English
  and Chinese, and the K9-K11 concurrency design documents.
- **Multi-parameter generic class declarations** — `class Pair<K, V>`
  and every wider parameter list now parse; the type-argument use
  site already accepted commas, the declaration list did not.

### Changed

- **Dual generic-opener grammar** — scan-flagged builtin names
  (`List`, `Dict`, `func`, `Channel`, `Future`) keep the dedicated
  type-bracket token that anchors the generic literal
  `List<int>{...}`; declared generics (`Promise`, user classes) parse
  on the plain-`<` family so a declaration's name never needs a
  scan-time set. The accepted-conflict ledger re-measures at
  30 shift/reduce, 3 reduce/reduce.

### Fixed

- `Future.selectAny` read the wait-set array with the pre-stage-2
  header layout, crashing on real sets; it now walks the unified
  layout (`ArrayHeaderCells`) and validates rank, capacity, and
  element nullness in order.
- The `Promise`/`Future` manual-page examples could deadlock or
  report a nondeterministic winner; both language versions now use a
  deterministic completer, and two e2e expectations were aligned
  with the merged compiler's messages.

## [0.11.7] - 2026-10-28

### Added

- **Concurrency execution architecture merged from master** —
  domain locks, GC world-stop, scheduler carrier slots, and the
  sharded heap land as the system design of the concurrency
  regions; the native `Semaphore` handle class joins the prelude
  (P2-1).

### Changed

- **Prelude builtin-declaration package** — `Object`, `Thread`,
  `Mutex`, `Semaphore`, the `Exception` family, and empty class
  bodies are declared in the prelude package; prelude spellable
  names and the shadowing rule (spec section 6.8) come with it.
- **Function-table layout contract** — `RegisterFunctions` fills
  each unit's table in two ownership phases (unit-own first, then
  prelude/builtin), so a consumer's shadow replay matches the
  library producer's layout and cross-unit import records cite
  stable ordinals.
- **GC sweep reads the stage-2 array header** — array struct
  elements are freed through `[3]=elemCount` and
  `ArrayPayloadBase`, matching allocation and mark.

### Fixed

- Catch-variable scoping, type-alias hijack of prelude names
  (rejected), ncc stdout flushing, and unobserved subtask failure
  reporting, merged from master's 0.10.12-0.10.20 batch.

## [0.11.0] - 2026-10-28

### Added

- **`Promise<T>` — a manual completion source for `Future`** — when the
  value does not come from a spawned function (bridging an external
  event, converging several producers), `Promise()` mints a
  completion-source handle and `future()` hands out its `Future<T>`
  view, usable everywhere a spawned `Future` is. `complete(value)`
  finishes it atomically under the scheduler lock — the first caller
  wins, racing losers return `false`; `completeExceptionally(e)` fails
  it with the caller's exception object; both may be called from any
  context. The backing context is born parked (never scheduled), so
  `get()`/`isDone()` on the result behave exactly like on a spawned
  task's `Future`, and an unobserved exceptional completion reaches the
  run-end report. `Promise<T>` is declared as ordinary generic source in
  the prelude (`stdlib/builtins.n`) — the first built-in class shipped
  as a declared generic (user-defined generic classes remain
  unsupported).
- **`Future.selectAny(futures)` — multi-way waiting** — the first
  static face on a built-in generic type name. `Future.selectAny` takes
  an array of `Future` values, parks the caller until any member
  decides, and delivers the winning index (the smallest one when
  several are already decided). A failed member counts as decided —
  observation of its value domain belongs to `get()`, and unobserved
  failures still reach the run-end report. Duplicated members are
  legal; losers keep running; the natural pre-selectAny workaround (one
  spawned waiter per source converging through a channel) remains
  available and behaves the same. Checked at runtime: empty array,
  `null` member, uninitialized handle, a `Future` awaited by its own
  context (uncatchable fatal, the `get` self-await shape), and a
  ceiling on the wait-set size.

### Fixed

- **A second in-process build no longer corrupts the first** — the
  generic-instance registry was process-global state keyed by raw
  pointers and per-build unit indices, so an embedder or test host
  building a second module in one process silently poisoned the first
  build's instances. The registry now lives in the per-build
  `ModuleRegistry` and owns every minted instance node.

## [0.10.22] - 2026-10-27

### Added

- **`AtomicInt` — the declared atomic-integer class** — lock-free
  single-value primitives for cross-carrier shared state: `load`,
  `store`, `getAndSet` (returns the previous value), `compareExchange`
  (CAS: equals-expect sets and returns true), and the add family with
  the Java `getAndX`/`xAndGet` naming convention (old/new), plus both
  increment faces. Counters, flags and sequence numbers no longer need
  a coarse mutex; a four-task four-carrier increment test lands exactly
  (10000/10000), and the CAS-as-flag race crowns exactly one winner.
  No method parks — all stay legal inside a re-entrant evaluation.
  Declared in the prelude package like the other handle classes — no
  import. Manual page (zh+en) covers the choice guide against Mutex,
  the counter and flag shapes, and the Java naming note.

## [0.10.21] - 2026-10-27

### Added

- **`ReentrantMutex` — the declared reentrant companion to `Mutex`** —
  the owning context's `lock()`/`tryLock()` increment a per-owner hold
  count and never park; `unlock()` decrements and releases only at
  zero, handing the FIFO-front waiter a fresh count of 1. This removes
  the easiest `Mutex` trap: composed methods (a public method locking
  the same lock a callee also locks) and recursive locking bodies
  self-deadlock a plain `Mutex` but complete cleanly here — the
  Python `threading.RLock` / Java `ReentrantLock` model. The plain
  `Mutex` keeps its non-reentrant rules (its self-relock deadlock
  report stays a useful design-bug signal); contended parking reuses
  the same Sync-domain handshake, stamped-waiter discipline and
  deadlock guard, with no new park reason. Declared in the prelude
  package like the other handle classes — no import. Manual page
  (zh+en) covers the choice guide, composition and recursion shapes.

## [0.10.20] - 2026-10-27

### Fixed

- **Unobserved spawned-task failures are no longer swallowed silently** —
  a spawned task whose uncaught exception no `join`/`Future.get` ever
  observed used to disappear without a trace: the run ended green with
  the error gone. At run end the VM now prints one stderr line per such
  task — `NLang VM: spawned task <id> failed with uncaught <Type>:
  <message> (never joined)` — the Python "Task exception was never
  retrieved" analogue. Failures a joiner observed (the eager rethrow of
  a join on an already-failed target included) stay silent; exit codes
  and program output are unchanged. Pinned by three e2e tests (unjoined
  warns; eager and late joins stay quiet).

## [0.10.19] - 2026-10-27

### Added

- **Prelude package `builtins`: built-in classes declared as ordinary
  source** — every build automatically imports a prelude package
  (`stdlib/builtins.n`, shipped with the toolchain; an explicit
  `import builtins;` is legal and deduplicates) that declares the
  compiler's non-generic built-in classes as ordinary source: the handle
  classes `Mutex`, `Semaphore`, `Thread`, the exception family
  (`Exception` and its seven built-in subclasses), and the hierarchy
  root `Object`. Constructor arities and method surfaces are exactly
  what the file declares, and the language service treats them like any
  other declaration. The generic containers `List<T>`/`Dict<K,V>`/
  `Channel<T>`/`Future<T>` and the streams `ByteStream`/`FileStream`
  stay compiler built-ins for now (a follow-up stage migrates them).
- **Empty class bodies** — `class Thread { }` (the marker-class shape)
  is legal grammar, mirroring interfaces.

### Changed

- **Same-name priority unified** — a root-level user class shadowing a
  prelude-declared name now wins at every position: type reference,
  bare construction (`Semaphore s = Semaphore();` resolves to the user
  class; previously the construction site still bound the synthesized
  built-in), and member lookup. Variable naming refuses any name that
  resolves to a visible type (unchanged behavior, now consults the real
  visibility chain), and type aliases may no longer hijack
  prelude-declared names (`using Semaphore = int;` previously compiled).
- Exception constructor arity is matched against the declared
  overloads, and the catch clause binds its class index from the
  resolved catch type directly — diagnostics at these sites reflect the
  declared signatures. `Thread t = Thread();` (bare allocation) stays
  legal; `Thread t = Thread(1);` is still rejected.

### Fixed

- **Catch variables scoped to their catch clause** — the catch variable
  is visible only inside its clause; declaring the same name in the
  enclosing scope afterwards is a proper local declaration instead of a
  silent collision.
- **User-thrown exceptions expose a usable backtrace** — `e.backtrace`
  on an exception built by user code is an empty list (previously a
  runtime error on first read).

### Notes

- Measurement (prelude probe — concurrency, exception and container
  mix; 7 runs): compile wall time min 11.8 ms → 13.2 ms, module size
  8102 → 9840 bytes; program output byte-identical.

## [0.11.6]

### Added

- **Matrix kernels in the tensor package** — `transpose` (`T[,]` →
  `T[,]`), `flatten` (`T[,]` → `T[]`) and the `reshape1`–`reshape8`
  family (flat `T[]` + `int[]` shape → any target rank up to 8) run
  as native block-copy kernels over the four scalar element kinds.
- **`tensor.matmul`** — native matrix product for
  `int`/`long`/`float`/`double` (i-k-j accumulator: integer kinds
  wrap around, floating kinds follow IEEE); rank-2 operand
  validation with both shapes spelled out in the mismatch message.
- **Rank-2 elementwise and reduction face** — `add`/`sub`/`mul`/`div`
  and `sum`/`max`/`min`/`mean` gain `T[,]` overloads mirroring the
  1-D names; elementwise kernels preserve the operand shape and
  require equal shapes, reductions flatten in row-major order.
- **Dynamic-shape array initializers** — an initializer entry above
  the leaf level may be any expression yielding an array of exactly
  one dimension below the target, mixing freely with bracket rows;
  the first row pins the inner dimensions at runtime, differing row
  widths raise a catchable base Exception naming the level and both
  widths, and a null row raises NullPointerException. Lowered via
  the new `OP_AssembleArrayN` opcode.
- **Host ABI v9** — `newArrayShaped(elemKind, rank, dims)` lets
  native code mint shaped arrays through the shared validation path.
- **Stage-3 matmul benchmark** — `tests/bench/tensor_stage3_bench.py`
  compares a hand-written triple loop against `tensor.matmul`
  (128×128 int matrices; ~107× on the reference machine).
- **Language specification Part I** — the specification gains the
  ten language chapters: program structure and name resolution,
  types, expressions, statements, functions and methods, object
  orientation, exceptions, execution model and memory semantics,
  concurrency, and packages and import search. Every citable clause
  of the language proper (§0–§12) is now normative.
- **Language specification Part II** — the specification gains the
  seven standard library chapters: built-in classes and library
  conventions, the math package, the io package and streams, the
  fs package, the concurrency library, the tensor package, and the
  library exception map. Every citable clause of the standard
  library (§13–§19) is now normative.
- **Language specification Part III** — the specification gains the
  three binary-format chapters: the `.ncu` unit image, the `.npkg`
  package archive and the native host ABI. Every citable clause of
  the binary formats (§20–§22) is now normative, completing the
  specification.
- **Chinese translation of the language specification** — the
  Chinese documentation tree now carries the reference translation
  of the complete specification: the index and every chapter §0–§22.
  The English text remains normative and the Chinese text is marked
  informative on every page. The translation backlog is empty, and
  the documentation guard now enforces strict navigation parity
  between the two language trees.

### Fixed

- **Floating-point division by −0.0** — the zero-divisor check now
  uses IEEE equality for the floating-point kinds, so `x / y` and
  `x % y` raise `DivByZeroException` for a −0.0 divisor as well as
  for +0.0 (the byte-wise check missed the sign-only bit pattern
  and −0.0 division silently produced IEEE −inf).
- **`tensor.dot` length mismatch message** — the message now
  names both operand lengths (`tensor: length mismatch (3 vs
  8)`), matching the shape and length mismatch messages
  elsewhere in the package.
- **Opcode names in disassembly** — `load_element_flat`,
  `array_length` and `array_shape` sat against the wrong entries
  of the opcode name table, so `ndisasm` printed a neighbouring
  instruction's name for these three; the table now matches the
  opcode order.
- **`.npkg` checksum basis** — the member checksum's FNV-1a 64
  offset basis had lost its final digit, hashing archives with a
  non-standard basis. The checksum now matches the standard
  FNV-1a 64 known-answer vectors; `.npkg` archives produced by
  earlier builds must be rebuilt (their stored checksums no
  longer verify).

## [0.11.5] - 2026-10-26

### Added

- **Normative language specification** — the documentation site gains
  a Specification section: a citable, clause-numbered normative
  definition of the language, its standard library and its binary
  formats, seeded with the introduction, lexical structure and syntax
  chapters (the Chinese tree carries the translated front pages). The
  user manual becomes informative: where the two disagree, the
  specification is the authority. Changes to observable semantics now
  go through the NLang Enhancement Proposal (NLEP) archive, opened
  with NLEP-0001. Automated guards keep the clause tree synchronized
  with the lexer, the parser and the site navigation.

### Changed

- **Array rank cap raised 8 → 64** — the language-wide maximum
  dimension count now matches the ecosystem ceiling (NumPy 2.0's
  `NPY_MAXDIMS` = 64), so deep tensors never hit an artificial wall.
  The grammar, the subscript resolver, the wire-format parser and the
  VM buffers all derive from the one constant. The host ABI bumps to
  v8 (`NativeArrayView.stridesInline` widened to 64): native modules
  must be recompiled, and stale binaries are rejected by the loader's
  ABI probe. The `.ncu` module format is unchanged — existing modules
  load as before.

## [0.11.4] - 2026-10-26

### Fixed

- **Grammar reject branches release abandoned parse results** — the
  comma-size declaration rejects (and the two leading-comma param-list
  rejects) discarded already-parsed subtrees without freeing them, so
  a long-lived host compiling repeatedly (nide) leaked every rejected
  attempt. The reject arms now delete the container and each element;
  deleting an element frees its whole subtree (node ownership).
- **Corrupt array records fail fast at the ABI boundary** —
  `getArrayView` read header cells before validating the record: a
  truncated dimensions run or an out-of-range array type index could
  read out of bounds. The record layout is now validated (dims-section
  size, arrayTypes bounds) before any header read.
- **Native ABI check runs before module init** — the loader called
  `nlang_native_init` and validated its return value afterwards, so an
  incompatible module's init executed in full and its registrations
  (pointers into a library the host unloads on rejection) reached the
  host registry before the error. Modules now export an
  `nlang_abi_version` probe (generated automatically by
  `NLANG_DEFINE_NATIVE_INIT`), resolved and validated before anything
  else; a module without the probe is rejected with a rebuild hint.

### Changed

- **One authoritative native module directory per build tree** — the
  standard-library native DLLs now build only into
  `<build>/native/<config>`; the per-tool `POST_BUILD` copies are gone.
  `NativeLibraryLoader` consults a built-in build-tree fallback (walk
  up from the executable looking for `native/<config>`) after the
  explicit search dirs, so tool and test executables resolve the
  modules without copies. Embed hosts and installed packages are
  unaffected (explicit dirs and beside-exe layout win). The directory
  suffix dispatches on the generator: multi-config generators keep
  `native/<config>` (the executable directory leaf is the config name
  the walk-up probes), single-config generators (Ninja/Makefiles — the
  typical Linux form) land the modules directly in `native/`, the only
  location both fallback candidates reach when executable leaves are
  tool names. Development note for existing build trees: the pre-0.11.4
  copies beside tool and test executables no longer refresh; they load
  first and fail (pre-probe copies report the missing
  `nlang_abi_version` export) — delete the stale copies: under
  `src/tools/*/<config>` and `tests/<config>` on multi-config
  generators, beside the tools under `src/tools/<tool>/` on
  single-config; the authoritative location is
  `<build>/native/<config>` or `<build>/native` respectively. The docs
  snippet audit now also waits for
  the tools and native modules, so parallel builds no longer report
  transient docs failures on half-rebuilt trees.

## [0.10.18] - 2026-10-26

### Fixed

- **Mutex/Semaphore stale-wake corruption under high carrier counts** —
  the unlock/release stamp arm (a permit or ownership handed to a waiter
  that had registered but not yet parked) also fired a wake. The wake is
  redundant there — the registering acquirer's recheck consumes the
  stamp synchronously — and, because the scheduler lock is unfair, a
  delayed one could land after that acquirer had moved on and parked on
  another primitive, flipping the unrelated park to Runnable and
  resuming it without its grant. Observed from three carriers up as
  section over-admission (`Semaphore(2)` admitting three), spurious
  `Mutex.unlock without holding the lock` errors, and lost-permit
  deadlocks. Stamp delivery now relies solely on the recheck; only the
  committed-park handoff wakes (the discipline the Channel family
  already followed). Pinned by a 4-worker gate-hammer end-to-end test.

## [0.11.3] - 2026-10-25

### Fixed

- **Array view strides are per-view (host ABI v7)** — `getArrayView`
  computed row-major strides into one host-wide scratch buffer: a second
  live view (or a concurrent view from another carrier inside a blocking
  native) overwrote the first's strides. Strides now live inside
  `NativeArrayView` itself; every view owns its storage. `ArgArray`
  takes an output parameter (a view holding a pointer into itself
  cannot travel by value).
- **Comma sizes in local declarations get a named diagnostic** —
  `int a[2, 3];` reported a bare syntax error; it now parses and is
  rejected with guidance toward the creation expression `int[2, 3]`
  (bare, `= expr`, and brace-initializer forms; class fields still
  need a creation initializer).
- **Zero-dimension arrays render their nesting** — `int[3,
  0].toString()` printed `[]`; it now prints `[[], [], []]` (zero rows
  still print `[]`; rank-1 empty arrays are unchanged).

## [0.11.2] - 2026-10-25

### Added

- **Rectangular multi-dimensional arrays** — `T[,]` / `T[,,]` (up to 8
  dimensions) are first-class types: comma subscript read/write
  (`a[i, j]`), the `rank()` / `shape()` / `length()` members,
  row-major `foreach`, and rectangular `[...]` initializers validated
  at compile time (nesting depth equal to the dimension count, equal
  row widths within a level; jagged literals and empty multi-
  dimensional literals are named rejections). Arrays share one heap
  layout across ranks — the header carries rank plus the per-dimension
  sizes, the payload is row-major — and the array opcodes unify into
  `OP_AllocArrayN` / `OP_LoadElementN` / `OP_StoreElementN` /
  `OP_ArrayShape` (1-D is the rank=1 case). `int[,]` signatures
  round-trip module imports (the .ncu type descriptor carries the
  rank; module format v2.11), and value formatting nests per rank
  (`[[1, 2], [3, 4]]`). The manual gains a multi-dimensional arrays
  section, the heap architecture page documents the array record
  layout, and the array instruction table reflects the unified
  opcodes.

### Changed

- **Array-typed method receivers** — array values pulled out of
  containers (`li[0].length()`) call the array method surface
  directly; the blanket rejection of method-receiver positions is
  gone (`switch` discriminants stay rejected).

### Fixed

- **Multi-dimensional leaf initializers** — initializer rows whose
  leaves are `List` / `Dict` / struct / class literals
  (`List<int>[,] m = [[{1, 2}, {3, 4}], [{5, 6}, {7, 8}]]`)
  miscompiled: the emitter treated brace-form leaves as rows and
  corrupted the frame. The shape gate, the emitter and the frame
  walkers now share one row predicate (a row is a bracket-form list;
  brace forms are leaf values), so validation and code generation
  cannot drift apart.
- **Array rank cap is a named compile-time diagnostic** — a rank-9
  declaration (`int[,,,,,,,,]`) previously compiled and died at
  runtime in an uncatchable VM throw; the grammar's production point
  and the sized creation twin both report `array rank N exceeds the
  maximum of 8`, from one shared rank-cap constant.
- **Host views of multi-dimensional arrays** — `ArrayProxy` and
  `getArrayView` hardcoded a rank-1 payload base and addressed the
  wrong cells for rank >= 2. The payload base now derives from the
  record's own rank cell at a single point shared by every consumer
  (host bridge, formatting, shape mint, GC, native views), and a
  corrupt record throws there instead of mis-reading neighbours.

## [0.10.17] - 2026-10-25

### Added

- **Native Semaphore handle class** — `Semaphore` becomes a built-in
  handle class (no import), the condition-wait counterpart to `Mutex`:
  `acquire()` at zero permits parks through a real two-phase handshake
  and wakes in first-in-first-out order; `release()` hands the permit
  directly to the front waiter (no ownership requirement — the count
  may exceed the initial value, as in Java and Python); `tryAcquire()`
  is a non-suspending probe, safe inside re-entrant evaluation. A new
  manual page (zh+en) covers admission limiting, signal switches, and
  the polling pattern.

### Changed

- The `concurrent` package drops its spin-yield `Semaphore` (the
  builtin replaces it; `WaitGroup` is unaffected). The known-limitations
  entry "Semaphore waits by yielding" is resolved; the concurrency
  pages now list `acquire` among the blocking calls that hand off
  automatically and among the suspensions rejected inside re-entrant
  evaluation.

## [0.10.16] - 2026-10-25

### Changed

- **Store locking split by domain** — the single store lock is replaced
  by five domain locks: containers (List/Dict), synchronization
  primitives (the mutex/channel side tables), streams, string
  maintenance (concatenation flattening, constant-cache fills), and
  allocator growth each hold their own lock, so same-domain operations
  serialize while different domains overlap. Heap and string
  allocation draws from per-carrier free lists without a lock, and
  object field reads and writes take none. In the contention probe,
  channel ping-pong gains 22–79% over the previous release and
  allocation-heavy garbage-collection pressure no longer grows
  per-carrier time with the carrier count.
- **Concurrent shared-object semantics are defined** — once an object
  is shared across carriers (through `spawn` arguments or a channel),
  concurrent reads and writes of its fields are a data race: a
  transitional value may be read, but memory is never corrupted;
  coordinate shared mutable state with a `Mutex`. Containers, strings,
  and streams stay VM-serialized.
- **The collector runs lock-free at the rendezvous** — the
  stop-the-world rendezvous pins the fact that every member is parked,
  so mark and sweep touch the stores without taking any domain lock,
  and the sweep repartitions heap shards back to the per-carrier free
  lists.
- **Native calls follow the ABI lock protocol** — declared-blocking
  natives park the calling context and release its locks for the wait;
  non-blocking natives run without locks (under ABI version 5 they must
  not wait); host-registered callbacks always take the blocking
  protocol; output-redirection callbacks serialize on a console mutex
  instead of a global lock.

### Fixed

- **Parked channel receives stay rooted across collections** — a
  context parked on a channel receive or join whose result cell lives
  in registry memory could have its accumulator reclaimed in a narrow
  window; live contexts' result cells are now conservatively rooted at
  the scan, and frame parking completes inside the scheduler's
  critical section.

## [0.11.1] - 2026-10-24

### Changed

- **The tensor creation surface follows one naming discipline** —
  `zeros`/`ones` are gone (redundant: the language's sized creation
  `T[n]` is already zero-initialized, and `full(n, 1)` covers ones),
  and `full`/`arange` are same-name overloads like every other family —
  the element kind comes from the typed arguments (`full(n, value)`,
  `arange(start, stop, step)`). The public surface drops from 25 names
  to 11. Internally, typed wrappers dispatch to per-kind natives; a
  native call carries raw value cells without kind metadata, so one
  native cannot see the scalar kind a call used. `arange(0, 10, -3)`
  yields `int[]` (exact match beats widening); long elements take long
  arguments.

### Added

- **`tensor` package — numeric array kernels** — a new standard-library
  package (`nlang_tensor.dll`) with creation kernels (`full`/`arange`
  over `int`/`long`/`float`/`double`; zero-filled arrays come from the
  language's sized creation `T[n]`), elementwise
  binary kernels (`add`/`sub`/`mul`/`div` as same-name overloads), and
  reductions (`sum`/`max`/`min`/`mean`/`dot`; `mean` always returns
  `double`, integer `dot` accumulates in 64 bits). Kernels run as
  native code over pinned payload views: stage-1 measurements show
  elementwise add at ~49x and dot at ~117x the hand-written loop.
  Error semantics follow the language families — null arrays raise
  `NullPointerException`, negative lengths `IndexOutOfBounds`,
  integer division by zero `DivByZeroException`.

- **NativeHost ABI v6: array access for native modules** — native
  libraries receive pinned payload views through `getArrayView`
  (`NativeArrayView`: rank/dims/strides/elemKind + the raw payload
  pointer, valid for the duration of the call) and mint zero-initialized
  arrays through `newArray`. The exception selector gained the
  `NullPointer`/`OutOfBounds`/`DivideByZero` families so kernels raise
  the same catchable classes the language runtime does.

### Fixed

- **Same-name same-arity type overloads link unambiguously across units**
  — the consumer build now records the producer function-table index for
  same-build cross-unit callees by shadow-registering every translation
  unit's tables (inlined library sources and sibling user units in a
  project alike); the linker single-selects the chosen overload instead
  of reporting `is ambiguous: 4 matching records`. The tensor
  elementwise shape now works in plain project code too.

- **Integer `MIN / -1` and `MIN % -1` wrap instead of trapping** — x86
  `idiv` raised STATUS_INTEGER_OVERFLOW and killed the process for
  `INT32_MIN / -1` and `INT64_MIN / -1` (and the matching modulo); the
  language rows and `tensor.div` now route a -1 divisor through the
  unsigned carrier, yielding the two's-complement wrap (Java's shape).
  `MIN % -1` is 0.

- **Array payloads are 8-byte aligned** — the rank-1 array record
  header grows to 4 cells so the long/double element family sits at a
  naturally aligned payload base (the payload sat at a 4-mod-8 offset:
  undefined behavior and an unaligned-access penalty native kernels
  paid); the first brick of the stage-2 unified n-dimensional array
  layout.

- **Array creation is uniformly bounded** — a negative length or one
  past 100 million elements raises the catchable
  `IndexOutOfBoundsException` at the creation site, from `T[n]` and
  native minting alike; without the cap a wide element kind at 1.1G
  elements overflowed int32 inside the allocator and died in an
  uncatchable vector blow-up.

- **GC arms at the array allocation choke point** — a pure native-mint
  loop (e.g. `tensor.arangeI` in a tight loop) never raised the
  collector's pending flag and grew unbounded (11.1 GB peak in the
  review probe; ~12 MB after).

- **Array return types register eagerly with their signatures** — a
  native returning `T[]` previously registered its array type lazily
  at call sites, so a call whose result went unused left the type
  unregistered and minting failed by invariant.

- **Overload trial scoring no longer leaks hard errors** — rejecting a
  non-matching overload candidate used to emit an "array value only
  converts" error even when another overload matched; the diagnostic now
  comes from the final verdict's per-argument notes, which name both the
  actual and the expected type.

## [0.10.15] - 2026-10-24

### Changed

- **The global interpreter lock now covers store operations** — heap,
  string, and container mutations still serialize on the lock, but
  frame-local computation segments run lock-free and overlap across
  carriers: pure-compute virtual threads now scale with the carrier
  count instead of executing one at a time. Single-carrier behavior is
  unchanged byte for byte; object-dense code still serializes (finer
  locks are future work).
- **Per-carrier evaluation stacks** — each carrier owns its evaluation
  stack (the executor no longer keeps one shared stack); contexts still
  move their frames into the scheduler on park and back on resume.
- **Garbage collection stops the world across carriers** — the
  stop-the-world rendezvous now parks every concurrently executing
  carrier at its next safepoint (the last arriver collects), and each
  carrier's evaluation stack is registered as a root while its window
  is open.
- **Debugger stops no longer hold the lock** — a stop now arms a
  reference-counted freeze gate that blocks new dispatches (in-flight
  segments finish and then halt), and debugger queries take the lock
  per query, so shared state stays serialized while no bytecode runs.
  While stopped, a context still held by a carrier reports no frames
  until it parks or finishes.

## [0.10.14] - 2026-10-24

### Added

- **Imported structs carry their fields across the boundary** — an
  imported `struct`'s `public` fields are now readable and writable in
  the importing module, and the anchored brace form `lib.Vec v =
  {x: 1, y: 2};` fills fields by name. Construction and field defaults
  already worked across the boundary; field access was the gap.
  `private` fields stay unreachable.

- **Enums are full module members** — an imported `enum`'s type, values,
  member methods, and `toString` are all reachable through the package
  name (`lib.Color`, `lib.Color.Red`, `lib.Color.Blue.rank()`,
  `lib.Color.Red.toString()`). A member method dispatches through either
  a variable receiver or a member constant, with the same static
  dispatch as inside the defining module; a `private` member method is
  not reachable across the boundary.

- **Cross-module overloads resolve by parameter type** — an imported
  free function, interface static method, or enum method that declares
  two same-name overloads with the same parameter count but different
  parameter types no longer reports a link-time ambiguity. The call
  site's type-based selection travels to the linker, which binds each
  call to the selected overload's own record in the producing unit.

- **A stale importing artifact is reported, not mis-linked** — when a
  producer is recompiled and an imported function's table position
  shifts while the importing module's `.ncu` is left stale, the linker
  reports `imported function '...' does not match its record in the
  owning unit` instead of silently binding the call to the wrong record.
  The remedy is to recompile the importing module.

### Changed

- **Module image format 2.9** — enum records now serialize their
  member-method indices and access bytes, the fourth instance of a type
  record carrying its own member-function indices (alongside class
  method indices, struct constructor indices, and interface static
  method indices). The `.ncu` format minor version rises 2.8 → 2.9;
  every `.ncu` must be recompiled with this version of the toolchain.

## [0.10.13] - 2026-10-23

### Fixed

- **The manual and README pair audited against real behavior** — every
  factual claim across the full manual (190 pages) and both READMEs was
  checked against the actual compiler, VM, debugger and IDE. The audit
  corrected stale or wrong statements, among them: undocumented
  compile-time restrictions now stated (bool comparison operands, named
  arguments in constructor calls, `out` parameter targets), diagnostics
  quoted under wrong names, a fabricated bytecode-opcode reference table
  replaced with the real instruction set, stale format-version records
  (module images record format 2.8), missing CLI flags
  (`nvm --carriers`), and stdlib pages completed with missing functions,
  limits and error behaviors.

- **Every manual code example now compiles and runs** — the docs
  pipeline builds and executes each code example in the manual for
  real, including error examples whose expected diagnostics are checked
  verbatim and examples whose exit codes come from the actual run;
  examples that had drifted behind language evolution were repaired.

- **Debugging documentation reflects the multi-context debugger** — the
  nide context tree (one row per debug context: id, scheduler state
  with a carrier suffix, location; clicking a row switches the
  inspection and stepping focus) is now documented in both READMEs and
  the debugging pages; the ndb `t <id>` command is described with its
  current semantics (focus switch plus step-target selection,
  per-context frame numbers), replacing the outdated single-focus
  description.

## [0.10.10] - 2026-10-23

### Added

- **Expression dictionary keys** — every entry of a `Dict<K,V>`
  initializer carries a key expression, checked against the declared
  key type K by the same conversion rule as values: variables
  (`{k: 7}`), calls (`{makeKey(1) + makeKey(2): 5}`), member accesses
  (`{c.name: 8}`), compound expressions (`{a + "y": 3}`), and
  non-string key types (`Dict<int, string> d = {1: "one", n: "ten"};`).
  Keys evaluate before their values and entries left-to-right; a
  duplicate key overwrites the earlier entry, the same `set()`
  semantics as at runtime. The previous "string literal keys only"
  restriction is removed.

### Fixed

- **Bracket-form keyed entries report named diagnostics** —
  `int[] arr = [1: 2];` and `List<int> l = [1: 2];` now report a
  positional-entries diagnostic naming the target kind instead of a
  bare syntax error.

## [0.10.9] - 2026-10-23

### Fixed

- **Entry key form must match the initializer target** — entry forms
  that were silently accepted are now compile errors: a keyed entry in
  a `List<T>` initializer (`List<int> l = {x: 1};` stored `1` and
  dropped the key), a keyless entry in a `Dict<K,V>` initializer
  (`Dict<string, int> d = {1, 2};` silently stored nothing), a
  string-literal key in a struct initializer (`S s = {"a": 1};` filled
  fields positionally), and an identifier key in a `Dict` initializer
  (`{a: 1}` was silently taken as the string `"a"` — dict keys must be
  string literals).

## [0.10.12] - 2026-10-22

### Changed

- **Stop-the-world GC rendezvous at safepoints** — garbage collection
  now runs a stop-the-world handshake at safepoints (function entry,
  loop back-edges, spawn): every executing window reaches a safepoint
  and the last one collects. With the global interpreter lock in
  place this is observationally identical to before — single-carrier
  output stays byte-for-byte.
- **GC thresholds back off after every sweep** — the heap and
  string-store thresholds rise to the larger of the store's high-water
  size and twice the live population: small-live churn workloads no
  longer collect at every safepoint once past the first threshold
  crossing, and growing workloads keep their collection cadence
  geometric (linear total cost). The heap side had no backoff at all
  before; the string side backed off to twice the live count, which
  could stick below the store size.

### Fixed

- A carrier parked in a blocking native call while its run was torn
  down (for example a detached context outliving the join grace)
  could corrupt the next run's GC roots and scheduler state; it now
  exits silently through a run-generation check.
- Concurrent blocking-native calls no longer risk truncating each
  other's GC roots (root entries are now removed by owner identity).

## [0.10.11] - 2026-10-22

### Added

- **Eight concurrency examples** — `examples/conc_*.n` cover spawn
  and join, `Future`, channel pipelines, `Mutex`, `Semaphore`,
  `WaitGroup`, close-as-broadcast, and a carrier-count demo; all
  eight run in the example test gate.

### Changed

- **Concurrency chapter from the user's side** — each page now leads
  with when-to-use guidance, and the chapter opens with a
  task-to-tool chooser table.
- **`nvm --carriers` documented** — the nvm page covers the flag's
  range, its default, and the deterministic single-carrier tier.

## [0.10.8] - 2026-10-22

### Added

- **Anchored generic instantiation literals** — `List<int>{60}`,
  `Dict<string, int>{"a": 1}`, and the nested `List<List<int>>{{1, 2}}`
  parse in any expression position (method receivers, call arguments,
  subscripts). The anchored head is limited to the built-in generic
  names (`List`, `Dict`, `Channel`, `Future`).
- **Bare brace values in keyed entries** —
  `Dict<string, List<int>> d = {"a": {1, 2}};` and struct field entries
  `{items: {1, 2}}`; array-typed fields keep the bracket form.
- **Brace-form `foreach` sources** — `foreach (int x in {1, 2, 3})`
  iterates a `List<int>` inferred from the loop variable's type.
- **Target-less bracket literals infer the element type** —
  `[1, 2].length()`, `[1, 2][1]`. Empty literals and mixed-type entries
  still require a typed target.

### Fixed

- **Nested `Channel`/`Future` generics** — types headed by `Channel` or
  `Future` with nested generic arguments (e.g. `Channel<Channel<int>>`)
  now parse; the lexer's generic-name check follows the compiler's
  built-in generic name predicate instead of a hardcoded two-name list.

## [0.10.7] - 2026-10-22

### Added

- **Declarator continuation forms** — after a comma, every declarator
  may use the full first-declarator form: sized `int a, b[3];`, sized
  with entries `int a[3], b[2] = [4, 5];`, direct-init
  `Vec a(2), b(3);`, zero-argument construction `Vec a(2), b();`, and
  brace initializer `List<int> a, b = {1};`.
- **Per-declarator typing** — each declarator's type is the head type
  plus its own brackets: in `int a[3], b;` the sibling `b` is a plain
  int (it previously inherited the array type from the sized
  declarator).
- **Interface field diagnostics** — an interface member written as a
  field with missing parts (`public int X = 1;`, `public int X;`,
  `static const int X;`) now reports the declaration contract
  ("must be static const", "must be a constant expression") instead of
  a bare syntax error.

### Changed

- **Protocol methods are public** — methods matching the Object
  protocol signatures (`equals`, `getHashCode`, `toString`) are
  callable externally regardless of the access modifier; the rule is
  now documented (behavior unchanged).
- **Brace form at sized declarations** — `int a[3] = {1, 2, 3};`
  parses and reports the array-initializer form diagnostic pointing at
  `[...]` instead of a syntax error.

## [0.10.6] - 2026-10-22

### Added

- **Merged language-feature line** — the dev language-feature series
  (0.9.10–0.9.15) joins the concurrency line in one binary: interface
  static methods and static constants, type-name-qualified static
  calls, compound shift assignment (`<<=` / `>>=`), constructor
  declarations without a return type, struct constructors, field
  initializers, constructor overload resolution, cross-module
  constructors and instance members, inferred and empty array
  literals, named-argument initializers, static-method function
  references, and top-level zero-argument construction.

### Changed

- **NCU format v2.8** — the merged module format carries both
  lines' record extensions (the v2.7 class/struct records plus the
  eval-area handle bitmap); `.ncu` files written by either line must
  be recompiled.
- **Class field visibility enforced** — reading a private-by-default
  class field through an instance is now rejected at compile time
  (the merged access-control rule); fields accessed from outside the
  class must be declared `public`.

## [0.10.5] - 2026-10-22

### Added

- **Multi-context debug page in nide** — the 调试 (Debug) page now leads with
  a context tree (context / state / location) listing every concurrent
  context next to main, refreshed at each stop. Clicking a row selects
  that context as both the inspection target and the step target
  (mainstream-IDE semantics): the call stack and locals switch to it
  (parked contexts included), and the subsequent F10/F11/Shift+F11
  step that context — a parked selection lets the others advance and
  stops at its next statement once woken. Every new stop redirects the
  selection back to the stopped context.
- **Selection-armed stepping in ndb** — `t <id>` now sets the step
  target too: the subsequent `s`/`n`/`f` act on the selected context;
  without a selection, stepping keeps targeting the stopped context
  (the previous behavior).
- **Read-only module table at run time** — the native registry is
  pre-warmed at run initialization, so every native the merged module
  declares is resolved before frames execute and the module table is
  read-only while frames run. A declared native whose library is
  unavailable keeps its exact lazy diagnostic at the first call.
- **GIL wait-time instrumentation** — two white-box counters join the
  scheduler's observability set: cumulative GIL wait time and the
  number of contended acquires (another waiter already queued when the
  acquire began). Both carrier guards and the timer thread's lock are
  instrumented; counters reset per run. Groundwork for the upcoming
  GIL-removal batches.

## [0.9.15] - 2026-10-22

### Added

- **Top-level zero-argument construction** — `Foo f();` now runs the
  zero-argument constructor at top level, the same reading the form has
  always had inside a function body; `Foo f() { ... }` stays a
  zero-parameter definition, and the bodyless declaration keeps its
  `func Foo f();` spelling.

## [0.9.14] - 2026-10-22

### Added

- **Static method function references** — a static method now binds as
  a function value through the type name: `func<int, int> h =
  Util.twice; h(21);`. Inherited statics, interface statics, native
  statics, and the bare form inside the owning class all work;
  references through an object receiver stay rejected.

## [0.10.4] - 2026-10-21

### Added

- **Multi-context debugging** — debug hooks (statement callbacks,
  breakpoints, throw triggers) now fire for every context, not main
  alone: a hit in any context is an all-stop pause (the debugger holds
  the GIL, every virtual thread freezes, and timer expirations that
  fall due during the pause are migrated only after the resume).
  `ndb` gained `threads` (list all contexts with state and location)
  and `t <id>` (switch the debug focus that stepping targets);
  `bt`/`frame`/`info locals` inspect the focused context, parked
  frames included. The `--machine` protocol carries a `contextId` tail
  field on stopped/frame events and new `contexts`/`context` commands
  (protocol version 2).
- **Wake affinity** — dequeuing now prefers locality: a carrier scans
  a constant window at the head of the run queue and takes the
  earliest context it last ran itself (a never-dispatched context
  matches any carrier); if the window holds no match, the head
  dispatches. Every dequeue consumes exactly one entry, so there is no
  starvation; under a single carrier every entry matches and the queue
  stays strictly FIFO.

### Changed

- **Multi-carrier scheduling order is unspecified**: the single-carrier
  mode (the library default) is the deterministic tier — the same
  program produces the same interleaving on every run; with multiple
  carriers the interleaving depends on wake affinity and is not
  guaranteed. Program correctness rests only on the `join`, channel,
  and mutex happens-before edges.

## [0.10.3] - 2026-10-21

### Added

- **`Future<T>`: typed spawn with a return value** — a zero-argument
  delegate with a return value (`func<T>`) now spawns through
  `thread.spawn` into a `Future<T>` handle instead of a `Thread`.
  `get()` is an honest blocking take: the caller parks, and the
  returned value arrives as the declared type `T`; if the spawned
  context failed, `get()` rethrows the original exception object into
  the caller (the `join` shape, `message`/`backtrace` preserved).
  `isDone()` is a non-parking probe. Several contexts may `get()` the
  same `Future`; all wake with the same value, and an already-finished
  target returns immediately and repeatedly. Functions stay un-colored:
  there is no `await` keyword — `f.get()` written inline reads as
  sequential code.
- **Bounded channels** — `Channel(n)` constructs a channel with a
  bounded buffer: `n >= 1` sets the capacity, `0` matches the unbounded
  default (`{}`), and a negative value is a runtime error naming the
  accepted range. On a full bounded channel, `send` parks in a
  first-in-first-out queue; a `recv` frees a slot and wakes the head
  sender, so earlier sends enter the buffer first.
- **Standard-library `concurrent` package** — `WaitGroup` and
  `Semaphore` implemented in NLang itself on top of the kernel
  primitives (`import concurrent;`), keeping the VM kernel small:
  `WaitGroup` is a Go-shaped counting barrier (`add`/`done`/`wait`),
  and `Semaphore(n)` is a counting semaphore (`acquire`/`release`,
  waiting by yielding while the count is zero).
- **The `thread` package is now an ordinary standard-library package** —
  its five declarations (`spawn`, `join`, `yield`, `id`, `sleep`) live
  in `stdlib/thread.n` and reach the compiler, completion, hover, and
  go-to-definition through the same symbol index as `io` and `math`;
  the implementations stay inside the virtual machine (intrinsic
  channel — no `nlang_thread.dll`). `spawn`'s typed form (`func<T>`
  delegate → `Future<T>`) is bound by a dedicated compiler arm on top
  of the declared `func<void>` base form.

### Changed

- **Channel close semantics now drawn by `ChannelClosedException`** —
  this replaces the K1 behavior where a closed channel's empty `recv`
  returned `null` and a post-close `send` was a fatal virtual-machine
  error. After `close`, buffered values are still delivered by `recv`;
  once drained, a further `recv` — and any `send` after closing —
  raises the catchable `ChannelClosedException` (a subclass of
  `Exception`). Parked waiters see the same boundary: `close` drains
  the buffer into them first, then wakes the remaining receivers and
  every parked sender with that exception. "Closed" now works as a
  broadcast signal that receivers finish with `try`/`catch`.
- **Breaking: `thread` now needs an explicit `import thread;`** — like
  every other standard-library package. The reserved-name gate is gone:
  a user package named `thread` collides with the standard library
  under the ordinary duplicate-package rule (the diagnostic names both
  sources), the same shape as a user `io.n`.

## [0.9.13] - 2026-10-21

### Added

- **Inferred array literals** — `foreach (int x in [1, 2, 3])` and
  `return [1, 2, 3];` from an `int[]` function now infer their element
  type from the loop variable and the function's return type.
- **Empty array literal** — `int[] a = [];` parses as a zero-length
  array and works in `foreach` sources and function arguments.
- **Named-argument initializers** — `count(items = {1, 2, 3})` infers
  the initializer's target from the named parameter's type.
- **Nested brace entries** — `List<List<int>> m = {{1, 2}, {3}};`:
  bare braces nest in value position inside a brace literal.
- **Clearer foreach brace-source diagnostic** — `foreach (int x in
  {1, 2})` reports the array-initializer form diagnostic instead of a
  syntax error.

## [0.9.12] - 2026-10-21

### Added

- **Cross-module instance members** — an imported `.ncu` class is a
  full citizen: its public instance fields are readable and writable,
  its public instance methods callable (inherited members, default
  parameters, overloads, and virtual dispatch included), consumers may
  extend it with `class D : lib.B`, override its virtual methods, and
  `implements` imported interfaces. The override and `implements`
  contracts are enforced across the module boundary exactly as within
  a unit: a signature mismatch, a missing interface member, or a
  static colliding with an inherited virtual method is a compile error.
- **Member access defaults and visibility modernized** — `struct`
  members and enum methods are `public` by default; a `struct` member
  may only carry the `public` modifier (anything else reports
  `The struct member "%s" must be public.`). The `protected` subclass
  rule now works: a subclass body reaches its base class's protected
  members, by bare name or through the base type name. Constructors
  gained an access gate — a non-public constructor cannot be called
  from outside its class, in-unit or across modules.
- **Interface instance signatures cross module boundaries** — an
  imported interface's instance method signatures (parameter types,
  `out` flags, return types, default values) ride the module record,
  so calls through an imported interface-typed variable work,
  including omitted default arguments.

### Changed

- **NCU format v2.7** — a class record now serializes only its own
  declared fields (the full instance layout is derived along the
  superclass chain at load time, as JVM class files and .NET metadata
  do it) and carries per-method access and virtual flags plus
  per-constructor access; `publicStaticMethodIndices` is dropped. A
  struct record carries constructor access. Existing `.ncu` images
  must be recompiled.

### Fixed

- **Qualified static calls on imported types** — `lib.Type.f()` always
  worked; the limitation note claiming otherwise was wrong, and the
  misleading "a module path exists" hint (which fired on prefixes) now
  matches the full dotted name exactly.
- **Field access checks no longer leak** — a private or protected
  field rejected by the access check used to slip through on the
  member-access path; reading `c.secret` from outside the class now
  reports `Cannot resolve the field: secret.` like any other
  inaccessible name.

## [0.10.1] - 2026-10-20

### Added

- **Multiple carrier threads under a global interpreter lock** — exactly
  one virtual thread interprets bytecode at a time (a global interpreter
  lock, GIL), and a pool of carriers absorbs waits: a blocking native
  call releases the GIL, and other carriers keep running other virtual
  threads meanwhile. `VmExecutor::SetCarrierThreadCount(n)` opts in; the
  library default stays one carrier, so embedding hosts that do not ask
  for more keep single-threaded callbacks. `nvm` runs
  `min(4, hardware concurrency)` carriers by default and accepts
  `--carriers=N` (1..64; any other value is rejected with a diagnostic),
  and `ndb` pins one carrier so stepping and breakpoints stay
  deterministic. A dedicated timer thread services `thread.sleep`
  deadlines, so a sleeper still wakes when every carrier is busy; once
  all carriers park, wake precision is bounded by the operating
  system's timer granularity (about 15.6 ms on Windows). An error raised
  on any carrier reaches the host identically, with its original
  backtrace.
- **Declarative blocking-native protocol (native ABI v5)** — a native
  that may block registers through the new blocking channel. The VM
  stages its arguments, releases the GIL for the duration of the call,
  reacquires it, and copies the result back. The staged argument cells
  and the return slot stay rooted across the lock gap, so a collection
  on another carrier cannot reclaim them, and VM callbacks made from
  inside a blocking native reacquire the GIL per callback. Native
  modules must be rebuilt against ABI v5; the loader refuses older
  versions with a diagnostic and there is no compatibility shim.
- **Precise GC root bitmap for frame slots (NCU format 2.4)** — every
  function record now serializes a two-bit class per frame-band slot:
  scalar (never tested), string handle, heap index, or unknown (both
  domains value-tested — the previous conservative test, kept as the
  fallback). The collector routes each slot by its class; evaluation-area
  classes are claimed by the code sites that use the slot and merge by
  widening only. Artifacts built by an older compiler are refused with
  "is outdated; recompile with current ncc".
- **Documentation** — the Concurrency pages (Chinese and English in
  lockstep) gain a GIL and multiple-carriers section, the known
  limitations, embedding API, and garbage-collection design pages
  describe the revised execution and rooting rules, and the carrier-count
  switches are documented for both tools.

## [0.10.0] - 2026-10-20

### Added

- **Virtual threads with deterministic single-carrier scheduling** — the
  interpreter is now a frame-stack machine: NLang calls are explicit
  call frames driven by one iterative loop, no C++ recursion, so a
  running context can park anywhere and its whole call stack freezes
  intact (locals, `try`/`catch`/`finally` handler state, and the
  instruction position survive verbatim; bare `throw;` works across a
  park). A first-in-first-out scheduler rotates contexts on a single
  carrier, with a back-edge quota that preempts only when another
  context is runnable — single-context programs are unchanged — and
  `sleep` parks wake in deadline order. When main parks and nothing
  remains runnable, the VM reports a deadlock error instead of hanging;
  when main returns, parked contexts are dropped silently.
- **The `thread` namespace (no import needed; `thread` is a reserved
  package name)** — `thread.spawn(f)` takes a zero-argument
  `func<void>` delegate and returns a `Thread` object; `thread.join(t)`
  suspends until the target finishes and rethrows the target's original
  exception object if it failed (multiple joiners are all woken);
  `thread.yield`, `thread.id` (main is 0), and `thread.sleep(ms)`
  (`sleep(0)` yields; a negative duration is a runtime error).
- **`Mutex` and `Channel<T>` builtins** — a non-reentrant mutex with
  first-in-first-out waiters, `tryLock`, and a named runtime error on
  unlocking a lock you do not hold; an unbounded message channel where
  `send` never parks, an empty `recv` parks until a send or close, and
  an idempotent `close` drains buffered values first — a drained,
  closed channel delivers `null` to reference-typed elements (primitive
  elements surface a runtime error instead, having no null
  representation), with values boxed exactly like `List<T>`.
- **Concurrency documentation** — a new Concurrency page in the
  language specification and a Frame Machine and Scheduler page in the
  VM architecture section (Chinese and English in lockstep), and the
  garbage collector design page now documents the parked-context root
  set.

### Fixed

- **Evaluation staging values can no longer be swept mid-call** — in
  `f(g(), h())`, g's object lived only in the caller's evaluation
  scratch area when h's frame push reached the safepoint; the precise
  locals scan could not see it, and a collection there swept it. Every
  frame now also gets a conservative band scan over the slots past the
  parameter area (a two-domain value test; the collector never moves
  objects, so a false hit can only over-mark). The same band covers
  parked contexts' frozen frames.
- **nvm and ndb no longer drop trailing output** — stdout is flushed
  before process exit.

## [0.9.11] - 2026-10-20

### Added

- **Constructor declarations without a return type** — a class constructor
  is written `public C(int a) { ... }` with no return type; the legacy
  typed form (`int C()`) and an explicit `void` are rejected, and a
  `return <expr>;` inside a constructor is a compile error. A same-name
  static method with a return type stays legal.
- **Struct constructors** — a `struct` may declare constructors with the
  same syntax as a class (optional access modifier, default parameters,
  overloads, implicit `this` bare-field access). They run only on an
  explicit construction (`S(2, 3)`, direct-init `S s(2, 3);`, `new S(...)`);
  a bare declaration `S s;`, an init list `S{...}`, array elements, nested
  struct fields, and a deep copy do not run a constructor.
- **Field initializers** — a class or struct field may carry a compile-time
  constant default (`int x = 5;`, `string tag = "pt";`, unary negation
  allowed; no field or `this` reference). A class field default is injected
  into every constructor before its body runs (a synthesized public
  zero-arg constructor appears when the class declares none), and `super()`
  must be the constructor's first statement when a field default is present.
  A struct field default is applied at every heap allocation, independent
  of any constructor, and materializes through the `.ncu` import record.
- **Constructor overload resolution** — a class or struct may declare
  several constructors; a construction call selects one by the same
  type-distance rule as method overloading, and a genuine tie reports
  `ambiguous constructor call to <type> "<name>": multiple constructors
  match the argument list`.
- **Cross-module constructors** — an imported `.ncu` module's class and
  struct constructors are callable through the qualified call form
  (`lib.Calc c = lib.Calc(21);`); the constructor index and a struct's
  field defaults ride the NCU v2.6 records. The imported class is usable
  via construction plus its imported functions; instance field access across
  the module boundary remains out of scope.
- **Dedicated diagnostic for script-mode statements plus an explicit
  `main()`** — top-level statements combined with a handwritten `main()` in
  the same file report `top-level statements cannot be combined with an
  explicit main() function; move the statements into main() or remove main()`
  as a single error, without the cascade the generic redefinition message
  used to produce.

### Changed

- **Array initializers use the bracket form** — `int[] a = {1, 2, 3};` is
  rejected with `array initializers use '[...]'; the brace form '{...}' is
  reserved for collection, struct, and class initializers`; the brace form
  is reserved for collection, struct, and class initializers.

### Fixed

- **Struct field defaults materialize from an imported `.ncu`** — a struct
  whose fields carry defaults now applies them through the v2.6 struct
  record across a module boundary, and a consumer constructing the struct
  no longer compiles a ghost constructor.

## [0.9.10] - 2026-10-19

### Added

- **Interface static methods** — an interface may declare `public static`
  methods with bodies, called through the interface name
  (`I.twice(21)`) or by bare name inside the interface. Statics stay
  outside the `implements` contract and live in their own namespace: a
  static and an instance method may share a name with different
  parameter lists, while an exact same-signature collision is a compile
  error. They cross module boundaries like the rest of the static
  surface.
- **Type-name-qualified static calls for classes** — `Util.twice(21)`
  works for class statics, including statics inherited from a parent
  class, with bare calls inside the class. The two call shapes are kept
  apart: calling a static through an object and calling an instance
  method through the type name are both compile errors.
- **Interface static constants** — `static const Type Name = expr;` on
  an interface folds at compile time and is read through the interface
  name; the value serializes into imported modules like a default
  parameter value.
- **Compound shift assignment `<<=` / `>>=`** — the left value's
  declared type is the carrier (no promotion, implicit store-back, the
  `+=` family rules) and the count follows the binary shift's admission
  rules with the same runtime range check.

### Fixed

- **Calling an instance method through a type name no longer crashes
  silently** — the shape is now a compile error (`must be called
  through a receiver object`), matching the static-via-object rejection.

## [0.9.9] - 2026-10-18

### Added

- **Shift operators `<<` and `>>`** — bitwise left and right shift for
  every integer type. The left operand decides the result type (the
  Java/C# rule): operands narrower than `int` promote unarily, so
  `byte << 2` is an `int`; the count must convert to that type
  implicitly, as in Java and C#. enum members ride their int32 carrier.
  `>>` is arithmetic on signed rows (`-8 >> 1 == -4`) and logical on
  unsigned rows; `<<` wraps in two's complement. A count outside
  `[0, bit width)` throws a named runtime error (the division-by-zero
  family) instead of C undefined behavior. Shifts also serialize into
  cross-module default parameters, and the depth-0 `>>` of
  nested-generic closes remains the shift token.

## [0.9.8] - 2026-10-18

### Fixed

- **Nested calls inside a function or method default no longer corrupt
  the call's arguments** — a default expression evaluates at the call
  site, and a call nested inside it (e.g.
  `int m(int x, int y = g(1, 2, 3, 4, 5, 6, 7, 8, 9))`) stages its own
  argument slots in the caller's frame; the frame was sized without
  them, so the staging silently overwrote the enclosing call's
  arguments. Method calls died with `struct field store out of
  bounds`; free-function calls returned wrong results with no
  diagnostic. The constructor side of the same frame sizing was fixed
  in 0.9.6; this fixes the remaining function and method cases.

## [0.9.7] - 2026-10-18

### Changed

- **Interface members now default to `public`** — a method declared as
  `int m();` inside an `interface` is public without any modifier, matching
  the contract reading of mainstream languages: an interface member is a
  signature with no private calling context to hide it from. Writing
  `public` explicitly remains valid (and redundant). Class, struct, and
  enum members keep the `private` default.
- **An explicit `private`/`protected` on an interface member is a
  compile-time error** — `The interface member "m" must be public.` —
  declared at the interface. Previously such a member was silently
  treated as private and only failed at call sites, with the misleading
  `The function "m" does not exist or is not accessible.` message.
- **`const`/`static`/`native`/`virtual` on an interface member are
  compile-time errors too** — completing the declaration invariant "an
  interface member is a public abstract signature". A `static` member
  used to compile in the interface and then poison the implementing
  class with dispatch-slot diagnostics it could not satisfy; `const`,
  `native`, and `virtual` were silently accepted with no meaning.

### Fixed

- **Same-class overloads of a name that owns a virtual method are
  rejected at the declaration site** (new compile-time diagnostic):
  within one class, a method name that has a `virtual` member owns one
  dispatch slot — virtual dispatch resolves by name at runtime, so a
  mixed-signature family compiled silently and ran the wrong body with
  bit-wrong argument reads (`{int f(string), virtual int f(int)}` routed
  `f(5)` into `f(string)`). The compiler now reports every own member
  whose signature differs from the family's first declaration; rename
  the overloads or make the whole family non-virtual. Fully non-virtual
  families overload exactly as before, and cross-class override
  contracts are unchanged.

## [0.9.6] - 2026-10-18

### Changed

- **Constructor and `super()` calls apply default parameter values** —
  the last call form that ignored them. `Vec(5)` against
  `Vec(int x, int y = 3)` leaves `y` at its default 3; `super(5)` in a
  derived constructor fills the parent constructor's omitted trailing
  formals the same way. Defaults evaluate at the call site under the
  same rules as function and method calls: earlier formals are in
  scope, and a default requiring the same defaults again is a
  compile-time error.
- **Constructor arity diagnostics became a range where defaults
  exist**: a constructor without defaults keeps the exact-count
  message (`constructor of "Vec" expects 2 argument(s), got 0`); one
  with defaults reports the accepted span (`constructor of "Vec"`
  `expects between 1 and 2 argument(s), got 0`). `super(...)`
  diagnostics follow the same split.
- **Constructor defaults cannot reference `this`** (new compile-time
  diagnostic): an explicit `this.a` or an implicit bare field name in
  a constructor's default expression is rejected at the declaration.
  Defaults evaluate at the call site — a construction call stages them
  before the object exists, and `super()` binds the object under
  construction whose fields are not initialized yet — so the reference
  could only ever read the wrong object or crash. Method and
  free-function defaults are unaffected.

### Fixed

- **Struct arguments to constructors are deep-copied**: the
  construction lowering now routes through the shared binding emitter,
  so a struct formal receives its own copy of the argument — mutating
  the parameter inside the constructor no longer shows through at the
  call site. Previously a struct argument was shared with the caller.

## [0.9.5] - 2026-10-17

### Changed

- **The `.ncu` import path now matches the source-inline path** — three
  cross-module limitations are gone. Imported functions accept named
  arguments: stubs carry the real formal names, so named, positional,
  and mixed argument lists work across module borders. Function values
  cross module boundaries: bind `func<int,int> g = lib.seven;`, pass a
  function reference to an imported function's func-typed parameter —
  `func` signatures serialize in the type descriptor, `func<void, T>`
  included. Complex default parameters survive the wire through a
  serialized expression subset — references to earlier formals, calls
  to the producing module's own free functions, unary negation, and
  `+` `-` `*` `/` `%` arithmetic over those, plus string constants —
  still evaluated at each call site. Expressions outside the subset
  (casts, member access, calls nested as arguments) keep their
  consumer-side rejection.
- **`.ncu` format version 2.3** (2.2 puts `func` signatures into the
  type descriptors, 2.3 puts default-value expressions into the image):
  the loader refuses images below the current version, so modules
  compiled by an older ncc must be recompiled.
- **The import-gate policy lives in one place**: the visibility rule
  for cross-module references (stub-synthesized references bypass the
  consumer gate, source references require the module in the gate) is
  now `ModuleRegistry::ImportGateAllows` instead of being re-encoded
  at each call site.

### Fixed

- **Moved `UniquePtrCollection` items leaked at destruction**: the move
  constructor took over the items but not their deleter, so every item
  moved into a destination container (`UniquePtrList`, `AutoPtrVector`)
  leaked. The move operations now transfer the deleter along with the
  items.

## [0.9.4] - 2026-10-17

### Changed

- **Override-signature mismatches are now compile errors**: a subclass
  method sharing a name with an ancestor virtual method or an interface
  contract must match its signature exactly (param types and count,
  return type, out-params). Virtual and interface dispatch select methods
  by name only, so a mismatched same-name method used to receive the call
  and read arguments bit-wrong with no diagnostic. Overloading a name that
  is bound to a virtual or interface contract is likewise rejected.
  The `Object` protocol signatures (`equals`/`getHashCode`/`toString`)
  are enforced the same way.
- **Interface implementation is now checked by signature**: missing
  implementations are reported at the class declaration; a mismatching
  same-name method — the class's own or an inherited dispatch winner —
  is reported at that method's declaration (the interface error
  message now includes the required signature), and each diagnostic is
  emitted once (a duplicated `implements` list was fixed).

## [0.9.3] - 2026-10-16

### Fixed

- **Leak and Debug assert on repeated in-process compiles**: builtin type
  syntax nodes inherited a "do not delete with the tree" flag from the
  runtime type information side, so every compile leaked the whole builtin
  node family; a second compile in the same process (embedding hosts, the
  IDE language service) hit a Debug assertion, while Release builds leaked
  silently. The per-build syntax tree now owns and frees these nodes.

## [0.9.2] - 2026-10-16

### Added

- **Embedding source entries**: `Interpreter::runSource`/`runFile` compile
  and execute ad-hoc scripts in-process (no `main()` boilerplate; temp
  artifacts are cleaned up automatically), plus the one-shot convenience
  functions `runScript`/`runScriptFile`.

### Changed

- **`Interpreter::load` resolves native modules through the
  `addImportDir` search list**: the standard library can live in any
  import directory, no longer required next to the host executable.

## [0.9.1] - 2026-10-15

### Added

- **nlang — the script runner**: run `.n` files or inline statements
  directly, python-style (`nlang script.n`, `nlang -c "..."`) —
  top-level statements are wrapped in a synthesized `main()`, the exit
  code is the top-level `return`, and no artifact is left on disk.

### Changed

- **Top-level forward declarations now use the `func` prefix**:
  `func int f();` declares without defining (for native or external
  implementations); the bare form is rejected. No existing corpus needs
  migration.

## [0.8.5] - 2026-10-11

### Added

- **Optional debug info stripping**: `ncc --no-debug-info` compiles
  without per-statement debug anchors — smaller artifacts at the cost
  of line numbers in backtraces (`(file:?)`) and unavailable
  breakpoints/stepping (`ndb` warns when it loads such a module).
- **`InvalidCastException`**: a failed `as` downcast now raises the
  built-in `InvalidCastException` — catchable from NLang with a
  readable `message` (previously a bare VM error no handler could
  catch); also constructible with `new InvalidCastException("...")`.
- **nide run-error navigation**: the terminal Ctrl+clicks a
  `(file:line)` reference to open the site (Ctrl+hover underlines);
  a new "运行错误/Run Errors" tab lists the finished run's error and
  backtrace rows, double-click to jump.

### Changed

- Runtime backtraces and `Exception.backtrace` now carry each frame's
  real compiled source path instead of a fabricated `<module>.n`
  (multi-file projects previously showed one wrong file for every
  frame).
- An uncaught user `throw` reports the exception's own message at top
  level (empty messages fall back to the exception class name)
  instead of the fixed text `user throw`.

## [0.8.4] - 2026-10-10

### Added

- Compound assignment on bare-subscript left-values: `arr[i] += v`, `li[i] += v`, `d[k] += v` (and `-=`/`*=`/`/=`/`%=`), member-base (`h.a[i] += v`) and nested (`m[i][j] += v`) forms, with single-evaluation of base and index.
- Compound assignment in the `for` update clause: `for (...; i += 1)`.
- Manual: the Object & Boxing page gains a class-hierarchy overview
  (the built-in classes sit under `Object` too) and a `toString`
  cross-reference; the built-in generics page gains an Object-elements
  (heterogeneous containers) subsection.

### Fixed
- **Chained method calls on built-in method results no longer crash the
  compiler**: using an intrinsically dispatched result as the receiver of
  another method call (`a.length().toString()`, `s.toString().length()`,
  protocol `equals`/`getHashCode`/`toString` results, stream reader
  results) crashed `ncc` in Release builds.

## [0.8.3] - 2026-10-10

### Changed
- **Array length is now a method**: `arr.length` (property form) is a
  compile error; write `arr.length()`, consistent with `string.length()`
  and the built-in containers. Calling it with arguments is rejected
  with a dedicated message.
- **`func` is now a keyword**: the function type is written
  `func<Return, Params...>`. The old capitalized `Func<...>` spelling
  is a compile error (`Func` is freed as a plain identifier); `func`
  cannot be used as an identifier. `List`/`Dict` keep their PascalCase
  class names.

## [0.8.2] - 2026-10-10

### Added
- **C++ host embedding API** (`nlang::Interpreter`): load and run compiled
  `.ncu`/`.npkg` artifacts in-process, register host functions callable
  from scripts, exchange typed values through read/write proxies with
  garbage-collector root guarantees, catch script exceptions as C++
  exceptions, and redirect script output. New manual chapter "Embedding
  NLang"; see `examples/embed_host` for a minimal host.

## [0.9.0]

### Added

- **Constructor calls without `new`**: `Point(2, 3)` constructs in any
  expression position; the module-qualified `shapes.Point(2, 3)`
  constructs imported classes.
- **Anchored brace initializer**: `Point{x: 2, y: 3}` initializes a
  named class or struct right at the spelling site.
- **Sized array creation expressions**: `int[3]` / `Foo[n]` create
  arrays in expression position.
- **Direct-initialization declarations**: `Point p(2, 3);`.
- **Fixed-length array declarations**: `int a[3];` (zero-filled),
  `string s[n];` (runtime size), and partial initialization
  `int b[100] = [7, 8];` (the remainder stays zero-filled).
- **Bare collection literals with target-type inference**:
  `int[] a = {1, 2};`, `l = [1, 2];`, `Dict<string, int> d = {"a": 1};`
  — the element shape (`[...]` vs `{...}`) together with the typed
  target picks the container; the empty container spells `{}`.

### Removed (Breaking)

- **The `new` keyword**: `new` is now an ordinary identifier. Every
  creation form above replaces it; the old spellings are plain syntax
  errors.
- **Variables may no longer reuse visible type names**: a local,
  parameter, catch parameter, loop variable, or class/struct field
  named like a visible type (`Vec Vec = ...;`) is now a compile error
  (`"Vec" names a type; it cannot be used as a variable name.`).
  Such declarations previously misresolved — misleading field errors
  or a VM crash on shadowed member access — so they are rejected at
  the declaration site instead. Built-in class names (`Object`,
  `Exception`, ...) and the generic names `List`/`Dict` are covered;
  namespaces stay exempt (`io`, `math`, `fs` remain ordinary variable
  names).

### Fixed

- **Chaining a member off a failed module-qualified call no longer
  crashes the compiler**: `shapes.Nope().tag` crashed `ncc` (access
  violation) instead of reporting the unresolved member.
- **Accessing a member of a void function's result no longer crashes
  the compiler**: `GetV().tag` crashed `ncc`; it now reports that the
  function returns void.
- **Scalar targets reject collection initializers**: `int x = [1];`
  (and the brace form) previously compiled silently and left the slot
  unwritten; both now report a clean type error.
- **Init-list diagnostics use matched brackets**: the array-form value
  in a type-mismatch diagnostic prints as `init_list[2 entries]` (the
  closing bracket was previously misprinted as `}`).

## [0.8.1] - 2026-10-08

### Changed
- nide: the terminal adopts a light theme to match the rest of nide's light
  windows — white background with black default text, a soft light-blue
  selection highlight, and a light 16-colour ANSI palette (VSCode Light
  Modern) so externally-coloured programs stay legible on the white
  background.

## [0.8.0] - 2026-10-08

### Added
- Packages: a `.n` file's package is its path relative to the matched
  search root (`vendor/graphics.n` under `-I <root>` is
  `vendor.graphics`), and dotted imports address library sources
  directly. One build may contain only one package of each dotted name
  (a duplicate is a compile error naming both source paths); the old
  reserved-name table (`io`/`math`/`fs`) is gone — a project directory
  named `io` is an ordinary directory. The manual gains a Packages
  page in both language trees.
- Compiler: `readStruct`/`readObject` type-name literals resolve at
  compile time against the visible packages and are rewritten to the
  declaration's qualified table key; ambiguous literals are a compile
  error asking for the qualified spelling.
- Artifacts: code generation is per translation unit. A single-source
  build emits the entry unit's `.ncu` image and nothing else; a project
  build (ncc and nide alike) packs a `.npkg` program archive — one
  member per unit plus the entry record, FNV-1a checksums. Library code
  is no longer baked into consumer artifacts: a program carries only
  its own units.
- Execution: every CLI runner resolves the import closure at load
  time. `nvm`, `ncc` and `ndb` discover the referenced units along the
  search path (a `.ncu` file or a `.npkg` member), verify version and
  checksum, and link the closure in memory before execution. The
  standard library ships as `stdlib.npkg` on the search path like any
  other library package.
- Native: free `native` functions are keyed `<package>.<name>` at run
  time, and a missing key lazily loads `nlang_<package>.dll` from the
  same search path (the standard library's io/math/fs are exactly such
  DLLs). A native declaration in a multi-segment package is a
  compile-time diagnostic — a dotted package cannot name a host DLL.
- VM: `.ncu` format v2.0 — struct/class/function table keys and stream
  type-name literals are package-qualified (ownerless built-ins keep
  bare keys), per-category import-slot tables record the referenced
  external symbols, and the entry point is stored by qualified name.
  The loader refuses every v1.x image outright; recompile.
- io: `io.write` — prints to stdout without a trailing newline (the
  prompt half of interactive programs), and `io.eprint` — prints to
  stderr. `io.print` is unchanged.
- VM: `IHostIo::ReadInputLine` — the host I/O seam now carries program
  input, not just output: an installed host can supply whole lines to
  `io.readLine` (blocking is allowed); a host that does not override
  it still answers NoChannel, which makes the input reads raise a
  catchable IOException (unchanged since 0.7.5). With no host installed (nvm,
  ncc, the CLI front ends) the console behavior is unchanged.
- ndb `--machine` mode: a `stdin<TAB><payload>` data command delivers
  one program input line over the protocol channel. It is recognized
  on the raw wire (payload spaces survive), accepted at every read
  site — queued as type-ahead before `run`, queued without breaking a
  frozen stop, consumed live while the program is parked in
  `io.readLine` — and never answers; the program's next read is the
  response. EOF on the channel still ends the session.
- nide: the Run Output page is replaced by an embedded system terminal
  (the vendored libvterm emulator behind a pseudo terminal (PTY) —
  ConPTY on Windows). Run and debug share it: while a run is live,
  typing interacts with the program directly (Ctrl+C sends the
  interrupt when no text is selected, Ctrl+V pastes, drag selects,
  the wheel scrolls back through history); while a debug session is
  live, the terminal switches to local line editing — Enter delivers
  the whole line over the machine channel to the program's next
  `io.readLine`, with an in-session history of 50. Chinese input and
  output are first-class UTF-8. Debug sessions no longer reject
  interactive-input programs.
- Tools: `--verbose` (short form `-v`) on ncc, nvm and ndb prints the
  resolved import search path before proceeding normally — one directory
  per line in search order, each annotated with the layer it came from
  (`(-I)`, `(project import paths)`, `(local directory)`, `(NLANG_PATH)`,
  `(system)`). It is the observability counterpart of the not-found
  diagnostic (rerun a failing invocation with `--verbose` to see every
  directory that will be searched); in `ndb --machine` mode the listing
  goes to stderr because stdout is the protocol channel.
- Examples: `examples/libdemo` — a flat search-path library demo. The
  library unit compiles first (`ncc build mylib.n`); the consumer
  imports it and the loader links both units at load time.
- User manual: new "Libraries and Integration" chapter (developing
  libraries, integrating NLang) and two getting-started introductions
  (extending NLang, embedding NLang in other programs).
- User manual: every abbreviation is expanded on its first occurrence
  per page (PRNG, ABI and friends); typography normalized to compact
  spacing (no space at CJK/Latin boundaries), navigation labels
  included.
- Docs: added `docs/user-manual-style-guide.md` as the single source
  for manual editing policies and the abbreviation glossary, enforced
  by two new automated guards in the docs test suite.
- io input symmetry: `hasInput()`, `readToken()` and `readChar()` natives
  plus `readInt`/`readLong`/`readFloat`/`readDouble`/`readBool` wrappers
  in the standard library. End-of-input follows C/C++/Java: line reads
  return the `""` sentinel, token/value reads raise `IOException`, and
  `hasInput()` tells a final empty line from end of input. Token reads
  mix with `readLine()` using the C++ `cin>>`/`getline` remainder
  semantics.
- nvm: the console code page is UTF-8 throughout — Chinese output no
  longer turns to mojibake when running directly in a terminal;
  handles redirected to a file or a pipe are unaffected.
- nide editor: go-to-definition accepts Ctrl+click and F6 alongside
  F12 — a pointing-hand cursor marks the jump targets while Ctrl is
  held — and multi-segment packages (`vendor.graphics.hue`) now
  resolve instead of only two-segment names. The symbol index also
  covers each open project's own directory and every open file's
  directory, so project-local packages are jump and completion targets
  too, and it rebuilds when a solution or project opens or closes (a
  project opened after startup previously missed its import paths in
  completion and go-to-definition until its properties dialog was
  touched).
- nide editor: the font size (6–48 pt) is a setting — set it under
  Tools → Options, or zoom with Ctrl+wheel inside an editor (one
  point per notch). Every code editor shares the one size, and it
  persists across sessions.
- nvm: an interactive console prints the runtime's `> ` prompt when
  the program is about to block on an input read — the REPL convention
  (Python, sqlite3). It is gated to consoles: both stdin and stdout
  must be consoles, so a direct run, `ncc` running a program and the
  nide run page get it, while any pipe or redirection keeps both
  streams byte-exact for scripted input.
- nide: the debug terminal's line mode heads the pending input line
  with the same `> ` prompt, and the committed line is echoed to the
  history with the prompt included.
- nide editor: an `import` statement's package name is itself a jump
  target — Go to Definition (F12, F6 or Ctrl+click) opens the file
  that declares the package. Multi-segment packages resolve through
  nested library directories: the index walk descends into
  subdirectories (dot directories are pruned), and the path-to-package
  rule now mirrors the compiler's, so the index offers only symbols a
  build can resolve.
- nide editor: while Ctrl is held, a jumpable name renders as a blue
  underlined hyperlink; the decoration clears when the pointer leaves
  the editor or the key is released.
- nide editor: the editor's context menu, and a new Edit menu, carry
  Go to Definition (F12); both entries are enabled only while the
  cursor sits on a jump target and follow the cursor as it moves.
- nide: the bottom panel tab is renamed from "Input & Output" to
  "Terminal", matching what the embedded terminal is.
- nide: the terminal gains the full Windows Terminal copy/paste family
  — a right-click menu (Copy / Paste / Select All, Select All covers
  the visible screen) plus Ctrl+Shift+C, Ctrl+Shift+V, Ctrl+Insert
  and Shift+Insert alongside the existing Ctrl+C / Ctrl+V.
- nide: Ctrl+wheel in the terminal zooms its font, persisted as its
  own setting (`ide/terminalFontPt`, 6–48) and separate from the
  editor font size; Tools > Options grows a "Terminal font size"
  field.

### Changed
- Manual: the Standard Library chapter is now a two-level section with
  one page per topic (math, io, fs, string methods, streams, libraries
  and search paths, exception mapping); the chapter page keeps the
  package model and the argument-type rules.
- Language: the `namespace` keyword is removed — the wrapper syntax,
  the cross-unit container merge and the reserved-name table went with
  it; every package identity is the path. User-visible diagnostics now
  say package (`Package 'io' is not imported. ...`), the IDE completes
  and indexes by package, and the project-properties dialog lost its
  never-read namespace field along with the `.nproj` attribute.
- Debugger/tooling spelling: function keys are qualified everywhere —
  breakpoints take `b main.main`, backtraces print `at main.main`,
  `ndisasm -func` filters by the qualified key, and function values
  render the qualified key. Type names inside value renders — an
  object's default `toString()` (`Point@1a2b`) and the debugger's value
  display (`Point{x=2, y=5}`) — use the leaf of the qualified key, the
  name as source wrote it. Cross-program object streams store the
  qualified class key (programs must agree on the package layout).
- Diagnostics: load-time failures surface as
  `Runtime error: nloader failed: ...`, reporting the missing module
  and every searched directory in one shot; link failures report in
  one shot under `Runtime error: nlink failed: ...` (unresolved or
  ambiguous imports in the closure).
- Manual: both language trees rewritten for the artifact model — the
  ncc/nvm/ndb/ndisasm references, the running guide and FAQ, module
  serialization and the library-mechanism design note; README, examples
  and the issue template follow the new artifact names.
- nide: the bottom panel tab "Run Output" is renamed "Input & Output" —
  it carries program input as well as output.

### Fixed
- nide editor: the package completion popup now dismisses like a menu
  — a click elsewhere in the editor or focus moving to another panel
  closes it. It used to float on top of the window until Escape or a
  keystroke.
- Compiler: assigning to a method call result (`obj.f() = v`,
  `obj.f() += v`) is now a compile error (`cannot assign to the result
  of a method call`). Both statements used to parse and compile
  cleanly and then silently emit no code — the call was not even
  evaluated. Field stores keep working; the receiver expression of a
  member left value is still evaluated exactly once.
- nide terminal: a wide glyph (CJK) at a non-zero column was clipped to
  its left grid cell — the draw rect now spans the glyph's columns, and
  the caret block and the repaint damage follow the same span; line
  mode's pending line got the same treatment.
- nide terminal: reading a line back dropped its interior blank cells.
  conhost steps over a gap with a cursor-forward escape instead of
  writing a space, so "Name: > " read back as "Name:>", and copying
  such a line lost the spaces; a blank cell now reads back as one
  space per column it spans.
- nide editor: the package completion popup is a child of the editor
  viewport now, so a candidate can be picked with the mouse — as a
  tool-tip top-level window it swallowed the press, and the list could
  only be dismissed. Typing an identifier narrows the list to the
  names starting with what was typed instead of closing the popup.


## [0.7.6] - 2026-10-02

### Fixed
- nide debugger: clicking a row of the call-stack tree no longer
  appends a duplicate frame to the list (the machine protocol's
  `frame <n>` selection command echoed a `frame` event on every
  variables-pane refresh; frame events now belong exclusively to `bt`
  responses).
- ndb `locals` now shows the receiver of a method frame as `this`
  (expanded one level); before, a method frame's locals query came
  back empty, which left nide's variables pane blank for those frames.
- nide: the run-output and compile-output pages now decode program
  and compiler output as UTF-8 (matching the debug page); they were
  decoded with the local code page, which mojibaked every non-ASCII
  output on a non-UTF-8 system locale.
- Debugger locals now honor declaration scope: a local joins the
  variables display only once the paused statement has reached its
  declaration line — on the declaration line itself it shows the
  default zero value (the gdb/IDE convention), and locals declared on
  later lines stay hidden. Before, the whole flat frame was dumped,
  so a local declared below the paused line showed up as a zero value
  (a string read as `""`). Applies to ndb `info locals`, the machine
  protocol, and nide's variables pane alike.
- The four command-line tools (ncc/nvm/ndisasm/ndb) now run with
  UTF-8 as the process active code page (declared in an embedded
  manifest, Windows 10 1903+): non-ASCII command-line arguments and
  paths work end to end. Before, a path character outside the system
  code page (an emoji directory name on a GBK-locale system, say) was
  destroyed during argv ingestion and the tool failed hard, and even
  representable paths echoed as mojibake for UTF-8 readers (nide's
  output pages).
- `.n` source files and `.nproj` project files are now validated as
  strict UTF-8 before tokenizing: invalid bytes are rejected with a
  named error carrying the first invalid byte's line, and a UTF-16
  save gets a dedicated hint. Before, a legacy-encoded source passed
  silently (the wrong bytes ended up inside string constants), a
  legacy-encoded `.nproj` passed silently or failed with mojibake
  diagnostics (an `outputDir` in the wrong encoding even created a
  mojibake-named directory), and a leading UTF-8 BOM corrupted the
  first token — a BOM-prefixed `int main()...` even "compiled
  successfully" to a module with no main function. The UTF-8 BOM is
  now accepted and skipped, so the editors' "UTF-8 with BOM" save
  form works, and line endings normalize to LF (CRLF pairs, and lone
  CRs, alike).
- nide: quitting (or closing the solution) no longer claims unsaved
  changes when the user only opened a project. Opening a project with
  no solution open auto-creates a solution wrapper, and the wrapper's
  own bookkeeping used to count as "the solution or its projects have
  unsaved changes" — a phantom save prompt at exit with zero user
  modifications. The wrapper is now ephemeral scaffolding: it never
  prompts on its own, saving it (Save Solution) promotes it to a
  first-class solution whose changes prompt as before, and at close
  or Save All only genuinely dirty projects are persisted, each to
  its own `.nproj` — no `.nsln` name is demanded for scaffolding the
  user never created. A project authored through the New Project
  dialog still counts as unsaved from its creation (nothing reaches
  the disk until it is saved), so closing keeps prompting for it.

### Added
- Manual: the char representation chain is documented end to end in
  both trees (source files must be strict UTF-8, a leading UTF-8 BOM
  accepted and skipped; a compiled char is
  its plain 32-bit code point in a 4-byte slot — neither UTF-8 nor
  UTF-16; UTF-8 appears on the string side and on the console, which
  receives verbatim UTF-8 bytes — the tools switch the attached
  console to UTF-8, so the default console renders it).

### Changed
- The four command-line tools switch the attached console to the
  UTF-8 code page at startup (companion to the manifest above):
  non-ASCII program output
  renders in a default console without `chcp 65001`, and non-ASCII
  `fs`/`io` paths and file names round-trip inside running programs.
  Redirected output stays verbatim bytes.
- `.nmod` format floor raised to v1.14 (a layout change): each local
  descriptor in a function's locals block gains a two-byte declaration
  PC, which the debug views use for the scope visibility above.
  Modules from older toolchains are rejected and must be recompiled.

## [0.7.5] - 2026-09-30

### Added
- The scalar primitive family is complete: twelve types — `byte`
  `ubyte` `short` `ushort` `int` `uint` `long` `ulong` `float` `double`
  `bool` `char` — over a single registry (RTK 10..19). Integer literals
  tier by value range across the family (`5000000000` is a long),
  constants must fit their declared target (`byte b = 1000` is a compile
  error, `byte b = 5` is not), and mixed integer arithmetic promotes to
  the minimal type that implicitly holds both operands (`int` + `uint`
  is a long; `int` + `ulong` has no implicit common type and is a
  compile error).
- `char`: a Unicode scalar value with `'\uXXXX'` literals (BMP only;
  adjacent surrogate escapes combine into one code point inside string
  literals, and char literals reject the surrogate range). The string
  bridge: byte access `s[i]` returning `ubyte`, code-point iteration
  `foreach (char c in s)`, and the `charAt`/`charCount`/`toChar` method
  family.
- Strict bool: comparisons and library predicates return `bool`; the
  five condition positions (`if`/`while`/`do-while`/`for`/`assert`) and
  the operands of `&&`/`||`/`!` accept bool only (`if (count)` must
  become `if (count != 0)`). `equals` deliberately stays int 0/1 as a
  user-overridable protocol, so its result needs `!= 0` in conditions.
- Lossy implicit conversions now warn (`implicit conversion from 'Long'
  to 'Float' loses precision`), with constants that are exactly
  representable exempt; `ncc --no-warn` suppresses warnings, and an
  explicit `as` never warns.
- Streams: 64-bit primitives `writeLong`/`readLong` and
  `writeDouble`/`readDouble` on `ByteStream` and `FileStream`, with
  scalar arguments checked per the conversion matrix (narrower integers
  and `float` widen implicitly; `ulong` needs `as long`).
- `io.print` accepts every scalar primitive (in addition to string and
  arrays); to-string rendering for all scalars goes through one
  generalized `OP_Prim_to_str <kind>`, with doubles printed in
  shortest round-trip form.
- nide: two-level compiler options — warning suppression globally under
  Tools → Options, with a per-project override in the project
  properties.
- ndb: locals render in type-aware form (char as `'中' (U+4E2D)`, bool
  as `true`/`false`, narrow and 64-bit integers decimally); ndisasm and
  the shared disassembler name scalar wire kinds
  (`i8/u8/i16/u16/i32/u32/i64/u64/f32/f64/bool/char`).

### Changed
- Breaking: `long`, `ulong` and `double` are reserved words (they were
  valid identifiers before).
- Unsuffixed decimal literals are `double` (`1.5f` stays `float`), and
  exponent literals are double; integer targets never accept float
  constants (`int x = 2e5` is a compile error).
- Numeric literals no longer carry a leading sign: `-5` is unary minus
  applied to the literal `5` (constant-fit still covers negated
  literals).
- Narrowing assignments (`float`→`int`, `double`→`float`, wider→narrower
  integers) are compile errors unless written with `as`; `as` performs
  exactly the conversions the implicit matrix does not admit.
- The math floating-point family runs at double precision (`floor`/
  `ceil`/`round` return `long`; integer and `float` arguments widen
  implicitly).
- Overload resolution ranks scalar conversion distance by type category
  and rank: a narrow integer argument now prefers an `int` formal over a
  `float` or `string` formal.
- The 0.7.3 string-subscript compile-time rejection is rescinded: `s[i]`
  is byte access returning `ubyte`; out of range throws at runtime.
- `.nmod` format v1.13: the scalar kind code space expands in local and
  field kind bytes, type descriptors, and boxing tags; numeric
  instructions emit as kind-immediate generic families dispatched
  through function-pointer tables. The loader rejects minor < 13 —
  older modules must be recompiled.

### Fixed
- Negative enum member values (`enum E { A = -1 }`) are an explicit
  compile rejection; they hung the compiler outright before.

## [0.7.4] - 2026-09-27

### Added
- Source-size regression guard (`tools/source_size_guard`): hand-written
  source files stay <= 500 lines and function definitions <= 50 lines,
  with any exception registered alongside its reason; enforced as the
  ctest case `source_size_guard`. CONTRIBUTING documents the guidelines.
- Manual: "Common Error Messages" reference page in both language
  trees, mapping the frequent ncc diagnostics to their causes.
- Manual: concept sections for loops and conditionals
  (`for`/`while`/`do..while`/`if`), arrays and virtual-method
  overriding, plus an `assert` example in the statements page.
- Manual: high-frequency nide FAQ entries (typical scenarios,
  help-window items) and a known-limitations cross-reference; the
  module-serialization page now documents the v1.12 format.
- Manual: the nide running guide now covers the recent-file list, the
  toolbar icon size and the project-properties dialog; the language
  overview page was renamed to match the project name
  (what-is-nlang).
- Manual: the language-spec reference was decomposed into per-construct
  pages — each type, statement, expression, and function feature now has
  its own focused page, and the overview pages retain shared semantics and
  link out to the per-construct pages.

### Changed
- Internal: the oversized core sources were split into per-concern
  files with zero behavior change — verified by a byte-identical
  bytecode golden set across all 1042 fixtures plus line-level purity
  proofs for every move. The backend emitter went from a single
  6533-line `VmBackend.cpp` to 24 files under `src/vm/backend/`, the
  expression and statement resolvers from a 4521-line
  `ExprResolver.cpp` to 23 per-concern files, and the bytecode
  interpreter from a 3894-line `VmExecutor.cpp` to 14 files with the
  largest non-dispatch function now a 30-line orchestrator.
- Internal: the decomposition pass then covered the remaining
  oversized modules, all behavior-neutral under the same test suites:
  the 695-line `ModuleBuilder.cpp` into three per-concern TUs,
  syntax-node class declarations into per-category TUs, the oversized
  functions of the CLI tools (ncc/nvm/ndb/ndisasm) and the shared
  disassembler, and the IDE — the 1974-line `MainWindow.cpp` into six
  domain TUs and the project model into in-memory operations plus
  .nproj/.nsln persistence TUs.

### Fixed
- Compiled module output is byte-reproducible again: the class table's
  per-field access byte was serialized from an uninitialized member of
  the compiler's class-field node (the node declared a member shadowing
  the base-class access value, and no constructor ever wrote it), so
  the same compiler could emit different module bytes for the same
  source across runs — with values outside the legal access range. The
  backend now reads the actual access value, and a new regression test
  (`nmod_determinism`) asserts byte-identical output across repeated
  compiles.
- Manual: the Object virtual-method documentation now matches the
  implementation (`equals`/`getHashCode`), and a stray reference to a
  separate bool type was corrected.


## [0.7.3] - 2026-09-25

### Added
- Manual: "Command-line Tools" reference chapter (ncc/nvm/ndb/ndisasm)
  in both documentation trees, including the full ndb command table with
  long aliases and both ncc default-output rules. Each tool page opens
  by stating what the tool is for and when to reach for it.
- nide: the Help menu gained a "Command-line Tools" entry, symmetric
  with the Getting Started / Language Specification / VM Architecture
  chapter entries.
- Manual: nide Tools → Options documentation (language setting and
  global build output directory with its precedence rules).

### Changed
- Runtime strings are garbage-collected immutable objects: long-running
  programs (prompt-building loops and similar) no longer grow memory
  without bound, and `s = s + x` appends are O(1) instead of O(n) copies
  (transparent concatenation nodes, flattened on first read).
- Manual: newcomer-readability pass across both documentation trees —
  internal development annotations were removed, unexplained
  implementation identifiers were replaced with named concepts, and
  tool usage is now cross-linked from the language specification and
  README.
- Array-valued expressions now carry an interned array type token in
  their static type channel: array types are first-class resolved
  entities (one interned token per element type per compilation),
  declarations and value sites share the same token, and the
  array-valued property is derived from it instead of a side channel.
  Same-type array flow compares tokens by identity, and cross-element
  array conversions (`string[] b = ia`) keep their named diagnostic.
- An array value now converts only to its own array type — element
  identity, not representation equivalence: the covariant upcast
  `Base[] ba = da` and the `enum[]` ↔ `int[]` shared-representation
  interop (both directions) are compile errors ("an array value only
  converts to the same array type"). This closes the unchecked
  covariant store hole at construction — `ba[0] = new Base()`
  previously passed both the compiler and the runtime and silently
  stored a `Base` object into a `Derived[]` slot.
- String subscripting (`s[i]`, read or store position) is now a
  compile-time rejection ("string does not support subscript access");
  it previously compiled and aborted at runtime with "null array
  access".
- String coercion of array values is uniform across all string targets:
  string parameters (`f(arr)` where `f` takes a `string`) and
  `io.print(arr)` now yield `"[1, 2]"` like assignment, return and
  concatenation positions, and string element slots coerce the same way
  (`string[] sa; sa[0] = ia`, `List<string>` subscript stores and
  `.add`) — the 0.7.2 whole-value-positions-only boundary is dropped.
- `foreach` accepts array-valued sources directly: all seven formerly
  rejected shapes — container `get` results (`li.get(0)` on a
  `List<int[]>`), container subscripts, call results, member-invoke
  chains, `new int[3]` allocations, `Dict` sources and dict subscripts —
  no longer need a typed local first; the source is evaluated exactly
  once (it is bound to a hidden iteration local).
- Array comparisons and conditions no longer pass silently through the
  degraded element type: `==`/`!=` between arrays, or against `null`,
  are identity comparisons, while cross-type comparisons (`arr == 5`),
  relational operators (`arr < arr2`), numeric binary operands
  (`arr + 1`) and condition positions (`if (arr)`, `while (arr)`) are
  compile errors. Overload resolution no longer picks arbitrarily
  between array-parameter candidates on a `null` argument —
  equally-legal candidates are an "ambiguous call" error.
- Container method value arguments are type-checked through the cast
  table: `List<int>.add(arr)` is a compile error ("Incompatible type")
  instead of storing a raw handle, `List<string>.add(arr)` coerces to
  the string form, and `l[0] = 5` on a `List<int[]>` rejects the
  non-null int ("only the null literal converts from int to a class,
  interface or array type").
- `Dict.set`'s key argument is type-checked through the same cast
  table as its value argument, in both spellings — the method form
  `d.set(k, v)` and the subscript sugar `d[k] = v`: a string key in
  `Dict<int, int>` is a compile error ("Incompatible type") instead
  of being stored raw — which corrupted the key slot and crashed
  later lookups — while a coercible key (an int into
  `Dict<string, int>`) converts implicitly like every other string
  target. Read positions (`get`, `containsKey`, `remove`) stay
  unchecked, as before.
- `.ncu` format floor raised to v1.11 → v1.12: recursive type
  descriptors record the true formal, return and field types (nested
  arrays, `List`/`Dict` instantiations, struct/class indices; depth
  capped at 8). Imported function stubs are rebuilt with real
  signatures instead of return-kind placeholders, so cross-module
  call-site type checking matches same-module calls — `lib.mk()`
  returning `float[]` into an `int[]` local is rejected, a float
  argument widens exactly as in same-module calls, and `out` arguments
  round-trip. Older modules are rejected as outdated and must be
  recompiled.

### Performance
- Short strings (up to 40 bytes) created at runtime are interned and
  reused; equality between interned strings is a handle comparison.

### Fixed
- Storing into an array element now goes through the same implicit
  conversion checks as plain assignment, for every base shape —
  identifier, member (`c.arr[i] = v`), chained (`li[0][1] = v`) and
  call (`mk()[0] = v`): primitives box into `Object[]` elements,
  `int` → `string` elements coerce, struct values deep-copy into
  `struct[]` elements, and mismatched stores (a struct into an
  `Object[]` element, a string into an `int[]` element, an array
  handle into a non-string element) are compile errors instead of
  silently storing a handle the garbage collector cannot trace.
  Array-form init lists (`int[] a = [1, 2]`) run the same
  per-element checks: entries box or coerce like element stores,
  struct entries deep-copy, and an array-valued entry into a
  non-string element is a compile error. Container subscript stores
  (`li[i] = v`) run the same element-type checks as array element
  stores (`int` → `float` elements coerce, a class value into
  `List<int>` is a compile error) and reject stores whose array-ness
  disagrees with a non-string container element — an array value
  into `List<int>`, or a scalar into `List<int[]>`. String element
  slots are the exception on the array side: they coerce an array
  value to its string form (see the uniform string coercion under
  Changed) instead of rejecting it.
- An array value no longer leaks through scalar positions as its
  degraded element type: `int x = arr`, `Object o = arr`,
  `return arr` from an `int` function, and `ia as int` /
  `ia as Object` are compile errors ("the stored value is an
  array" / "the returned value is an array") instead of compiling
  and passing the raw handle through as an int. Passing an array to
  a non-array parameter — or a value whose array-ness or element
  type disagrees with an array parameter, including `out`
  arguments — is likewise rejected by the invoke compatibility
  check. The two legal targets — the same array type, and string
  coercion at every string position — are described under
  Changed above.
- Assigning a non-null `int` or enum value to a class- or
  interface-typed target is now a compile error ("only the null
  literal converts from int to a class, interface or array type");
  previously it compiled and stored a garbage handle. Variable
  initialization, assignment and element stores are all covered.
- `null as T` keeps its null identity through the cast: storing it
  into an `Object[]` element (`oa[0] = null as Object`) stores the
  raw null handle instead of a boxed 0, so later null comparisons and
  protocol calls behave as with a plain null literal. One corner
  changed from silent garbage
  to an error: an argument that must not be null
  (`io.print(null as int)`) is now rejected at compile time instead
  of printing `0`.
- Runtime diagnostics no longer mention internal phase names: the
  `WriteStruct`/`ReadStruct` "does not support array/Func fields"
  errors read the same without the development-phase suffix.
- `Object`-declared storage holding a boxed primitive now works end to
  end: `Object o = 5; o.toString()` returns `"5"` instead of garbage
  like `Object@1` (virtual dispatch no longer misreads the boxed type
  tag as a class index), and the garbage collector traces boxed
  records held in class/struct `Object` fields and `Object[]` elements
  (previously swept while still reachable, leaving dangling handles).
- Assigning a primitive into an `Object[]` element now boxes it, so a
  later `as int` read returns the value instead of crashing.
- `nvm --gc-stress=N` is accepted both before and after the module
  path (previously only after it).
- `List.indexOf`/`contains` now compare string elements by content;
  concatenated or interned equivalents of a stored element now match.
- `Exception.backtrace.get(i)` no longer raises
  "unbox on null/invalid reference"; frame entries read normally.
- Manual: FAQ ".ncu output location" answer now reflects the 0.7.0
  global build output directory; the shipped-tools table now lists all
  five tools.
- Manual: the stack-frame layout page was rewritten to match the actual
  frame layout, and the exit-code limitation now states precisely that
  only a POSIX shell's `$?` truncates to the low 8 bits.

## [0.7.0] - 2026-09-19

### Added

- nide `Tools → Options` dialog: UI language (system / Chinese /
  English, applied on restart) and a global build output directory
  (standalone `.ncu` files land there; projects fall back to it when
  the `.nproj` sets no output directory).
- The manual is now fully bilingual: the docs site builds two complete
  trees (`zh/` + `en/`) behind a language-detecting landing page with
  a cross-tree switch link, and the nide Help menu opens the tree
  matching the language setting.
- Root documentation is bilingual: `README.zh-CN.md` and
  `CHANGELOG.zh-CN.md` mirror the English originals (cross-linked at
  the top of each file) and ship in the release packages.
- nide: while the build output directory is unset, the Tools → Options
  field shows the default location (`%TEMP%\nlang-nide`) as a
  placeholder, and Browse starts there.

## [0.6.2] - 2026-09-15

### Added

- Generic type arguments may be array types (`List<int[]>`,
  `Dict<int[], int>`): instantiation keys carry per-argument
  array-ness, array-typed elements flow as raw GC-traced handles
  instead of boxed primitives, and `Func` signature matching and
  `Dict.keys()` preserve array-ness across the erasure boundary.
- `foreach` and `for` loop variables may be array-typed
  (`foreach (int[] row in grid)`); the loop-variable type must match
  the element type exactly — same field and same arrayness, no numeric
  widening (`foreach_var_mismatch_reject`, `foreach_var_widen_reject`).
- Array element opcodes (`OP_LoadElement`, `OP_StoreElement`,
  `OP_ArrayLength`) validate the base slot kind at run time and fail
  with a named diagnostic instead of reading a dangling handle.

### Changed

- `.ncu` format floor raised to v1.10 → v1.11: a semantic change in
  generic container element storage (raw traced handles, no primitive
  boxing); older modules are rejected as outdated and must be
  recompiled.

## [0.6.1] - 2026-09-12

### Changed

- Positioning rewrite across README, CONTRIBUTING and the docs site:
  NLang is described as a statically-typed scripting language for
  embedding and automation — with a small C++ host API, native bindings
  and in-process debug hooks — and a testbed for AI-friendly language
  features. All references to the private predecessor codebase were
  removed from the shipped sources and documentation.
- The getting-started `switch` example no longer returns from each case
  arm; the accumulated-result form makes the no-fall-through semantics
  visible.

### Added

- Public-text guard: a single pattern source scans every tracked file
  (ctest `nlang_docs_pytest`) and every release package
  (`verify_package.py`), failing the build or the release when
  predecessor references reappear in public prose.

## [0.6.0] - 2026-09-12

### Added

- Array-valued expressions carry a resolve-time type property; jagged
  array declarations (`T[][]`) and non-container `foreach` sources are
  rejected at compile time with named diagnostics.
- GC tracks array records held in array-typed element slots.

### Changed

- `.ncu` format floor raised to v1.10: array struct/class fields now
  store `RTK_Array` as their field kind (previously the element kind);
  older modules must be recompiled.
- Streaming a struct with an array field (`bs.writeStruct`) now throws
  a named error instead of silently writing the raw heap handle.

### Fixed

- Class fields typed `int[]` no longer break `toString()` dispatch.
- `.length` resolves on any array-valued receiver (`li.get(0).length`,
  `lib.mk(3).length`), not just identifier locals/fields.

## [0.5.0] - 2026-09-09

### Added

- nide: a debugging suite. F5 starts a session — the program builds,
  then runs to the first breakpoint or to completion — and pressing F5
  again continues; Shift+F5 stops the session at any time (a hard
  terminate that always works, including inside infinite loops or
  native code). F9 or a gutter click toggles a breakpoint (filled dot =
  bound in the live session, hollow = not bound); breakpoints persist
  across restarts and follow file renames. F10/F11/Shift+F11 step
  over/into/out. The new 调试 page in the output area shows the session
  status, a 抛异常时中断 (break-on-throw) switch, the call stack
  (clicking a frame selects it, jumps to the line and refreshes locals)
  and the selected frame's locals; the paused line is highlighted in
  the editor with a gutter arrow. Program output and error backtraces
  stream to the 运行输出 page. Build/Run are disabled while a session
  is live, and closing nide terminates the debugged process.
- VM: `IHostIo` — a host I/O seam for embedded front ends: output bytes
  arrive verbatim through a callback, and an installed host that
  declares no input makes `io.readLine` raise a catchable IOException
  instead of silently consuming the embedder's stream. With no host
  installed (the default) the console behavior is unchanged, so ncc,
  nvm and the CLI debugger are unaffected.
- ndb: `--machine` mode — a line protocol over stdin/stdout for IDE
  embedding (tab-joined events with escaped fields:
  hello/bp/stopped/frame/local/done/output/exited/error/err; breakpoint
  setup before `run`).

### Changed

- VM: while/for/do-while line breakpoints and stepping now hit on every
  iteration — the back edge lands on the anchor (condition entry for
  while/for, tail condition for do-while; gdb semantics). Previously
  the anchor fired only at loop entry, so an empty-body loop had no
  per-iteration checkpoint.
- ndb: breakpoint identity is now one id per source line — a line
  carrying several statement anchors (e.g. a loop header) merges them
  under a single breakpoint id, so setting, deleting and reporting
  breakpoints behave identically in the CLI and machine mode.
- nide: 运行 → 开始运行 moved from F5 to Ctrl+F5; F5 now starts (and
  continues) the debugger.

## [0.4.0] - 2026-09-07

### Added

- ndb: a CLI debugger for compiled modules. Breakpoints
  (`b <file.n:LINE | LINE | funcName>`), continue, step into/over/out,
  backtrace, frame selection, `info locals`, `p`, source listing `l`,
  disassembly `x`, `catch on|off` (break on throw). Initial stop at the
  first statement (like gdb `start`); stdin EOF behaves like `q`; ndb
  exits with the debugged program's exit code.
- VM: in-process debug hooks (`IDebugHooks` — statement and throw
  checkpoints) plus a read-only frozen-state view (`IVmDebugView`);
  front-end-agnostic interfaces a future DAP adapter or the IDE can
  reuse. Disassembly printing extracted into a shared `Disassembler`
  (ndisasm output byte-identical).
- `.ncu` v1.9: each function records its source file path (cross-file
  breakpoint addressing). The import merge now also copies
  `func.locals`, fixing a pre-existing GC root-set hole where imported
  frames had an empty root set (live objects could be swept).

### Changed

- `.ncu` format floor raised from 8 to 9: older modules are refused
  by the loader and must be recompiled.

## [0.3.0] - 2026-08-31

### Added

- nide: the About dialog now shows the project's GitHub address
  (https://github.com/dliting/nlang) as a blue underlined link; clicking
  it opens the default browser.

### Changed

- Language: `&&` and `||` now short-circuit (the skipped operand is never
  evaluated — no side effects, no throws), matching C/C++/Java/Python
  conventions; results stay `int` `0`/`1`. Operands of `&&`, `||` and `!`
  must now be `int` (float/string operands were previously read as raw
  bits with meaningless truthiness — now a compile error). Old bytecode
  modules containing the removed eager `OP_LogicalAnd`/`OP_LogicalOr`
  instructions must be recompiled.

## [0.2.0] - 2026-08-31

### Added

- nide: **File > Recent** submenu — recent solutions, projects and files,
  most-recently-used first, persisted across sessions. Entries with the same
  file name are disambiguated by parent directory and carry full-path
  tooltips; opening, creating, save-as and rename all feed the list.
- Version management: the repository-root `VERSION` file is now the single
  source of the version — `ncc`/`nvm`/`ndisasm --version`, the IDE About
  dialog, the documentation-site footer and package names all derive from
  it. This changelog is part of that workflow.

## [0.1.0] - 2026-08-30

First public release.

### Added

- Language: a statically-typed scripting language — classes and structs
  with inheritance and `super()`, functions, methods and delegates, type
  aliases, arrays, `List`/`Dict`, `foreach`, `switch`/`enum`, exception
  handling (`try`/`catch`/`finally`/`throw` with built-in exception
  classes), string interpolation, incremental assignment, `assert` and
  `const` locals.
- Toolchain: `ncc` (compile and run; single files and `.nproj` projects),
  `nvm` (bytecode runner), `ndisasm` (bytecode disassembler).
- nide: a Qt5 IDE — solution tree with standalone files, editor, build and
  run, embedded offline documentation viewer, Chinese/English UI.
- Standard library: `math`/`io`/`fs` namespaces and built-in string
  methods.
- Cross-file programming: explicit `import` (single, wildcard and
  precompiled `.ncu` module forms).
- Documentation: a fully offline-capable documentation site and runnable
  `examples/`.
- Windows packaging: portable zip and NSIS installer.


[0.7.0]: https://github.com/dliting/nlang/compare/v0.6.2...v0.7.0
[0.6.2]: https://github.com/dliting/nlang/compare/v0.6.1...v0.6.2
[0.6.1]: https://github.com/dliting/nlang/compare/v0.6.0...v0.6.1
[0.6.0]: https://github.com/dliting/nlang/compare/v0.5.0...v0.6.0
[0.5.0]: https://github.com/dliting/nlang/compare/v0.4.0...v0.5.0
[0.4.0]: https://github.com/dliting/nlang/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/dliting/nlang/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/dliting/nlang/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/dliting/nlang/releases/tag/v0.1.0