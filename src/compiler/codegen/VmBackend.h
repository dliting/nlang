#pragma once
#include "nlang/core/CompiledModule.h"
#include "nlang/core/TypeDesc.h"
#include <nlang/core/BytecodeEmitter.h>
//Kind-immediate opcode encodings incl. BoxTypeTagOfKind (the promoted-
//storage emitters key their box tags through it; v0.13.9 phase 3).
#include "EmitPrimOps.h"
//Intrinsic binding table + package/name projections (compile-time
//declaration metadata; moved compiler-side with the concurrency import
//redesign so pure-compiler link targets resolve).
#include "builder/BindingTable.h"
//Macro-generated per-node-kind Visit methods; VmBackend doubles as the
//accessor (Access overloads below) for emission dispatch.
#include <nlang/compiler/SyntaxNodeVisitor.h>
#include <nlang/compiler/SnArrayTypeToken.h>
//TypeArgDesc — the shared type-argument vocabulary the descriptor
//spelling reads (0.13.1c Task 8: the interface descriptor twin).
#include <nlang/core/TypeArgSpelling.h>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <set>
#include <vector>
#include <string>
#include <utility>
#include <functional>

namespace nlang {

class SnExpression;
class SnField;
class SnStatement;
class SnFunction;
class SnEnumDecl;
class SnInvokeExpr;
class SnClassDecl;
class SnInterfaceDecl;
class SnSubscriptAssignStmt;
class SnStructDecl;
class SnClassField;
class SnFieldExpr;
class SnLiteralExpr;
class SnBinaryExpr;
class SnCastExpr;
class SnAsExpr;
class SnSubscriptExpr;
class SnMemberExpr;
class SnIdentifierExpr;
class SnAssignStmt;
class SnCompoundAssignStmt;
class SnCatchClause;
class Module;

//Phase 9c: forward-declared so EmitBinding/EmitCallArgs can take
//references without including SnExpressions.h (heavy header dep). Full
//type defined in SnExpressions.h.
struct FormalBinding;
//Phase 8e-6 init-list entry; the init-list emitters below hand entries
//to their per-entry helpers. Defined in SnExpressions.h.
struct InitEntry;
//Library declaration index (nlang_langservice); codegen reads stdlib
//signatures from it. Pointer only, never owned.
namespace langservice { class SymbolIndex; struct SymbolInfo; }

//Phase 5: the compile-time module registry (src/compiler/builder/
//ModuleRegistry.h) — the package/qualified-name seam KeyOf spells table
//keys from. Pointer only, never owned.
class ModuleRegistry;
//Compile-time generic instance bookkeeping (the declared templates'
//placeholder and instance tables; nlang/compiler/GenericInstanceRegistry.h).
class GenericInstanceRegistry;

//0.13.13a D-3: the ctor-chain argument snapshot. The two argument-list
//view types differ by owner shape — a new-expression's args carry the
//class-name child, while an invoke's params exclude the postfix callee
//from the view — and every ctor-chain consumer below works on plain
//pointers, so each call site materializes once through this helper
//(pSkip names the class-name child for new-expression args, null
//otherwise).
template <class LIST_T>
inline std::vector<SnExpression*> SnapshotCtorArgs(LIST_T& args,
                                                   SnExpression* pSkip)
{
    std::vector<SnExpression*> snapshot;
    for (auto& arg : args)
        if (&arg != pSkip)
            snapshot.push_back(&arg);
    return snapshot;
}

class VmBackend {
public:
    //0.13.1a Task 5: one erased-container boundary slot's plan — a box
    //crosses the boundary either statically (the receiver's type
    //argument is concrete; `tag` is known) or dynamically (the argument
    //is the calling generic body's own placeholder; the executing
    //frame's descriptor decides via OP_Box_TypeArg/OP_Unbox_TypeArg).
    //The member-call path maps callParamBase slot index to plan. Public:
    //file-local backend records (foreach iterable classification)
    //embed it.
    struct ArgBoxPlan {
        bool needsBox = false;
        bool bDynamic = false;
        uint8_t tag = 0;
        uint8_t dynOrdinal = 0;
        //Record stabilization (v0.13.9 phase ②): List.set/Dict.set
        //value slots suppress EmitBinding's emit-side struct staging
        //copy — the intrinsic copies the value into the element's
        //EXISTING record in place (the old element handle is only
        //knowable at runtime). add keeps the staging copy (position
        //establishment happens at emit time).
        bool suppressStagingCopy = false;
    };

    VmBackend();
    ~VmBackend();

    void OnModuleCreate(Module& module);

    //Write an arbitrary compiled module as this build's .ncu artifact.
    //Phase 6: BuildArtifacts single-file mode saves the ENTRY UNIT IMAGE
    //through here (project mode packs the .npkg instead and never calls
    //this) — the backend's own m_compiledModule is a moved-out husk
    //after GenerateUnits.
    bool WriteModuleArtifact(BuildEnvironment& env,
                             const CompiledModule& module,
                             const std::string& entryKey);

    //Phase 6 per-unit codegen: reset the per-unit tables and select the
    //unit whose members the registration walks will see.
    void BeginUnit(uint32_t unitIdx, const std::string& modulePath);

    //The per-unit registration sequence (builtin classes → structs → classes →
    //array types → enums → functions → member tables → interfaces →
    //enum methods), in the order that lays out the unit's tables. Run
    //for every real unit before its bytecode pass, and by the library
    //shadow registration below (table layout only — no bytecode).
    void RegisterUnitTables(SnNamespace& root);

    //Stage-2 emit gate: rank of the expression's resolved array token,
    //0 when the expression is not array-typed. The temporary ND gates
    //(task 2) reject rank >= 2 until task 4 lands the ND emission.
    static uint8_t EmitGateRankOf(const SnExpression& expr);

    //Declared runtime kind for a type field — the one source local
    //descriptors, field kinds and signature leaves classify through.
    //v0.12.3: placeholder types classify as RTK_TypeParam (T slots;
    //see Types.cpp). Public for unit tests, same as EmitGateRankOf.
    static uint8_t RuntimeTypeKind(SnField* pType);

    //Own-unit test for the per-unit walks (Register.cpp).
    bool IsOwnUnit(const SnField& member) const;
    //Same-build cross-unit callee support: ShadowRegisterUnits runs
    //the per-unit registration sequence over EVERY translation unit
    //once (registration only, no bytecode, no image) and archives each
    //one's function-table map; ProducerIdxOfCrossUnitFunc then reads
    //the authoritative producer-side index for the import record
    //ordinal (nlink single-selects same-name same-arity overloads of
    //inlined library sources and sibling user units alike). 0xFFFF =
    //no archived record.
    void ShadowRegisterUnits(SnNamespace& root);
    uint16_t ProducerIdxOfCrossUnitFunc(const SnFunction& callee);
    //Same-build cross-unit static support, the static-slot mirror of
    //the function archive above: StaticSlotIndexOf replays the
    //producer's staticSlots index for a foreign-unit static field (an
    //inlined library source's class static or interface runtime
    //constant — nodes that carry no wire rider, unlike rebuilt .ncu
    //stubs). 0xFFFF = no archived slot.
    uint16_t ProducerIdxOfCrossUnitStatic(
        const SnClassField& field) const;
    //The one query every rider-gated site asks: the wire rider when the
    //node carries one, else the archive replay above (0xFFFF = neither,
    //the producer folded the constant or owns no slot row). Both call
    //sites route through this so they cannot drift apart again.
    uint16_t EffectiveProducerSlotIdx(const SnClassField& field) const;

    //Cross-unit reference slots (SymbolSlots.hpp): resolve a bound
    //declaration to its unit-local table slot — own declarations via the
    //existing lookups, cross-unit ones via placeholder records + import
    //entries.
    uint32_t FunctionSlotFor(SnFunction& callee);
    //FunctionSlotFor's own-unit arm: table lookup with the dictionary-
    //model clone-to-owner fallback (see Slots.cpp).
    uint32_t OwnFunctionSlotFor(SnFunction& callee);
    uint32_t ClassSlotFor(SnClassDecl& decl);
    //v0.12.6 Task 7 (D11): the interface-table index of an own-unit
    //interface (RegisterInterfaces fills the map) — kind-1 gate
    //operands address the interface owner through it.
    uint16_t InterfaceSlotFor(SnInterfaceDecl& decl);
    uint32_t StructSlotFor(SnStructDecl& decl);
    uint32_t EnumSlotFor(SnEnumDecl& decl);
    //v0.13.21 Task 9 (NCU 2.35): the TypeDesc tier's struct slot for a
    //generic instantiation — the TEMPLATE's row (the consumer rebuilds
    //the instantiation spelling from it), the same anchor doctrine
    //ClassSlotFor's recursion draws for the class family. StructSlotFor
    //keeps returning the shell's own synthesized row: the storage tier
    //(allocation, the nested-field ring, static-slot value boundary)
    //resolves against the per-instantiation layout.
    uint32_t StructTemplateSlotFor(SnStructDecl& decl);
    //v0.13.21 Task 9 (NCU 2.35): the static-slot table's storage-tier
    //desc form. A top-level struct-instantiation leaf re-anchors to
    //RTK_Struct + the shell's own row (the VM's value boundary store
    //and GC routing read the closed row's layout); signature-tier descs
    //keep the template-anchor leaf (the consumer rebuilds the spelling
    //from it) — only the slot table speaks the storage tier. Any other
    //kind passes through unchanged.
    TypeDesc StorageTierTypeDescOf(const TypeDesc& td, SnField* pType);

    //Ctor slot for a class that already has its class slot. 0.9.11 T6
    //invariant: reached only when the resolver recorded no selected ctor
    //for the call — the builtin/generic intrinsic single-ctor shapes and
    //types without any ctor. Own/builtin records carry
    //constructorIndices (the builtin writers; [0] = the intrinsic ctor);
    //the cross-unit AST scan is a defensive dead branch for user types
    //since T6 (their calls always carry an AST selection slotted
    //through FunctionSlotFor). 0xFFFF = no ctor.
    uint16_t CtorSlotFor(SnClassDecl& decl, uint16_t classSlot);

    //Phase 6 per-unit build: one image per unit in unitIdxs (module
    //identity = registry ModulePathOf). Every cross-unit reference in a
    //unit's code lands as a placeholder slot + import record; nothing is
    //baked in. entryKey is the program entry (empty = none) — at most
    //one unit provides it (the merged-namespace front end rejects
    //duplicate top-level names at resolve; the per-unit gate in
    //FindEntryCandidate routes the entry to its owning unit's image).
    struct UnitBuildResult
    {
        std::vector<CompiledModule> units;
        std::string entryKey;
    };
    UnitBuildResult GenerateUnits(SnNamespace& root,
                                  const std::vector<uint32_t>& unitIdxs);

    //v2.37 contract summaries (0.16.31 design §3, S3-8): the per-function
    //DIRECT effect face harvested while its body emits. Blocking is NOT
    //decided here — the intrinsic channel stamps records after the walk
    //of the callee that uses it, so the native/intrinsic reach resolves
    //at FinalizeContractSummaries over this map's own-unit call graph
    //(transitive closure; a later consumer can trust blocking/writes).
    //A function whose body holds an unclassifiable shape (value call,
    //new, ctor without a resolved own target) or a cross-unit callee
    //drops its summary entirely at capture — batch 1 trusts only the
    //single-unit closure (cross-unit callee merge is deferred).
    struct DirectSummaryEffects {
        std::set<std::string> writes;      //shared-state fields assigned
        std::set<SnFunction*> ownCallees;  //resolved own-unit direct callees
        bool nativeCall = false;           //body reached a native/intrinsic face
        bool unclassifiable = false;       //value call / new / opaque shape
    };

    //Own-region record index of a function, or nullptr when the function
    //is not an own-unit member (the capture walk's cross-unit probe —
    //the capture drops a summary whose callee has no own face). The map
    //keys on the non-const pointer (the map's vocabulary).
    const size_t* OwnFuncIndex(SnFunction* fn) const
    {
        const auto it = m_funcIndexMap.find(fn);
        return it == m_funcIndexMap.end() ? nullptr : &it->second;
    }

    //Inject the library declaration index (stdlib/*.n signatures) before
    //GenerateUnits. Codegen reads param/return types from it; the
    //pointer is borrowed, not owned.
    void SetLibraryIndex(const langservice::SymbolIndex* pIndex)
    {
        m_pLibraryIndex = pIndex;
    }

    //Phase 5: the package/qualified-name seam lives on the compile-time
    //registry. Codegen must build the SAME string the resolver shows the
    //user, so it borrows the registry (never owns it; it outlives codegen
    //inside one build). The env pointer is the diagnostic channel:
    //VmBackend has no env of its own, so the entry-point scan and the D5
    //native-package diagnostics need it injected.
    void SetModuleRegistry(const ModuleRegistry* pRegistry,
        BuildEnvironment* pEnv)
    {
        m_pRegistry = pRegistry;
        m_pEnv = pEnv;
    }

    //Phase 5: canonical VM key of a declaration — "<package>.<name>", or
    //the unqualified name when the node carries no owner tag. Every name written
    //into or looked up in the VM tables goes through here, so the spelling
    //cannot drift from what the resolver reports. Requires the registry
    //injected by ModuleBuilder. Defined in Register.cpp.
    std::string KeyOf(const SnField& field) const;

    //--- Emission visitor (2026-09-25 maintainability refactor) ---
    //EmitExpression/EmitStatement are thin entries: they store the emitter
    //and result slot into m_pCurrEmitter/m_resultOffset, then dispatch
    //here through m_EmitVisitor. One overload per node kind; each method
    //snapshots the context members into locals at entry (nested emission
    //rewrites them). Unlisted kinds hit the base-class fallbacks
    //Access(SnExpression&)/Access(SnStatement&) with the same
    //unhandled-kind throw as the pre-refactor chain tails.
    void Access(SnArrayTypeExpr&);   //round-13: type reference reaching codegen = invariant break
    void Access(SnGenericTypeExpr&); //same
    void Access(SnQualifiedTypeExpr&); //same (Phase 4b)
    void Access(SnLiteralExpr&);
    void Access(SnIdentifierExpr&);
    void Access(SnInvokeExpr&);
    void Access(SnOutArgExpr&);      //out argument in value position (pre-existing throw)
    void Access(SnCastExpr&);
    void Access(SnAsExpr&);
    void Access(SnMemberExpr&);
    void Access(SnNameExpr&);
    void Access(SnNewExpr&);
    void Access(SnThisExpr&);
    //v0.13.1 D4: typeName emission — folded spelling via the string
    //pool, bare type parameter via OP_TypeNameArg (the receiver's
    //descriptor), composition instantiations via OP_TypeNameCompose.
    void Access(SnTypeNameExpr&);
    //v0.13.20 Task 10 (spec D-9): default(T) emission — the open arm
    //reads the frame's cell (OP_Default_T, the typeName display
    //remap twin); the concrete arm lowers the documented zero by kind
    //(OP_ConstZero + assign; struct via the decl-storage twin).
    void Access(SnDefaultExpr&);
    //0.13.10 Task 6: a lambda literal binds its anchor display instance
    //and synthetic method (OP_MakeBoundFunc) in value position.
    void Access(SnLambdaExpr&);
    void Access(SnNewArrayExpr&);
    void Access(SnInitListExpr&);
    void Access(SnSubscriptExpr&);
    void Access(SnBinaryExpr&);
    void Access(SnExpression&);      //fallback: unhandled expression kind
    void Access(SnReturnStmt&);
    void Access(SnInvokeStmt&);
    void Access(SnParagraph&);
    void Access(SnLocalDeclStmt&);
    void Access(SnAssignStmt&);
    void Access(SnAssertStmt&);
    void Access(SnCompoundAssignStmt&);
    void Access(SnSubscriptAssignStmt&);
    void Access(SnIfStmt&);
    void Access(SnWhileStmt&);
    void Access(SnDoStmt&);
    void Access(SnForStmt&);
    void Access(SnForeachStmt&);
    void Access(SnBreakStmt&);
    void Access(SnContinueStmt&);
    void Access(SnSwitchStmt&);
    void Access(SnTryStmt&);
    void Access(SnThrowStmt&);
    void Access(SnSuperCallStmt&);
    //v0.13.23 defer: registration emission (staging + tail duplication
    //+ DeferPush) and the defer-bearing block wrap. Declarations live in
    //EmitStmtDefer.cpp.
    void Access(SnDeferStmt&);
    //True when this node's subtree (stopping at lambda boundaries — a
    //lambda body is its own function with its own frame/chain) contains
    //a defer statement. Gates the block Enter/Exit wrap so defer-free
    //blocks pay nothing.
    bool ContainsDefer(SyntaxNode& node);
    //One block's defer bracket: Enter, the body, Exit (drain count 1),
    //and the deferredBlocks region record — spanning Enter through the
    //Exit operand, the contract the unwinding search matches crossing
    //throws and inline tail copies against. Both wrapping shapes (a
    //self-wrapping paragraph, a bare single statement) go through this
    //one site so the region contract cannot drift between them.
    template <typename Body>
    void EmitDeferBracket(BytecodeEmitter& emitter, const Body& body) {
        const uint32_t blockStart =
            static_cast<uint32_t>(emitter.CurrentOffset());
        emitter.Emit(OpCode::OP_DeferBlockEnter);
        ++m_deferBlockDepth;
        body();
        --m_deferBlockDepth;
        emitter.Emit(OpCode::OP_DeferBlockExit);
        emitter.EmitUint16(1);
        m_currFunc->func->deferredBlocks.push_back(
            {blockStart, static_cast<uint32_t>(emitter.CurrentOffset())});
    }
    //Emit one statement as a defer-bearing block when it contains a
    //defer. Bare single-statement bodies (`if (c) defer f();`) get the
    //same block semantics as paragraphs (paragraphs self-wrap inside
    //Access(SnParagraph)); defers at loop/try body positions are
    //paragraph-coerced by the grammar, so they never reach here.
    void EmitDeferBlock(SyntaxNode& stmt, BytecodeEmitter& emitter);
    void Access(SnStatement&);       //fallback: unhandled statement kind
    void Access(SyntaxNode&);        //fallback: non-emissible node (internal error)

    //K2 slice 5: root class for one RTK kind byte (the serialized form
    //the locals table and the return kind arrive in). Public: the class
    //taxonomy is a VM-wide contract — the band mask the emitter packs,
    //the GC root scan's mask consumer and the white-box classification
    //tests all read it; the emit helpers are the only writers.
    static uint8_t EvalSlotClassOfKind(uint8_t rtk);

    //v0.13.9 phase 3 Task 4: true when a bare-identifier descriptor is a
    //reference to scalar/enum/string storage — the OP_LoadRef/
    //OP_StoreRef dereference ops apply to its pair slot. Aggregate-
    //typed references (struct/class/array) never take the dereference
    //arms: their pair slot reads as an ordinary handle slot to the
    //field ops and CopyStructInPlace. Public: consumed from TU-level
    //helpers (the out-spill shape selector) as well as member arms.
    static bool IsDerefRefDescriptor(SnField* pField);

    //Task 8: true when a bare-identifier descriptor is a T& formal of a
    //generic body — NF_Ref with a type-parameter placeholder declared
    //type. The OP_LoadRef_T/OP_StoreRef_T descriptor-dispatched ops
    //apply: the pair's kind resolves at runtime from the frame context.
    bool IsTypeArgRefFormal(SnField* pField);

private:
    //Task 11: the locals-table kind for one & binding's slot — the
    //cell-addressed family (RTK_ByrefCell) when the declared element
    //is scalar/string/enum, the aggregate family (RTK_Byref) otherwise
    //(T& formals included: the element kind is only known per
    //instantiation). Shared by the param and local declarator arms.
    static uint8_t ByrefSlotKindOfType(SnField* evalType);
    //Descriptor kind of one instance field: the captured flavors claim
    //byref/box-shaped cells (both root their heap handle), everything
    //else files under its runtime kind (RegisterClass.cpp).
    static uint16_t InstanceFieldSlotKind(const SnClassField& cf);
    void GenerateFunction(SnFunction& func, size_t funcIdx);
    //GenerateFunction's native arm (split for the 50-line function
    //budget): signature fill via FillNativeFunctionRecord, then the
    //binding-table intrinsic stamp.
    void EmitNativeFunctionRecord(SnFunction& func,
        CompiledFunction& compiledFunc);
    //GenerateFunction's abstract arm (0.13.1c): signature-only record
    //via FillAbstractFunctionRecord; no binding-table stamp.
    void EmitAbstractFunctionRecord(SnFunction& func,
        CompiledFunction& compiledFunc);
    //GenerateFunction's body-less dispatch (native vs abstract).
    void EmitBodylessFunctionRecord(SnFunction& func,
        CompiledFunction& compiledFunc);
    //EmitNativeFunctionRecord's stamping tail (binding table, §4.5).
    void StampIntrinsicChannel(SnFunction& func,
        CompiledFunction& compiledFunc);    //StampIntrinsicChannel's owner resolution (context walk, with the
    //declared-generic instance-copy arm resolving through the template).
    uint32_t IntrinsicChannelOwnerOf(const SnFunction& func) const;

    //v0.12.6 lazy static initialization (spec §6.2): gate+call prefix
    //for a first-active-use site. Emits nothing when the class needs no
    //initializer. EmitStaticFieldGate is the field-bound convenience
    //the static access arms call (gate the DECLARING class, D4; an
    //interface parent routes to the interface gate, D11).
    void EmitClassInitGate(SnClassDecl& decl, BytecodeEmitter& emitter);
    void EmitInterfaceInitGate(SnInterfaceDecl& decl,
                               BytecodeEmitter& emitter);
    void EmitStaticFieldGate(SnField* field, BytecodeEmitter& emitter);
    //GenerateFunction's static-init arm plus its protocol body (super
    //gate inside the try, assignments, catch-all Fail+Rethrow, Done).
    //The interface flavor is the same protocol with kind=1 and no
    //super chain (Task 7, D11).
    void GenerateStaticInitFunction(SnFunction& func, size_t funcIdx);
    void EmitStaticInitBody(SnClassDecl& decl, SnFunction& func,
        BytecodeEmitter& emitter);
    void EmitInterfaceStaticInitBody(SnInterfaceDecl& decl, SnFunction& func,
        BytecodeEmitter& emitter);
    //Shared protocol core of the two bodies above (Fail/Done carry the
    //owner index and kind; the super gate is classes-only).
    void EmitStaticInitProtocolBody(uint16_t ownerIdx, uint16_t kind,
        SnFunction& func, SnClassDecl* super, BytecodeEmitter& emitter);

