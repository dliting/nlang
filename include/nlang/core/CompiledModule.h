#pragma once
#include "CompiledModuleRecords.h"
#include <nlang/runtime/Config.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

namespace nlang {

//Container magic: 8 bytes, NUL-padded "NLANGCU". Single source of truth
//for writer, reader and packaging smoke (verify_package.py keeps a byte
//copy — Python cannot include this header).
inline constexpr char NCU_MAGIC[8] = {'N', 'L', 'A', 'N', 'G', 'C', 'U', '\0'};
//Artifact extension; the spelling has changed before — never hard-code
//its length.
inline constexpr const char *NCU_EXTENSION = ".ncu";
//Package archive extension (the container, distinct from the unit).
inline constexpr const char *NPKG_EXTENSION = ".npkg";

//Table keys ("functions/structs/classes" name fields) are package-
//qualified linkage identity ("<unit>.<name>"). User-visible renders
//(Object.toString, debugger displays) name the leaf as source wrote it;
//frame/function displays stay qualified (pinned debugger output).
inline std::string LeafNameOfKey(const std::string &key)
{
    const size_t lastDot = key.find_last_of('.');
    return lastDot == std::string::npos ? key : key.substr(lastDot + 1);
}

//.ncu format version. Single source of truth shared by the writer
//(ModuleSaver.cpp) and the reader (ModuleLoader); bump both atomically.
inline constexpr uint16_t NCU_FORMAT_MAJOR = 2;
//v1.7 (Phase 11): stdlib namespace intrinsics + reserved namespaces. No
//field-layout change, but the later relational string opcodes share this
//step, so older VMs must refuse these modules outright.
//v1.8 (Phase 13): first-class function values — RTK_Func heap records,
//the OP_MakeFunc/OP_CallDelegate/OP_Eq_func/OP_Ne_func/OP_Func_to_str
//opcodes (Step 1: free function references) plus OP_MakeBoundFunc/
//OP_MakeVFunc/OP_CallDelegateOut (Step 2: bound methods); refuse older.
//v1.9 (debugger): per-function source file path — CompiledFunction::
//sourceFile, emitted unconditionally after the locals block. Cross-module
//breakpoint addressing (b file.n:LINE) depends on it. No new opcodes.
//v1.10 (array redesign): SEMANTIC floor — no new serialized fields, but
//array struct/class fields now store RTK_Array as their fieldTypeKinds
//entry (previously the element kind, e.g. RTK_Int32). A v1.9 module
//carries the old field-kind meaning and would misroute GC marking and
//struct serialization dispatch; the loader refuses it.
//v1.11 (C-period generic array args): SEMANTIC floor — no new serialized
//fields, but array-typed elements of generic containers (List<T[]> /
//Dict keys and values) now flow as raw array handles with no boxing, and
//foreach loop variables over them occupy RTK_Array local slots the GC
//traces. A v1.10 module boxes those elements into primitive slots the
//GC never traces; the loader refuses it.
//v1.12 (type descriptors): true formal / return / field types — recursive
//TypeDesc payloads (see TypeDesc.h) after the source-file block (per
//formal, count-prefixed; return, gated on returnTypeKind != RTK_Void)
//and per struct/class field. Consumers rebuild imported stubs with real
//signatures instead of return-kind placeholders, so imported callees get
//call-site type checking; the loader refuses v1.11 and older outright.
//v1.13 (basic types): ten new scalar RTK kinds (RTK_Byte..RTK_Char,
//10..19; 8/9 stay the TypeDesc descriptor-only kinds), generalized
//numeric opcodes with kind immediates, bool conditions, 8-byte scalar
//slots (long/ulong/double) and the unified 3-slot boxed record. The
//numeric RTK_* values are defined in PrimitiveTypes.h (scalars) and
//RuntimeTypeCodes.h (non-scalars); this log lists wire values only.
//v1.14 (debugger): per-local declaration PC in the locals block — the
//debug views filter locals whose declaration the paused PC has not
//reached yet (scope visibility). A v1.13 module lacks the two bytes per
//local and misparses every name that follows.
//v2.0 (phase 6 runtime linking): LAYOUT bump — the header gains the
//module's dotted path (the compile unit's package identity) right after
//the version fields, and the version floor/ceiling move to the 2.x line.
//A v1.x module misparses at the first new field; the loader refuses it.
//v2.1 merges the master and dev lines: the 1.13/1.14 content changes
//ride on the 2.0 layout. Every older module — any 1.x, and 2.0 images
//from the pre-merge phase-6 line — is refused outright.
//v2.2 (cross-module function values): the TypeDesc grammar gains
//RTK_Func (u8 paramCount + paramCount+1 nested descriptors — params
//then return; see TypeDesc.h). A v2.1 module carries no func signatures:
//stub formals degrade to int32 placeholders. Refuse v2.1 and older.
//v2.3 (cross-module complex defaults): every DefaultValueDesc record
//gains a u16-length-prefixed ExprDesc payload (see exprBytes). A v2.2
//module carries only literal defaults; expression defaults cannot cross
//module borders. Refuse v2.2 and older outright.
//v2.4 (static members): every function record gains a static flag so
//name-based dispatch can skip static members (a namespace separate from
//instance dispatch). Class records gain the exported public-static method
//indices, a per-unit interface table carries the interface statics, and
//function import records gain the static flag the linker matches on. A
//v2.3 module misparses every record after the native flag; refuse older.
//v2.5 (interface constants): every interface record gains a constants
//block after its static method indices — per constant, a u16 name, a
//length-prefixed TypeDesc, and a DefaultValueDesc folded value. A v2.4
//module misparses those bytes as the constant count; refuse v2.4 and older.
//v2.6 (type-init modernization): every struct record gains a field-
//defaults block after its type descriptors — a u16 count (== fieldCount)
//plus one DefaultValueDesc per field (RTK_Void = no default). The same
//version line carries the constructor-index and import ownerKind/
//ownerOrdinal segments. A v2.5 module misparses the bytes after the
//type descriptors as the next record; refuse v2.5 and older.
//v2.7 (imported instance members): class field lists become OWN-ONLY —
//the runtime derives the full instance layout by walking the superclass
//chain base-first, so a v2.6 image (whose list already carries inherited
//fields) would double-count them and misroute every field offset; this
//is a semantic floor even where the bytes would parse. The class record
//drops the public-static method index block (statics now ride the method
//table, flagged by a per-method access byte) and appends the parallel
//methodAccess/methodVirtual byte arrays after the method indices plus a
//constructorAccess byte array after the constructor indices; the struct
//record appends its constructorAccess array; the interface record gains
//an instance-method signature section after its constants block (name,
//paramCount, per-formal ParamTypeDesc, return TypeDesc, DefaultValueDesc
//list) so consumer units can resolve and contract-check imported
//instance members. Refuse v2.6 and older outright.
//v2.8 (concurrency merge, from the master line): every function record
//gains a trailing eval-area handle mask (uint32 byte count + packed
//2-bit classes; see EvalSlotClass). It gives the GC a per-slot root
//class for the whole frame band, replacing the conservative both-domain
//value test. The master line's other concurrency releases changed no
//wire shape (K1 thread stubs and K3 futures/bounded channels ride the
//existing intrinsic-stub serialization). A v2.7 module has no trailing
//mask and misparses the next record's leading bytes; refuse v2.7 and
//older outright.
//v2.9 (0.10.14): per-enum member-method tables (enumMethodIndices /
//enumMethodAccess), parallel to enumNames/enumKeys — the fourth
//instance of "a type record carries its own member-function indices"
//(classes, structs, interfaces carry the first three). Minor bump:
//every .ncu recompiles with the current ncc (loader floor unchanged).
//v2.11 (stage-2 task 5): the TypeDesc array arm carries a rank byte
//(int[,] formals/returns round-trip; the rank-less rebuild degraded
//them to rank-1 and broke consumer indexing). Minor bump: every .ncu
//recompiles with the current ncc (the loader's hard floor, unchanged).
//v2.12 (v0.12.4): every class and struct record carries a const-
//aggregate marker byte (after superClassIdx / fieldCount). A v2.11
//module has no byte and misparses every record after the leading
//scalars; refuse v2.11 and older outright.
//v2.13 (v0.12.6): the static-slot section — a module-level
//staticSlots table between the enum and import sections, a
//staticFields block plus staticInitFuncIdx at each class-record tail,
//slotIdx per interface constant and staticInitFuncIdx per interface
//record, and a fifth import section (staticSlotImports). A v2.12
//module lacks the class/interface tail bytes and misparses every
//record after the first class; refuse v2.12 and older outright.
//v2.14 (v0.13.0): OP_Eq_struct/OP_Ne_struct join the opcode set —
//struct ==/!= now compiles to them instead of a raw handle compare.
//Wire layout unchanged; a v2.13 module silently compares heap indices
//(identity), so refuse v2.13 and older to keep struct ==/!= value-correct.
//v2.14 (v0.13.7 bitwise batch, unified): bitwise operators also enter
//the foldable default-expression grammar — the ED_BitNot tag (0x24)
//and the EDB_BitAnd / EDB_BitOr / EDB_BitXor binary codes (7/8/9)
//rode the same minor on the dev line; the unified format keeps both
//additions and refuses everything older through the v2.19 floor.
//v2.15 (v0.13.1): the module descriptor table — one row per generic
//instantiation descriptor the unit registers (canonical name +
//composition record bytes), between the string-constant and function sections.
//A v2.14 module has no section and misparses at the first record
//after the string table; refuse v2.14 and older outright.
//v2.16 (v0.13.1, ABI v12): every function record gains an instance-
//method flag byte after the static flag (the compiler's
//HasThisReceiver verdict). The native call bridge reads it to locate
//the receiver handle in the call's slot 0. A v2.15 module lacks the
//byte and misparses the record tail; refuse v2.15 and older outright.
//v2.17 (0.13.1a): every function record gains a generic flag byte
//after the instance-method flag plus a type-parameter name list for
//generic records; the free-call opcodes gain a u16 descriptor operand
//(OP_CallStatic family). A v2.16 module misparses the record tail and
//call operands; refuse v2.16 and older outright.
//v2.18 (0.13.1c): every function record gains an abstract flag byte
//after the instance-method flag; body-less abstract methods now carry
//a signature-only record (previously they registered nothing, so the
//wire lost them and consumer stubs could not see the obligation). A
//v2.17 module lacks the byte and misparses the record tail; refuse
//v2.17 and older outright.
//v2.19 (0.13.1c Task 8): every interface record gains a generic
//declaration tail (isTemplate byte + type-parameter name list) after
//staticInitFuncIdx — the generic-interface template marker a consumer
//stub rebuilds a generic DECLARATION from. A v2.18 module lacks the
//tail and misparses at the next interface record; refuse v2.18 and
//older outright.
//v2.20 (0.13.8 item 5): declared access bytes — free functions,
//top-level types (record tails) and enums (enumAccess, parallel to
//enumNames). The consumer stub rebuilds cross-module visibility; the
//loader refuses FA_Default and above as corrupt images. A v2.19 module
//lacks the bytes and misparses each record tail; refuse older.
//v2.21 (0.13.9 phase 3 Task 10): &/const marks ride the formal
//descriptor flags and per-element flag bytes follow every RTK_Func
//element — refuse older.
//v2.22 (0.13.9 phase 4 Task 5): the out wire forms (OP_*Out opcodes,
//outMask channel, PTDF_Out bit) are gone; a v2.21 module can carry
//them — refuse older.
//v2.23 (0.13.10 Task 5): OP_MakeFunc gained its second u16 (the
//instantiation descriptor row) and function records carry the isLambda
//flag — a v2.22 module lacks both and misparses at the first MakeFunc
//stride — refuse older.
//v2.24 (0.13.14): TypeDesc gained the two generic-instantiation leaves
//(RTK_GenericClassInst / RTK_GenericInterfaceInst — u16 template row, u8
//argument count, nested arguments); a v2.23 reader rejects the new kinds
//at the descriptor parser. No record-layout shift otherwise — refuse
//older.
//v2.25 (0.13.14 D3): the class record grew the implements-edge tail —
//u16 count + one length-prefixed TypeDesc per edge after the access
//byte. A v2.24 reader stops at the record's old tail and misparses the
//following records; a v2.25 reader reading a v2.24 image sees count
//bytes from the next record — refuse older.
//v2.26 (0.13.14): the class record gained the prelude-mirror marker —
//one u8 flag after the implements-edge tail. A v2.25 reader stops one
//byte short of every class record and misparses the following records;
//refuse older. The marker names the prelude's declared records riding
//the image (never the image's own declarations); the consumer's stub
//builder skips them.
//v2.27 (0.13.15): the class record gained the generic-base edge — a u8
//presence flag (+ a length-prefixed TypeDesc when set) right after the
//superClassIdx. A v2.26 reader takes the flag byte for the const-
//aggregate marker of the first generic-base record and misparses the
//rest; refuse older.
//v2.28 (0.13.15): the opcode set grew OP_UnboxStruct (u16 structIdx,
//accumulator channel — the struct out-cast) and OP_Box_ObjectTypeArg
//(u8 ordinal — the generic-body Object entry's descriptor-dispatched
//box). A v2.27 executor walks those opcodes as unknown ops and dies
//mid-stream; a v2.28 nvm refuses a v2.27 stdlib package at load
//instead.
//v2.29 (0.13.15): the opcode set grew the Object-slot outbound pair
//OP_CheckCastInterface (u16 interfaceIdx) and OP_CheckCastFunc (u16
//typeDescIdx), and the module gained the typeDescConstants pool — a
//u32 row count + one length-prefixed TypeDesc per row, written between
//the descriptor table and the function section. Bytecode addresses
//rows by index; the linker remaps every row's row-referencing leaves
//on merge (RemapTypeDesc). A v2.28 executor walks the new opcodes as
//unknown ops; a v2.28 reader takes the pool's row count for the
//function count and misparses the rest of the image — refuse older.
//v2.30 (0.13.16 D-3wire): the TypeDesc wire gained the RTK_Enum kind —
//enum-typed declarations carry a u16 enumKeys row (a new arm; the
//scalar arms keep their kind-byte-only positional contract) instead of
//degrading to a bare RTK_Int32, and the post-load bounds pass
//validates the row against the enumKeys table (an empty table bounds
//normally; kNoEnumCount skips it). A v2.29 reader takes the new kind
//byte for an unknown descriptor kind and refuses the image outright;
//a v2.30 nvm refuses a v2.29 image at the floor — refuse older.
//Minor bump: every .ncu recompiles with the current ncc.
//v2.31 (0.13.16 Task 7): OP_CheckCastInterface gained its second u16
//(the target's instantiation descriptor row; 0xFFFF = the bare face) —
//a v2.30 module lacks the word and misparses at the first
//CheckCastInterface stride — refuse older.
//v2.32 (0.13.16 M-1): the generic-instantiation descriptor arms carry
//the qualified head spelling — a u16 length + bytes between the
//argument count and the nested arguments. The class rows stay
//erasure-bare (two-key contract), so the wire is the only channel that
//can rebuild the descriptor vocabulary's head. A v2.31 module lacks
//the field: its first nested descriptor's kind byte is misread as the
//length prefix's low byte and everything after misparses — refuse
//older. Minor bump: every .ncu recompiles with the current ncc.
//v2.33 (0.13.19 Task 8): all three template row kinds — classes,
//interfaces, free functions — carry a type-parameter constraint block
//after the declared names (u8 entry count + per-entry bytes). A v2.32
//module lacks the block: its first following byte (the class access
//byte) would be misread as the entry count, so a wrong-count or
//misaligned image dies at the loader's validation instead of silently
//dropping the consumer's constraint check — refuse older.
//v2.36 (v0.13.24): the exception surface, the debug line table and the
//generic-method wire all ride this one minor. Function records carry a
//deferredBlocks region table (u16 count + per-entry two u32 pcs, the
//deferred-drain search input) and a line table right after the byte-
//code array (u32 count + per-record two u32 (pc, line): the source
//positions by bytecode offset, one record per statement start plus
//the synthetic intervals no statement owns, line 0), and carry the
//method-own table after their own constraint block (u8 gate flag +
//u16 name count + names + constraint block — the second-cell
//resolution gate has no other source in the linked run). Every tryBlock
//row carries the trailing filterPc u16 (the catch filter trampoline,
//0 = no filter); the catch clause's type arm is a variable typeIndices
//row (u16 arm count + arm rows) with a parallel armDescRowIdxs row of
//the same length (the instantiation-identity descriptor of each catch
//alternative, kNoInstDescriptor for plain classes). The call ops carry
//their method-own operand word (OP_CallMethod/OP_CallMethodDirect three
//words, OP_CallStatic four). The struct row carries its tail (cell
//layout table + template channel) and the constraint blocks carry
//per-parameter conjunction lists. An image of any older minor misparses
//at whichever of these fields comes first — refuse older.
//v2.37 (0.16.31): the contract summary, one trailing block per function
//record after the access byte (see ContractSummary in
//CompiledModuleRecords.h). The block is optional per record (present
//flag) but the field itself is unconditional — an older image's next
//section read would misframe against it, so refuse older. Every
//present summary is stamped with an FNV fingerprint over (modulePath,
//record name, signature kinds, bytecode, payload); the loader
//recomputes and degrades a mismatched block to present=false instead
//of refusing the image — the verification consumer then reports an
//unknown call (design §3's degrade rule), the image itself still loads.
//v2.38 (0.17.6): one minor carries both sides of the dev/master merge.
//dev's 37 (v0.17.1, Throwable root and the Cancelled class model) and
//master's 37 (0.16.31, the per-function contract summary block above)
//were independent bumps of the same number; the merged tree needs an
//image that carries both, so it moves to 38. An image of either 37
//lineage misparses here — refuse older. Minor bump: every .ncu
//recompiles with the current ncc.
inline constexpr uint16_t NCU_FORMAT_MINOR = 38;

//--- Slot-width ABI (0.7.5) ----------------------------------------------
//The frame and the heap use two different stride contracts; both live
//here because they are shared by the backend (producer) and the
//executor (consumer) — a per-TU constant on either side would drift.
//
//Frame: every slot — params, locals, temps, return, call staging, eval
//area — is one uniform 8-byte cell. 4-byte kinds live value-extended in
//the low half (narrow ints sign/zero-extended by their row); the upper
//half may hold garbage that no kind-correct consumer ever reads.
//long/ulong/double use all 8 bytes. One uniform stride replaces the
//former 4-byte per-TU VALUE_SIZE statics, so no emission site has to
//pick a copy width by kind (returns, switch value slots, temps and
//eval-area claims are width-correct by construction).
static constexpr uint16_t kFrameSlotBytes = 8;

//Heap: records are vectors of int32 cells. Class data fields stay
//uniform 2-cell (8-byte) slots — field i sits at cell 1+2i (cell 0 =
//classIdx for virtual dispatch) — which keeps the positional class
//walks kind-free. Struct fields are quota-driven since v0.13.21
//(CellQuotaOfRtk below): each field occupies as many cells as its
//declared kind requires, laid out densely at per-row offsets, so a
//struct record is exactly totalCells wide. Array elements are
//registry-driven: 1 cell for kinds up to 4 bytes, 2 cells for the
//long/double family.
static constexpr uint16_t kHeapCellBytes = 4;
static constexpr uint16_t kHeapFieldStrideBytes = 8;  // = 2 * kHeapCellBytes (class-field stride)
//Array record header (stage-2 unified layout):
//  [0]=RTK_Array, [1]=arrayTypeIdx, [2]=rank, [3]=elemCount,
//  [4..4+rank-1]=dims (elements per dimension), then padding so the
//  payload base sits at an EVEN cell index — the 8-byte element family
//  (long/double) is naturally aligned; SIMD loads in native kernels
//  rely on it. Element i of a rank-1 array lives at
//  ArrayHeaderCells(rank) + i*ArrayElemCells(elemKind); for rank >= 2
//  the payload is row-major over dims.
inline uint32_t ArrayHeaderCells(uint8_t rank)
{
    const uint32_t cells = 4u + rank;
    return cells + (cells & 1u);
}
//Element-count cap for one array, language creation and native creation
//alike: the single allocation choke point raises the OutOfBounds family
//beyond it. 100M elements is 800MB at the widest element — every
//legitimate operand fits, and 4 + n*cells can never overflow int32.
static constexpr int32_t kMaxArrayElems = 100 * 1000 * 1000;
//View record tail (v0.12.7, spec §4.2 of the array/tensor design). The
//strides/offset/target cells follow the dims run DIRECTLY — no even-
//padding: ArrayHeaderCells' pad serves the OWNED record's payload
//alignment only, and a view record has no payload.
//  [4+rank .. 4+2*rank-1] = strides (elements per logical step; 0 =
//                           broadcast axis, negative = reversed axis)
//INVARIANT — enforced at the consumer, not trusted from producers: a
//stride is the axis's true affine step in owner space; 0 exists only
//from broadcast semantics (broadcastTo or slicing an already-broadcast
//axis). Writeability is DERIVED from the record at the store gate
//(RejectZeroStrideStore): an axis blocks stores iff stride==0 AND
//dim>1 (several coordinates fold onto one owner cell). A size-1 axis
//addresses one cell through any stride, so no producer's encoding
//choice — fold, placeholder, or true step — can lock a legal write
//out or let an aliasing write through. Producers still record true
//steps where they fit; the one address-irrelevant corner (an
//int32-overflowing step on a single-element axis) takes a non-zero
//placeholder so the record carries no fake broadcast marker.
//  [4+2*rank]             = offset (element position in the OWNER's
//                           payload space)
//  [4+2*rank+1]           = target (always an owned RTK_Array record —
//                           depth one)
//Only view-aware consumers read past the dims run; ordinary payload
//consumers are kind-gated and never touch a view record. The shared
//header prefix ([0]=kind, [1]=arrayTypeIdx, [2]=rank, [3]=elemCount,
//[4..4+rank-1]=dims) is field-for-field identical to the owned layout,
//so every metadata consumer (length/shape/rank/toString/foreach length)
//reads views with zero branching.
inline uint32_t ArrayViewStridesBase(uint8_t rank)
{
    return 4u + rank;
}
inline uint32_t ArrayViewOffsetCell(uint8_t rank)
{
    return 4u + 2u * rank;
}
inline uint32_t ArrayViewTargetCell(uint8_t rank)
{
    return 5u + 2u * rank;
}
inline uint32_t ArrayViewRecordCells(uint8_t rank)
{
    return 6u + 2u * rank;
}
//--- Eval-area slot classes (K2 slice 5) ----------------------------------
//Precise GC root class for one frame-band slot (the band is
//[paramCount, localsSize) — return slot, temps, call staging, evalArea
//and the user locals). Packed 2 bits per slot into CompiledFunction::
//evalAreaHandleMask, byte i's low half holding slot 4i. The class says
//which domain a slot's value can belong to at a safepoint; the GC tests
//only that domain (None skips the slot entirely). Dual == StrHandle |
//HeapIndex by construction — overlapping claim classes merge by OR, a
//union that can only widen toward Dual (no site's claim narrows what
//another site's claim widened; soundness of a narrow class is each
//site's own contract, see EvalAreaClaim).
enum EvalSlotClass : uint8_t {
    ESC_None      = 0,  //scalar kinds — never a reference, never tested
    ESC_StrHandle = 1,  //string-store handle (RTK_String slots)
    ESC_HeapIndex = 2,  //struct/class/array/func heap index
    ESC_Dual      = 3   //unknown — value-test both domains (conservative)
};

//Cells occupied by one array element of the given RTK elem kind:
//2 for the 8-byte scalar family (long/ulong, double when it lands),
//1 for everything else (≤4-byte scalars and every reference kind).
//Element i of an owned array record lives at
//ArrayHeaderCells(rank) + i*cells (the padded payload base).
inline int ArrayElemCells(uint8_t elemRtk)
{
    int pi = ScalarPrimIndexOfRtk(elemRtk);
    return (pi >= 0 && kScalarPrims[pi].slotWidth > 4) ? 2 : 1;
}

//v0.13.21 Task 2: the struct row-table quota — heap cells one struct
//field occupies by its declared kind. The 8-byte scalar family
//(long/ulong/double) spans two cells; every other scalar (int, float,
//byte, ubyte, short, ushort, uint, bool, char), enums, and every
//handle kind — string, class, interface, array, func, type-parameter,
//and nested struct fields, whose single cell holds the nested record's
//handle — take one cell. Same width rule as array elements today; the
//named entry point keeps the struct-row and array-payload layouts free
//to evolve apart (a future struct row could pad where an array payload
//must stay dense). The register-time fill, the loader's back-fill and
//the compile-time offset solver all derive from this one function.
inline uint8_t CellQuotaOfRtk(uint8_t rtk)
{
    return static_cast<uint8_t>(ArrayElemCells(rtk));
}

//v2.15 (v0.13.1): one generic-instantiation descriptor row. `spelling`
//is the canonical no-space form ("Box<int>", see GenericInstDescriptor);
//`composition` is empty for a static entry (the spelling is the whole fact)
//or the runtime-composition bytecode for an entry whose arguments
//contain type parameters — a tag stream, little-endian u16 lengths:
//   0 TEMPLATE_HEAD  u16 nameLen + bytes (template unqualified name)
//   1 ARG_CONST      u16 spellingLen + bytes (complete leaf form)
//   2 ARG_THIS       u8 paramIdx (receiver descriptor's argument index)
//   3 ARG_ARRAY      u8 rank + one child ARG encoding (the element)
//   4 ARG_NESTED     u16 compositionLen + child composition record bytes (a full
//                    TEMPLATE_HEAD-led stream; length-prefixed so the
//                    parent's argument loop resumes after the child)
//Rows are self-describing by leading tag: an instantiation-path row
//(OP_New, typeName(Box<T>)) leads with TEMPLATE_HEAD; a typeName row for
//a non-instantiation operand with a type parameter (T[]) is a single ARG
//encoding — tag 1..4, never 0, so the two forms cannot alias; identical
//rows merge. A composition row's spelling is empty; the runtime composes
//and interns the canonical spelling per execution — spelling equality IS
//descriptor equality, so consumers resolve a row by interning it.
struct DescriptorEntry {
    std::string spelling;
    std::vector<uint8_t> composition;
};

struct CompiledModule {
    //v2.0: the module's dotted path (the compile unit's package identity).
    std::string modulePath;
    std::string name;
    std::vector<CompiledFunction> functions;
    std::vector<std::string> stringConstants;
    //v2.15 (v0.13.1): generic-instantiation descriptor rows, written
    //between the string-constant and function sections. Bytecode
    //addresses rows by index (OP_New's descIdx operand).
    std::vector<DescriptorEntry> descriptorTable;
    //v2.29 (0.13.15): TypeDesc constant rows addressed by bytecode —
    //the third constant pool after stringConstants and descriptorTable.
    //First consumer: OP_CheckCastFunc's target signature (an RTK_Func
    //desc with the ref qualifiers in elemFlags — the descriptor table's
    //spelling channel cannot carry them). Rows serialize through the
    //shared TypeDesc wire form (AppendTypeDescBytes, the implementsEdges
    //channel) and remap on link (RemapTypeDesc per row).
    std::vector<TypeDesc> typeDescConstants;
    std::vector<CompiledStruct> structs;
    std::vector<CompiledClass> classes;
    //0.9.10 (v2.4): interface statics, keyed like enumKeys (qualified).
    std::vector<CompiledInterface> interfaces;
    std::vector<CompiledArrayType> arrayTypes;
    //Phase 8e-9b: per-enum value name tables (outer = enumDefIdx, inner =
    //int value); OP_Enum_to_str renders `Color.Red.toString()` → "Red".
    std::vector<std::vector<std::string>> enumNames;
    //v2.0 phase 6: qualified key per enum entry, parallel to enumNames
    //(same count; placeholder slots carry the target's key with empty
    //names). nlink name-addresses enum import slots and dedups enums
    //by key — enumNames alone carries no type identity.
    std::vector<std::string> enumKeys;
    //v2.9 (0.10.14): per-enum member-method tables, parallel to
    //enumNames/enumKeys (all sites keep the vectors in lockstep;
    //placeholder slots carry empty vectors). enumMethodIndices[i] = the
    //enum's method functions' indices into the producer's own table,
    //declaration order; enumMethodAccess[i] = the per-method byte (FA_*).
    std::vector<std::vector<uint16_t>> enumMethodIndices;
    std::vector<std::vector<uint8_t>> enumMethodAccess;
    //v2.20 (0.13.8 item 5): the per-enum declared access byte (FA_*),
    //parallel to enumNames/enumKeys like the method tables — the enum
    //TYPE's visibility, which the consumer stub rebuilds the declaration
    //from (the method tables above carry the MEMBERS' access).
    std::vector<uint8_t> enumAccess;
    //v2.13 (v0.12.6): static slot table — one entry per runtime-addressed
    //static (mutable class statics, runtime-const fields, static locals)
    //in allocation order; bytecode addresses slots by index.
    std::vector<CompiledStaticSlot> staticSlots;

