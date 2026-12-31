/*---
    CompiledModuleRecords.h — per-table record types of the .ncu image
    (public header). Split out of CompiledModule.h (0.9.12 source-size
    maintainability refactor, zero behavior change): this header carries
    the record structs the container vectors hold; the runtime type kind
    constants they used to define here live in
    nlang/runtime/RuntimeTypeCodes.h and are included from there (0.13.11
    layering fix: the compiler's spelling header needs those constants, and
    including a VM header from a compiler header is the wrong direction). The
    container itself (CompiledModule), the format
    version and the slot-width ABI stay in CompiledModule.h, which
    includes this one — consumers keep including CompiledModule.h alone.
---*/
#pragma once
#include "DefaultValueDesc.h"
#include "Intrinsics.h"
#include "TypeDesc.h"
#include "LineTable.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/RuntimeTypeCodes.h>
#include <cstdint>
#include <string>
#include <vector>

namespace nlang {

struct LocalDescriptor {
    uint16_t offset = 0;
    uint16_t size = 0;
    uint8_t  isParam = 0;
    uint8_t  typeKind = 0;
    //Debugger scope visibility (v1.14): bytecode offset where the local
    //joins its function's flat frame. 0 = live from entry (params and
    //the implicit this receiver). The debug views hide a local while the
    //frame's position (its line table interval, FramePosition.h) starts
    //below this value; the GC root scan deliberately ignores it — slots
    //are zero-initialized at every call, so tracing from entry is safe.
    uint16_t declPc = 0;
    std::string name;
};


struct CompiledStruct {
    std::string name;
    uint16_t fieldCount = 0;
    //v2.12 (v0.12.4 D10): declared const-struct marker — one wire byte
    //after fieldCount. The consumer stub rebuilds SetConstAggregate()
    //from it, so a lost byte silently unseals imported const structs.
    bool isConstAggregate = false;
    //v2.20 (0.13.8 item 5): the STRUCT's declared access (FA_*), the
    //record's trailing wire byte — the consumer stub rebuilds the type
    //declaration's visibility from it (the member bytes below carry the
    //members'). FA_Public default keeps records created outside the AST
    //capture pass (intrinsics, test forges) valid.
    uint8_t access = FA_Public;
    std::vector<std::string> fieldNames;
    std::vector<uint16_t> fieldTypeKinds;       // RTK_* per field
    std::vector<uint16_t> fieldStructIndices;    // struct index for struct-typed fields, 0xFFFF for non-struct
    std::vector<uint16_t> fieldClassIndices;     // class index for class-typed fields, 0xFFFF for non-class
    //v1.12: per-field recursive type descriptors (empty entries = not
    //expressible). Survive the import merge (indices remapped). 0.10.14:
    //the consumer struct stub reads these back to rebuild field members
    //(CreateStructStub, mirroring the class stub); they also let a
    //consumer re-saving the module emit correct descriptors.
    std::vector<TypeDesc> fieldTypeDescs;
    //0.9.11 (v2.6): constructor function indices in declaration order —
    //struct constructors are registered unqualified-name members, so the
    //ordinal within this vector is the only stable cross-module selector
    //(SymbolImport::ownerOrdinal). Empty = the struct has no constructor.
    std::vector<uint16_t> constructorIndices;
    //0.9.12 (v2.7): FA_* per constructor, parallel to constructorIndices
    //(size equality enforced by the loader). A consumer stub rebuilds
    //each constructor with its declared access so cross-module calls see
    //the same visibility as own-module ones.
    std::vector<uint8_t> constructorAccess;
    //0.9.11 D4: per-field compile-time defaults (v2.6), one entry per
    //field in declaration order (RTK_Void = no default, keeping the
    //vector dense and positionally aligned). Applied at every
    //AllocStructOnHeap; RTK_String entries carry producer-pool indices
    //that the import merge remaps.
    std::vector<DefaultValueDesc> fieldDefaults;
    //v0.13.21 Task 1: the row layout table. Cell offsets and widths
    //per field (cells, not bytes — the heap's word is kHeapCellBytes)
    //plus the record's total cell count. Task 2's quota engine fills
    //them per declared kind (CellQuotaOfRtk): 2 cells for the 8-byte
    //scalar family (long/ulong/double), 1 cell for every other scalar,
    //enum and handle kind — nested struct fields included, their one
    //cell holding the nested record's handle. Offsets are the running
    //sum of widths; totalCells is the sum. Field ops address struct
    //slots by ORDINAL and resolve through this table at runtime (class
    //slots keep byte offsets — see OP_LoadField/OP_StoreField).
    std::vector<uint32_t> fieldCellOffsets;
    std::vector<uint8_t> fieldCellWidths;
    uint32_t totalCells = 0;
    //v2.36 (v0.13.21 Task 9): the template struct row's declaration
    //tail, mirroring CompiledClass::isTemplate/typeParamNames — a
    //generic struct registers its declaration row (the wire tail is
    //what a consumer stub rebuilds a generic DECLARATION from, so
    //sourceless packages stay instantiable). Template-ness derives
    //from a non-empty typeParamNames (the grammar cannot declare a
    //generic with zero parameters); synthesized closed rows carry the
    //defaults.
    std::vector<std::string> typeParamNames;
    //v2.36 (v0.13.21 Task 9): the row's constraint block — mirrors
    //CompiledClass::typeParamConstraints (the struct is the third
    //template row kind; one conjunction list per parameter).
    TypeParamConstraintLists typeParamConstraints;
};

struct CompiledArrayType {
    uint8_t  elemKind = 0;       // scalar kinds/RTK_String/RTK_Struct/RTK_Class/RTK_Interface (0.13.9 D14)/RTK_Func
    uint16_t elemTypeIdx = 0xFFFF; // struct/class/interface table row (0xFFFF for primitives; func rows carry no signature identity yet)
    uint8_t  rank = 1;           // stage-2: 1 for T[], 2 for T[,], ...
};

//Phase 9d: try/catch descriptor. One entry per catch clause. At throw
//time, VmExecutor linearly scans func.tryBlocks for the first entry where
//startPc <= opPc < endPc and (the row is a guard row or the thrown class
//reaches one of the listed type rows via CatchTypeIndicesMatch); on
//match, control jumps to handlerPc with the exception heap idx bound to
//locals[catchLocalOff].
//  typeIndices: the catch clause's type rows in declaration order
//               (v0.13.23 Task 7: catch alternatives — size >= 1, a
//               single-type clause carries the one-element list; an arm
//               matches its own class and every subclass). The finally
//               and static-init guard legs carry the single 0xFFFF row.
//               0xFFFF never mixes into a resolved list: an unresolved
//               arm (post-compile-error only) collapses the whole list
//               to the catch-all.
//  armDescRowIdxs: parallel to typeIndices, one row per arm — the
//               instantiation-identity descriptor of that arm
//               (v0.13.20 Task 9, spec D-8: a catch over a CLOSED
//               generic instantiation matches by instantiation identity;
//               the runtime appends the identity check after the class
//               walk, the same D6 rule the as-cast path uses).
//               0xFFFF (kInstDescNone; the emit side spells it
//               kNoInstDescriptor) = no instantiation constraint (plain
//               class or Exception row — the class walk alone decides);
//               any other value = descriptorTable row whose composition
//               the thrown instance must match. Guard rows and the
//               defensive unresolved-arm collapse carry the sentinel on
//               every arm.
//Guard-row sentinel for TryBlock::typeIndices: the finally/static-init
//legs (and the defensive unresolved-arm collapse) carry this row and
//match every thrown object. Same value as the frame-side kNoFilterTry
//et al., but a different meaning — each subsystem names its own.
constexpr uint16_t kCatchAllTypeRow = 0xFFFF;

struct TryBlock {
    uint16_t startPc = 0;
    uint16_t endPc = 0;
    uint16_t handlerPc = 0;
    std::vector<uint16_t> typeIndices{kCatchAllTypeRow};
    //Parallel to typeIndices (equal length on the wire; the loader
    //rejects a mismatch) — see the TryBlock comment above.
    std::vector<uint16_t> armDescRowIdxs{};
    uint16_t catchLocalOff = 0;
    //v0.13.23 Task 6 (filters): offset of the clause's `when` filter
    //trampoline — [display copy if captured][expression][OP_FilterResult].
    //The unwinding search arms it between the type hit and the unwind
    //(filterPc 0 = no filter; the trampoline sits past the function's
    //implicit return, so offset 0 is never a real filter entry). The
    //linker carries it through untouched: like the other pc fields it is
    //an absolute in-function offset.
    uint16_t filterPc = 0;
};

//Guard-row test: see kCatchAllTypeRow. The list-level form is shared
//with the VM's handler-table matcher (CatchTypeIndicesMatch).
inline bool IsCatchAllTypeList(const std::vector<uint16_t>& typeIndices) {
    return !typeIndices.empty() && typeIndices[0] == kCatchAllTypeRow;
}
inline bool IsCatchAllRow(const TryBlock& tb) { return IsCatchAllTypeList(tb.typeIndices); }

//Per-record count caps for the loader's corrupt-image early reject
//(before any resize). The wire counts are u16; the cap sits far above
//the largest real table while staying small enough that a resize
//cannot exhaust memory on a hostile header. Shared by every record
//family the loader parses; the writer keeps tables under the same
//ceiling. (v0.13.23: tryBlock/deferredBlock/catch-type counts.)
constexpr uint16_t kMaxPerFunctionRecords = 1024;
constexpr uint16_t kMaxCatchTypesPerClause = 1024;

//v0.13.23 Task 5: one entry per defer-bearing block, emitted by the
//DeferBlockEnter..DeferBlockExit wrapper ([startPc, endPc), half-open
//like TryBlock). The unwinder attributes a frame's pending deferred
//chain to blocks by containing pc (a chain entry's tailPc sits inside
//its block's region — the Go d.sp frame attribution in isomorphic
//form) and runs the crossed blocks innermost-first.
struct DeferredBlock {
    uint32_t startPc = 0;
    uint32_t endPc = 0;
};

//v2.37 (0.16.31 design §3): contract summaries. The .ncu image carries,
//per function, the contract face a verification consumer may trust:
//the full signature spelling, the @requires/@ensures/@invariant
//clauses as canonical quantifier-free expression rows, whether the
//body can block, and the shared-state names the body assigns. The
//block is stamped with an FNV fingerprint over (modulePath, record
//name, signature kinds, bytecode, payload); a stamped-versus-recomputed
//mismatch degrades to present=false at load — the consumer reports an
//unknown call, the image itself still loads.
//
//Rows are the wire's shared spelling between the capture walker
//(SnExpression → rows, producer) and the import-stub rebuilder
//(rows → SnExpression, consumer); both read these definitions so
//neither can drift from the other. A clause outside the subset must
//drop the WHOLE summary (present=false), never a single clause — an
//omitted requires would silently weaken the caller's obligation.
enum : uint8_t {
    SummaryExprIdent = 0,      //text = identifier name
    SummaryExprIntLiteral = 1, //text = decimal literal
    SummaryExprBoolLiteral = 2,//text unused (true/false)
    SummaryExprBinary = 3,     //op = SnBinaryExpr::Operator, children a/b
    SummaryExprUnary = 4,      //op = SnBinaryExpr::Operator (Neg/LogicalNot), child a
    SummaryExprLength = 5,     //child a's array length (.length())
    SummaryExprResult = 6,     //the function's own result (kind, not a
                               //name: a parameter named "result" must
                               //not collide with the result marker)
};
//Clause mode: mirrors SnAssertStmt::Mode positions (Runtime=0 skipped —
//a runtime assert is not a contract face; Requires=1, Ensures=2,
//Verify=3 skipped, Invariant=4; Decreases=5 unsupported in summaries —
//the capture static_asserts the mapping).
enum : uint8_t {
    SummaryModeRequires = 1,
    SummaryModeEnsures = 2,
    SummaryModeInvariant = 4,
};
struct SummaryExprRow {
    uint8_t kind = 0;
    uint8_t op = 0;
    uint32_t a = 0;        //first child row index (kinds 3/4/5)
    uint32_t b = 0;        //second child row index (kind 3)
    std::string text;      //identifier name / decimal literal
};
struct ContractSummaryClause {
    uint8_t mode = 0;
    uint32_t rootIndex = 0;    //the clause expression's root row
    std::vector<SummaryExprRow> rows;
};
struct ContractSummary {
    bool present = false;      //false = absent or degraded at load
    std::string signature;     //full signature spelling (the quadruple's signature)
    std::vector<ContractSummaryClause> clauses;
    bool blocking = false;
    std::vector<std::string> writes;   //shared-state names the body assigns
};

struct CompiledFunction {
    std::string name;
    std::vector<uint8_t> bytecode;
    //v2.36: (pc, line) records by bytecode offset — the function's source positions (LineTable.h).
    std::vector<LineTableEntry> lineTable;
    std::vector<LocalDescriptor> locals;
    uint16_t localsSize = 0;
    uint16_t paramCount = 0;
    uint16_t returnTypeKind = 0;
    uint16_t intrinsicId = INTR_None;    //INTR_None = normal bytecode, else VM intrinsic
    //Phase 9f: native function declaration (`native int f(...);`). No
    //bytecode — OP_CallStatic dispatches by name through the host's
    //native table (VmExecutor::RegisterNative). Body-less by contract.
    bool isNative = false;
    //0.13.1c (v2.18): pure-virtual declaration (`virtual int f(...);`
    //without a body). Signature-only record with empty bytecode —
    //dispatch must find an override; FindMethodByName raises when a
    //lookup lands here (unreachable through the compiler's own output:
    //the instantiation gate refuses abstract classes, so a dispatch
    //winner is always concrete — the flag guards artifacts produced
    //outside compiler invariants). The consumer stub rebuild marks the
    //member NF_Abstract from it, keeping Task 5's on-demand
    //IsAbstractClass()/CollectAbstractObligations working across the
    //import boundary.
    bool isAbstract = false;
    //0.9.10 (v2.4): static member. Static frames carry no __this slot,
    //and name-based instance dispatch (FindMethodByName) must skip
    //these records — static members are a separate namespace.
    bool isStatic = false;
    //v2.16 (ABI v12): instance method — a class/struct/enum member that
    //is not static (the compiler's HasThisReceiver verdict). The frame
    //carries a slot-0 __this receiver, and the native call bridge reads
    //the receiver's heap handle from the call's slot 0 when this is set
    //— a flag, not a name-shape guess, so the method-key convention can
    //evolve without silently disabling receiver reads.
    bool isInstanceMethod = false;
    //0.13.1a (v2.17): generic record — a member of a generic class row
    //or a generic free function. Generic frames carry the instantiation
    //descriptor cell filled at push (receiver head, caller forward, or
    //call-site descriptor row); T operations read it. Non-generic
    //records leave the cell null and pay nothing.
    //v0.13.20 Task 5: this flag now means the OWNER context only —
    //a generic class/interface row member or a generic FREE function.
    //A method with its own type parameters on a NON-generic class must
    //NOT set it: the receiver-head read gate (isGeneric &&
    //isInstanceMethod) would read a plain receiver as an instantiation
    //head. The method-own table lands on methodOwnGeneric below.
    bool isGeneric = false;
    //v0.13.20 Task 5: the method-own parameter table — set for every
    //record declaring its own type parameters (member methods and the
    //generic free functions whose own row re-routes to the frame's
    //second cell). On the wire since v2.36: the linked run's records
    //come from the image alone, and the second-cell resolution gate
    //branches on this flag (ruling R-T5-1 — an in-memory flag left
    //every linked generic-method frame's own cell unfilled).
    bool methodOwnGeneric = false;
    std::vector<std::string> methodOwnTypeParamNames;
    //v2.36 (v0.13.21 Task 9): one conjunction list per parameter on
    //every template row kind.
    TypeParamConstraintLists methodOwnTypeParamConstraints;
    //v2.23: a lambda function record, independent of its synthetic name.
    bool isLambda = false;
    //v2.17: declared type-parameter names (generic records only). The
    //stub rebuild matches these to bind placeholder leaves in
    //signatures, mirroring CompiledClass::typeParamNames.
    std::vector<std::string> typeParamNames;
    //v2.33 (v0.13.19 Task 8): the record's OWN constraint block —
    //filled only for generic FREE functions (the third template row
    //kind; FillGenericRecordMeta's own-parameters arm). Member records
    //of a generic class/interface name the OWNER's parameters and keep
    //this empty; the owner row's block carries the constraints.
    //v2.36 (v0.13.21 Task 9): one conjunction list per parameter.
    TypeParamConstraintLists typeParamConstraints;
    //Option B: per-formal default values. Free functions: size ==
    //paramCount. Methods and constructors: paramCount counts the
    //implicit __this slot (locals[0], isParam), so size == paramCount-1
    //— one entry per written formal, never for 'this'. Formals without
    //defaults carry tag=RTK_Void.
    std::vector<DefaultValueDesc> defaultValues;
    //Phase 9d: try/catch table. Empty for functions without try blocks.
    std::vector<TryBlock> tryBlocks;
    //v0.13.23 Task 5: defer-block region table (see DeferredBlock).
    //Empty for functions without defer statements.
    std::vector<DeferredBlock> deferredBlocks;
    //v1.9 (debugger): source file path this function was compiled from,
    //as recorded by the TU (empty for intrinsics/unknown). Survives the
    //import merge so breakpoints can address imported functions.
    std::string sourceFile;
    //v1.12: true formal types (one per AST formal — methods exclude the
    //implicit this slot, mirroring defaultValues' sizing) and the return
    //type. Empty / NonSerialized entries are "not expressible in the
    //descriptor grammar"; stub reconstruction degrades to the int32
    //placeholder for those, while embed call marshalling defers to the
    //frame-layout locals table (CallMarshalling.h DeclaredParamKind).
    //Intrinsics/builtins carry none (their records are created without
    //the AST capture pass and never become stubs).
    std::vector<ParamTypeDesc> paramTypeDescs;
    TypeDesc returnTypeDesc;
    //K2 slice 5 (v2.8): per-slot root classes for the frame band (see
    //EvalSlotClass). Built by the backend at function finalize: the
    //fixed scratch region (temps + call staging) is Dual, named slots
    //and the return slot take their declared kinds, evalArea slots
    //start None and widen by OR-merged claim classes. Serialized as
    //the function record's trailing field. Empty when the band is
    //empty (native/builtin bandless records); a length that disagrees
    //with localsSize/paramCount makes the GC fall back to the
    //conservative band scan.
    std::vector<uint8_t> evalAreaHandleMask;
    //v2.20 (0.13.8 item 5): the function's declared access (FA_*), the
    //record's trailing wire byte. For FREE (namespace-level) functions
    //this is the only access carrier on the wire; for members the owner
    //row's per-member access tables already exist (the class
    //methodAccess/constructorAccess, the struct ctor table, the enum
    //method table) and this byte mirrors them. FA_Public default keeps
    //records created outside the AST capture pass (intrinsics, test
    //forges) valid.
    uint8_t access = FA_Public;
    //v2.37 (0.16.31 design §3): the function's verification contract
    //face (see ContractSummary above). Written as the record's trailing
    //block, fingerprint-stamped; empty (present=false) on absence or
    //load-time degrade. Only public functions carry one on the wire —
    //non-public faces are invisible to import consumers.
    ContractSummary summary;
};

struct CompiledModule;

//v2.13 (v0.12.6): one runtime-addressed static — mutable class statics,
//runtime-const fields, static locals. Compile-time-folded constants
//occupy no slot (they never materialize at runtime).
struct CompiledStaticSlot {
    std::string name;          //declared name; static locals append "#<n>" to disambiguate same-named sites in one function
    std::string ownerKey;      //class/interface qualified key; owning function key for static locals
    uint8_t ownerKind = 0;     //0 = class, 1 = interface, 2 = static local
    uint8_t isRuntimeConst = 0;
    uint8_t hasInitializer = 0;   //drives D12 init-bit participation
    TypeDesc type;
};

//v2.13 (v0.12.6): per-class declared static field, textual order. The
//consumer stub rebuilds it for cross-module access checks; slotIdx ties
//the field to its module slot (0xFFFF = compile-time-folded constant —
//foldedValue carries it and no slot exists).
struct CompiledStaticField {
    std::string name;
    TypeDesc type;
    uint8_t access = 0;        //FA_*, mirrors CompiledClass::fieldAccess
    bool isConst = false;
    uint16_t slotIdx = 0xFFFF; //0xFFFF = compile-time-folded const (foldedValue); u16 matches the operand width that addresses slots
    DefaultValueDesc foldedValue;
};

struct CompiledClass {
    std::string name;
    uint16_t fieldCount = 0;
    int16_t superClassIdx = -1;
    //v2.12 (v0.12.4 D10): declared const-class marker (own bit — the
    //chain is derivable from superClassIdx). One wire byte after
    //superClassIdx; the consumer stub rebuilds SetConstAggregate() from
    //it, keeping the store gate and copy-on-read seal working against
    //imported const classes.
    bool isConstAggregate = false;
    std::vector<std::string> fieldNames;
    std::vector<uint16_t> fieldTypeKinds;       // RTK_* per field
    std::vector<uint16_t> fieldStructIndices;    // struct index for struct-typed fields, 0xFFFF for non-struct
    std::vector<uint16_t> fieldClassIndices;     // class index for class-typed fields, 0xFFFF for non-class
    std::vector<uint8_t>  fieldAccess;           // FA_* per field
    //0.9.12 (v2.7): OWN-ONLY instance fields — fieldNames/fieldTypeKinds/
    //.../fieldTypeDescs list just the fields this class declares; the
    //full instance layout is derived at runtime by walking superClassIdx
    //base-first (VmClassLayout). A v2.6 image carries the inherited
    //fields too and would double-count them; hence the semantic floor.
    //v1.12: per-field recursive type descriptors (empty entries = not
    //expressible). Survive the import merge (indices remapped). Wire
    //fidelity only — like the struct sibling, no stub-side reader. Built-in
    //classes carry none (no AST capture; no consumer).
    std::vector<TypeDesc> fieldTypeDescs;
    //0.9.12 (v2.7): every member function this class declares — static
    //and instance, in declaration order. The public-static index block
    //of v2.4 is gone: statics ride this table flagged by the parallel
    //access bytes, so a consumer stub rebuilds the complete member
    //surface (instance methods included).
    std::vector<uint16_t> methodIndices;
    //0.9.12 (v2.7): FA_* / virtual-0-1 per method, parallel to
    //methodIndices (size equalities enforced by the loader). The stub
    //rebuilder applies them (NF_Static for static entries, NF_Virtual
    //for virtual entries, declared access for visibility checks).
    std::vector<uint8_t> methodAccess;
    std::vector<uint8_t> methodVirtual;
    //0.9.11 (v2.6): constructor function indices in declaration order —
    //replaces the single constructorIdx (last-wins) record; the
    //cross-unit ownerOrdinal is the index into this vector. Empty = the
    //class has no constructor. Constructors also appear in methodIndices
    //and in the parallel access/virtual arrays (the producer registers
    //every member function once); the stub rebuilder must skip those
    //entries when rebuilding methods and rebuild them from
    //constructorIndices instead, or every constructor becomes a ghost
    //instance method on the consumer side.
    std::vector<uint16_t> constructorIndices;
    //0.9.12 (v2.7): FA_* per constructor, parallel to constructorIndices
    //(size equality enforced by the loader).
    std::vector<uint8_t> constructorAccess;
    //v2.13 (v0.12.6): declared static fields in textual order — the
    //consumer stub rebuilds the static surface from them; slotIdx ties
    //each to the module's staticSlots table.
    std::vector<CompiledStaticField> staticFields;
    //v2.13 (v0.12.6): the class's lazy static-initializer function
    //(0xFFFF = none; u16 = function-index operand width).
    uint16_t staticInitFuncIdx = 0xFFFF;
    //v0.13.1 (D7): the template marker and the declared type-parameter
    //names — a generic declaration registers the one erased row, and
    //this tail is what the consumer stub rebuilds a generic DECLARATION
    //from, so a sourceless package can still be instantiated (the
    //dictionary model's consumer-side shape). Non-template rows carry
    //the defaults.
    bool isTemplate = false;
    std::vector<std::string> typeParamNames;
    //v2.33 (v0.13.19 Task 8): the row's constraint block, dense and
    //index-aligned with typeParamNames when non-empty — the consumer
    //stub rebuild re-creates the declaration's constraints from it, so
    //the instantiation throat re-checks what the producer declared.
    //v2.36 (v0.13.21 Task 9): one conjunction list per parameter.
    TypeParamConstraintLists typeParamConstraints;
    //v2.20 (0.13.8 item 5): the CLASS's declared access (FA_*), the
    //record's trailing wire byte — the consumer stub rebuilds the type
    //declaration's visibility from it (the member tables above carry the
    //members'). FA_Public default keeps records created outside the AST
    //capture pass (intrinsics, test forges) valid.
    uint8_t access = FA_Public;
    //v2.25 (0.13.14 D3): the implements edges, one TypeDesc per edge —
    //a bare interface edge is RTK_Interface (typeIdx = the interface
    //row), an instantiated edge is an RTK_GenericInterfaceInst leaf
    //(open-T argument positions carry RTK_TypeParam with the owning
    //row's ordinal, the D2 ruling). The consumer stub re-creates the
    //AST edge list from them (AddImplements), so the implements
    //contract check and `as` casts survive the .ncu boundary. Written
    //as a u16 count + the descs after the access byte (the record's
    //true tail); carried through the merge remap (RemapTypeDesc per
    //edge). Empty = no edges (the pre-v2.25 shape).
    std::vector<TypeDesc> implementsEdges;
    //v2.27 (0.13.15): the generic-base edge — the superclass's
    //declaration shape when the base is a generic instantiation (an
    //RTK_GenericClassInst leaf anchored on the template row, open-T
    //argument positions as RTK_TypeParam). The erased superClassIdx
    //stays the runtime chain link; the edge is the wire's witness of
    //that link's instantiation shape, and the consumer's stub rebuild
    //re-creates the base expression from it (LinkSuperclassStub).
    //Non-instantiation base = the default desc (empty); the loader
    //refuses a set edge that does not anchor the superClassIdx row.
    TypeDesc superClassEdge;
    //v2.26 (0.13.14): the prelude-mirror marker — this row is a prelude
    //member's declared record riding the image (IsOwnUnit's prelude
    //arm: each prelude unit is a library TU that never generates, so
    //its records ride every project image), NOT the image's own
    //declaration. The consumer's stub builder skips mirror rows: its
    //own prelude injection is the same declaration, and an
    //owner-tagged stub would collide with it in the bare pool. The
    //row itself stays in the wire tables — the runtime needs one row
    //per image and the linker dedups peers by key. Clear for every
    //genuinely-owned row (a user class that merely shares a prelude
    //class name keeps its stub).
    bool isPreludeMirror = false;
};

//0.9.12 (v2.7): one exported interface instance-method signature. The
//interface table previously carried only statics (instance members need
//a receiver the consumer could not build); with the signature on the
//wire a consumer resolves calls on imported interface-typed receivers
//and the implements contract can be checked across modules. Interface
//members are implicitly public and non-virtual (declaration contract),
//so no access/virtual bytes are carried. paramTypeDescs/returnType/
//defaultValues follow the same conventions as CompiledFunction.
struct CompiledInterfaceMethod {
    std::string name;
    uint16_t paramCount = 0;
    std::vector<ParamTypeDesc> paramTypeDescs;
    TypeDesc returnType;
    std::vector<DefaultValueDesc> defaultValues;   //size == paramCount
};

//0.9.10 (v2.4): per-unit interface table. name is the interface's
//qualified key and staticMethodIndices point at its static function
//records.
//0.9.12 (v2.7): instance-method signatures join the record — a consumer
//resolves calls on imported interface-typed receivers and checks the
//implements contract across the module border.
//0.9.10 D3: one exported interface constant. `type` is the declared
//type (scalar or string by the declaration contract); `value` is the
//folded initializer in the same RTK channel as a formal default
//(stringIdx is a producer-side pool index, remapped on merge).
struct CompiledInterfaceConstant {
    std::string name;
    TypeDesc type;
    DefaultValueDesc value;
    //v2.13 (v0.12.6): the constant's module slot when it is a
    //runtime-initialized static const (D11's non-foldable arm); 0xFFFF =
    //compile-time-folded (value carries it, no slot).
    uint16_t slotIdx = 0xFFFF;
};

struct CompiledInterface {
    std::string name;
    std::vector<uint16_t> staticMethodIndices;
    std::vector<CompiledInterfaceConstant> constants;
    //0.9.12 (v2.7): instance-method signatures in declaration order.
    std::vector<CompiledInterfaceMethod> instanceMethods;
    //v2.13 (v0.12.6): the interface's lazy static-initializer function
    //(0xFFFF = none).
    uint16_t staticInitFuncIdx = 0xFFFF;
    //v2.19 (0.13.1c Task 8): the generic-declaration tail, mirroring
    //CompiledClass::isTemplate/typeParamNames — a generic interface
    //registers the one erased template row (its statics compile against
    //T; call sites ride the descriptor), and this tail is what a
    //consumer stub rebuilds a generic DECLARATION from so sourceless
    //packages stay instantiable. Non-template rows carry the defaults.
    bool isTemplate = false;
    std::vector<std::string> typeParamNames;
    //v2.33 (v0.13.19 Task 8): the row's constraint block — mirrors
    //CompiledClass::typeParamConstraints (the interface is the second
    //template row kind; the stub rebuild re-creates the declaration's
    //constraints from it). v2.36: one conjunction list per parameter.
    TypeParamConstraintLists typeParamConstraints;
    //v2.20 (0.13.8 item 5): the INTERFACE's declared access (FA_*), the
    //record's trailing wire byte. Members are implicitly public by the
    //declaration contract (see CompiledInterfaceMethod), so this byte
    //gates only the type name itself. FA_Public default keeps records
    //created outside the AST capture pass (intrinsics, test forges)
    //valid.
    uint8_t access = FA_Public;
};

} // namespace nlang