    //v0.12.6 Task 7 (spec §8): static locals. Registration runs at the
    //declaration statement (one module slot per declarator, ownerKind=2,
    //no frame slot); the decomposed init assign (NF_Generated) emits the
    //once-guard below; every later read/store is a plain static-slot
    //access (the declaration is lexically upstream of all uses).
    void RegisterStaticLocalDeclarators(SnLocalDeclStmt& decl,
        SnField* evalType);
    //One non-static declarator's storage (split for the 50-line
    //function budget): slot allocation plus the kind-specific creation
    //opcodes; returns the slot offset.
    uint16_t EmitLocalDeclaratorStorage(SnLocalDeclStmt& decl,
        const SnLocalDeclStmt::LocalDecl& local, SnField* evalType,
        BytecodeEmitter& emitter);
    //The struct-typed declarator's OP_AllocStruct tail.
    void EmitStructDeclStorage(uint16_t offset, SnField& evalType,
        BytecodeEmitter& emitter);
    void EmitStaticLocalInitSequence(SnAssignStmt& assign, uint16_t slotIdx,
        BytecodeEmitter& emitter);

    //pResult reload before any accumulator-reading opcode (the cast_f2i
    //quirk and the "s" + (a+b) dedup bug — see the definition comment in
    //EmitCall.cpp). Consumed by every emission path.
    static void EmitPResultRefresh(BytecodeEmitter& emitter, uint16_t slot);

    //v0.13.9 phase 3 Task 4 — promoted reference storage (definitions in
    //EmitStmtRef.cpp). A promoted local/param's frame slot holds the
    //pair (boxed-record handle, ...) instead of a bare value; reads and
    //writes ride the payload cells at BYTE offset kHeapCellBytes inside
    //the box (the box tag lives in cell 0). All helpers take the
    //emission context as parameters (nested emission overwrites
    //m_pCurrEmitter/m_resultOffset). The box's type tag comes from the
    //existing BoxTypeTagOfKind (EmitPrimOps.h).
    //Prologue for a promoted value formal: wraps the raw argument (still
    //in the frame slot) into a fresh boxed record and rewrites the slot
    //to the pair. Emitted before the body in EmitBodyAndImplicitReturn.
    void EmitPromotedParamPrologue(SnFunction& func,
        BytecodeEmitter& emitter);
    //Wrap the raw value already in the slot into a fresh box
    //(VarLocal; Box; Assign) - shared tail of the promoted-formal
    //prologue and the promoted foreach iteration store.
    void EmitPromotedValueWrap(uint16_t slot, NodeKind typeKind,
        BytecodeEmitter& emitter);
    //The decomposed `r = init` binding store (assign carries
    //NF_Generated): point the reference slot at its target storage.
    void EmitRefBindInit(SnAssignStmt& assign, uint16_t offset,
        BytecodeEmitter& emitter);
    //v0.13.9 phase 3 Task 5: build the (base record, cell) byref pair
    //for one bindable expression — the &-formal argument arm and the
    //&-binding initializer arm share it (spec §3.9, one MakeRef
    //judgment). Arms: identifier (pair copy / RefOfPromoted /
    //RefOfLocal), member chain (the field-shape throat of Task 13),
    //subscript (RefOfElement / RefOfElementN), rvalue (fresh temporary
    //record; writes lost). Definitions in EmitExprRef.cpp.
    void EmitMakeRef(uint16_t dstOffset, SnExpression& expr,
        BytecodeEmitter& emitter);
    void EmitMakeRefOfIdentifier(uint16_t dstOffset,
        SnIdentifierExpr& idExpr, BytecodeEmitter& emitter);
    //Compile-time cell offset of one field within its owner record
    //(the field ops' byte offsets mapped to heap cells). Struct owners
    //carry the quota-driven offsets of the row table (v0.13.21 Task 2);
    //class owners keep the uniform 2-cell stride.
    int RefFieldCellOffset(SyntaxNode& ownerDecl, SnField& field);
    //Task 13: the pair-shape ruling for binding one field — ONE throat
    //both field-bind sites route through (the ThisField arm and the
    //member-chain final hop), so the struct/identity deref can never
    //drift between sites again. pType is the final hop's USE-SITE type
    //node; cellOff is in heap cells (the pair convention); loadOperand
    //is the Record/Handle arms' OP_LoadField operand (the field
    //ordinal for a struct-record receiver, the byte offset for a class
    //receiver — v0.13.21 Task 2).
    enum class FieldRefShape { Cell, Record, Handle, Descriptor };
    FieldRefShape ShapeOfFieldBind(const SyntaxNode* pType);
    void EmitFieldRefBind(const SyntaxNode* pType, uint16_t dstOffset,
        uint16_t baseSlot, int cellOff, int loadOperand,
        uint16_t scratchSlot, BytecodeEmitter& emitter);
    //v0.13.21 Task 2: the OP_LoadField operand of a ref-bind deref —
    //the field ordinal for a struct-record receiver (the VM resolves
    //it through the row's layout table), the flattened byte offset for
    //a class receiver (generated displays included). The uniform-phase
    //halving is gone — compacted cell offsets are not 2*ordinal.
    int StructAwareLoadOperand(SyntaxNode& ownerDecl, SnField& field);
    //Collect a member chain final-hop-first; returns the root expression.
    SnExpression* CollectMemberChain(SnMemberExpr& member,
        std::vector<SnField*>& chain);
    void EmitMakeRefOfMemberChain(uint16_t dstOffset,
        SnMemberExpr& member, BytecodeEmitter& emitter);
    //Task 6: member-call shape in a & context — &-returning class
    //methods pass the raw pair through; builtin container get shares
    //the subscript core; everything else is the rvalue contract.
    void EmitMakeRefOfMemberCall(uint16_t dstOffset,
        SnMemberExpr& member, BytecodeEmitter& emitter);
    //Task 6: &-returning invoke — the raw (record, cell) pair stages
    //straight into the destination.
    void EmitMakeRefOfInvoke(uint16_t dstOffset,
        SnInvokeExpr& invoke, BytecodeEmitter& emitter);
    void EmitMakeRefOfSubscript(uint16_t dstOffset,
        SnSubscriptExpr& sub, BytecodeEmitter& emitter);
    //Task 6: the container & read core shared by subscript sugar and
    //the explicit .get(i) spelling — get() staging plus pair-build
    //(primitive elements name the boxed payload cell, struct/class
    //elements name the element record).
    void EmitMakeRefOfContainerGet(uint16_t dstOffset,
        SnExpression& receiver, SnExpression& index,
        BytecodeEmitter& emitter);
    void EmitMakeRefOfRvalue(uint16_t dstOffset,
        SnExpression& expr, BytecodeEmitter& emitter);
    //Task 6: the value-side deref kind byte for a &-returning callee —
    //kNoRefDeref when no normalization is needed (non-ref callees;
    //struct/class/array returns: the pair's low half IS the record
    //handle every value consumer reads). Scalar/string/enum returns
    //name the payload tag OP_LoadRef derefs, valid on any bindable
    //pair — not just the promoted-box pairs OP_Unbox accepts.
    //Task 8: the sentinel is 0xFF (BoxTypeTagOfKind's "not a boxable
    //kind" convention) — RTK_Int32 is 0, so a 0 sentinel silently
    //dropped the int/enum &-return normalization.
    static constexpr uint8_t kNoRefDeref = 0xFF;
    uint8_t RefReturnDerefKind(SnFunction* pCallee);
    //In-place dereference of a pair already parked in a frame slot:
    //OP_LoadRef with dst==src (safe — the executor captures the pair
    //before copying the payload cells).
    void EmitRefDerefInPlace(uint8_t derefKind, uint16_t slot,
        BytecodeEmitter& emitter);
    //Write-through store to a promoted local's payload.
    void EmitPromotedAssignBareLocal(SnAssignStmt& assign,
        SnField* pLeftField, uint16_t offset, BytecodeEmitter& emitter);
    //Write-through store through a reference slot (bound or rvalue
    //temporary): the tagged StoreRef, not a slot assign.
    void EmitRefAssignBareLocal(SnAssignStmt& assign, SnField* pLeftField,
        uint16_t offset, BytecodeEmitter& emitter);
    //Task 8: user store through a T& formal in a generic body — the
    //kind-aware OP_StoreRef_T (the body is template-shared, so the
    //store's kind resolves from the frame's instantiation descriptor).
    void EmitRefTypeArgAssignBareLocal(SnAssignStmt& assign,
        SnField* pLeftField, uint16_t offset, BytecodeEmitter& emitter);
    struct BareIdTarget;   //fwd decl — defined below; EmitRefLocalRead uses it early
    //Activation-time box for one promoted declarator (the type-default
    //payload; the decomposed init assign overwrites it).
    void EmitPromotedDeclStorage(uint16_t offset, SnField* evalType,
        BytecodeEmitter& emitter);
    //Identifier read arm for promoted/reference locals: emits the
    //payload or dereference read and returns true; false leaves the
    //caller on the plain 8-byte copy (aggregate-typed references).
    bool EmitRefLocalRead(SnField* field, const BareIdTarget& target,
        uint16_t resultOffset, BytecodeEmitter& emitter);
    //Compound read-modify-write through promoted/reference local
    //storage (old value + RHS in an exclusive EvalAreaClaim(2)).
    void EmitCompoundRefLocal(SnCompoundAssignStmt& ca, SnField* field,
        const BareIdTarget& target, int op, BytecodeEmitter& emitter);

    //--- Lambda capture emission (0.13.10 Task 6) — EmitCapture.cpp ---
    //True while emitting inside a $lambda_N synthetic frame (the current
    //class is a generated display class). Locals resolve local 0 = the
    //anchor display instance; "this" reads the anchor's "$this" field.
    bool InSyntheticCaptureFrame() const;
    //Load the implicit receiver into a slot: the this-override slot when
    //one is active, local 0 in a synthetic frame, otherwise the frame's
    //implicit this slot (with a null check — same contract as a ThisField
    //read).
    void EmitReceiverLoad(uint16_t dstOffset, BytecodeEmitter& emitter);
    //Load the record that physically holds a captured field's storage:
    //the display instance slot for DisplayField (hops 0 = itself), or
    //local 0 chased through `outerHops` "$outer" fields for
    //CaptureField. A promoted capture chases one more level — the
    //field cell holds the box handle, and the box payload is the
    //storage — so downstream flavor arms address a single base.
    void EmitCaptureCellLoad(uint16_t dstOffset, const BareIdTarget& target,
        SnField* pField, BytecodeEmitter& emitter);
    //Store a value (already in valueSlot) into a captured field's cell:
    //struct-typed captures copy in place into the born record, everything
    //else is an 8-byte cell store. Pair/box flavors must not come here.
    void EmitCaptureCellStore(SnField* pDisplayField, int fieldOff,
        uint16_t cellOwnerSlot, uint16_t valueSlot,
        BytecodeEmitter& emitter);
    //Identifier read through captured storage (value / promoted / ref).
    void EmitCapturedRead(SnField* field, const BareIdTarget& target,
        uint16_t resultOffset, BytecodeEmitter& emitter);
    //Plain assign through captured storage. The NF_Generated binding-init
    //assign stages the ref pair into the field; flavors otherwise mirror
    //the local promoted/ref/value assign shapes. (EmitCaptureStorage.cpp.)
    void EmitCapturedAssign(SnAssignStmt& assign, SnField* field,
        const BareIdTarget& target, BytecodeEmitter& emitter);
    //Compound read-modify-write through captured storage
    //(EvalAreaClaim(3) — the walker's uniform compound charge).
    void EmitCapturedCompound(SnCompoundAssignStmt& ca, SnField* field,
        const BareIdTarget& target, int op, BytecodeEmitter& emitter);
    //Frame prologue halves: allocate + construct one display instance per
    //marked paragraph in the body subtree (uniform rule, body root
    //included), then copy captured formals from their frame slots into
    //the display fields. (EmitCapture.cpp.)
    void EmitCaptureDisplayPrologue(SnParagraph& body, BytecodeEmitter& emitter);
    //Construct one display instance into its frame slot — the shared
    //recipe behind the frame prologue and the loop activation.
    void EmitDisplayConstruct(SnClassDecl& cls, uint16_t displaySlot,
        BytecodeEmitter& emitter);
    //Loop-body display activation for Task 9: allocate the displays owned
    //by one iteration, optionally carrying the previous loop-head fields
    //through an eval-area claim (the two carry halves emit around the
    //construct).
    void EmitLoopDisplayActivation(SnParagraph& loopBody,
        bool linkPrevious, BytecodeEmitter& emitter);
    void EmitDisplayHeadCarryIn(SnParagraph& loopBody, uint16_t claimBase,
        BytecodeEmitter& emitter);
    void EmitDisplayHeadCarryOut(SnParagraph& loopBody, uint16_t claimBase,
        BytecodeEmitter& emitter);
    void EmitLoopDisplayHeadCopies(SnParagraph& loopBody,
        BytecodeEmitter& emitter);
    //True when any captured loop head stores through the struct-aware
    //tail during the activation window (EmitStructAwareStoreField's
    //claim(1)): value-flavor struct heads only — reference heads keep
    //the plain pair copy and promotion never applies to structs. The
    //frame-size walkers mirror the claim with this predicate.
    bool LoopHeadUsesStructTail(SnParagraph& loopBody) const;
    //One display instance's "$outer" field init (the parent display slot
    //or the frame-boundary local 0).
    void EmitDisplayOuterInit(uint16_t displaySlot, int outerOff,
        SnClassDecl& cls, BytecodeEmitter& emitter);
    void EmitCapturedFormalCopies(SnFunction& func, BytecodeEmitter& emitter);
    //One captured formal's prologue copy — one flavor dispatch.
    void EmitCapturedFormalCopy(SnFormalParam& param,
        BytecodeEmitter& emitter);
    //The flavor-dispatched store of one captured value (dstSlot's field
    //at fieldOff takes frame slot srcSlot's value), dispatching on the
    //capture flavor the display field's flags carry — shared by the
    //prologue's formal copies and the call-site snapshot fill
    //(EmitCaptureFrame.cpp).
    void EmitCapturedFieldStore(SnField& field, uint16_t dstSlot,
        uint16_t fieldOff, uint16_t srcSlot, BytecodeEmitter& emitter);
    //D-1 (0.13.13a): the lambda literal at a formal's default-value
    //root — its display's one construction point, at the call site
    //(EmitCaptureFrame.cpp).
    void EmitCallSiteLambdaHandle(SnClassDecl& display,
        SnFunction& method, BytecodeEmitter& emitter,
        uint16_t resultOffset);
    //One call-site display's member fill from the call site's override
    //bindings ("$this" and the snapshot fields).
    void EmitCallSiteSnapshotMembers(SnClassDecl& display,
        uint16_t resultOffset, BytecodeEmitter& emitter);
    //I2: a captured catch variable's handler-entry copy — the runtime
    //lands the caught exception in the clause's frame slot, and this
    //bridges that slot into the display field before any handler
    //statement (the formal-copy analog; the value lands by protocol,
    //not by an argument register). (EmitCaptureFrame.cpp.)
    void EmitCatchVarDisplayCopy(SnCatchClause& catchClause,
        uint16_t catchOff, BytecodeEmitter& emitter);
    //Binding-order step 2: NF_Captured fields. A display class's local
    //slot wins (the instance lives in this frame); otherwise hop-walk the
    //synthetic frame's "$outer" chain to the owning display. NotFound on
    //a captured name is an invariant break.
    BareIdTarget DisplayFieldOfCaptured(SnField* field);
    //The delegate callee's handle load, one arm per resolved storage
    //kind (EmitExprCore.cpp).
    void EmitDelegateCalleeLoad(const SnInvokeExpr& invoke,
                                const BareIdTarget& target,
                                uint16_t calleeSlot,
                                BytecodeEmitter& emitter);
    //The display field behind a captured descriptor — the resolver
    //stamped both halves (NF_Captured on the descriptor, the field
    //pointer beside the ownership list). A null here is an invariant
    //break. Shared by the capture emission TUs.
    static SnClassField* CapturedDisplayFieldOf(SnField* field);
    //A captured descriptor reads/writes through display storage — the
    //walker claim shapes and the emission dispatch share this predicate
    //so their +1 claim cannot drift from the dispatch decision. Two
    //stamps route there: the ordinary NF_Captured redirect, and the
    //0.13.13a D-1 call-site snapshot — the default lambda's display
    //field mirrors the host formal and the same DisplayField pointer
    //is published beside the descriptor (first-set-wins), the
    //walker-visible trace of the CaptureSource link the synthetic
    //frame's reference resolves through. In the host's own frame a
    //snapshot-captured name still answers from its slot, so the
    //predicate over-approximates there: reserving a slot the emission
    //never claims is safe, only under-reserving trips the drift check.
    static bool IsCapturedField(const SnField* pField);

    //--- Captured-storage mutation arms — EmitCaptureStorage.cpp ---
    //Reference-typed capture store-through: re-stage the pair out of the
    //field cell into the scratch record slot (the read-modify-write's
    //in-place deref consumed the staged pair), then the tagged
    //store-through. Shared by the plain assign and the compound
    //store-back so their pair staging cannot drift.
    void EmitCapturedRefStore(SnClassField& displayField,
        int fieldOff, uint16_t recordSlot, uint16_t valueSlot,
        BytecodeEmitter& emitter);
    //Old-value read of a captured compound: the chased record sits in
    //cellSlot; the flavor dispatch stages the old value (the deref
    //flavors in place over the staged pair).
    void EmitCapturedOldValueRead(SnClassField* pDisplayField,
        const BareIdTarget& target, uint16_t cellSlot,
        uint16_t oldValSlot, BytecodeEmitter& emitter);
    //Reference-binding MakeRef over chased display storage (the
    //DisplayField/CaptureField arm of EmitMakeRefOfIdentifier).
    void EmitCapturedMakeRef(uint16_t dstOffset, SnIdentifierExpr& idExpr,
        const BareIdTarget& target, BytecodeEmitter& emitter);
    //A captured declarator owns no frame slot — the display field IS the
    //storage; a promoted capture writes its activation box into the
    //field cell. True when the declarator was captured.
    bool EmitCapturedDeclaratorStorage(SnField* pDeclNode,
        SnField* evalType, BytecodeEmitter& emitter);

    //Shared shape predicates, consumed by both the emission members and
    //the frame-size walkers (Walkers*.cpp) so the dispatch
    //decision cannot drift between codegen and walkers.
    static bool IsContainerSubscript(SnExpression& baseExpr);
    static bool IsDelegateInvoke(const SnInvokeExpr& invoke);

    //Task 8: the func<...> key behind a delegate slot (the local/field's
    //declared type) — null when the slot is not a func-typed value. The
    //key's GenericRefFlags carry the & marks: [0] the return slot,
    //[i+1] the argument positions.
    static SnClassDecl* DelegateFuncTypeOfField(const SnField* pSlot);
    //v0.13.13a D-3: the func<...> key behind either delegate-call
    //shape — the postfix shape carries it on the callee expression's
    //EvalDataType (the resolver admitted the shape through
    //IsFuncTypeDecl), the named shape on its value field. Shared by
    //emission and the walkers so the key lookup cannot miss a shape.
    static SnClassDecl* DelegateFuncTypeOfInvoke(const SnInvokeExpr& invoke);
    //Any & mark on the key's ARGUMENT positions — gates the walker's
    //MakeRef charge and the argument-side pair staging.
    static bool DelegateKeyHasRefArg(const SnInvokeExpr& invoke);
    //The key's RETURN & mark (refFlags[0]) — gates the &-context
    //staging of a delegate invoke (raw pair, MakeRef contract).
    static bool DelegateKeyHasRefReturn(const SnInvokeExpr& invoke);
    //Value-side return normalization tag for a delegate key: refFlags[0]
    //set with a scalar/string/enum return slot names the OP_LoadRef tag;
    //struct/identity & returns and plain keys return 0 (raw pass-through
    //per the offset-0-pair convention).
    static uint8_t DelegateReturnDerefKind(const SnClassDecl* pFuncType);

    //Flattened member-field offset helpers (definitions live in
    //FieldOffsets.cpp), shared by the member-read, assign-store,
    //and new-expression emitters across emission TUs. Non-static: the
    //handle-class skip consults the owner via the registry, the same
    //predicate CollectOwnClassFields inserts the hidden __handle with.
    static int FindFieldOffset(SnStructDecl& structDecl,
                               const std::string& fieldName);
    //v0.13.21 Task 1: the struct field-op operand — the declaration
    //ordinal the VM resolves through the row layout table (struct
    //slots); byte offsets remain the contract of FindFieldOffset's
    //consumers (byref cell pairs, the Task 2 layout engine).
    static int FindFieldOrdinal(SnStructDecl& structDecl,
                                 const std::string& fieldName);
    //v0.13.21 Task 1: the field-op operand of an implicit this.<field>
    //access — the declaration ordinal for a struct owner's record,
    //the flattened byte offset for class owners. Every ThisField
    //dispatch site routes through it.
    int ThisFieldOperandOf(const BareIdTarget& target, SnField* field);
    int FindClassFieldOffset(SnClassDecl& classDecl,
                             const std::string& fieldName);
    //FindClassFieldOffset arm: one ancestor in the root→parent walk —
    //returns the field offset when the field lives there, else -1; `off`
    //always advances past that ancestor's data fields.
    int ClassAncestorFieldOffset(SnClassDecl& ancestor,
                                 const std::string& fieldName,
                                 uint16_t& off);
    //v0.12.6 D14: the declared-type companion of FindClassFieldOffset —
    //same root→parent→own search (statics skipped); returns the field's
    //declared type node or null. The store sites consult it for the
    //struct deep-copy decision (manual 4.7.4).
    SnField* FindClassFieldDecl(SnClassDecl& classDecl,
                                const std::string& fieldName);
    //0.13.13a D-1 review round 1: the identity-keyed companion of
    //FindClassFieldOffset for generated display classes. A call-site
    //display can hold two members of the same simple name (a host
    //formal's snapshot cell beside a same-named body local's capture
    //mirror), which the name walk aliases onto the first cell. The
    //offset arithmetic is FindClassFieldOffset's own; generated displays
    //have no superclass and no handle slot, so the walk covers the
    //class's own instance fields. A miss returns -1 like the name-keyed
    //family (the callers assert).
    int FindDisplayFieldOffset(SnClassDecl& display,
                               const SnClassField& field);
    //0.9.11 D2: generalized to struct fields — returns the owning type
    //decl (SnClassDecl or SnStructDecl) for a member field of either,
    //null otherwise; the caller dispatches the offset helper by the
    //field's kind.
    static SnField* OwningTypeOfMemberField(SnField* pField);
    //v0.13.19 Task 4 (spec D-4): the compile-time layout face of a member
    //receiver. A constrained type-parameter placeholder carries no
    //members of its own; the nominal constraint target's flattened
    //layout is the face the argument-point check guarantees the actual
    //argument descends from, so every member-face consumer — the typed
    //read dispatch throat (field loads, method dispatch), the &-return
    //storage-shape gate, the plain field store and the compound-assign
    //offsets — solves on the substituted target. Every other receiver
    //type — a real class, a struct, an instantiation, an unconstrained
    //or family-constrained placeholder — passes through unchanged (the
    //unconstrained shape is pinned byte-identical by the err legs; the
    //resolver refuses those member uses first).
    SnField* ConstraintLayoutOfClassReceiver(SnField* pType);