    //v2.0 phase 6: cross-unit reference slots. Each unit's tables hold its
    //OWN declarations first (indices 0..n-1); slots n..n+m are PLACEHOLDER
    //entries pushed by codegen when the unit references another unit's
    //symbol, described here. nlink (the load-time linker) resolves each
    //slot against the linked closure's tables and remaps the unit's
    //bytecode operands (local slot → global index). modulePath drives the
    //import-closure discovery; paramCount disambiguates overloads
    //(functions share the qualified key across overloads).
    struct SymbolImport {
        std::string modulePath;   //target unit's dotted path
        std::string name;         //qualified key; unqualified name when ownerClassKey is set
        uint32_t paramCount = 0;  //functions only
        //Functions only (empty for the type tables): "" = namespace-level
        //function (name is its qualified key); non-empty = a method or
        //constructor of that class's qualified key (unqualified name, the
        //class's name for a constructor). Table keys stay bare — the owner
        //key lives in the slot record only (phase6 design section 2).
        std::string ownerClassKey;
        //0.9.10 (v2.4): part of the linkage identity — a static and an
        //instance member of the same name and arity are distinct slots.
        bool isStatic = false;
        //0.9.11 (v2.6): which table kind ownerClassKey addresses —
        //0 = namespace-level (ownerClassKey empty), 1 = class member,
        //2 = struct member. The linker dispatches its owner lookup on
        //this (a bare key alone cannot tell a struct constructor from a
        //same-named class method). Unused (0) on the type import lists.
        uint8_t ownerKind = 0;
        //0.9.11 (v2.6), generalized 0.9.12 D-new-8: the member's ordinal
        //in the owner's table — constructors: index into
        //constructorIndices; methods and statics: position in
        //methodIndices with constructor entries skipped. Overloaded
        //members share name+paramCount, so the ordinal single-selects.
        //0xFFFF = no ordinal (namespace-level records, malformed or
        //legacy method matches).
        uint16_t ownerOrdinal = 0xFFFF;
    };
    std::vector<SymbolImport> functionImports;   //slots after own functions
    std::vector<SymbolImport> classImports;      //slots after own classes
    std::vector<SymbolImport> structImports;     //slots after own structs
    std::vector<SymbolImport> enumImports;       //slots after own enum tables
    //v2.13 (v0.12.6): cross-unit static-slot placeholder tail. ownerKind
    //here is table-local — 0 = class owner, 1 = interface owner —
    //unrelated to functionImports' encoding (never dispatched that way).
    std::vector<SymbolImport> staticSlotImports; //slots after own staticSlots

