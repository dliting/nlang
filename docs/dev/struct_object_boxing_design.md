# Struct box representation and runtime arms (v0.13.15 design record)

> Implementation-time design record for the struct→Object boxing half of
> v0.13.15, commit batch 69b4d8e..a69c6ae. "Task N" numbers below are the
> internal numbering of that version's implementation plan; the rulings
> shipped with the code and this file is preserved as written. The
> container element-form question left open here (Rulings 2/7/8) is the
> designated v0.13.16 kind-model v2 work.

Grounding: spec §四 D-G (box = independent copy), D-H (out-cast identity +
copy-out, catchable InvalidCastException, null throws — no null form),
D-I (record layout [tag, structIdx, recordHandle], tag-aware GC), D-K
(generic-body entry becomes a boxed copy — I1 behavior change).

## Facts pinned by probes (pre-design)

- `Object o = p` today emits OP_Box with tag 0xFF: BoxTypeTagOfKind maps
  every non-scalar/non-string kind to RtkOfKind = 0xFF. BoxAccumulatorAs
  treats it as a narrow scalar: the 3-cell record becomes [0xFF, source
  record handle, 0] — an ALIASING passthrough (no copy, no structIdx),
  and MarkBoxedPayload skips it (tag ≠ RTK_String) — the wrapped record is
  untraced. The earlier cast-ladder corpora ran green only because
  nothing read the box.
- `o as Point` is a compile error today (`Invalid cast: ... not allowed`)
  — the plan's "RED = runtime error after the ladder work" was wrong: CastInfo
  still verdicts TCK_None for Object→struct, and no emission channel
  carries the target structIdx. PLAN GAP: the Files list named no
  compiler file, but D-H requires both.
- The target structIdx cannot ride OP_Unbox's single tag byte. OP_CheckArrayType
  (0.12.7) solved the same "identity check on an out-cast" need with a
  dedicated fixed-shape opcode; opcode additions bump NCU_FORMAT_MINOR
  (v2.14 precedent: OP_Eq_struct/OP_Ne_struct).
- TypeArgDesc.rowRef carries the struct table row for RTK_Struct
  arguments (TypeArgSpelling.h:91) — the descriptor channel can check
  identity. AsReferenceMatchesArg already does the equivalent
  membership test for OP_As_TypeParam (OpsDescriptor.cpp:396-399).
- GC acceptance arms already admit RTK_Boxed runtime records under
  Object/class-declared fields and Object[] elements
  (DeclaredFieldAcceptsRuntime, ArrayElemKindAccepts) — verify-only, no
  change. The trace arm is the gap: MarkBoxedPayload handles only
  RTK_String payloads and receives no worklist.
- RaiseNlangException(m_invalidCastExcClassIdx, ...) is the catchable
  family (RaiseAsTypeParamMismatch precedent).

## Rulings

1. **Out-cast encoding: new opcode OP_UnboxStruct (u16 structIdx),
   accumulator channel.** Alternatives rejected: (a) variable-length
   OP_Unbox (tag RTK_Struct + trailing u16) makes every decoder
   (executor dispatch, Disassembler, ndb frontends, linker walk)
   peek-branch on a tag byte, and an old nvm desyncs mid-stream on a new
   .ncu instead of refusing at load; (b) reusing OP_CheckCast — struct
   rows live in the struct table, not the class table. The new opcode
   mirrors OP_CheckCast's u16 row operand, OP_CopyStruct's StructSlotFor
   emission, PatchTypeOperands' struct remap row, and a one-word stride
   row. Wire: NCU_FORMAT_MINOR 27→28 (opcode-set growth; v2.14
   precedent) + version-history line + module corrupt-walk test row +
   stdlib.npkg repackage for affected trees (a v2.27 package is refused
   by the new nvm).