    //--- Member-expression emission helpers (definitions in
    //EmitExprMember*.cpp, split by responsibility: reads and
    //properties in EmitExprMember.cpp, the method-call family
    //in EmitExprMemberCall.cpp, the string-method/toString
    //family in EmitExprMemberString.cpp). Like every Access
    //helper they
    //take the emission context (emitter + resultOffset) as parameters:
    //m_pCurrEmitter/m_resultOffset are overwritten by nested emission
    //and must never be read inside a helper.

    //Access(SnMemberExpr&) dispatch phases, in evaluation order; each
    //bool phase returns true when it emitted the expression.
    bool EmitMemberHeaderDispatch(SnMemberExpr& member, SnField* field,
                                  BytecodeEmitter& emitter,
                                  uint16_t resultOffset);
    //Compile-time constant reads: enum member and (0.9.10 D3) interface
    //constant. Both fan out to an inline literal with no receiver.
    bool EmitMemberConstantRead(SnField* field, BytecodeEmitter& emitter,
                                uint16_t resultOffset);
    //0.9.10 D3: interface constant literal — the initializer is folded
    //at the use site into a Const* op writing pResult (the caller
    //assigns it to the result slot, like the enum-member arm).
    //v0.12.6: serves interface constants AND compile-time-folded class
    //static consts — the same inline-literal emission for both forms.
    void EmitFoldedConstantRead(SnClassField& field,
                                BytecodeEmitter& emitter);
    bool EmitMemberBuiltinDispatch(SnMemberExpr& member,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset);
    //0.9.10: type-name-qualified static call (Util.twice(21), I.stat()).
    bool EmitMemberStaticCall(SnMemberExpr& member,
                              BytecodeEmitter& emitter,
                              uint16_t resultOffset);
    //Delegate flavor of the receiverless static call — the callee bound
    //to a func-typed static field (Cfg.dbl(21)); handle straight off the
    //module slot, no receiver. (EmitExprMemberStatic.cpp.)
    bool EmitMemberStaticDelegateCall(SnInvokeExpr& invoke,
                                      BytecodeEmitter& emitter,
                                      uint16_t resultOffset);
    //0.13.1a Task 2: an inferred template-row static — the resolver
    //bound a created instantiation's clone member; the frame descriptor
    //cell rides OP_CallStatic's operand (OP_CallMethodDirect has none).
    void EmitInferredTemplateRowStaticCall(SnInvokeExpr& invoke,
                                           SnFunction& callee,
                                           BytecodeEmitter& emitter,
                                           uint16_t resultOffset);
    //0.12.6: type-name-qualified static field read (Counter.total, the
    //D4 inherited Derived.tag). Keyed on the bound field, never the
    //receiver — the receiver names a type and has no value to emit.
    bool EmitMemberStaticFieldRead(SnMemberExpr& member, SnField* field,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset);
    //Static face on a builtin generic type name (Future.selectAny):
    //no receiver — args stage from claim slot 0 and dispatch straight
    //to OP_CallIntrinsic (the face table's row carries the id).
    bool EmitMemberStaticFaceCall(SnMemberExpr& member,
                                  BytecodeEmitter& emitter,
                                  uint16_t resultOffset);
    bool EmitMemberTypedReceiverDispatch(SnMemberExpr& member,
                                         SnField* outerType,
                                         BytecodeEmitter& emitter,
                                         uint16_t resultOffset,
                                         bool bRawRefResult = false);
    //Struct-receiver member emission: field read, or delegate invoke on
    //a func-typed field (structs have no methods — a non-delegate invoke
    //here is an internal error, not a silent no-op).
    void EmitStructMemberAccess(SnMemberExpr& member,
                                SnStructDecl& structDecl,
                                BytecodeEmitter& emitter,
                                uint16_t resultOffset,
                                bool bRawRefResult);
    void EmitMemberStringMethodTail(SnMemberExpr& member, SnFieldExpr* inner,
                                    SnField* outerType,
                                    BytecodeEmitter& emitter,
                                    uint16_t resultOffset);
    //Field read tails: field-operand lookup + OP_LoadField into
    //resultOffset (arr[i].field arrives through the typed dispatch
    //like pt.x — the receiver expression is the subscript, its type
    //the element type). Struct receivers carry the declaration
    //ordinal (v0.13.21 Task 1); class receivers keep byte offsets.
    void EmitStructFieldLoad(SnStructDecl& structDecl,
                             const std::string& fieldName,
                             BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitClassFieldLoad(SnClassDecl& classDecl,
                            const std::string& fieldName,
                            BytecodeEmitter& emitter, uint16_t resultOffset);
    //v0.12.4 D5: copy-on-read seal — after a field load, when the field
    //is declared by a const aggregate and typed as a List/Dict
    //instantiation, emit the copy intrinsic over the loaded handle so
    //the read yields a fresh container (method calls and subscript
    //stores through the read mutate the copy). No walker change: the
    //sequence claims no eval-area slots (the zero-arg receiver-intrinsic
    //shape, string getHashCode family). Definition in EmitExprMember.cpp.
    void EmitSealedFieldCopyIfNeeded(SnField* pField,
                                     BytecodeEmitter& emitter,
                                     uint16_t resultOffset);
    //Array length() builtin method.
    bool EmitMemberArrayRankMethod(SnMemberExpr& member,
        BytecodeEmitter& emitter, uint16_t resultOffset);
    bool EmitMemberArrayShapeMethod(SnMemberExpr& member,
        BytecodeEmitter& emitter, uint16_t resultOffset);
    bool EmitMemberArrayLengthMethod(SnMemberExpr& member,
                                     BytecodeEmitter& emitter,
                                     uint16_t resultOffset);
    //v0.12.7: Array protocol methods equals(Object)/getHashCode() —
    //identity semantics via the Object protocol intrinsics, staged in
    //the string protocol-call shape. Definition in
    //EmitExprMemberArray.cpp.
    bool EmitMemberArrayProtocolMethod(SnMemberExpr& member,
                                       BytecodeEmitter& emitter,
                                       uint16_t resultOffset);
    //v0.12.7 Task 3: boundary rank check — an annotated target (interned
    //token) receiving an unannotated array value (the Array<E> spelling)
    //verifies the record's rank at the assign/argument/return boundaries.
    //Emits OP_CheckArrayRank in place on the staged slot; no-op when the
    //target is not an annotated token or the value already carries the
    //annotation (same-rank annotated flow is compile-checked, mismatched
    //annotated flow is a compile error). Definition in EmitArrayBoundary.cpp.
    void EmitArrayRankBoundary(const SnField* targetType,
                               const SnExpression* pSource,
                               uint16_t slot, BytecodeEmitter& emitter);
    //v0.12.7 Task 5: the Object→array downcast (`o as int[]`) — registers
    //the target's array type and emits OP_CheckArrayType in place on the
    //staged slot. False = the target is not an array token (the caller
    //falls through to the class OP_CheckCast arm). Definition in
    //EmitArrayBoundary.cpp.
    bool EmitAsArrayDowncastOp(const SnField* targetType, uint16_t slot,
                               BytecodeEmitter& emitter);
    //Bound method reference in value position (c.foo) — func handle.
    void EmitMemberFuncHandleRef(SnMemberExpr& member, SnField* field,
                                 BytecodeEmitter& emitter,
                                 uint16_t resultOffset);
    //Receiverless function reference in value position (lib.seven or a
    //static method) — the bare static func handle. The member expr is
    //the referrer whose stamped inferred arguments drive a generic
    //free function's descriptor row.
    void EmitReceiverlessFuncHandleRef(SnField& func,
                                 const SnFieldExpr& referrer,
                                 BytecodeEmitter& emitter,
                                 uint16_t resultOffset);
    //User-defined enum method call.
    bool EmitMemberEnumMethodCall(SnMemberExpr& member,
                                  BytecodeEmitter& emitter,
                                  uint16_t resultOffset);
    //Non-class receiver toString() dispatch (array/string/enum/int/float).
    bool EmitMemberToStringNonClass(SnMemberExpr& member,
                                    BytecodeEmitter& emitter,
                                    uint16_t resultOffset);
    bool EmitMemberArrayToString(SnMemberExpr& member,
                                 BytecodeEmitter& emitter,
                                 uint16_t resultOffset);
    bool EmitMemberEnumToString(SnMemberExpr& member, SnField* outerType,
                                BytecodeEmitter& emitter,
                                uint16_t resultOffset);
    bool EmitMemberEnumLiteralToString(SnMemberExpr& member,
                                       BytecodeEmitter& emitter,
                                       uint16_t resultOffset);
    bool EmitMemberNumericToString(SnMemberExpr& member, NodeKind outerKind,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset);
    //Interface method call — always virtual by name.
    void EmitMemberInterfaceCall(SnMemberExpr& member,
                                 BytecodeEmitter& emitter,
                                 uint16_t resultOffset);
    //Class method call family: func-handle toString / delegate / generic.
    void EmitMemberClassMethodCall(SnInvokeExpr& invoke,
                                   SnClassDecl& classDecl,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset,
                                   bool bRawRefResult = false);
    //Delegate invoke on a receiver-held func field: caller-computed
    //field operand (byte offset for class receivers, declaration
    //ordinal for struct receivers — v0.13.21 Task 1), receiver
    //heap index already at resultOffset.
    void EmitMemberDelegateInvoke(SnInvokeExpr& invoke,
                                  int fieldOffset,
                                  BytecodeEmitter& emitter,
                                  uint16_t resultOffset,
                                  bool bRawRefResult);
    void EmitMemberGenericMethodCall(SnInvokeExpr& invoke,
                                     SnClassDecl& classDecl,
                                     BytecodeEmitter& emitter,
                                     uint16_t resultOffset,
                                     bool bRawRefResult = false);
    //Phase 8e-4 boundary plan for generic method calls, derived
    //from the declared template signatures (phase-2 D6; the dynamic
    //variant is 0.13.1a Task 5).
    void PlanGenericMethodBoxing(SnClassDecl& classDecl,
                                 const std::string& methodName,
                                 std::map<uint16_t, ArgBoxPlan>& argPlans,
                                 ArgBoxPlan& returnPlan);
    //Class method dispatch tail: virtual / direct / builtin + unbox,
    //assign, ParaEnd. ownDescIdx (v0.13.20 Task 5): the callee's
    //method-own descriptor row (kInstDescNone when the callee declares
    //no own type parameters) — the third operand of the two call ops.
    //v0.14.32: the signature row (params + return leaf) and own
    //type-parameter count of one method, from its compiled record
    //(interface members have no record and use the declaration).
    void BuildMethodSignature(SnFunction& callee, TypeDesc& signature,
                              uint16_t& ownTypeParamCount);
    //v0.14.32: emit OP_CallMethodSig for a virtual/abstract/interface
    //callee. The signature row is built from the callee's compiled
    //function record (paramTypeDescs + qualifiers), the own-parameter
    //count from the same record.
    void EmitVirtualSignatureCall(SnFunction& callee,
                                  BytecodeEmitter& emitter,
                                  uint16_t ownDescIdx);
    void EmitMemberMethodDispatch(const SnInvokeExpr& invoke,
                                  SnFunction* callee,
                                  const ArgBoxPlan& returnPlan,
                                  BytecodeEmitter& emitter,
                                  uint16_t resultOffset,
                                  uint16_t ownDescIdx,
                                  bool bRawRefResult = false);
    void EmitMemberDirectMethodCall(SnFunction* callee,
                                    BytecodeEmitter& emitter,
                                    uint16_t ownDescIdx);
    //Dispatch tail's return normalization (split for the 50-line
    //function budget): container unbox, or the &-return park + in-place
    //deref (see EmitExprMemberCall.cpp).
    void EmitMethodReturnNormalization(SnFunction* callee,
        const ArgBoxPlan& returnPlan, bool bRawRefResult,
        uint16_t resultOffset, BytecodeEmitter& emitter);
    void EmitMemberBuiltinMethodCall(const SnInvokeExpr& invoke,
                                     BytecodeEmitter& emitter);
    //String receiver builtin methods (intrinsic-dispatched).
    void EmitMemberStringHashCode(SnMemberExpr& member,
                                  BytecodeEmitter& emitter,
                                  uint16_t resultOffset);
    void EmitMemberStringEquals(SnInvokeExpr& invoke, SnMemberExpr& member,
                                BytecodeEmitter& emitter,
                                uint16_t resultOffset);
    bool EmitMemberTableStringMethod(SnInvokeExpr& invoke,
                                     SnMemberExpr& member,
                                     BytecodeEmitter& emitter,
                                     uint16_t resultOffset);

    //Phase 9c follow-up: compute per-function call slot statistics for
    //dynamic frame sizing. Returns {maxArgs, peakDepth} where:
    //  maxArgs   = max callee formal count (+1 for method `this`) across all
    //              InvokeExpr in the function body. Determines callParamBase size.
    //  peakDepth = max simultaneous evalArea slot need across all call sites.
    //              Determines evalArea size. Computed as the maximum over all
    //              InvokeExpr of: claimSize + max(peakDepth of arg sub-exprs,
    //              peakDepth of callee default expressions).
    struct CallSlotStats { uint16_t maxArgs; uint16_t peakDepth; };
    CallSlotStats ComputeCallSlotStats(SnFunction& sn);

    //GenerateFunction decomposition (2026-09-25): each phase stamps one
    //slice of the CompiledFunction record / frame layout, in call order.
    //FuncContext is defined below in the private section (forward-declared
    //here so these declarations can refer to it).
    struct FuncContext;
    //v1.12: stamp paramTypeDescs + returnTypeDesc from the AST signature.
    void CollectSignatureTypeDescs(SnFunction& func, CompiledFunction& compiledFunc);
    //Phase 9f: fill the signature-only record for a `native` declaration.
    void FillNativeFunctionRecord(SnFunction& func, CompiledFunction& compiledFunc);
    //0.13.1c: fill the signature-only record for an abstract declaration.
    void FillAbstractFunctionRecord(SnFunction& func, CompiledFunction& compiledFunc);
    //The shared body of both: flags, frame-layout locals, param count,
    //return kind, defaults — everything but the family flag byte.
    void FillSignatureOnlyRecord(SnFunction& func, CompiledFunction& compiledFunc);
    //Signature-fill helpers shared by the body-less record family and
    //AllocParamsAndDefaults (defined in VmBackendSignatures.cpp):
    //slot-0 `this` predicate, the receiver's GC kind, and the generic-
    //record metadata stamp (0.13.1c Task 8: class, interface and free-
    //function owners). v2.33: no longer static — the free-function arm
    //builds its own constraint block, which needs the leaf-slot
    //resolvers (both call sites are instance methods).
    static bool HasThisReceiver(const SnFunction& func);
    static uint8_t ThisReceiverKind(const SnFunction& func);
    void FillGenericRecordMeta(const SnFunction& func,
                               CompiledFunction& compiledFunc);
    //FillGenericRecordMeta's arm 4 (v0.13.20 Task 5, VmBackendSignatures.cpp):
    //the method-own table stamp — an independent test beside the owner-
    //context arms (the double case needs both tables). Instance method:
    //the own constraint block builds through BuildTypeParamConstraintDescs.
    void FillMethodOwnRecordMeta(const SnFunction& func,
                                 CompiledFunction& compiledFunc);
    //Allocate the `this` + formal slots, then collect foldable defaults.
    void AllocParamsAndDefaults(SnFunction& func, FuncContext& ctx,
                                CompiledFunction& compiledFunc);
    //AllocParamsAndDefaults' Option B arm (VmBackendSignatures.cpp):
    //extract each formal's constant-foldable default, ExprDesc-encode
    //the near-constant shapes, stamp RTK_Unfoldable on the rest.
    void CollectParamDefaults(SnFunction& func,
                              CompiledFunction& compiledFunc);
    //Reserve return slot, temp pool, callParamBase and evalArea; returns
    //the call-slot stats consumed by the finalize-time drift check.
    CallSlotStats ReserveReturnAndCallSlots(SnFunction& func, FuncContext& ctx,
                                            CompiledFunction& compiledFunc);
    //Emit the body statements, then the implicit fallback return.
    void EmitBodyAndImplicitReturn(SnFunction& func, FuncContext& ctx,
                                   BytecodeEmitter& emitter);
    //Per-function emission context setup (GenerateFunction): FuncContext
    //fields plus the leak-proofing member resets (see GenerateUnits.cpp).
    void InitFunctionContext(SnFunction& func, FuncContext& ctx,
                             CompiledFunction& compiledFunc);
    //v0.13.23 defer: post-emission half of defer registration — read
    //back the isolated expression peak, append the tail copy +
    //OP_DeferDone + the OP_DeferPush descriptor, neutralize the
    //original tail bytes (staging half: Access(SnDeferStmt)).
    void ArmDeferRegistration(BytecodeEmitter& emitter, FuncContext& ctx,
        const DeferTailTap& tap, uint16_t savedPeak);
    //Finalize-time tripwire: evalArea claims must fit the reserved peakDepth.
    void CheckEvalAreaWalkerDrift(SnFunction& func, FuncContext& ctx,
                                  const CallSlotStats& stats);
    //Finalize-time limit check: a function's code must stay under
    //kMaxFunctionBytecodeBytes (jump operands are absolute in-function
    //uint16 pcs). Logs a named error; the build fails with the artifact
    //unwritten (BuildUnitImages gates on HasError).
    void CheckFunctionBytecodeSize(const SnFunction& func,
                                   const std::vector<uint8_t>& bytecode);
    //K2 slice 5: pack the per-slot band classes into the mask (see
    //CompiledFunction::evalAreaHandleMask).
    void BuildEvalAreaHandleMask(CompiledFunction& cf,
                                 const FuncContext& ctx);

    //Recursive frame-depth walkers behind ComputeCallSlotStats.
    //visited guards recursion through callee default expressions.
    //isMethodContext=true when the InvokeExpr is the Inner() of a
    //MemberExpr (method-call shape reserving slot 0 for `this`).
    static uint16_t ExprPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited,
        bool isMethodContext = false);
    //ExprPeakDepth front: transparent wrappers (Cast/As/NamedArg/OutArg/
    //SliceItem) evaluate their inner into the parent's claim slot — no
    //claim of their own. True (with outDepth) when expr is one.
    static bool TryTransparentWrapperDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited,
        uint16_t& outDepth);
    //Instance method: the NK_SuperCallStmt arm reads m_pCurrClass to
    //find the parent ctor's formal count (P3) — same shape as the
    //MaxArgs walker family.
    uint16_t StmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //ExprPeakDepth arms — one expression shape family each; the node-kind
    //dispatch stays in ExprPeakDepth.
    //NK_InvokeExpr: call claim + arg/default-expression depth.
    static uint16_t InvokeExprPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited, bool isMethodContext);
    //InvokeExprPeakDepth helper: the callee's formal default-expression
    //depth, evaluated in the caller frame (split for the line budget).
    static uint16_t CalleeDefaultExprDepth(SnFunction *callee,
        const std::unordered_set<SnFunction*>& visited);
    //NK_LambdaExpr: the one scratch cell the call-site snapshot fill may
    //claim inside the formal-claim slice (1 when the lambda takes the
    //call-site shape and a filled member goes through the struct-aware
    //store; 0 otherwise — every other flavor stores without a scratch).
    static uint16_t CallSiteFillScratch(SnLambdaExpr& lambda);
    //0.9.0: the ctor-invoke arm — NewExpr claim shape {this, formals...}
    //plus default-expression depth (walker symmetry with NewExprPeakDepth).
    static uint16_t CtorInvokePeakDepth(SnInvokeExpr& invoke,
        const std::unordered_set<SnFunction*>& visited);
    //NK_BinaryExpr (also unary: Right()==nullptr).
    static uint16_t BinaryExprPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited);
    //NK_SubscriptExpr: 2-slot claim over the deeper operand.
    static uint16_t SubscriptExprPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited);
    //NK_SliceItemExpr (v0.12.7 Task 11): no own claim — the deepest of
    //its present parts (they stage into the parent subscript's claim).
    static uint16_t SliceItemExprPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited);
    //NK_MemberExpr: receiver + method-call inner (string-method trailing
    //arg reservation included).
    static uint16_t MemberExprPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited);
    //NK_NewExpr: {this, formals...} claim + arg/default depth.
    static uint16_t NewExprPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited);
    //v0.13.9 phase 3 Task 5: an argument bound to a & formal emits
    //through the MakeRef family (EmitBinding's ref arm → EmitExprRef.cpp)
    //whose nested claims ride above the call's own arg claim band.
    //MakeRefPeakDepth mirrors those claim shapes; the invoke-family arg
    //loops charge it when CalleeHasRefFormal gates the callee (per-arg
    //max — over-reserving is the safe direction).
    static bool CalleeHasRefFormal(SnFunction* pCallee);
    static uint16_t MakeRefPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited);
    //Per-argument depth for the three invoke-family arg loops (plain
    //depth widened by the MakeRef mirror under the CalleeHasRefFormal
    //gate).
    static uint16_t ArgPeakDepth(SnExpression& arg,
        const std::unordered_set<SnFunction*>& visited, bool bHasRefFormal);
    //Shared tail of the three ctor-call depth arms (NewExpr /
    //ctor-invoke / super()): max(argDepth, parent-ctor default-
    //expression depth) under the visited-set recursion guard.
    static uint16_t CtorDefaultExprDepth(SnFunction* pCtorFn,
        const std::unordered_set<SnFunction*>& visited,
        uint16_t argDepth);
    //MaxArgs-side counterpart of CtorDefaultExprDepth: reserve the
    //nested-call demand inside a callee's default expressions (a nested
    //call bulk-copies its argument slots into the CALLER's callParamBase
    //while the default stages). Serves all four call-emitting arms —
    //function/method invokes plus the three ctor shapes. Not static —
    //the recursion guard is the member set below (the MaxArgs walker
    //has no visited parameter to thread).
    void CalleeDefaultMaxArgs(SnFunction* pCalleeFn, uint16_t& maxArgs);
    //NK_NewArrayExpr: 1-slot size-expression claim.
    static uint16_t NewArrayExprPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited);
    //NK_InitListExpr: per-entry claim (Dict 3 / List 2 / other 1).
    static uint16_t InitListExprPeakDepth(SnExpression& expr,
        const std::unordered_set<SnFunction*>& visited);
    //StmtPeakDepth arms — one statement shape each. All instance
    //methods (the super arm reads m_pCurrClass; recursive arms reach
    //back into the instance dispatcher).
    //NK_Paragraph: max over child statements.
    uint16_t ParagraphPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_ReturnStmt: result-expression depth.
    uint16_t ReturnStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_AssignStmt: lvalue + RHS depth + member/identifier claim.
    uint16_t AssignStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_IfStmt: condition claim + then/else branches.
    uint16_t IfStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_WhileStmt: condition claim + body.
    uint16_t WhileStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_DoStmt: condition claim + body.
    uint16_t DoStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_ForStmt: init/InitExtras/cond/fini/body.
    uint16_t ForStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_SwitchStmt: condition + case labels + case/default bodies.
    uint16_t SwitchStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_ForeachStmt: iterable + body.
    uint16_t ForeachStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_AssertStmt: condition claim.
    uint16_t AssertStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_TryStmt: try/catch/finally bodies.
    uint16_t TryStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_DeferStmt: the discarded-result claim (1) + call-expression depth
    //(walker symmetry with Access(SnDeferStmt)'s resultClaim).
    uint16_t DeferStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_SuperCallStmt: {this, formals...} claim + arg/default depth.
    //Instance method: the parent class comes from m_pCurrClass.
    uint16_t SuperCallStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_ThrowStmt: thrown-expression claim + depth.
    uint16_t ThrowStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_CompoundAssignStmt: uniform 3-slot claim + receiver/RHS depth.
    uint16_t CompoundAssignStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //NK_SubscriptAssignStmt: 3-slot claim + array/index/value depth.
    uint16_t SubscriptAssignStmtPeakDepth(SnStatement& stmt,
        const std::unordered_set<SnFunction*>& visited);
    //MaxArgs walker behind ComputeCallSlotStats (callParamBase sizing):
    //statement/expression recursion collecting the largest call claim
    //into maxArgs; isMethodContext as in ExprPeakDepth. Instance
    //methods (the super arm reads m_pCurrClass — same as the
    //StmtPeakDepth family).
    void MaxArgsWalkStmt(SnStatement& stmt, uint16_t& maxArgs);
    void MaxArgsWalkExpr(SnExpression& expr, uint16_t& maxArgs,
        bool isMethodContext = false);
    //MaxArgsWalkStmt arms.
    //NK_AssignStmt: Left() lvalue + RHS (subscript receivers).
    void MaxArgsAssignStmt(SnStatement& stmt, uint16_t& maxArgs);
    //NK_ForStmt: init/InitExtras/cond/fini/body.
    void MaxArgsForStmt(SnStatement& stmt, uint16_t& maxArgs);
    //NK_SwitchStmt: condition + labels + case/default bodies.
    void MaxArgsSwitchStmt(SnStatement& stmt, uint16_t& maxArgs);
    //NK_ForeachStmt: expansion prelude reserves 2 slots + iterable/body.
    void MaxArgsForeachStmt(SnStatement& stmt, uint16_t& maxArgs);
    //NK_TryStmt: try/catch/finally bodies.
    void MaxArgsTryStmt(SnStatement& stmt, uint16_t& maxArgs);
    //NK_SuperCallStmt: 1 + totalFormals claim + args (parent ctor from
    //m_pCurrClass).
    void MaxArgsSuperCallStmt(SnStatement& stmt, uint16_t& maxArgs);
    //NK_CompoundAssignStmt: Left() receiver + RHS.
    void MaxArgsCompoundAssignStmt(SnStatement& stmt, uint16_t& maxArgs);
    //NK_SubscriptAssignStmt: container set() reserves 3 slots + children.
    void MaxArgsSubscriptAssignStmt(SnStatement& stmt, uint16_t& maxArgs);
    //MaxArgsWalkExpr arms.
    //NK_InvokeExpr: the call's own claim, then nested calls in its args.
    void MaxArgsInvokeExpr(SnExpression& expr, uint16_t& maxArgs,
        bool isMethodContext);
    //0.9.0: the ctor-invoke arm — bulk-copies {this, formals...} into
    //callParamBase like MaxArgsNewExpr (walker symmetry).
    void MaxArgsCtorInvoke(SnInvokeExpr& invoke, uint16_t& maxArgs);
    //NK_SubscriptExpr: container get() reserves 2 slots.
    void MaxArgsSubscriptExpr(SnExpression& expr, uint16_t& maxArgs);
    //NK_MemberExpr: method-context flag for a method-call inner.
    void MaxArgsMemberExpr(SnExpression& expr, uint16_t& maxArgs);
    //NK_NewExpr: ctor claim = 1 (this) + totalFormals.
    void MaxArgsNewExpr(SnExpression& expr, uint16_t& maxArgs);
    //NK_InitListExpr: implicit Dict set(3) / List add(2) claims.
    void MaxArgsInitListExpr(SnExpression& expr, uint16_t& maxArgs);
    void EmitExpression(SnExpression& expr, BytecodeEmitter& emitter,
                        uint16_t resultOffset);
    void EmitStatement(SnStatement& stmt, BytecodeEmitter& emitter);
    void EmitStatementRecord(SnStatement& stmt, BytecodeEmitter& emitter);
    //v0.13.22 (LineTableEmit.cpp): the line table — the function's
    //source positions as (pc, line) records. EmitStatementRecord writes
    //the statement's record at the first instruction it owns; the
    //emitters of code no statement owns (exception handler entries, the
    //finally rethrow, catch filter trampolines) call
    //EmitSyntheticRecord at the offset, and the foreach emitters add
    //the loop-head record. Debug builds verify the finished table
    //(CheckLineTableInvariants).
    bool LineTableStripped() const;
    uint32_t StatementLine(const SyntaxNode& stmt) const;
    void EmitLineRecord(BytecodeEmitter& emitter, uint32_t line);
    void EmitSyntheticRecord(BytecodeEmitter& emitter);
    void EmitForeachLoopHeadRecord(SnForeachStmt& fe, BytecodeEmitter& emitter);
    void CheckLineTableInvariants(const SnFunction& func,
                                  const CompiledFunction& compiled) const;

    //--- Statement emission helpers, one family per statement TU
    //(EmitStmt*.cpp). Same hazard contract as the expression
    //helpers: they take the emitter snapshot as a parameter and never
    //read m_pCurrEmitter/m_resultOffset (overwritten by nested emission).
    //Subscript store (EmitStmtStore.cpp): container set()
    //sugar vs plain array element store.
    void EmitContainerSubscriptSet(SnSubscriptAssignStmt& sub,
                                   BytecodeEmitter& emitter);
    void EmitArrayElementStore(SnSubscriptAssignStmt& sub,
                               BytecodeEmitter& emitter);

    //Struct-element tail of EmitArrayElementStore (same TU): load the
    //element's established record handle, then copy the value's cells
    //into that record in place.
    void EmitStabilizedElementStore(bool dynOps, uint16_t elemSlot,
        uint16_t claimBase, uint16_t idxBase, uint16_t valueSlot,
        uint16_t rank, SnField* elemType, BytecodeEmitter& emitter);

    //Assign store (EmitStmtDecl.cpp): bare-identifier and member
    //targets, one helper per destination shape. BareIdentifier
    //dispatches Local vs ThisField; MemberField tries the
    //subscripted-element store first, then the plain class/struct
    //field stores. ResolveMemberFieldOffset is the shared field
    //operand lookup (throws when the field is missing) for the
    //class/struct element/member targets — byte offsets for class
    //targets, declaration ordinals for struct targets (v0.13.21
    //Task 1).
    uint16_t ResolveMemberFieldOffset(SyntaxNode* elemType,
                                      const std::string& fieldName);
    //v0.12.6 D14: the declared-type twin of ResolveMemberFieldOffset —
    //the field's type node for a class (chain walk) or struct (flat
    //scan) element/member target, null on a miss.
    SnField* DeclaredMemberFieldType(SyntaxNode* elemType,
                                     const std::string& fieldName);
    void EmitAssignBareIdentifier(SnAssignStmt& assign, SnField* field,
                                  BytecodeEmitter& emitter);
    //Static-slot arm of the bare-identifier assign: declaration-site
    //init under the slot's once-guard, or the plain gated slot write.
    void EmitAssignStaticSlot(SnAssignStmt& assign, SnField* field,
                              uint16_t slotIdx, BytecodeEmitter& emitter);
    void EmitAssignToLocal(SnAssignStmt& assign, uint16_t offset,
                           SnField* varType, BytecodeEmitter& emitter);
    //Implicit this.<field> store — fieldOff is the caller-computed
    //field operand (ordinal for a struct owner, byte offset for a
    //class owner, via ThisFieldOperandOf) and bStructReceiver routes
    //the store throat (v0.13.21 Task 1).
    void EmitAssignToThisField(SnAssignStmt& assign, int fieldOff,
                               bool bStructReceiver, SnField* fieldType,
                               BytecodeEmitter& emitter);
    //ThisField arm of the bare-identifier read (implicit this.<field>,
    //receiver redirect included).
    void EmitThisFieldRead(SnField* field, const BareIdTarget& target,
                           uint16_t resultOffset, BytecodeEmitter& emitter);
    //Local arm of the reference binding (EmitMakeRefOfIdentifier): the
    //pair/box/record shapes of one frame local.
    void EmitLocalMakeRef(uint16_t dstOffset, SnIdentifierExpr& idExpr,
                          BytecodeEmitter& emitter);
    void EmitAssignMemberField(SnAssignStmt& assign,
                               SnMemberExpr& memberExpr,
                               BytecodeEmitter& emitter);
    //Static-store arm of the member assign (class-name keyed). False
    //when the member is not a storable static.
    bool EmitAssignStaticClassField(SnAssignStmt& assign, SnField* field,
                                    BytecodeEmitter& emitter);
    bool EmitAssignSubscriptElementStore(SnAssignStmt& assign,
                                         SnMemberExpr& memberExpr,
                                         BytecodeEmitter& emitter);
    void EmitAssignContainerElementFieldStore(SnAssignStmt& assign,
        SnSubscriptExpr& sub, SyntaxNode* elemType, uint16_t fieldOff,
        SnField* fieldType, BytecodeEmitter& emitter);
    void EmitAssignArrayElementFieldStore(SnAssignStmt& assign,
        SnSubscriptExpr& sub, SyntaxNode* elemType, uint16_t fieldOff,
        SnField* fieldType, BytecodeEmitter& emitter);
    void EmitAssignClassField(SnAssignStmt& assign,
        SnMemberExpr& memberExpr, SnClassDecl* classDecl,
        BytecodeEmitter& emitter);
    //Struct member field store: resolves the field's declaration
    //ORDINAL (struct receivers address fields by row index,
    //v0.13.21 Task 1) and its type, then delegates to the deep-copy
    //or plain store. fieldOff is that ORDINAL in the InPlace/Plain
    //tails.
    void EmitAssignStructField(SnAssignStmt& assign,
        SnMemberExpr& memberExpr, SnStructDecl* structDecl,
        BytecodeEmitter& emitter);
    void EmitAssignStructFieldInPlace(SnAssignStmt& assign,
        SnMemberExpr& memberExpr, uint16_t fieldOff, SnField* fieldType,
        BytecodeEmitter& emitter);
    void EmitAssignStructFieldPlain(SnAssignStmt& assign,
        SnMemberExpr& memberExpr, uint16_t fieldOff,
        BytecodeEmitter& emitter);

    //Phase 8e-4: RTK_* tag for boxing a primitive-T argument, plus an
    //isPrimitive flag (needed because RTK_Int32 == 0 — same collision as
    //the Phase 8e-3 C1 fix). Shared by List<T>/Dict<K,V> codegen and the
    //0.8.4 compound-subscript path. Defined here (before the compound
    //declarations that name it) rather than at its former later spot.
    struct BoxingTagResult { uint8_t tag; bool isPrimitive; };

    //Compound assign (EmitStmtCompound.cpp): read-modify-write on the
    //bare local / implicit this-field / member field targets. op is the
    //underlying binary operator; int avoids requiring SnBinaryExpr's
    //full definition here (same as EmitCompoundOp).
    void EmitCompoundAssignBareIdentifier(SnCompoundAssignStmt& ca,
        SnField* field, int op, BytecodeEmitter& emitter);
    //Implicit this.<field> compound assign: fieldOff is the caller-
    //computed field operand (ordinal for a struct owner, byte offset
    //for a class owner, via ThisFieldOperandOf — v0.13.21 Task 1).
    void EmitCompoundAssignThisField(SnCompoundAssignStmt& ca,
        SnField* field, int fieldOff, int op, BytecodeEmitter& emitter);
    void EmitCompoundAssignMemberField(SnCompoundAssignStmt& ca,
        SnMemberExpr& memberExpr, int op, BytecodeEmitter& emitter);
    //v0.12.6 D3: static read-modify-write (bare or class-qualified) —
    //slot load, RHS, compound op, slot store; old value and RHS park in
    //an exclusive claim across the RHS emission.
    void EmitCompoundAssignStaticField(SnCompoundAssignStmt& ca,
        uint16_t slotIdx, SnField* lhsType, int op,
        BytecodeEmitter& emitter);
    //0.8.4: bare-subscript LHS (arr[i] += v, li[i] -= v, d[k] *= v) —
    //read-modify-write with base and index each evaluated exactly once
    //(JLS 15.26.1), parked in an EvalAreaClaim(4) [base, index, old, rhs].
    void EmitCompoundAssignSubscript(SnCompoundAssignStmt& ca,
        SnSubscriptExpr& sub, int op, BytecodeEmitter& emitter);
    //v0.14.17: tensor compound assign (m[sel] op= v) — the read view
    //parks in claim[0], the value in claim[1]; the elementwise op
    //dispatches over claim[0..1] into claim[2], and assignInto writes
    //claim[0] from the summed slot. All slots are array handles, so
    //base and items evaluate exactly once.
    void EmitTensorCompound(SnCompoundAssignStmt& ca,
        BytecodeEmitter& emitter);
    //0.8.4: container-subscript compound assign (li[i] op= v, d[k] op= v) —
    //sugar over get()/set() on the already-parked [base, index, result]
    //claim slots, so base and index are not re-emitted.
    void EmitCompoundSubscriptContainer(SnCompoundAssignStmt& ca,
        SnSubscriptExpr& sub, SnField* elemType, int op,
        uint16_t claimBase, uint16_t indexSlot, uint16_t oldValSlot,
        uint16_t rhsSlot, BytecodeEmitter& emitter);
    //0.8.4: array-subscript compound assign (arr[i] op= v) — direct
    //element ops over the parked claim slots, no call frames.
    void EmitCompoundSubscriptArray(SnCompoundAssignStmt& ca,
        SnSubscriptExpr& sub, SnField* elemType, int op,
        uint16_t claimBase, uint16_t indexSlot, uint16_t oldValSlot,
        uint16_t rhsSlot, BytecodeEmitter& emitter);
    //0.8.4: get() call over the parked [base, index] claim slots
    //(mirrors EmitContainerGetCall without re-emitting base/index).
    void EmitSubscriptGetFromClaim(uint16_t claimBase,
        uint16_t indexSlot, uint16_t oldValSlot, const ArgBoxPlan& valBox,
        BytecodeEmitter& emitter);
    //0.8.4: set() call over the parked [base, index, result] claim slots.
    void EmitSubscriptSetFromClaim(uint16_t claimBase,
        uint16_t indexSlot, uint16_t oldValSlot, const ArgBoxPlan& valBox,
        BytecodeEmitter& emitter);

    //Foreach (EmitStmtForeach.cpp): the user loop variable plus the
    //three uniquified hidden locals of the index-based expansion
    //(iterable ref, counter, cached length). Slot kinds feed GC root
    //tracing — see EmitStmtForeach.cpp / the foreach-lowering doc.
    struct ForeachSlots {
        uint16_t userVarSlot = 0;
        uint16_t iterSlot = 0;
        uint16_t iSlot = 0;
        uint16_t nSlot = 0;
    };
    struct StringForeachSlots {
        uint16_t userVarSlot = 0;
        uint16_t iterSlot = 0;
        uint16_t offSlot = 0;
        uint16_t condSlot = 0;
    };
    ForeachSlots AllocForeachLocals(SnForeachStmt& fe, uint8_t elemKind,
                                    bool isArray, bool bRefLoop);
    StringForeachSlots AllocStringForeachLocals(SnForeachStmt& fe);
    void EmitForeachArrayLoadElement(SnField* pElemType,
        uint8_t elemKind, bool bPromotedVar, const ForeachSlots& slots,
        BytecodeEmitter& emitter);
    //The index-based expansion for Array/List/Dict sources (Access
    //classifies the iterable and dispatches; the string arm has its
    //own expansion).
    void EmitForeachIndexed(SnForeachStmt& fe, bool isArray, bool isDict,
                            SnField* pElemType, const ArgBoxPlan& elemBox,
                            BytecodeEmitter& emitter);
    //Dict arm: inline keys() prelude replacing iterSlot with List<K>.
    void EmitForeachDictKeysPrelude(uint16_t iterSlot,
                                    BytecodeEmitter& emitter);
    //Iteration count into nSlot (OP_ArrayLength vs List.length()).
    void EmitForeachLength(bool isArray, uint16_t iterSlot,
                           uint16_t nSlot, BytecodeEmitter& emitter);
    //Loop start + LoopContext push + i<n condition; returns loopStart
    //for the back-jump. Registers the miss-jump as this loop's break
    //target. probeLength re-probes n from iterSlot at the top of every
    //iteration (container loops — the bound tracks body mutations,
    //Task 12; arrays pass false, their length is record-fixed).
    size_t EmitForeachLoopHead(uint16_t iSlot, uint16_t nSlot,
                               BytecodeEmitter& emitter,
                               bool probeLength, uint16_t iterSlot);
    //Body-prelude: element i into the user slot (LoadElement +
    //struct deep copy vs get() + unbox under the boundary plan; the
    //reference form binds the pair instead — Task 7 D6).
    void EmitForeachLoadElement(bool isArray, SnField* pElemType,
                                uint8_t elemKind, const ArgBoxPlan& elemBox,
                                bool bRefLoop, bool bPromotedVar,
                                const ForeachSlots& slots,
                                BytecodeEmitter& emitter);
    //Array & bind: OP_RefOfElement twin of LoadElementFlat (Task 7 D6).
    void EmitForeachArrayRefBind(const ForeachSlots& slots,
                                 BytecodeEmitter& emitter);
    //List & bind tail: park the raw handle, build the pair in place
    //(RefOfPromoted for boxed payloads, RefOfLocal for struct records).
    void EmitForeachListRefPair(const ArgBoxPlan& elemBox,
                                const ForeachSlots& slots,
                                BytecodeEmitter& emitter);
    //Loop tail: i+=1 continue target, back-jump, break/continue
    //patching, LoopContext pop.
    void EmitForeachLoopTail(size_t loopStart, uint16_t iSlot,
                             BytecodeEmitter& emitter);
    //0.7.5 string arm: code-point iteration — OP_StrForeachStep at the
    //loop head decodes+advances; continue targets the step (the head),
    //break the loop end. Hidden locals mirror the index-based expansion
    //(iter handle / byte offset / continue flag).
    void EmitStringForeach(SnForeachStmt& fe, BytecodeEmitter& emitter);

    //Switch (EmitStmtSwitch.cpp): per-clause emission and the
    //clause-exit fixup. EmitSwitchCaseClause appends to clauseExits the
    //jumps the fixup must patch (OP_Case placeholder + last label's
    //miss) and reports the implicit no-fallthrough exit via
    //bodyExitJump. EmitSwitchOneLabelCompare returns the label's
    //miss-jump offset (caller picks next-label vs clause-exit target);
    //EmitSwitchLabelNormalize applies its 0.7.5 cross-width PrimCast
    //wrap. 0.7.5: the per-switch compare descriptor — string
    //discriminants keep the dedicated OP_Eq_str; scalar discriminants
    //ride the kind-immediate OP_Cmp Equal (enum ≡ int32, never the raw
    //NK_EnumDecl kind — RtkOfKind would reject it).
    struct SwitchCompare {
        NodeKind kind = NK_Int32;
        bool isString = false;
    };
    static SwitchCompare SwitchCompareOf(SnSwitchStmt& switchStmt);
    void EmitSwitchCaseClause(SnCaseClause& clause, uint16_t switchSlot,
                              const SwitchCompare& compare,
                              std::vector<size_t>& clauseExits,
                              size_t& bodyExitJump,
                              BytecodeEmitter& emitter);
    void EmitSwitchLabelCompares(SnCaseClause& clause,
                                 uint16_t switchSlot,
                                 const SwitchCompare& compare,
                                 std::vector<size_t>& clauseExits,
                                 BytecodeEmitter& emitter);
    size_t EmitSwitchOneLabelCompare(SnExpression& label,
                                     uint16_t switchSlot,
                                     const SwitchCompare& compare,
                                     BytecodeEmitter& emitter);
    void EmitSwitchLabelNormalize(SnExpression& label,
                                  const SwitchCompare& compare,
                                  uint16_t condSlot,
                                  BytecodeEmitter& emitter);
    //0.7.5: in-place PrimCast of a staged scalar slot — shared by the
    //switch-label normalize and the default-argument fill (EmitBinding).
    void EmitScalarSlotCast(NodeKind from, NodeKind to, uint16_t slot,
                            BytecodeEmitter& emitter);
    void EmitSwitchClauseExits(
        const std::vector<size_t>& caseStartOffsets,
        const std::vector<std::vector<size_t>>& exitJumps,
        bool hasDefault, size_t locCaseEnd, size_t locEnd,
        BytecodeEmitter& emitter);

    //Try/catch/finally (EmitStmtTry.cpp). EmitTryCatchClauses
    //registers each handler's tryBlocks entry, emits its body and the
    //completion jump; the returned patch offsets target postTry (or
    //finallyNormal when a finally clause exists). EmitTryFinallyTail
    //lays out the handler + normal finally copies and pops
    //m_finallyStack.
    //Catch clause's type rows, one per listed alternative arm in
    //declaration order (v0.13.23 Task 7). Each resolved arm maps to its
    //class slot (own entry or import placeholder). If any arm is
    //unresolved (earlier resolver error), the whole list collapses to
    //the catch-all row {kCatchAllTypeRow} — runtime catch-all, but
    //unresolved types only occur after a reported compile error.
    //armDescRowIdxs (v0.13.24) comes back parallel: one instantiation-
    //identity row per arm (kNoInstDescriptor for plain classes — the
    //v0.13.20 D-8 rule per arm), collapsing with the same lockstep
    //rule (the collapsed catch-all carries the sentinel).
    void FindCatchTypeIndices(SnCatchClause& pCatch,
        std::vector<uint16_t>& typeRows,
        std::vector<uint16_t>& armDescRowIdxs);
    std::vector<size_t> EmitTryCatchClauses(SnTryStmt& ts,
        uint16_t tryStart, uint16_t tryEnd, BytecodeEmitter& emitter);
    void EmitTryFinallyTail(SnStatement* pFinally, uint16_t tryStart,
        size_t tryEndJumpPatch,
        const std::vector<size_t>& catchEndJumpPatches,
        BytecodeEmitter& emitter);
    //v0.13.23 Task 6 (catch filters): finalize-time pass emitting each
    //pending clause's `when` filter as its function-tail trampoline and
    //patching the row's filterPc (see FuncContext::PendingFilterTrampoline).
    void EmitPendingFilterTrampolines(FuncContext& ctx,
                                      BytecodeEmitter& emitter);

    //Phase 9c: emit each formal's actual-or-default expression into the
    //callParamBase area, applying binding decisions from the resolver.
    //pCallee is the resolved function (may be null for unresolved invokes —
    //in that case, fall back to legacy positional emit). For B_Default
    //entries, evaluates the formal's default expression under a binding
    //override scope that maps earlier formals' names to their slots.
    //slotBase is the callParamBase offset (in slot units) where binding[0]
    //begins — 0 for free functions, 1 for method calls (slot 0 is `this`).
    //pArgPlans (optional): if non-null, applied after each arg's emit —
    //used by built-in generic class methods to box primitive-typed args.
    void EmitCallArgs(const SnInvokeExpr& invoke, SnFunction* pCallee,
                      BytecodeEmitter& emitter, size_t slotBase = 0,
                      const std::map<uint16_t, ArgBoxPlan>* pArgPlans = nullptr,
                      uint16_t thisSlot = UINT16_MAX);

    //Phase 9c: emit a single binding (positional/named caller expr or
    //default expression) at callParamBase[slotIdx]. Handles default's
    //override scope and struct deep-copy. Used by EmitCallArgs and by
    //method call paths that need per-arg post-processing (e.g. boxing
    //for built-in generic class methods).
    //Phase 9c: emit a single binding at callParamBase[slotIdx]. For
    //B_Default entries, pushes an override scope mapping earlier formals'
    //names (looked up via bindings[0..bindingIdx-1]) to their slots so the
    //default expression can reference earlier formals by name. Handles
    //struct deep-copy. Caller is responsible for any post-emit per-arg
    //work (e.g. boxing for built-in generic class methods).
    //claimBase: the base offset of the current evalArea claim slice
    //(or callParamBase for non-EmitCallArgs callers).
    //pArgPlans: the call's boxing plans (EmitCallArgs' member-generic
    //path); a slot plan with suppressStagingCopy skips the struct
    //staging copy (the intrinsic copies in place instead).
    void EmitBinding(const FormalBinding* pBindings, size_t bindingIdx,
                     uint16_t slotIdx, size_t slotBase,
                     BytecodeEmitter& emitter,
                     uint16_t thisSlot,
                     uint16_t claimBase,
                     const std::map<uint16_t, ArgBoxPlan>* pArgPlans
                         = nullptr);
    //B_Default arm of EmitBinding: the override scope, the default
    //expression, and the 0.7.5 in-place kind normalize to the formal.
    void EmitDefaultBinding(const FormalBinding* pBindings,
                            size_t bindingIdx, uint16_t slotIdx,
                            size_t slotBase, uint16_t base,
                            uint16_t paramOffset,
                            BytecodeEmitter& emitter, uint16_t thisSlot);

    //Struct value-semantics tail shared by every deep-copy site: copy
    //the heap subtree src → dst via OP_CopyStruct. Per-unit: a
    //cross-unit struct slots as an import placeholder (StructSlotFor).
    void EmitStructDeepCopy(uint16_t dst, uint16_t src,
                            SnStructDecl& structDecl,
                            BytecodeEmitter& emitter);
    //Record stabilization twin (v0.13.9 phase ②): copy the heap subtree
    //src → dst IN PLACE via OP_CopyStructInPlace — dst's existing record
    //is overwritten (zero allocation, stable record identity); a null
    //dst establishes one fresh record. Same operand shape as
    //EmitStructDeepCopy (dst/src byte offsets + struct table index).
    void EmitStructCopyInPlace(uint16_t dst, uint16_t src,
                               SnStructDecl& structDecl,
                               BytecodeEmitter& emitter);
    //Struct deep-copy arm of EmitBinding (source-size split): a
    //struct-typed formal receives its own heap subtree unless the slot's
    //arg plan says suppressStagingCopy (List.set/Dict.set value).
    void EmitStructBindingCopy(SnField* pFormalType, uint16_t paramOffset,
                               uint16_t slotIdx,
                               const std::map<uint16_t, ArgBoxPlan>* pArgPlans,
                               BytecodeEmitter& emitter);
    //v0.12.6 D14: struct-aware field store — when the field's declared
    //type is a struct, deep-copy the staged value in place before the
    //store (a struct moving into a field is copied, manual 4.7.4);
    //every other kind stores the cell as-is. valueSlot already holds
    //the right side's value (OP_CopyStruct reads the source cell before
    //writing the destination, so dst == src is safe).
    //v0.13.21 Task 1: bStructReceiver carries the RECEIVER record's
    //kind — true means objSlot holds a struct record and fieldOff is
    //the field ORDINAL (emitted as-is by both internal ops); false is
    //the legacy contract (class/display receivers, byte offsets).
    void EmitStructAwareStoreField(SnField* fieldType,
                                   uint16_t objSlot, uint16_t fieldOff,
                                   uint16_t valueSlot, bool bStructReceiver,
                                   BytecodeEmitter& emitter);
    //Element row of an array-element store's base (nullptr when the
    //base is not array-valued). Shared by EmitArrayElementStore and
    //SubscriptAssignStmtPeakDepth so the walker's claim size mirrors
    //codegen exactly (struct elements claim one extra handle slot).
    SnField* ArrayElementStoreType(SnSubscriptAssignStmt& sub);

    //EmitCallArgs decomposition (2026-09-25): one arm/phase per helper.
    //applyBox flows through as std::function so the per-arg boxing
    //decision stays defined once in EmitCallArgs.

    //Optional per-arg boxing application (built-in generic class methods):
    //box the staged argument in place when a plan marks its slot.
    void ApplyArgBoxPlan(uint16_t slotIdx, uint16_t claimBase,
                         BytecodeEmitter& emitter,
                         const std::map<uint16_t, ArgBoxPlan>* pArgPlans);

    //One container-boundary normalization at a slot: refresh it (the box
    //must read the staged value, not a stale accumulator left behind by
    //expression emission), emit the dynamic-or-static box opcode, store
    //back. The uniform front half of every boundary plan application.
    static void EmitBoundaryBox(const ArgBoxPlan& box,
                                BytecodeEmitter& emitter, uint16_t slot);
    //One boundary unbox of the accumulator where it stands — the
    //dynamic-or-static opcode pair after every container get()/add().
    static void EmitBoundaryUnbox(const ArgBoxPlan& box,
                                  BytecodeEmitter& emitter);

    //Stage the receiver into claim slot 0 before method-call bindings.
    void StageReceiverInClaim(size_t slotBase, uint16_t thisSlot,
                              uint16_t claimBase, BytecodeEmitter& emitter);

    //Bulk-copy an evalArea claim slice to callParamBase just before a
    //call. Used by EmitCallArgs.
    void CopyClaimToCallParams(uint16_t claimBase, uint16_t slotCount,
                               BytecodeEmitter& emitter);

    //EmitCallArgs arm: unresolved invoke (pCallee == null) — positional
    //emit with the delegate &-position staging.
    void EmitUnresolvedInvokeArgs(const SnInvokeExpr& invoke,
                                  BytecodeEmitter& emitter, size_t slotBase,
                                  uint16_t claimBase,
                                  const std::function<void(uint16_t)>& applyBox);

    //EmitCallArgs arm: legacy positional emit (no resolver bindings).
    void EmitLegacyPositionalArgs(const SnInvokeExpr& invoke,
                                  BytecodeEmitter& emitter, size_t slotBase,
                                  uint16_t claimBase,
                                  const std::function<void(uint16_t)>& applyBox);

    //EmitCallArgs arm: resolver bindings (Phase 9c) — param ceiling,
    //default-emission recursion guard, per-binding emission. Returns
    //true when the kMaxFuncParams ceiling fired (caller aborts emission).
    bool EmitFormalBindingArgs(const SnInvokeExpr& invoke,
                               SnFunction* pCallee, BytecodeEmitter& emitter,
                               size_t slotBase, uint16_t claimBase,
                               uint16_t thisSlot,
                               const std::function<void(uint16_t)>& applyBox,
                               const std::map<uint16_t, ArgBoxPlan>* pArgPlans
                                   = nullptr);

    //RAII registration of "pFn's defaults are mid-emission", shared by the
    //three default-emission sites (function/method bindings, ctor
    //invocation, super forwarding). Re-entry of the same function means a
    //recursive default — a default expression requiring the same defaults
    //again — which would overflow the compile stack; the guard turns it
    //into a compile-time error. armed=false registers nothing (and erases
    //nothing: an unarmed entry must never drop an enclosing frame's
    //in-progress registration for the same function).
    struct DefaultEmitGuard {
        VmBackend* pBackend; SnFunction* pFn; bool armed;
        DefaultEmitGuard(VmBackend& backend, SnFunction* pFn, bool armed);
        ~DefaultEmitGuard();
    };

    //The registration predicate every ctor scan shares (0.9.11 v2.6):
    //a ctor participates in the unit table when it has a body, carries
    //the native flag, or is an imported stub — stub members are
    //registered by construction (the import record IS the registration;
    //no bytecode is emitted for them). The predicate's single definition
    //is the AST-level SnFunction::HasImplementation; this delegates to it
    //so the resolver's ctor-candidate filter (ExprResolverNew.cpp) and the
    //backend share one source. Every consumer (CtorSlotFor's placeholder
    //scan, FunctionSlotFor's ordinal scan, RegisteredCtor, and the frame
    //walkers through them) must use this one predicate: divergent filters
    //split the walker claim (1) from the codegen claim (1+formals) and
    //trip the observedPeakCursor tripwire far from the cause.
    static bool IsRegisteredCtor(const SnFunction& ctor);

    //v2.6 import-record owner metadata for a cross-unit callee
    //(Slots.cpp): the owning class/struct's qualified key + table kind,
    //and the callee's ordinal in the owner's member table — the
    //declaration-order registered-ctor list for a constructor, the
    //method list (ctor entries skipped) for methods and statics
    //(0.9.12 D-new-8). The defaults are the namespace-level shape
    //(kind 0, ordinal 0xFFFF = no ordinal).
    struct OwnerMemberMeta {
        std::string ownerClassKey;
        uint8_t ownerKind = 0;
        uint16_t ownerOrdinal = 0xFFFF;
    };
    OwnerMemberMeta CrossUnitOwnerMeta(const SnFunction& callee) const;
    //FunctionSlotFor's namespace-branch tail: replays the record's
    //ordinal from the stub's producer index (see Slots.cpp).
    void ReplayNamespaceBranchOrdinal(OwnerMemberMeta &meta,
        SnFunction &callee);

    //0.9.11 D2/T6: the AST-selected constructor (SnNewExpr/SnInvokeExpr/
    //SnSuperCallStmt CtorFunction()) when it is registered
    //(IsRegisteredCtor) — else null. The resolver's overload selection
    //replaced every first-scan path: a body-less non-native ctor
    //allocates without running (the class path's CtorSlotFor 0xFFFF
    //shape). Static: the frame-size walkers consume it too.
    static SnFunction* RegisteredCtor(SnFunction* pCtorFn);

    //0.9.11 T6 (D10): the super-call tail of Access(SnSuperCallStmt&) —
    //the resolver-selected parent ctor drives the invocation
    //(EmitStmtTry.cpp).
    void EmitSuperCtorCall(SnSuperCallStmt& sc, SnClassDecl* pParent);

    //Build the defaults-aware FormalBinding array shared by the ctor
    //invocation and super() forwarding: the caller arguments bind the
    //leading formals positionally, each omitted trailing formal stages
    //its default expression. Returns the ctor's total formal count (the
    //caller-arg count when pCtorFn is null — nothing to default there).
    static size_t BuildCtorBindings(SnFunction* pCtorFn,
        const std::vector<SnExpression*>& callerArgs,
        std::vector<FormalBinding>& bindings);

    //True when any binding stages a default expression — the shared
    //DefaultEmitGuard arms only then (an all-supplied call must not
    //claim the guard and reject a sibling default expansion).
    static bool BindingsEmitDefaults(
        const std::vector<FormalBinding>& bindings);

    //Emit one ctor-call binding set into claim[1..N]: defaults-aware via
    //EmitBinding when the AST ctor is known, legacy positional emission
    //when bindings is empty (builtin/generic/imported target — their
    //signatures never take user structs, so no deep-copy tail applies).
    //Shared by the NewExpr/invoke lowering and super() (thisSlot
    //UINT16_MAX vs local 0).
    void EmitCtorCallBindings(const std::vector<FormalBinding>& bindings,
        const std::vector<SnExpression*>& callerArgs, uint16_t claimBase,
        BytecodeEmitter& emitter, uint16_t thisSlot);

    //0.9.11 D2: which allocator the ctor-call tail emits. A class
    //allocates through OP_New(typeIdx, descIdx); a struct through
    //OP_AllocStruct(typeIdx, fieldCount, descIdx) — v0.13.21 (M-3)
    //gave the struct allocator the same descriptor word. Everything
    //else in the ctor lowering (claim layout {this, formals...}, this
    //staging, callParamBase copy, OP_CallMethodDirect) is shared.
    struct CtorAlloc {
        bool isStruct = false;
        uint16_t typeIdx = 0;     //class slot or struct slot
        uint16_t fieldCount = 0;  //struct only (OP_AllocStruct operand)
        //v0.13.1 D1: the instantiation descriptor row for OP_New's third
        //operand — 0xFFFF (kNoInstDescriptor) when the construction
        //carries no descriptor (non-instantiation types; runtime-composition
        //constructions until that path lands).
        uint16_t descIdx = 0xFFFF;
    };
    static constexpr uint16_t kNoInstDescriptor = 0xFFFF;

    //v0.13.1: the descriptor-table row for a generic instantiation — a
    //static row keyed by the complete spelling when every argument is
    //concrete; a composition-record row (composed against the executing
    //frame at run time) when an argument carries a type parameter;
    //kNoInstDescriptor for non-instantiations. Rows dedup by their exact
    //bytes; the intern pool stays runtime-only (a compile-phase intern
    //would seed it with compiling-module rows).
    uint16_t DescriptorIndexFor(SnClassDecl& inst);
    //0.13.1c Task 8: the interface instantiation twin — a static call
    //through a generic INTERFACE instantiation (`Pair<int,string>.echo`)
    //rides the interface's descriptor row on OP_CallStatic's operand.
    //Same two row families as the class arm.
    uint16_t DescriptorIndexFor(SnInterfaceDecl& inst);
    //v0.13.21: the struct instantiation twin — a generic struct's
    //synthesized row rides its own descriptor row (the M-3 chain's
    //OP_AllocStruct descIdx operand and the composition paths resolve
    //through it). Same two row families as the class arm.
    uint16_t DescriptorIndexFor(SnStructDecl& inst);
    //0.13.1a Task 4 (D4): the descriptor-table row for a generic FREE
    //function call site — the inferred type arguments, the function's
    //name as the row head (the runtime composes the callee's frame cell
    //from it; the head name itself is diagnostics-only). Arguments
    //containing type parameters (a generic body calling generic with T
    //riding an argument) spell the composition form so the row composes
    //against the CALLER's frame cell at execution — the free-function
    //recursion/forwarding shape.
    uint16_t FreeCallDescriptorIndexFor(const std::string& funcName,
        const std::vector<SnField*>& typeArgs);
    //v0.13.1: composition record row for a typeName operand containing a type
    //parameter (see DescriptorSpelling.cpp); the row composes at run
    //time through OP_TypeNameCompose.
    uint16_t CompositionIndexFor(SnField& operand);
    //v0.13.16 Task 15: record the provider dependency for the declared-
    //kind leaves baked into a descriptor row (DescriptorSpelling.cpp):
    //a row's spelling resolves against the MERGED tables at load, so a
    //lazy-kind leaf (class/struct/enum) whose producer unit is not in
    //the nlink merge set turns the load into the "unresolved link key"
    //diagnostic. Slotting the leaves through the standard resolvers
    //appends the deduped placeholder + import record - only merge-set
    //membership is added, the row identity is untouched. Interface
    //heads ride the eager placeholder rows and take no head slot here.
    void RecordDescriptorArgImports(SnField& arg);
    //v0.13.1: an array allocation's element-instantiation row — 0xFFFF
    //unless the element type is a generic instantiation (v0.13.16 Task 11:
    //class and interface instantiation elements both stamp; a bare
    //interface element has no arguments and stays 0xFFFF).
    uint16_t ElemDescriptorIndexFor(SnField* pElemType);
    //v0.13.1 D6: a placeholder type's declared parameter position (the
    //ordinal the T opcodes read from the receiver descriptor);
    //kNoTypeParamOrdinal when the type is not a placeholder. The routed
    //twin (v0.13.20 Task 5, channel 1) adds the slot selector bit — the
    //T-op emit sites call it, the wire/record surfaces keep the plain
    //form (see DescriptorSpelling.cpp).
    uint8_t TypeParamOrdinalOfType(const SnField& type);
    uint8_t TypeParamOrdinalEncodedOfType(const SnField& type);
    //v0.13.20 Task 5 (display channel): the emission-time display scope
    //— the current class while emitting inside a synthetic capture
    //frame, null in every host-frame or registration context. The row
    //producers and the routed ordinal member thread it into the
    //argument build, so placeholder bytes index the display's composed
    //row (receiver-head channel) instead of the frame cells there.
    const SnClassDecl* EmissionDisplayScope() const;
    //The frame-ordinal flavor of the same channel: the composed-row
    //position `type` reads inside a synthetic capture frame, -1 when
    //the current frame is not a display's or the type is outside its
    //row. The T-op emit sites consult this before the routed encoding.
    int DisplayFrameOrdinalOf(const SnField& type) const;
    //The wire-side twin: a described class's placeholder-typed member
    //records its DISPLAY-ROW position when the described class is a
    //display (the instance's row is the composed [class, method-own]
    //list), and the plain template ordinal otherwise.
    uint16_t DisplayAwareFieldOrdinal(const SnClassDecl& described,
        const SnField& type);
    //v0.13.20 Task 5: the method-own descriptor row for an invoke on a
    //method that declares its own type parameters — the call-site-bound
    //own arguments (spelled-preferred, inferred-filled: the invoke
    //carries the final list, same surface the free-function row uses).
    //kInstDescNone when the callee's template row declares none.
    uint16_t MethodOwnRowForInvoke(SnInvokeExpr& invoke,
                                   SnFunction& callee);

    //DescriptorSpelling.cpp (0.13.1c): the one two-family row core every
    //descriptor entry shares — composition record row when an argument carries a
    //type parameter, interned static row (dedup by spelling) otherwise.
    uint16_t DescriptorRowIndexFor(const std::string& rowName,
        const std::vector<TypeArgDesc>& args);

    //Ctor-call tail after the bindings: allocate the object into
    //allocSlot (OP_New / OP_AllocStruct per alloc), stage it as claim[0]
    //(= this), bulk-copy the claim to callParamBase, and invoke the ctor.
    void EmitCtorCallTail(uint16_t allocSlot, uint16_t claimBase,
        uint16_t slotCount, const CtorAlloc& alloc, uint16_t ctorIdx,
        BytecodeEmitter& emitter);

    //One iteration of the resolved-binding loop: emit + optional boxing.
    void EmitOneFormalBinding(const FormalBinding* pBindings,
                              size_t bindingIdx, size_t slotBase,
                              BytecodeEmitter& emitter, uint16_t thisSlot,
                              uint16_t claimBase,
                              const std::function<void(uint16_t)>& applyBox,
                              const std::map<uint16_t, ArgBoxPlan>* pArgPlans
                                  = nullptr);

    //Phase 9a: emit a compound-assign arithmetic op (locals[dst] op= locals[src]).
    //op is the underlying binary operator (Add/Sub/Mul/Div/Mod).
    //lhsType determines int/float variant selection.
    //Uses int for op to avoid requiring SnBinaryExpr's full definition here;
    //implementation casts back to SnBinaryExpr::Operator.
    void EmitCompoundOp(int op, BytecodeEmitter& emitter,
                        uint16_t dst, uint16_t src, SnField* lhsType);

    //Registration phases (run in order per unit inside GenerateUnits).
    //Each phase corresponds to a distinct compilation pass over the AST.
    //Future evolution: each phase can become an Accessor for multi-backend support.
    void RegisterBuiltinClasses();
    void RegisterStructs(SnNamespace& root);
    //RegisterStructs phase: build one CompiledStruct (+ parallel field lists).
    void RegisterStructDecl(SnStructDecl& sn);
    //RegisterStructDecl's per-field tail: one field's row entries (the
    //v0.13.21 source-size extraction; a member because ExtractDefaultValue
    //and RuntimeTypeKind are members, and the field is the derived
    //SnStructField — Initializer() lives there).
    void AppendFieldRecord(CompiledStruct& cs, SnStructField& field,
                           std::vector<SnField*>& fieldTypes);
    void RegisterClasses(SnNamespace& root);
    //RegisterClasses phases: one class record; its post-registration
    //resolution pass; the Phase 8e-1 implicit-Object parent fixup.
    void RegisterClassDecl(SnClassDecl& sn,
        std::unordered_map<std::string, SnClassDecl*>& declMap);
    void CollectOwnClassFields(SnClassDecl& sn, CompiledClass& cc);
    void ResolveClassMetadata(std::unordered_map<std::string, SnClassDecl*>& declMap);
    //classIdx (not a CompiledClass&) because slot resolution can append
    //import placeholders to m_compiledModule.classes mid-call — a held
    //element reference would dangle across the reallocation, so the
    //helpers re-index per statement.
    void ResolveClassFieldRefs(SnClassDecl* pDecl, size_t classIdx);
    void BuildClassFieldTypeDescs(SnClassDecl* pDecl, size_t classIdx);
    //0.12.6 D1: static-field slot allocation (module declaration order)
    //and the deferred type-descriptor fill for those slots — descriptors
    //wait for the all-classes-registered phase, like the sibling above.
    void AllocateStaticFieldSlot(SnClassField& cf, CompiledClass& cc);
    void BuildStaticFieldTypeDescs(SnClassDecl* pDecl, size_t classIdx);
    //v2.25 (0.13.14 D3): the implements edges' deferred TypeDesc fill —
    //one descriptor per ImplementsList entry, same all-classes-registered
    //phase as the siblings above (interface slots resolve then).
    void BuildClassImplementsEdges(SnClassDecl* pDecl, size_t classIdx);
    //v2.33 (v0.13.19 Task 8): one template row's constraint block — the
    //AST's dense SnTypeConstraint list to the wire descriptors (a
    //nominal entry's target through BuildTypeDesc on the resolved decl,
    //the implements-edge discipline). Shared by the class, interface,
    //struct and free-function fills; rows that own no parameters pass
    //an empty list and take the empty vector. v2.36: one conjunction
    //list per parameter, every constraint carried.
    TypeParamConstraintLists BuildTypeParamConstraintDescs(
        const std::vector<SnTypeConstraintList>& constraints);
    //v2.27 (0.13.15): the generic-base edge's deferred TypeDesc fill —
    //the superclass's descriptor when the base is a generic
    //instantiation, same all-classes-registered phase as the sibling
    //above.
    void BuildClassSuperclassEdge(SnClassDecl* pDecl, size_t classIdx);
    //TypeLeafSlots wiring for BuildTypeDesc: leaves slot through
    //StructSlotFor/ClassSlotFor (own entry or import placeholder).
    //v0.13.20 Task 5 (display channel): `pDescribed` names the class
    //whose members the walk describes — its placeholder leaves then
    //slot through the display channel (see DisplayAwareFieldOrdinal).
    //Null (the default) keeps the plain template ordinal; every
    //non-field caller passes nothing.
    TypeLeafSlots LeafSlotResolvers(const SnClassDecl* pDescribed = nullptr);
    void ApplyImplicitObjectInheritance();
    void ResolveStructClassRefs();
    void RegisterArrayTypes(SnNamespace& root);
    //RegisterArrayTypes walkers: type expressions, declaration fields and
    //formal params, statements, and namespace/class child nodes.
    void RegisterArrayTypeExpr(SnFieldExpr* pTypeExpr);
    void WalkArrayTypeField(SnField& f);
    void WalkArrayTypeStmt(SnStatement& s);
    //Per-unit: only this unit's declarations contribute array types (a
    //foreign unit's array entries belong to its own image; a shared
    //element type slots through StructSlotFor/ClassSlotFor).
    void WalkArrayTypeNode(SnField& n);
    void RegisterEnums(SnNamespace& root);
    void RegisterFunctions(SnNamespace& root);
    void PopulateClassMethods(SnNamespace& root);
    //PopulateClassMethods worker: one class's method/ctor tables from its
    //AST members in declaration order (keys on m_funcIndexMap).
    void AppendClassMemberMethods(SnClassDecl& sn, CompiledClass& cc);
    //0.9.11 D2: struct counterpart — fills CompiledStruct.constructorIndices
    //in declaration order (structs declare constructors only).
    void PopulateStructMethods(SnNamespace& root);
    //0.10.14 (v2.9): per-enum member-method index/access tables
    //(parallel to enumNames/enumKeys; keyed on m_funcIndexMap). Defined
    //in backend/RegisterEnums.cpp beside RegisterEnums.
    void RegisterEnumMethods(SnNamespace& root);
    //0.9.10 D5: per-unit interface statics table (name = qualified key,
    //static method indices into the function table). Defined in
    //backend/RegisterInterfaces.cpp.
    void RegisterInterfaces(SnNamespace& root);
    //v0.13.9 Task 12 (D14): the table's row phase — own rows in
    //declaration order, then foreign placeholders; runs FIRST in
    //RegisterUnitTables so the early identity-tier consumers
    //(fieldTypeDescs, the array-type pre-pass) can slot interface
    //leaves through InterfaceSlotFor.
    void RegisterInterfaceRows(SnNamespace& root);
    //RegisterInterfaces worker: contentless placeholder rows for foreign
    //interfaces (v0.12.6 Task 8 — unit-local indices for kind-1 gates
    //against imported interfaces; nlink's merge prefers the provider's
    //rich row at the same merged index).
    void RegisterForeignInterfacePlaceholders(SnNamespace& root);
    //RegisterInterfaces worker: the constants loop (fold split rides
    //StaticConstFoldsAtCompileTime; runtime constants take ownerKind=1
    //module slots).
    void RegisterInterfaceConstants(SnInterfaceDecl& sn,
                                    CompiledInterface& ci);
    //RegisterInterfaces worker: one interface's instance-method signature
    //records from its AST members (uses the leaf-slot resolvers and the
    //default-value encoders, hence a member).
    void AppendInterfaceSignatures(SnInterfaceDecl& sn, CompiledInterface& ci);
    //RegisterInterfaces worker: the static-function indices + the
    //$staticInit index of one interface (0.13.1c Task 8 extraction, the
    //source-size guard).
    void AppendInterfaceStaticIndices(SnInterfaceDecl& sn,
                                      CompiledInterface& ci);
    void GenerateAllBytecode(SnNamespace& root);
    //GenerateAllBytecode close-out: scan the root for the entry function
    //and stamp m_compiledModule.entryPoint. Defined in Register.cpp (it
    //shares the registry spelling helpers with the key registration).
    void ResolveEntryPoint(SnNamespace& root);
    //ResolveEntryPoint worker: this unit's entry candidate from the
    //merged root — the unique project member function `main`. Methods,
    //library units, and (in per-unit builds) other units' mains are
    //not candidates. Null when the unit has none.
    SnFunction* FindEntryCandidate(SnNamespace& root);
    //Every entry candidate in the tree (no owner filter) — the shared
    //collection behind FindEntryCandidate and the pre-check below.
    std::vector<SnFunction*> CollectEntryCandidates(SnNamespace& root);
    //Reporter shared by the two ambiguity gates: keys + source files.
    void LogAmbiguousEntries(const std::vector<SnFunction*>& candidates);
    //Phase 6 per-unit driver pre-check: two or more project units each
    //owning an executable main is ambiguous — the per-unit owner gate in
    //FindEntryCandidate hides each sibling unit's candidate, so the unit
    //set is judged as a whole here. Returns true (after logging) when the
    //build must fail.
    bool RejectAmbiguousUnitEntries(SnNamespace& root);

    //Recursively visit every declaration node under a function-parent
    //(namespace/class/interface) at any depth; enum methods are visited as
    //functions. fn runs on each node before descending. Replaces the old
    //fixed two-level (root -> parent -> member) traversal so a type nested
    //inside a library namespace (root -> ns -> class -> method) is reached.
    void ForEachDeclNode(SnField& parent,
        const std::function<void(SnField&)>& fn);
    //GenerateAllBytecode worker: recursive, maintaining m_pCurrClass as it
    //descends into a class so method bodies resolve the right receiver.
    void GenerateBytecodeRecursive(SnField& parent);
    //v0.12.6: shared generation dispatch — the synthesized "$staticInit"
    //member routes to its protocol emitter, everything else to the
    //ordinary body emitter.
    void DispatchFunctionGeneration(SnFunction& func, size_t funcIdx);

    //Register an array type from its element type field.
    //Returns the arrayTypeIdx in m_compiledModule.arrayTypes.
    uint16_t RegisterArrayType(SnField* pElemType, uint8_t rank = 1);

    //Return-type kind for .ncu serialization; array-ness is read from the
    //return TYPE EXPRESSION, not from Field() (which resolves to the
    //element field and would degrade `int[]` to RTK_Int32).
    static uint16_t SerializedReturnKind(SnFunction& func);
    //Option B Step 3: extract a constant-foldable default expression into
    //a DefaultValueDesc for serialization. Returns tag=RTK_Void when the
    //expression isn't foldable (caller-side check rejects for IsImported).
    //0.9.11 T4: declaredKind (the formal's or field's RuntimeTypeKind)
    //re-stamps the folded literal into the declared slot's carrier — the
    //raw-slot consumers (default-arg fill, struct field materialization)
    //write the cell once and the slot is read back by its declared kind.
    DefaultValueDesc ExtractDefaultValue(SnExpression* pExpr,
                                         uint8_t declaredKind);
    //ExtractDefaultValue arms: direct literal, and OP_Neg over a literal.
    void ExtractLiteralDefault(SnLiteralExpr* lit, DefaultValueDesc& dv);
    void ExtractNegatedLiteralDefault(SnBinaryExpr* bin, DefaultValueDesc& dv);
    //v2.3: encode a formal's default expression into the ExprDesc wire
    //grammar (CompiledModule.h). True = dv carries RTK_Expr + exprBytes;
    //false = outside the subset, caller keeps the RTK_Unfoldable stamp.
    bool EncodeDefaultExpr(SnFunction& func, SnExpression* pExpr,
                           DefaultValueDesc& dv);
    //Recursive ExprDesc encoder. allowCall gates the call arm — nested
    //calls in call arguments are out of the subset (spec decision D3).
    bool EncodeExprDesc(SnExpression& expr,
                        const std::vector<SnFormalParam*>& formals,
                        std::vector<uint8_t>& out, bool allowCall, int depth);
    //EncodeExprDesc arms: arithmetic (negation + five binaries), the
    //producing-module call, the bare-name reference (formal or function
    //value) and the static member spellings.
    bool EncodeBinaryDesc(SnBinaryExpr& bin,
                          const std::vector<SnFormalParam*>& formals,
                          std::vector<uint8_t>& out, bool allowCall,
                          int depth);
    bool EncodeCallDesc(SnInvokeExpr& invoke,
                        const std::vector<SnFormalParam*>& formals,
                        std::vector<uint8_t>& out, int depth);
    bool EncodeNameRefDesc(SnIdentifierExpr& name,
                           const std::vector<SnFormalParam*>& formals,
                           std::vector<uint8_t>& out);
    bool EncodeStaticSpellDesc(SnMemberExpr& member,
                               const std::vector<SnFormalParam*>& formals,
                               std::vector<uint8_t>& out, bool allowCall,
                               int depth);
    //Shared ED_Call frame emitter for the two call spellings (the
    //bare-name invoke arm and the qualified static member call in the
    //member arm): module-prefix gate, full application (D4), args
    //encoded with allowCall=false (D3). The spellings differ only in
    //how the target key is assembled.
    bool AppendCallFrame(const std::string& key, size_t paramCount,
                         SnInvokeExpr& invoke,
                         const std::vector<SnFormalParam*>& formals,
                         std::vector<uint8_t>& out, int depth);
    //Member-reference tail of the member arm: a by-name static method
    //reference (ED_FuncRef) or a static field read (ED_StaticMember),
    //keyed by StaticMemberKey. Callers guarantee the NF_Static +
    //type-name-receiver shape.
    bool EncodeMemberRefDesc(SnField& member, std::vector<uint8_t>& out);
    //Wire chain key of a type member: "<module>.<Enclosure...>.<name>".
    //KeyOf/LinkKeyOf spells class statics bare (methods dispatch by
    //receiver), so the encoder assembles the chain from the enclosure
    //walk; the registry package supplies the module prefix. An empty
    //result flags an out-of-subset member (prelude-owned or ownerless).
    std::string StaticMemberKey(const SnField& member) const;
    //Literal arm: the same kind set ExtractLiteralDefault folds.
    bool EncodeLiteralDesc(SnLiteralExpr& lit, std::vector<uint8_t>& out);
    static BoxingTagResult BoxingTagFor(SnField* pT);
    //0.13.1a Task 5: the erased-container boundary plan for an element-
    //typed signature slot against its receiver instantiation — a
    //static tag when the type argument is concrete, a dynamic frame
    //ordinal when it is the calling generic body's own placeholder,
    //no box otherwise (reference kinds pass through).
    ArgBoxPlan PlanBoundaryBox(SnField* pElemType, SnClassDecl* pReceiverInst);
    //Emit one operand into its claim slot, boxing it in place when
    //the plan says so (the OP_Box/OP_Box_TypeArg sequence needs a
    //pResult refresh first). Used by the container subscript SET
    //sugar path; the get path keeps its own inline unboxing.
    void EmitBoxedOperand(SnExpression& operand, uint16_t slot,
                          const ArgBoxPlan& box,
                          BytecodeEmitter& emitter);
    uint16_t AllocLocal(const std::string& name, uint16_t size,
                        uint8_t typeKind, bool isParam,
                        const std::string& debugName = std::string());
    uint16_t FindLocal(const std::string& name) const;
    //0.13.10 Task 9 (declaration-keyed storage): allocate (or return) the
    //private slot of one published declaration descriptor. A null
    //descriptor keeps the legacy name-keyed behavior — defensive for
    //paths that never publish. '$' never appears in user identifiers, so
    //the suffixed slot name can neither collide with nor silently reuse a
    //same-named outer slot.
    uint16_t AllocDeclSlot(const SnField* decl, const std::string& name,
                           uint8_t typeKind);
    //Descriptor-first raw-slot read for a loop head; the name-keyed
    //fallback keeps legacy shapes (no published descriptor) working.
    uint16_t DeclSlotOf(const SnField* decl, const std::string& name) const;
    uint16_t AddStringConstant(const std::string& s);

    //--- Access(SnXExpr) decomposition (2026-09-25 maintainability
    //refactor): one helper per emission sub-path. Each receives the
    //emission context (emitter + resultOffset) explicitly — helpers must
    //never read m_pCurrEmitter/m_resultOffset, which nested emission
    //overwrites mid-flight.

    //SnIdentifierExpr arms: default-param binding-override read, enum
    //member constant, function handle, local/implicit-this field tail.
    //Definitions in backend/EmitExprIdent.cpp (2026-11-02 size-guard
    //split out of EmitExprCore.cpp).
    void EmitIdentifierOverrideRead(BytecodeEmitter& emitter,
                                    uint16_t resultOffset,
                                    uint16_t overrideSlot);
    void EmitIdentifierEnumMemberRead(BytecodeEmitter& emitter,
                                      uint16_t resultOffset, SnField* field);
    void EmitIdentifierFuncHandleRead(BytecodeEmitter& emitter,
                                      uint16_t resultOffset, SnField* field,
                                      const SnFieldExpr& referrer);
    void EmitIdentifierFieldRead(BytecodeEmitter& emitter,
                                 uint16_t resultOffset, SnField* field);
    //v0.12.6 D3: inline-literal read of a compile-time-folded static
    //const; false = not a folded const (caller falls through).
    bool TryEmitFoldedStaticConstRead(SnField* field,
                                      BytecodeEmitter& emitter,
                                      uint16_t resultOffset);

    //SnLiteralExpr arm: registry-driven scalar const emission (the
    //caller has already verified typeKind is a registry row).
    void EmitScalarLiteral(SnLiteralExpr& lit, NodeKind typeKind,
                           BytecodeEmitter& emitter, uint16_t resultOffset);

    //SnInvokeExpr arms: delegate invoke (callee handle + args staging +
    //dispatch — callee evaluated before the actuals are staged, see
    //EmitExprCore.cpp) and the free-function OP_CallStatic tail.
    void EmitDelegateInvoke(const SnInvokeExpr& invoke,
                            BytecodeEmitter& emitter, uint16_t resultOffset,
                            bool bRawRefResult);
    void EmitDelegateDispatch(BytecodeEmitter& emitter, uint16_t calleeSlot,
                              uint16_t resultOffset,
                              uint8_t refDerefKind);
    //0.13.1a: a receiverless callee's descriptor operand —
    //kInstDescForwardCaller for a same-generic-row callee, kInstDescNone
    //otherwise (see EmitExprCore.cpp for the rule).
    uint16_t StaticCallDescIdxFor(const SnFunction& callee) const;
    //Free-function (receiverless) call: OP_CallStatic. descIdx fills the
    //callee's owner-context cell (0.13.1a); ownDescIdx fills the
    //method-own cell (v0.13.20 Task 5 — a generic free function's own
    //row re-routes here with descIdx none: free functions have no owner
    //context; a static of a generic class carries its own row beside the
    //owner row; every other receiverless call passes kInstDescNone).
    void EmitFreeFunctionCall(int funcIndex, BytecodeEmitter& emitter,
                              uint16_t resultOffset,
                              uint16_t descIdx,
                              uint16_t ownDescIdx,
                              uint8_t refDerefKind = kNoRefDeref);
    //The staged-invoke dispatch tail: the Round-11-guarded
    //free-function/member call (delegate shapes are routed before
    //argument staging and never reach here). bRawRefResult (Task 6)
    //suppresses the value-side deref for &-returning callees.
    void EmitInvokeDispatch(SnInvokeExpr& invoke, SnFunction* callee,
                            BytecodeEmitter& emitter, uint16_t resultOffset,
                            bool bRawRefResult = false);
    //Task 6: shared bare-invoke staging for value reads and the
    //&-return pass-through (static gate + args + dispatch).
    void EmitBareInvokeShape(SnInvokeExpr& invoke, uint16_t resultOffset,
                             bool bRawRefResult);

    //SnCastExpr arms: boxing, the to-string special cases (enum detection,
    //func/class/array), and the numeric/primitive-string conversions.
    void EmitCastBoxOp(SnCastExpr& cast, BytecodeEmitter& emitter,
                       uint16_t resultOffset);
    //v0.13.15: the dynamic box arm shared by EmitCastBoxOp (implicit
    //flows) and EmitAsBoxOp (`as`) — a placeholder source emits
    //OP_Box_ObjectTypeArg + the frame ordinal; false = concrete source,
    //the caller emits the static OP_Box + tag.
    bool EmitCastBoxDynamic(SnField* sourceType, BytecodeEmitter& emitter,
                            uint16_t resultOffset);
    bool EmitCastToStringOp(SnCastExpr& cast, NodeKind srcKind,
                            NodeKind dstKind, SnField* sourceType,
                            BytecodeEmitter& emitter, uint16_t resultOffset);
    bool EmitCastClassSourceToString(SnCastExpr& cast, SnField* sourceType,
                                     BytecodeEmitter& emitter,
                                     uint16_t resultOffset);
    bool EmitCastEnumToString(SnCastExpr& cast, NodeKind srcKind,
        SnField* sourceType, BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitCastFuncToString(BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitCastClassToString(BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitCastArrayToString(BytecodeEmitter& emitter, uint16_t resultOffset);
    //v0.13.1 D6: a type-parameter value converts through the receiver's
    //instantiation kind (OP_TypeArg_to_str).
    void EmitCastTypeArgToString(BytecodeEmitter& emitter,
        uint16_t resultOffset, uint8_t ordinal);
    void EmitCastNumericOrStringOp(NodeKind srcKind, NodeKind dstKind,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset);

    //SnAsExpr arms: box / unbox / downcast / the scalar PrimCast (both
    //the 0.7.5 narrowing and the 0.13.11 explicit widening), and the
    //`f as string` render.
    //v0.13.1 D6: `x as T` — the runtime kind decides (OP_As_TypeParam).
    void EmitAsTypeParamOp(BytecodeEmitter& emitter, uint16_t resultOffset,
                           uint8_t ordinal);
    bool EmitAsTypeParamTarget(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                               uint16_t resultOffset);
    bool EmitAsCastKindOp(SnAsExpr& asExpr, TypeCastKind kind,
                          BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitAsBoxOp(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                     uint16_t resultOffset);
    void EmitAsUnboxOp(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                       uint16_t resultOffset);
    void EmitAsDowncastOp(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                          uint16_t resultOffset);
    //v0.13.15 Task 11: the Object-slot outbound pair — an interface
    //target walks the operand class chain's implements edges
    //(OP_CheckCastInterface); a func target registers its signature in
    //the TypeDesc constant pool and matches the record against the row
    //(OP_CheckCastFunc). Both ride the accumulator channel; both are
    //self-testing intercepts (false = target is not theirs).
    bool EmitAsInterfaceDowncastOp(SnAsExpr& asExpr,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset);
    bool EmitAsFuncDowncastOp(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                              uint16_t resultOffset);
    //v2.29: registers a TypeDesc row in the module's typeDescConstants
    //pool — byte-identity (AppendTypeDescBytes) is row identity, the
    //same discipline the linker merge applies across units.
    uint16_t TypeDescConstantIndexFor(const TypeDesc& td);
    bool EmitAsPrimCastOp(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                          uint16_t resultOffset);
    bool EmitAsFuncToString(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                            uint16_t resultOffset);

    //SnSubscriptExpr arms: List/Dict get() sugar — classification, then
    //the claimed receive/index/call emission. EmitStringByteAt is the
    //0.7.5 string s[i] byte-read arm (OP_StrByteAt on a 2-slot claim).
    void EmitContainerSubscriptGet(SnSubscriptExpr& sub,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset);
    //Task 6: the get() classification and staging shared by the value
    //read and the & read (receiver + index expressions cover both the
    //subscript sugar and the explicit .get(i) spelling).
    void ClassifyContainerGet(SnExpression& receiver, ArgBoxPlan& keyBox,
                              ArgBoxPlan& valBox);
    void StageContainerGetCall(SnExpression& receiver, SnExpression& index,
                               const ArgBoxPlan& keyBox, uint16_t claimBase,
                               BytecodeEmitter& emitter);
    void EmitContainerGetCall(SnSubscriptExpr& sub, const ArgBoxPlan& keyBox,
                              const ArgBoxPlan& valBox,
                              BytecodeEmitter& emitter, uint16_t resultOffset);
    //v0.14.21: the fancy-read lowering arm of Access(SnSubscriptExpr&)
    //— the bound gather1d callee and plan emitted through the standard
    //invoke path (the v0.13.7 binary lowering's arm relocated).
    void EmitFancyReadInvoke(SnSubscriptExpr& sub,
                             BytecodeEmitter& emitter,
                             uint16_t resultOffset);
    void EmitStringByteAt(SnSubscriptExpr& sub, BytecodeEmitter& emitter,
                          uint16_t resultOffset);

    //Plain array element read (OP_LoadElement on a 2-slot claim) — the
    //fall-through arm of Access(SnSubscriptExpr&) after the creation,
    //string, and container shapes dispatch away.
    void EmitArraySubscriptRead(SnSubscriptExpr& sub,
                                BytecodeEmitter& emitter,
                                uint16_t resultOffset);
    //v0.12.7 Task 11: true when any subscript index is a slice item —
    //the read re-routes from the element load to the view creation.
    static bool HasSliceAxis(const SnSubscriptExpr& sub);
    //v0.12.7 Task 11: the slice-subscript view creation — receiver, one
    //start/stop/step slot per axis and the presence-mask words stage in
    //one exclusive claim; OP_MakeArrayView normalizes and allocates.
    void EmitArrayViewRead(SnSubscriptExpr& sub,
                           BytecodeEmitter& emitter,
                           uint16_t resultOffset);
    //Staging half of EmitArrayViewRead (split for the function-size
    //guard): one axis's parameter slots + its presence bits into the
    //mask word array (layout at the implementation).
    void EmitViewAxisParams(SnSubscriptExpr& sub, size_t d,
                            uint16_t paramsBase, BytecodeEmitter& emitter,
                            uint32_t* mask);
    //v0.12.7: shared static/dyn element-op choice — true when the base's
    //static type carries no rank annotation (the Array<E> spelling), so
    //the record rank verifies at run time via the Dyn pair. Shared by
    //the read, store, compound, and field-store element emitters.
    static bool SubscriptNeedsDynOps(const SnExpression& arrExpr);
    //v0.12.7: `Array(dims)` dynamic-rank construction — the elem type
    //comes from the declared instantiation's type argument.
    void EmitArrayDynCtor(SnClassDecl& instance,
                          const std::vector<SnExpression*>& dims,
                          uint16_t resultOffset);

    //SnBinaryExpr arms: unary, short-circuit And/Or, and the binary tail
    //(operand staging + opcode dispatch into the arithmetic/relational/
    //equality family emitters).
    void EmitUnaryOp(SnBinaryExpr& bin, BytecodeEmitter& emitter,
                     uint16_t resultOffset);
    void EmitShortCircuitOp(SnBinaryExpr& bin, BytecodeEmitter& emitter,
                            uint16_t resultOffset);
    void EmitShortCircuitAnd(SnExpression& leftChild, SnExpression& rightChild,
                             BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitShortCircuitOr(SnExpression& leftChild, SnExpression& rightChild,
                            BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitBinaryOp(SnBinaryExpr& bin, BytecodeEmitter& emitter,
                      uint16_t resultOffset);
    void EmitBinaryOpCode(SnBinaryExpr& bin, NodeKind numKind, bool isString,
                          bool isFunc, bool isStruct, bool isTypeParam,
                          BytecodeEmitter& emitter,
                          uint16_t resultOffset, uint16_t rightSlot);
    void EmitBinaryArithmeticOp(SnBinaryExpr& bin, NodeKind numKind,
                                bool isString,
                                BytecodeEmitter& emitter, uint16_t resultOffset,
                                uint16_t rightSlot);
    //v0.13.19 D-3 (Task 6): the arithmetic case's dispatch split —
    //placeholder operand lifts to the kind-dispatched T arithmetic.
    void EmitArithmeticCase(SnBinaryExpr& bin, NodeKind numKind,
                            bool isString, bool isTypeParam,
                            BytecodeEmitter& emitter, uint16_t resultOffset,
                            uint16_t rightSlot);
    void EmitBinaryRelationalOp(SnBinaryExpr& bin, NodeKind numKind,
                                bool isString,
                                BytecodeEmitter& emitter, uint16_t resultOffset,
                                uint16_t rightSlot);
    void EmitBinaryEqualityOp(SnBinaryExpr& bin, NodeKind numKind,
                              bool isString, bool isFunc, bool isStruct,
                              bool isTypeParam, BytecodeEmitter& emitter,
                              uint16_t resultOffset, uint16_t rightSlot);
    //0.13.7 bitwise arms: the opcode follows the node's operator; the
    //resolver has already fixed the shared integer carrier row.
    //v0.13.21 Task 6: a placeholder operand lifts to the T bitwise
    //family emission.
    void EmitBitwiseOp(SnBinaryExpr& bin, NodeKind numKind,
                       bool isTypeParam, BytecodeEmitter& emitter,
                       uint16_t resultOffset, uint16_t rightSlot);
    //v0.13.1 D6: the OP_Eq_T/OP_Ne_T emission (operand slots, null-side
    //marker, receiver ordinal).
    void EmitTypeParamEqualityOp(SnBinaryExpr& bin,
                                 BytecodeEmitter& emitter,
                                 uint16_t resultOffset, uint16_t rightSlot);
    //v0.13.19 D-3 (Task 6): the kind-dispatched T arithmetic emission
    //(OP_Add_T..OP_Mod_T; dst and lhs alias on resultOffset, the
    //binary-tail convention) and the unary-minus arm (OP_Neg_T; same
    //aliasing, no rhs). Emission lives in EmitExprTypeParamArith.cpp.
    void EmitTypeParamArithmeticOp(SnBinaryExpr& bin,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset,
                                   uint16_t rightSlot);
    void EmitTypeParamNegateOp(SnBinaryExpr& bin,
                               BytecodeEmitter& emitter,
                               uint16_t resultOffset);
    //v0.13.19 D-3 (Task 7): the relational case's dispatch split —
    //placeholder operand lifts to the kind-dispatched T relational —
    //and the OP_Lt_T..OP_Ge_T emission (dst is the fresh verdict
    //slot; lhs/rhs read-only). Both live in EmitExprTypeParamArith.cpp
    //(the EmitExprBinary.cpp file cap forced the case body's TU).
    void EmitRelationalCase(SnBinaryExpr& bin, NodeKind numKind,
                            bool isString, bool isTypeParam,
                            BytecodeEmitter& emitter,
                            uint16_t resultOffset, uint16_t rightSlot);
    void EmitTypeParamRelationalOp(SnBinaryExpr& bin,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset,
                                   uint16_t rightSlot);
    //v0.13.21 Task 6: the T bitwise family's emission
    //(OP_BitAnd_T/OP_BitXor_T/OP_BitOr_T; dst and lhs alias on
    //resultOffset, the binary-tail convention) and its complement arm
    //(OP_BitNot_T; same aliasing, no rhs). Both live in
    //EmitExprTypeParamArith.cpp beside the other T emitters.
    void EmitTypeParamBitwiseOp(SnBinaryExpr& bin,
                                BytecodeEmitter& emitter,
                                uint16_t resultOffset,
                                uint16_t rightSlot);
    void EmitTypeParamBitNotOp(SnBinaryExpr& bin,
                               BytecodeEmitter& emitter,
                               uint16_t resultOffset);

    //New-object emission, shared by the SnNewExpr arm and the 0.9.0
    //ctor-invoke twin (`Foo(args)` without new, invoke.CtorClass()):
    //Round-12 class-resolution guard, class-slot resolution, and the
    //ctor invocation ({this, args} claim → OP_New → OP_CallMethodDirect)
    //or the plain alloc when the class has no ctor. ctorArgs is the
    //caller-side snapshot (SnapshotCtorArgs): the NewExpr arm's class-
    //name child is already skipped at the call site, and the invoke
    //twin's Params() view never carries one (0.13.13a D-3). pCtorFn is
    //the AST-selected ctor (0.9.11 T6): registered → its function slot;
    //null (builtin/generic, no AST ctor) → the CtorSlotFor table path;
    //selected but unregistered → plain alloc (the mirror of
    //EmitStructCtor's third branch).
    void EmitNewObject(SnClassDecl* pClassDecl, SnFunction* pCtorFn,
                       const std::vector<SnExpression*>& ctorArgs,
                       uint16_t resultOffset);
    //Ctor-selection tail of EmitNewObject: registered selection → its
    //function slot, table fallback, else plain OP_New alloc.
    void EmitNewCtorDispatch(SnClassDecl* pClassDecl, SnFunction* pCtorFn,
                             const std::vector<SnExpression*>& ctorArgs,
                             uint16_t classIdx, uint16_t resultOffset);
    //0.9.11 D2/D3: struct construction lowering for the explicit call
    //forms (the direct-init `S name(args);` spelling decomposes into a
    //NewExpr, bare/qualified `S(args)` into the ctor-invoke twin).
    //pCtorFn is the AST-selected constructor; null or unregistered
    //(body-less, non-native) mirrors the class no-ctor path: plain
    //OP_AllocStruct, arguments unevaluated, no call (D3 keeps bare
    //declarations, init lists, and copies constructor-free — only these
    //call forms reach here).
    void EmitStructCtor(SnStructDecl& structDecl, SnFunction* pCtorFn,
                        const std::vector<SnExpression*>& ctorArgs,
                        uint16_t resultOffset);
    //Ctor call lowering: one FormalBinding per formal (caller args first,
    //then the defaults of the omitted trailing formals) emitted through
    //the shared EmitBinding — the same mixed-form loop as EmitCallArgs.
    //pCtorFn is the registered AST ctor (null for the builtin/generic
    //table path — the legacy positional shape, nothing to default);
    //alloc selects the allocator opcode; thisSlot is UINT16_MAX (the
    //object under construction does not exist yet, so a ctor default must
    //not reference `this`). callerArgs is the caller-side snapshot
    //already freed of the NewExpr class-name child (SnapshotCtorArgs).
    void EmitCtorInvocation(SnFunction* pCtorFn,
                            const std::vector<SnExpression*>& callerArgs,
                            BytecodeEmitter& emitter, uint16_t ctorIdx,
                            const CtorAlloc& alloc, uint16_t resultOffset);

    //New-array emission, shared by the SnNewArrayExpr arm and the 0.9.0
    //type-subscript twin (`int[n]` / `Foo[n]`, subscript.NewArrayElem()):
    //registers the element type (idempotent) and stages the size in an
    //evalArea claim before OP_AllocArray.
    void EmitNewArray(SnField* pElemType, SnExpression& sizeExpr,
                      uint16_t resultOffset);
    //Stage-2: ND creation — dims evaluated once each, left to right,
    //staged into consecutive eval-area slots for OP_AllocArrayN.
    void EmitNewArrayND(SnField* pElemType,
        const std::vector<SnExpression*>& dims, uint16_t resultOffset,
        BytecodeEmitter& emitter);

    //SnInitListExpr arms: one per target shape (array / List<T> /
    //Dict<K,V> / user class / struct). EmitNewObjectAndNoArgCtor is the
    //OP_New + optional no-arg-ctor sequence shared by the class-shaped
    //arms; pCtorFn is the zero-formal ctor the resolver selected for the
    //init list (0.9.11 T6; null on the List/Dict arms and on the table
    //path, where classDecl feeds CtorSlotFor — placeholders have no
    //table ctor). The per-entry helpers stage values in evalArea claims.
    void EmitInitListArray(SnInitListExpr& initList, SnField* pElemField,
                           BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitInitListArrayEntry(const InitEntry& entry, int32_t entryIndex,
                                SnField* pElemField, BytecodeEmitter& emitter,
                                uint16_t resultOffset, uint16_t valueSlot);
    //Stage-2 ND: the rectangular-literal lowering (rank>=2 targets).
    void EmitInitListArrayND(SnInitListExpr& initList,
                             SnArrayTypeToken& token,
                             BytecodeEmitter& emitter,
                             uint16_t resultOffset);
    //v0.13.1 D5: the array opcode emission choke points (definitions
    //in EmitArrayOpcodes.cpp) — each owns its opcode's complete operand
    //layout and derives the element descriptor word from the element
    //field, so allocation sites cannot hand-write a stale sequence.
    void EmitAllocArrayN(uint16_t resultOffset, uint16_t arrayTypeIdx,
                         uint8_t rank, uint16_t dimsBase,
                         SnField* pElemField, BytecodeEmitter& emitter);
    void EmitAssembleArrayN(uint16_t resultOffset, uint16_t arrayTypeIdx,
                            uint16_t rowsBase, uint16_t rowCount,
                            SnField* pElemField, BytecodeEmitter& emitter);
    void EmitAllocArrayDyn(uint16_t resultOffset, uint16_t arrayTypeIdx,
                           uint16_t dimsSlot, SnField* pElemField,
                           BytecodeEmitter& emitter);
    void EmitCheckArrayTypeOp(uint16_t slot, uint16_t arrayTypeIdx,
                              SnField* pElemField, BytecodeEmitter& emitter);
    void EmitNDInitListLeaves(SnInitListExpr& node,
                              SnArrayTypeToken& token,
                              std::vector<int32_t>& coords,
                              uint16_t coordBase, uint16_t valueSlot,
                              BytecodeEmitter& emitter,
                              uint16_t resultOffset);
    //Walker-side mirror of the ND literal band: rows never emit, so
    //this is the deepest leaf claim (the band is max(rank, 1 + this)).
    static uint16_t NDLeafPeakDepth(SnInitListExpr& init,
                             const std::unordered_set<SnFunction*>& visited);
    //Stage-3 D3: true when any above-leaf entry is not a bracket row
    //(a plain expression, or a brace-form row the resolver let
    //through) - the dynamic OP_AssembleArrayN arm owns such literals.
    //Shared by the emitter dispatch and the walker peak-depth mirror
    //so the two cannot drift.
    static bool NDInitListHasExpressionRow(SnInitListExpr& node,
                             uint8_t aboveLeaf);
    //Depth of the dynamic arm (see EmitInitListArrayNDynamic).
    static uint16_t NDInitListDynamicPeakDepth(SnInitListExpr& init,
                             const std::unordered_set<SnFunction*>& visited);
    //Stage-3 D3 dynamic arm: rows evaluate into one claim band, then
    //OP_AssembleArrayN builds the record at runtime.
    void EmitInitListArrayNDynamic(SnInitListExpr& initList,
                             SnArrayTypeToken& token,
                             BytecodeEmitter& emitter,
                             uint16_t resultOffset);
    void EmitNewObjectAndNoArgCtor(SnClassDecl& classDecl,
                                   SnFunction* pCtorFn, uint16_t classIdx,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset,
                                   const int32_t* pExtraConstSlot = nullptr);
    void EmitInitListListForm(SnInitListExpr& initList, SnClassDecl& classDecl,
                              BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitInitListEntryAdd(const InitEntry& entry, const ArgBoxPlan& tBox,
                              uint16_t addNameIdx, uint16_t resultOffset,
                              BytecodeEmitter& emitter);
    void EmitInitListDictForm(SnInitListExpr& initList, SnClassDecl& classDecl,
                              BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitInitListEntrySet(const InitEntry& entry, const ArgBoxPlan& kBox,
                              const ArgBoxPlan& vBox, uint16_t setNameIdx,
                              uint16_t resultOffset, BytecodeEmitter& emitter);
    //0.10.10: stage one entry slot (a Dict key or a List/Dict value) and
    //box it in place when the boundary plan says so — the shared
    //shape of the "add"/"set" argument slots.
    void EmitInitListStageBoxed(SnExpression& expr, uint16_t off,
                                const ArgBoxPlan& box,
                                BytecodeEmitter& emitter);
    void EmitInitListClassForm(SnInitListExpr& initList, SnClassDecl& classDecl,
                               BytecodeEmitter& emitter, uint16_t resultOffset);
    //K1 Slice 9: `Channel<T> c = {};` — construct only (no entries).
    void EmitInitListChannelForm(SnInitListExpr& initList,
                                 SnClassDecl& classDecl,
                                 BytecodeEmitter& emitter, uint16_t resultOffset);
    //Class-shaped dispatcher by base name (List/Dict/Channel erasure;
    //default arm = user class init form).
    void EmitInitListClassTarget(SnInitListExpr& initList,
                                 SnClassDecl& classDecl,
                                 BytecodeEmitter& emitter,
                                 uint16_t resultOffset);
    void EmitInitListStructForm(SnInitListExpr& initList,
                                SnStructDecl& structDecl,
                                BytecodeEmitter& emitter, uint16_t resultOffset);
    void EmitInitListStructEntries(SnInitListExpr& initList,
                                   SnStructDecl& structDecl,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset);
    //Per-entry call tail shared by the List "add" and Dict "set" emitters:
    //this (resultOffset) into claim slot 0, bulk-copy the claim to
    //callParamBase, then OP_CallMethod methodName.
    void EmitInitListMethodCallTail(uint16_t claimBase, uint16_t slotCount,
                                    uint16_t methodNameIdx,
                                    uint16_t resultOffset,
                                    BytecodeEmitter& emitter);

    //Loop arms: claim-staged condition + JumpIfNot placeholder (returns
    //the patch offset — shared by while/do/for), the for init part
    //(display pre-activation + init + decomposed assigns), and the
    //shared break/continue patch.
    size_t EmitLoopCondition(SnExpression& cond, BytecodeEmitter& emitter);
    void EmitForInitPart(SnForStmt& forStmt, BytecodeEmitter& emitter);
    void EmitLoopExitFixups(size_t breakTarget, size_t continueTarget,
                            BytecodeEmitter& emitter);

    //Codegen-side mirror of the resolver's identifier binding order for a
    //bare identifier that resolved to an SnField:
    //  1. binding override scope (default-param formal) — checked by the
    //     caller via LookupOverride() before calling here
    //  2. NF_Captured — the display instance (0.13.10): DisplayField when
    //     the owning display is a frame slot of the current function,
    //     CaptureField when it sits behind $outer hops (synthetic frame)
    //  3. local frame (params + user locals) — localOffsets
    //  4. implicit this.<classField> — bare member access inside a method
    //     (redirected through the display's "$this" field inside a
    //     synthetic method — 0.13.10)
    //  5. static class field — module slot (0.12.6 D1/D3: no instance
    //     involved; locals keep shadowing per the bare-pool precedence)
    //  6. NotFound — resolver/codegen model divergence (internal error)
    //Single source of truth shared by the IdentifierExpr read, AssignStmt
    //write, and CompoundAssignStmt paths so the three stay in lockstep.
    struct BareIdTarget {
        enum Kind { Local, DisplayField, CaptureField, ThisField,
                    StaticSlot, NotFound };
        Kind kind = NotFound;
        uint16_t localOffset = 0;   //Local; DisplayField: display instance
        uint16_t slotIdx = 0;       //StaticSlot: module slot index
        //ThisField/DisplayField/CaptureField: owning type decl. ThisField
        //consumers consult the owner (struct owners address fields by
        //ordinal, ThisFieldOperandOf — v0.13.21 Task 1); display
        //consumers read fieldOff only.
        SnField* owner = nullptr;
        //flattened BYTE field offset (all field kinds) — ThisField
        //dispatch sites convert it through ThisFieldOperandOf before
        //it reaches a field op. Struct owners carry the quota-driven
        //offsets (v0.13.21 Task 2); class/display fields stay at the
        //uniform 2-cell stride.
        int fieldOff = -1;
        int outerHops = 0;          //CaptureField: $outer hops from local 0
    };
    BareIdTarget ResolveBareIdentifier(SnField* field);
    //Field-first storage channels of ResolveBareIdentifier (static local
    //module slot, captured display field, declaration-private slot).
    //True with t filled when one answers.
    bool TryResolveOwnedStorage(SnField* field, BareIdTarget& t);
    //D-1 (0.13.13a) arm of TryResolveOwnedStorage: inside a synthetic
    //frame, a declaration snapshotted onto the arriving display answers
    //through the snapshot field's CaptureSource link, hopping the
    //"$outer" chain from the frame's anchor class. True with t filled
    //when a hop matches.
    bool TryResolveSnapshotCaptureField(SnField* field, BareIdTarget& t);
    //ThisField arm of ResolveBareIdentifier: the owning class/struct walk
    //with the offset solver (structs flatten, classes walk the chain).
    //True with t filled when the field resolves to instance storage.
    bool ResolveThisFieldTarget(SnField& field, BareIdTarget& t);
    //0.12.6: the module slot a static class field owns (declaration
    //order, assigned at class registration). Throws on a static field
    //the registration walk never saw — an internal invariant break.
    //v0.12.6 Task 8: non-const — an imported stub field (producer slot
    //rider) creates its placeholder import record on first use, so the
    //lookup mutates the unit table and the field→slot cache.
    uint16_t StaticSlotIndexOf(SnClassField& field);
    //Task 7: the same lookup for a static local, keyed by name in the
    //current function's context (function-scoped by construction).
    uint16_t StaticLocalSlotIndexOf(const SnField& field) const;

    //Receiver slot for implicit this.<field> access: local 0 (`this` in a
    //method body), or the caller-side this-override slot when emitting a
    //method-call default-param expression that references a bare field.
    uint16_t ImplicitThisSlot() const
    {
        auto ovr = LookupThisOverride();
        return ovr.first ? ovr.second : 0;
    }

    //Emission dispatch state (see the Access block above): the visitor is
    //bound to *this at construction; thin entries store the per-call
    //context here right before Accept.
    SyntaxNodeVisitor<VmBackend> m_EmitVisitor;
    BytecodeEmitter* m_pCurrEmitter = nullptr;
    uint16_t m_resultOffset = 0;
    //v2.0: the entry function's qualified key (ResolveEntryPoint), e.g.
    //"main.main". Serialized so the loader can re-resolve the index —
    //the index itself is table-layout-dependent and not serialized.
    std::string m_entryKey;
    CompiledModule m_compiledModule;
    std::unordered_map<SnFunction*, size_t> m_funcIndexMap;
    std::unordered_map<size_t, DirectSummaryEffects> m_summaryDirectEffects;
    //Per-function capture (GenerateFunction, both record arms): lowers
    //the public face's contract clauses into compiledFunc.summary and
    //harvests the direct effect face into m_summaryDirectEffects.
    void CaptureContractSummary(SnFunction& func,
                                CompiledFunction& compiledFunc,
                                size_t funcIdx);
    //Per-unit close (GenerateUnits, after GenerateAllBytecode): closes
    //the blocking bit over the own-unit call graph, then clears the
    //capture map — fingerprints stamp later at save time, over the
    //final payload.
    void FinalizeContractSummaries();
    //The callee-scan half of the blocking closure (CaptureSummary.cpp):
    //a native face blocks by definition; otherwise any own callee whose
    //face is missing from the capture map (unknown → blocking) or that
    //itself reaches an effect blocks. The recursion rides the caller's
    //memoized closure.
    bool OwnCalleeBlocks(size_t idx,
        const std::function<bool(size_t)>& reachesEffect) const;
    //The whole-tree passes that must precede per-unit codegen
    //(GenerateUnits.cpp): the entry-ambiguity refusal, the §6.8
    //shadowed-prelude set, and the producer function-table archive.
    //False = the refusal logged and failed the build.
    bool PrepareUnitTree(SnNamespace& root);
    //0.12.6 D1: static class field -> its module slot index (assigned
    //in declaration order at class registration; the emit-side mirror
    //of CompiledModule::staticSlots for OP_LoadStatic/OP_StoreStatic).
    std::unordered_map<SnClassField*, uint16_t> m_staticSlotByField;
    //v0.12.6 Task 7 (D11): interface decl -> its interface-table index,
    //filled at RegisterInterfaces; kind-1 gates address the interface
    //owner through it.
    std::unordered_map<SnInterfaceDecl*, uint16_t> m_ifaceIndexByDecl;
    //Archived per-unit function tables (indexed by module idx), the
    //producer-index source for cross-unit import records. Filled by
    //ShadowRegisterUnits.
    std::vector<std::unordered_map<SnFunction*, uint16_t>>
        m_unitFuncIdxByModule;
    //The static-slot sibling of the archive above: per-unit static
    //field -> producer staticSlots index, harvested from the same
    //shadow registration pass (staticSlots order is declaration order
    //within one unit — no prelude interleaving, the prelude declares
    //no statics — so the replay matches the producer image exactly).
    std::vector<std::unordered_map<SnClassField*, uint16_t>>
        m_unitStaticSlotIdxByModule;

    //Phase 6 per-unit mode: the registration walks only see members owned
    //by the selected unit, and cross-unit references become import slots.
    //NO_UNIT = no unit selected — every walk runs inside one BeginUnit
    //scope, so the sentinel only marks the pre-BeginUnit construction
    //state (a real unit index can never reach it). The value matches
    //ModuleRegistry::NO_OWNER numerically; benign by construction:
    //IsOwnUnit treats NO_OWNER as own by design, and the entry scan
    //filters NO_OWNER owners before it ever compares to m_currentUnitIdx.
    static constexpr uint32_t NO_UNIT = 0xFFFFFFFFu;
    uint32_t m_currentUnitIdx = NO_UNIT;
    std::unordered_map<SnEnumDecl*, size_t> m_enumIndexMap;  //Phase 8e-9b: AST enum decl → enumDefIdx (parallel to m_compiledModule.enumNames)
    //v1.12: per-struct resolved field types (parallel to the own-struct
    //entries) — captured at registration, descriptors and field
    //struct/class indices built from the nodes once all tables exist
    //(names alone cannot carry cross-unit provenance for the slots).
    std::vector<std::vector<SnField*>> m_structFieldTypes;
    //Runtime creators (INTR_Dict_Keys, INTR_String_Split) allocate List
    //instances through this index; since phase 2 the declared erasure
    //record is resolved by name in CacheBuiltinClassIndexes.
    int16_t m_listClassIdx = -1;
    int16_t m_dictClassIdx = -1;    //Phase 8e-4: index of Dict<K,V> built-in class (-1 until RegisterBuiltinClasses)

    //Shadowed prelude names (builtin-decls source-of-truth design §6.8):
    //unqualified names a NON-prelude top-level declaration claims. The prelude's
    //same-name declarations retire from every registration site
    //(innermost-wins); user declarations bind first anyway (project TUs
    //precede the prelude TU on the root), this set keeps the VM tables
    //from carrying the shadowed prelude records. Computed once per build
    //in GenerateUnits, before the per-unit loop.
    std::set<std::string> m_shadowedPreludeNames;

    //Borrowed library declaration index (SetLibraryIndex); null until
    //ModuleBuilder injects it. Codegen reads stdlib signatures from it.
    const langservice::SymbolIndex* m_pLibraryIndex = nullptr;
    //Phase 5: borrowed compile-time registry + diagnostic channel
    //(SetModuleRegistry; one injection point carries both). The registry
    //outlives codegen inside one build; m_pEnv is where the entry
    //scan's ambiguity diagnostic goes (VmBackend has no env of its own).
    const ModuleRegistry* m_pRegistry = nullptr;
    BuildEnvironment* m_pEnv = nullptr;

    //Functions whose default-parameter expressions are currently being
    //emitted (EmitCallArgs recursion guard — round-9, finding 3). Re-entry
    //means the default expansion recurses infinitely (compile-time stack
    //overflow pre-fix); the emitter rejects it with a clean error.
    std::unordered_set<SnFunction*> m_defaultEmitting;

    //Callee default expressions currently walked by CalleeDefaultMaxArgs
    //(recursion guard). The frame-size walker runs before DefaultEmitGuard
    //rejects a recursive default at codegen time, so without this set a
    //self-referential default would descend forever here.
    std::unordered_set<SnFunction*> m_calleeDefaultMaxArgsWalking;

    //Per-loop code generation context.
    struct LoopContext {
        std::vector<size_t> breakJumps;
        std::vector<size_t> continueJumps;
        bool isSwitch = false;  //true for switch contexts, false for loops
        //Phase 9d follow-up: snapshot of m_catchBodyDepth at loop entry.
        //break/continue exiting this loop must pop
        //(m_catchBodyDepth - catchBodyDepthAtEntry) OP_PopHandler entries
        //to balance handlerExcStack for the catch bodies it exits through.
        int catchBodyDepthAtEntry = 0;
        //Phase 9d-2: snapshot of m_finallyStack size at loop entry.
        //break/continue exiting this loop must run (inline copies of) the
        //finally bodies added after the loop was entered, i.e.
        //m_finallyStack entries with index >= finallyDepthAtEntry.
        int finallyDepthAtEntry = 0;
        //v0.13.23 defer: snapshot of m_deferBlockDepth at loop entry.
        //break/continue exiting this loop must drain
        //(m_deferBlockDepth - deferBlockDepthAtEntry) block marks — the
        //defer-bearing blocks the jump leaves (their own Exit
        //instructions are jumped over).
        int deferBlockDepthAtEntry = 0;
    };
    std::vector<LoopContext> m_loopStack;

    //Phase 9d follow-up: tracks how many catch bodies we're currently
    //lexically nested inside. Used by break/continue to emit the right
    //number of OP_PopHandler instructions when a jump exits one or more
    //catch bodies (specifically: when the target loop sits outside a
    //catch body that the break/continue is lexically inside).
    int m_catchBodyDepth = 0;

    //Phase 9d-2: stack of enclosing finally bodies (innermost last). A
    //break/continue/return that leaves the corresponding try region must
    //execute a copy of each finally body it passes through, innermost
    //first. Exception paths are covered separately by the catch-all
    //finally handler (see EmitStatement NK_TryStmt).
    std::vector<SnStatement*> m_finallyStack;

    //v0.13.23 defer: how many defer-bearing blocks we're currently
    //lexically nested inside (one per emitted OP_DeferBlockEnter on the
    //static path). Block exits read this for their drain-count operand:
    //return drains the whole depth; break/continue drain the delta back
    //to the target loop's entry snapshot. Structured control flow keeps
    //static depth == dynamic depth at every exit site. Reset per
    //GenerateFunction (functions emit sequentially, never nested).
    int m_deferBlockDepth = 0;

    //Phase 9d follow-up: push a loop context with catch-body depth snapshot.
    void PushLoopContext(bool isSwitch = false) {
        LoopContext ctx;
        ctx.isSwitch = isSwitch;
        ctx.catchBodyDepthAtEntry = m_catchBodyDepth;
        ctx.finallyDepthAtEntry = static_cast<int>(m_finallyStack.size());
        ctx.deferBlockDepthAtEntry = m_deferBlockDepth;
        m_loopStack.push_back(std::move(ctx));
    }

    //Per-function code generation context.
    //Layout of the local variable frame (all slots are uniform
    //kFrameSlotBytes = 8-byte cells):
    //  [params...] [returnSlot] [tempSlot..tempSlot4] [callParamBase(N)] [evalArea(peakDepth)] [user locals...]
    //N = max callee formal count seen in this function's body (min 1).
    //peakDepth = max simultaneous evalArea slot need across all call sites.
    //The 4-slot temp pool is pure scratch (each use consumed immediately);
    //live operands across nested emission stage in the evalArea via
    //EvalAreaClaim. Historically PickTempSlot chained temps for nested
    //binaries (pre-8e-1.5 had only 2 slots, clobbering outer-left operands);
    //Phase 10 audit rounds replaced every live-value use with claims and
    //removed PickTempSlot entirely — temps must never hold a live value.
    struct FuncContext {
        CompiledFunction* func = nullptr;
        std::unordered_map<std::string, uint16_t> localOffsets;  //name -> frame offset
        //v0.12.6 Task 7: a static local's name -> module slot index.
        //Function-scoped by construction (reads live in the declaring
        //function only), so the name key is unambiguous per context;
        //the declaration statement registers before any use can emit.
        std::unordered_map<std::string, uint16_t> staticLocalSlots;
        uint16_t nextOffset = 0;     //next free offset in the frame
        uint16_t tempSlot = 0;       //temp pool slot 0 (binary op left / condition eval)
        uint16_t tempSlot2 = 0;      //temp pool slot 1
        uint16_t tempSlot3 = 0;      //temp pool slot 2
        uint16_t tempSlot4 = 0;      //temp pool slot 3
        uint16_t returnSlot = 0;     //slot for function return value
        uint16_t callParamBase = 0;  //base of N-slot area for call arguments
        uint16_t callParamSlots = 0; //N = max callee formal count in body
        uint16_t evalAreaBase = 0;   //base of evalArea (disjoint from callParamBase)
        uint16_t evalAreaCursor = 0; //current claim offset in evalArea (stack-disciplined)
        uint16_t observedPeakCursor = 0; //max evalAreaCursor seen — asserted ≤ walker's peakDepth at function finalize (walker drift must fail loudly at compile time, not OOB at runtime)
        //K2 slice 5: every EvalAreaClaim appends its slice + root class;
        //BuildEvalAreaHandleMask OR-merges them per slot (the same slot
        //serves many claims across the function — union, not last-wins).
        struct ClaimClassRecord {
            uint16_t baseOffset;  //absolute frame offset of the slice
            uint16_t slots;
            uint8_t  slotClass;   //EvalSlotClass
        };
        std::vector<ClaimClassRecord> claimClasses;
        //Phase 8e-5: per-function counter for foreach hidden-local uniquification.
        //AllocLocal dedupes by name (VmBackend.cpp:2194); without uniquification,
        //nested foreach loops would collide on __foreach_iter / __foreach_i / __foreach_n.
        uint16_t foreachCounter = 0;
        //0.13.10 Task 9: storage identity moves from name to declaration.
        //The flat frame's name-keyed slot reuse aliases shadowed bindings
        //(loop head vs outer local, nested same-name heads, catch var,
        //block declarations). Every allocation site that owns a published
        //descriptor (local declarators incl. for-heads, foreach heads,
        //catch variables) records descriptor → slot here; the bare-name
        //routing consults it field-first, the same medicine the static
        //(v0.12.6) and captured (Task 6) channels already apply.
        std::unordered_map<const SnField*, uint16_t> localSlotOfDecl;
        //Per-function counter for the $-suffixed private slot names.
        uint16_t declSlotCounter = 0;
        //v0.12.7 Task 3: the declared return type of the function being
        //emitted (non-owning; null for void) — the return-boundary rank
        //check reads the annotation from it. Static-init contexts leave
        //the default (their synthesized functions are void).
        SnField* pDeclaredReturnType = nullptr;
        //Task 6: whether the declared return carries the & mark. Kept
        //beside pDeclaredReturnType because that points at the INNER
        //type node (ReturnType()->Field()) — the mark rides the wrapper.
        bool bDeclaredReturnRef = false;
        //v0.13.23 Task 6 (catch filters): catch clauses carrying a `when`
        //filter, recorded during body emission. Each filter's expression
        //emits as a trampoline AFTER the body's implicit return
        //(EmitPendingFilterTrampolines), where the trampoline's pc is
        //patched into the clause's tryBlocks row (filterPc). The tail
        //position keeps it outside every tryBlocks range, so a throw in
        //the filter's own call tree routes through the armed search
        //instead of re-entering this region's handler. pCatch is
        //non-owning (the AST outlives the emission pass); tryBlocksIdx
        //stays valid (rows are append-only while the body emits).
        struct PendingFilterTrampoline {
            uint16_t tryBlocksIdx = 0;
            uint16_t catchOff = 0;   //catch var's frame offset (display copy)
            SnCatchClause* pCatch = nullptr;
        };
        std::vector<PendingFilterTrampoline> pendingFilters;
    };
    FuncContext* m_currFunc = nullptr;

    //Phase 9d-2: the class whose methods are currently being generated.
    //super(...) statements look up the parent class ctor through it.
    //Set in GenerateAllBytecode's class loop; nullptr elsewhere.
    SnClassDecl* m_pCurrClass = nullptr;
    //v0.12.6 Task 7 (D11): the interface whose members are currently
    //being generated — the interface $staticInit arm reads it the way
    //the class arm reads m_pCurrClass. Set in the same walk; nullptr
    //elsewhere.
    SnInterfaceDecl* m_pCurrInterface = nullptr;

    //Phase 9c: identifier binding override stack for default-parameter
    //evaluation. When emitting a default expression that references earlier
    //formal params (e.g., foo(int a, int b = a + 1) called as foo(5)), the
    //resolver has decided each formal's slot in callParamBase. EmitCallArgs
    //pushes a scope mapping earlier formals' names to their slots before
    //evaluating the default; IdentifierExpr emit consults LookupOverride()
    //first and emits OP_VarLocal of the bound slot when matched.
    //
    //The stack (not a single map) supports nested default evaluation: a
    //default expression that itself calls a function with defaults would
    //push another scope recursively.
    std::vector<std::map<std::string, uint16_t>> m_OverrideStack;

    //When evaluating a default-param expression inside a method call,
    //`this` must resolve to callParamBase[0] (the caller-side slot where
    //the receiver was placed), NOT the hardcoded local 0. The default
    //expression is emitted in the caller's context, where local 0 is
    //the caller's own return slot or a temp — not `this`. This stack
    //is pushed/popped alongside OverrideScope; NK_ThisExpr consults
    //the top entry. A value of UINT16_MAX means "no override" (use
    //the normal method-internal path).
    std::vector<uint16_t> m_ThisOverrideStack;

    //RAII guard for a single binding-override scope. Pushes an empty map
    //on construction, pops on destruction (exception-safe).
    class OverrideScope {
        VmBackend& m_Backend;
    public:
        explicit OverrideScope(VmBackend& b) : m_Backend(b)
        {
            m_Backend.m_OverrideStack.emplace_back();
            //Inherit `this` from the enclosing scope (or mark as
            //unbound if no scope is active). This lets nested default
            //evaluation still see the right `this`.
            if (m_Backend.m_ThisOverrideStack.empty())
                m_Backend.m_ThisOverrideStack.push_back(UINT16_MAX);
            else
                m_Backend.m_ThisOverrideStack.push_back(
                    m_Backend.m_ThisOverrideStack.back());
        }
        ~OverrideScope()
        {
            m_Backend.m_OverrideStack.pop_back();
            m_Backend.m_ThisOverrideStack.pop_back();
        }
        void Add(const std::string& name, uint16_t slot)
        { m_Backend.m_OverrideStack.back()[name] = slot; }
        //Bind `this` to the caller-side callParamBase slot holding the
        //receiver object. Used when emitting method-call default params.
        void BindThis(uint16_t slot)
        { m_Backend.m_ThisOverrideStack.back() = slot; }
    };

    //RAII guard for claiming a slice of the evalArea. Each EmitCallArgs
    //invocation claims N slots (where N = callee formal count + slotBase).
    //Nested calls claim deeper slices, so inner bindings never overwrite
    //outer bindings. On destruction, the cursor restores automatically.
    class EvalAreaClaim {
        VmBackend& m_B;
        uint16_t   m_slots;
    public:
        //slotClass (K2 slice 5): the EvalSlotClass of every value this
        //claim parks. Dual (default) keeps the conservative both-domain
        //test. A site may pass a narrower class ONLY when it can
        //enumerate everything that transits the slice: nested emissions
        //use claim slots as their resultOffset, so a subtree argument
        //parks all its intermediates there (typing from the subtree's
        //final type alone is unsound). Overlapping claims OR-merge at
        //finalize — union, not last-wins.
        EvalAreaClaim(VmBackend& b, uint16_t slots,
                      uint8_t slotClass = ESC_Dual)
            : m_B(b), m_slots(slots)
        {
            auto& ctx = *m_B.m_currFunc;
            ctx.evalAreaCursor += m_slots * kFrameSlotBytes;
            if (ctx.evalAreaCursor > ctx.observedPeakCursor)
                ctx.observedPeakCursor = ctx.evalAreaCursor;
            ctx.claimClasses.push_back({ base(), m_slots, slotClass });
        }
        ~EvalAreaClaim()
        { m_B.m_currFunc->evalAreaCursor -= m_slots * kFrameSlotBytes; }
        uint16_t base() const
        { return m_B.m_currFunc->evalAreaBase
              + m_B.m_currFunc->evalAreaCursor
              - m_slots * kFrameSlotBytes; }
    };

    //Returns {true, slot} if `name` is bound in any active override scope
    //(innermost first), else {false, 0}.
    std::pair<bool, uint16_t> LookupOverride(const std::string& name) const
    {
        for (auto it = m_OverrideStack.rbegin();
             it != m_OverrideStack.rend(); ++it) {
            auto found = it->find(name);
            if (found != it->end())
                return {true, found->second};
        }
        return {false, 0};
    }

    //Returns {true, slot} if `this` is bound in the current override scope
    //(method-call default param emit), else {false, 0}.
    std::pair<bool, uint16_t> LookupThisOverride() const
    {
        if (m_ThisOverrideStack.empty())
            return {false, 0};
        uint16_t slot = m_ThisOverrideStack.back();
        if (slot == UINT16_MAX)
            return {false, 0};
        return {true, slot};
    }

    //--- prelude shadowing + handle-class certification (definitions in
    //backend/DeclPredicates.cpp; consumed by the registration walks and
    //the FieldOffsets mirror. The intrinsic binding table itself lives
    //compiler-side — builder/BindingTable.h).

    //One whole-tree pass collecting the shadowed prelude names (see the
    //m_shadowedPreludeNames member comment). Top-level members only:
    //prelude declarations are all root-level, and method-level shadowing
    //is per-class dispatch, not an unqualified-name question.
    void ComputeShadowedPreludeNames(SnNamespace& root);

    //True when THIS declaration is a prelude one whose unqualified name a
    //foreign declaration claims — the registration sites skip it (the
    //foreign declaration is the visible winner).
    bool IsShadowedPreludeDecl(const SnField& node) const;

    //True when this class declaration is a prelude builtin whose record
    //leads with the hidden __handle field (binding-table marker, §6.4).
    //Owner-gated: a user class sharing the name after shadowing is not
    //the builtin. Record insertion (CollectOwnClassFields) and the
    //FieldOffsets mirror consult the SAME predicate so the layouts
    //cannot diverge.
    bool IsHandleClassDecl(const SnField& decl) const;
};

//Intrinsic binding table (builtin-decls source-of-truth design §4.5):
//package-partitioned name→id rows for declarations implemented inside
//the VM — declared in builder/BindingTable.h since the concurrency
//import redesign moved the table to the compiler (it is compile-time
//declaration metadata; the runtime never reads it).

//v0.12.2 (the string-method signature table is retired): the number of
//argument slots a string-method call must stage (receiver excluded):
//substring 1 or 2, indexOf 1 or 2, toInt 0 or 1; every other method
//stages exactly its argument count. OP_CallIntrinsic carries no
//argument count, so a defaulted slot must still be staged and filled
//(substring's end with receiver.length() via OP_StrLen; indexOf's from
//with 0; toInt's radix with 10 — see the fill dispatch in
//EmitMemberTableStringMethod; the declared overloads are the interface,
//the intrinsic always reads every slot). Shared by the emitter and both
//frame walkers — the three sides keep ONE predicate (former table
//fields trailingDefault/maxArgs).
inline uint16_t StringMethodStagedArgCount(const std::string& name,
    uint16_t argCount)
{
    if (name == "substring" && argCount < 2) { return 2; }
    if (name == "indexOf") { return argCount < 2 ? 2 : argCount; }
    if (name == "toInt") { return argCount < 1 ? 1 : argCount; }
    return argCount;
}

//0.13.1c: abstract-record admission is a class-member concept — an
//interface method's bodylessness is intrinsic to the kind (its surface
//rides CompiledInterface.instanceMethods), so admitting a record for it
//would create a second, placeholder-named stub beside the interface's own
//rebuild. Shared by RegisterFunctions and the generation walk.
inline bool IsAbstractClassMember(const SnField& field)
{
    return field.ContainFlags(NF_Abstract)
        && field.Parent() != nullptr
        && field.Parent()->Kind() == NK_ClassDecl;
}

//The one definition of "owns a function record": a member occupies a row
//of the module function table (and, for a class member, of the owner's
//methodIndices) when it has a body, is native, is an imported stub, or is
//an abstract class member whose signature-only record the vtable still
//occupies. Both sides of the cross-module contract must use it — the
//producer's registration (RegisterFunctions, the generation walk) and the
//consumer's ownerOrdinal replay (CrossUnitOwnerMeta). The gap that makes
//this more than HasImplementation(): the consumer of a source-shipped
//package replays the library's declarations from source, where an abstract
//member has neither a body nor the imported-stub flag, so filtering on the
//implementation alone drops its row and shifts every later member's
//ordinal — nlink then matches the wrong row and refuses (or, on a
//coincidental name+arity match, silently binds) the call. At the
//producer's own-unit gate an imported stub never reaches the test
//(IsOwnUnit excludes NF_Imported), so HasImplementation()'s imported
//arm is inert there and the predicate stays equivalent to the
//body/native/abstract test it replaced.
inline bool IsRegisteredMember(const SnFunction& func)
{
    return func.HasImplementation() || IsAbstractClassMember(func);
}

} // namespace nlang