    //Runtime only (never serialized): nlink sets it after linking — the
    //global index of this module's main() (or the tool layer's entry).
    int32_t entryPoint = -1;
    //Runtime only (never serialized): every linked unit's modulePath —
    //admits descriptor heads at intern (linked images keep no imports).
    std::vector<std::string> mergedUnitPackagePaths;

    int FindFunction(const std::string& funcName) const {
        for (int i = 0; i < static_cast<int>(functions.size()); ++i)
            if (functions[i].name == funcName)
                return i;
        return -1;
    }

    int FindStruct(const std::string& structName) const {
        for (int i = 0; i < static_cast<int>(structs.size()); ++i)
            if (structs[i].name == structName)
                return i;
        return -1;
    }

    int FindClass(const std::string& className) const {
        for (int i = 0; i < static_cast<int>(classes.size()); ++i)
            if (classes[i].name == className)
                return i;
        return -1;
    }

    //Bare input: the D8 UNIQUE ".name" suffix scan (ambiguous -> -1).
    //Dotted input: only a generic-template spelling can miss exact —
    //strip the package, FindClass first-match (rows key bare BaseName).
    int FindClassBareOrUniqueSuffix(const std::string& name) const {
        if (int idx = FindClass(name); idx >= 0)
            return idx;
        if (name.find('.') != std::string::npos)   //erasure arm
            return FindClass(name.substr(name.rfind('.') + 1));
        const std::string suffix = "." + name;
        int found = -1;
        for (size_t i = 0; i < classes.size(); ++i)
        {
            if (classes[i].name.size() > suffix.size()
                && classes[i].name.compare(
                       classes[i].name.size() - suffix.size(),
                       suffix.size(), suffix) == 0)
            {
                if (found >= 0)
                    return -1;   //ambiguous: two packages declare it
                found = static_cast<int>(i);
            }
        }
        return found;
    }