2. **STATIC in-cast needs no new opcode (AMENDED mid-implementation —
   see Ruling 7; AMENDED AGAIN after the family sweep — see Ruling 8).**
   The source record's own m_slotStructIdx stamp is
   the structIdx authority — the tag byte only needs to become
   RTK_Struct **on the Object-slot channel only** (the new
   ObjectSlotBoxTagOfKind helper beside BoxTypeTagOfKind), and the
   runtime arm resolves +
   deep-copies from the source record. This covers every static entry
   (concrete struct source: init/assign/argument/Object[]-element
   stores). The ORIGINAL form of this ruling ("D-K auto via
   BoundaryKindBoxes") was WRONG — OP_Box_TypeArg also serves the
   erased-container boundary, where struct T must stay a raw record
   (probe 3: the static container path emits no box op; the native
   set-stabilization and struct protocol equals intrinsics all assume
   raw records). Flipping BoundaryKindBoxes would mix two element forms
   in one erased List (reachable: `class Keeper<T> { List<T> items; }`
   plus concrete writers on the same list). The SECOND amendment
   (Ruling 8): putting the struct arm in the SHARED BoxTypeTagOfKind
   flips the boxing domain for the container/capture/refbind channels
   too (BoxingTagFor consults it) — the first family sweep caught 13
   struct-in-container corpora red (raw-record assumptions met box
   plans: `invalid unbox - expected struct, got unknown`,
   copy_struct on box records → vector OOB crashes). The fix separates
   the channels: BoxTypeTagOfKind keeps struct = 0xFF (the shared
   boxing domain stays raw-record), ObjectSlotBoxTagOfKind carries the
   struct arm and ONLY the Object-slot cast emitters use it.
3. **Plan-gap: compiler files join the change set.** CastInfo (Object→
   struct = TCK_Unbox, as-only), EmitPrimOps (BoxTypeTagOfKind struct
   arm), EmitExprCast (struct target → OP_UnboxStruct). The roundtrip
   corpus REDs as a compile error, not a runtime error — RED is RED.
4. **(SUPERSEDED by Ruling 7)** BoundaryKindBoxes does NOT flip: the
   container boundary keeps structs raw (uniform with the static path —
   the uniform-T-representation invariant). OpUnboxTypeArg needs no
   struct branch. The boundary pair's struct arm now lives in the NEW
   Object-entry opcode instead (Ruling 7). The stale-comment fix (F-I1)
   is folded into Ruling 7's comment rewrite.
5. **UnboxStructFromSlot(structIdx, pResult) is the shared unbox
   primitive** (the value-carrier task reuses it). Checks, in order:
   null/invalid → catchable InvalidCastException (D-H: struct unbox has
   no null form — message says so); slot kind ≠ RTK_Boxed → same family;
   rec[0] ≠ RTK_Struct (scalar/string box) → same family; rec[1] ≠
   structIdx (wrong struct identity) → same family; success →
   DeepCopyStruct(rec[2], structIdx) into pResult.
6. **MarkBoxedPayload gains the worklist parameter** — the struct arm
   pushes rec[2] (the copy), which then walks as RTK_Struct
   (MarkStructFields per layout — reference fields covered). String arm
   unchanged. The "other boxed tags carry raw bits" comment is the
   stale-comment fix site (F-I1 sibling).
7. **Generic-body Object entry: new opcode OP_Box_ObjectTypeArg (u8
   paramOrdinal), appended beside OP_UnboxStruct (same v2.28 bump).**
   Facts that forced this (probes 1-4, 2026-12-01): (a) the direct
   `T → Object` flow emits NOTHING today — CastInfo verdicts the
   placeholder→Object pair TCK_Same (the class-gate Object name check),
   so the raw frame value lands in the Object slot for EVERY binding
   kind; for scalar T that is raw bits masquerading as a handle (probe 2
   fails at runtime: "unbox target is not a boxed primitive"), for
   struct T it is the I1 aliasing passthrough the k1 corpus pins. (b)
   The argument entry is worse: `Show(t)` with a placeholder source is a
   COMPILE ERROR today (probe 4) — the ladder has no placeholder→Object
   rung. (c) The spec D-K's mechanism ("该op已有标量箱/引用直通分派，本版
   补struct箱臂" via OP_Box_TypeArg) collides with the container boundary
   (Ruling 2 amendment) — the two sites share one opcode but need
   opposite struct policies, and the runtime inputs are identical.
   RULING: CastInfo verdicts placeholder→Object as TCK_Box (the one
   boxing authority admits the flow; the ladder's ObjectTargetDistance
   TCK_Box rung then grants kDistToBox for the argument entry — the
   three-entry-point doctrine extends to generic bodies). The two box
   emitters (EmitCastBoxOp implicit, EmitAsBoxOp as-arm) gain a dynamic
   arm: placeholder source → OP_Box_ObjectTypeArg + frame ordinal
   (TypeParamOrdinalOfType; the EmitBoundaryBox duality precedent). The
   runtime body: struct binding → BoxStructAccumulator (the shared deep
   copy+box arm, D-K); scalar/string binding → BoxAccumulatorAs;
   class/array/func binding → handle passthrough. The out-direction
   (`o as T`) already has OP_As_TypeParam; AsBoxedToArg grows the struct
   arm (boxed record → deep copy out under arg.rowRef) — without it the
   tag-match path would hand the structIdx cell out as the value
   (corruption, newly reachable once boxed structs exist). The container
   element form redesign stays OUT of scope (0.13.16 kind-model v2 is
   the designated home — the spec's own note on this dispatch). Cost if
   wrong: every T→Object flow in generic bodies changes emission —
   class/array/func bindings keep runtime-identical passthrough
   behavior (verify via the existing generic-body corpora), scalar
   bindings change from broken-bits to a proper box (a bug fix, probe 2
   pins it), struct bindings change from aliasing to copy (I1, k1 corpus
   pins it).
8. **(FOUND BY THE FAMILY SWEEP, post-implementation) The struct tag
   arm must live in a channel-scoped predicate, NOT in the shared
   BoxTypeTagOfKind.** Ruling 2's second amendment ("the tag byte
   becomes RTK_Struct") was first implemented by adding the struct arm
   to BoxTypeTagOfKind itself — the family sweep then turned 13
   struct-in-container corpora red: BoxingTagFor (the erased-container
   boundary planner, EmitGenericBoxing) consults the SAME predicate, and
   so do the T-frame capture/refbind/subscript tag emitters (~15
   consumers); flipping it re-planned every container struct element as
   a box while the runtime keeps raw records (symptoms: `invalid unbox -
   expected struct, got unknown` — an OP_Unbox emitted onto a raw
   record; copy_struct_in_place reading a box record as a raw record →
   MSVC `vector subscript out of range` crashes in list_struct_basic,
   lambda_capture_struct_head, refbind_foreach_list_struct). The same
   one-opcode-two-policies hazard Ruling 2 caught on BoundaryKindBoxes,
   one layer up in the compiler. FIX: BoxTypeTagOfKind reverts (struct
   stays 0xFF — the shared boxing domain keeps the raw-record verdict);
   the new ObjectSlotBoxTagOfKind carries the struct arm and ONLY
   EmitCastBoxOp/EmitAsBoxOp (the Object-slot cast emitters) use it.
   EmitAsUnboxOp keeps the shared predicate (struct targets never reach
   its tag line — the OP_UnboxStruct branch intercepts first). Cost if
   wrong (both directions): struct-in-container breaks the way the
   sweep showed (13 corpora), or the Object-slot box arm silently
   emits 0xFF and the executor raises on every static struct box
   (boxed_struct_entry/roundtrip/independence catch it by name).

## Layer checklist

- compiler: CastInfo.cpp (TCK_Unbox arm + placeholder→Object TCK_Box
  arm), EmitPrimOps.h (ObjectSlotBoxTagOfKind — the Object-slot
  channel's tag, distinct from the shared BoxTypeTagOfKind, Ruling 8),
  EmitExprCast.cpp
  (EmitAsUnboxOp struct branch; EmitCastBoxOp + EmitAsBoxOp dynamic
  arms), ExprResolverCast.cpp (no change — ObjectTargetDistance's
  TCK_Box consult already grants the rung once CastInfo verdicts Box)
- vocabulary: BytecodeOps.h (OP_UnboxStruct + OP_Box_ObjectTypeArg),
  BytecodeStrides.h (kStrideOneWord row; kStrideByteTag row),
  Disassembler.cpp (case rows), OpCodeTable.cpp (name rows),
  NcuLinkerRemap.cpp (PatchTypeOperands struct row),
  CompiledModule.h (NCU_FORMAT_MINOR 28 + history line),
  test_vm module corrupt walk (v2.28 row)
- vm: VmExecutorOps.cpp (dispatch cases), VmExecutorOpsObjects.cpp
  (BoxAccumulatorAs struct arm via BoxStructAccumulator,
  AllocBoxedStruct, OpUnboxStruct, UnboxStructFromSlot),
  VmExecutorOpsDescriptor.cpp (OpBoxObjectTypeArg; AsBoxedToArg struct
  arm; BoundaryKindBoxes comment rewrite — container boundary
  unchanged), VmExecutorGCMarks.cpp (MarkBoxedPayload worklist +
  struct arm)
- tests: boxed_struct_roundtrip.n / boxed_struct_independence.n /
  boxed_struct_error_paths.n (new), boxed_struct_entry.n (assertions +
  deferred manifest row joins), subscript_store_struct_to_object_elem.n
  (round-trip assertion joins), k1 generic-body independence corpus
  (boxed_struct_independence.n carries it), GC pressure corpus (struct
  box with string/class field survives churn), manifest rows; probes
  1/2/4 become positive corpora for the generic-body entry family

## Cost if wrong

- Encoding wrong (aliasing instead of copy): independence corpus
  catches; D-G④ the user-visible aliasing bug ships.
- GC arm wrong: boxed_struct_field_gc-style pressure corpus catches a
  freed record; ASan e2e confirms.
- Wire cascade missed (stdlib not repackaged): every e2e leg fails
  loudly at module load — unmissable, mechanical fix.
- Identity check wrong (accepts wrong struct): error-path corpus
  catches type confusion before the value-carrier work builds on the
  primitive.
- Ruling 7 wrong (verdict or emission): the generic-body corpora turn
  red at the exact binding kind that diverges; class/array/func
  bindings must stay runtime-identical (passthrough) — the existing
  generic corpora over those bindings guard the no-regression side.