    int FindEnum(const std::string& enumKey) const {
        for (int i = 0; i < static_cast<int>(enumKeys.size()); ++i)
            if (enumKeys[i] == enumKey)
                return i;
        return -1;
    }

    //Interface rows key the KeyOf spellings exactly (no erasure model,
    //no dotted-strip bridge — both producer faces spell the same name).
    int FindInterface(const std::string& ifaceName) const {
        for (int i = 0; i < static_cast<int>(interfaces.size()); ++i)
            if (interfaces[i].name == ifaceName)
                return i;
        return -1;
    }

    int FindArray(uint8_t elemKind, uint16_t elemTypeIdx, uint8_t rank) const {
        for (int i = 0; i < static_cast<int>(arrayTypes.size()); ++i)
            if (arrayTypes[i].elemKind == elemKind
                && arrayTypes[i].elemTypeIdx == elemTypeIdx
                && arrayTypes[i].rank == rank)
                return i;
        return -1;
    }
};

//Serialize a CompiledModule to a stream in the current .ncu format.
//Single writer shared by the artifact writers (VmBackend::
//WriteModuleArtifact / the .npkg packer) and unit tests, so
//hand-written byte layouts can never drift from the reader again.
bool WriteCompiledModule(std::ostream& fs, const CompiledModule& mod,
                         const std::string& entryKey);

} // namespace nlang
