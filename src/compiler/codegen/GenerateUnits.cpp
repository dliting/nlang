/*---
    GenerateUnits.cpp — 字节码产码驱动：单函数发射（GenerateFunction）、
    每单元的字节码游走（GenerateAllBytecode）与逐单元驱动（GenerateUnits）。
    从 VmBackend.cpp 拆出（phase 6 B1 产码切换战役）。
---*/
#include "VmBackend.h"
#include "builder/ModuleRegistry.h"
#include "builder/ThreadNamespace.h"
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <nlang/compiler/SnData.h>

namespace nlang {

void VmBackend::GenerateAllBytecode(SnNamespace& root) {
    //v0.12.3 dictionary model: a generic template's members ARE the
    //emitted records — they sit in the syntax tree, so the plain
    //recursive walk emits them like any other member. Instantiation
    //copies are compile-time types and never reach emission.
    GenerateBytecodeRecursive(root);
    //Phase 5: entryPoint write-side close-out (definition in Register.cpp).
    ResolveEntryPoint(root);
}

//Per-function emission driver. The record is emitted OUT of the table:
//body emission can append placeholder function records (a cross-unit
//call slots through FunctionSymbolSlot), reallocating
//m_compiledModule.functions — a record left in the table (and
//FuncContext::func pointing into it) would dangle across it. The
//vacated slot keeps the index reserved; nothing reads own records
//during emission (placeholder dedup scans the import region only),
//and the finished record moves back after.
void VmBackend::GenerateFunction(SnFunction& func, size_t funcIdx) {
    CompiledFunction compiledFunc =
        std::move(m_compiledModule.functions[funcIdx]);

    CollectSignatureTypeDescs(func, compiledFunc);

    if (func.ContainFlags(NF_Native) || func.ContainFlags(NF_Abstract)) {
        //Body-less records (native Phase 9f / abstract 0.13.1c). A
        //dotted module's native is admitted since 0.13.18: the loader
        //resolves the qualified key at call time, host DLL = first segment.
        EmitBodylessFunctionRecord(func, compiledFunc);
        //v2.37: native faces carry their own @requires summaries
        //(blocking=true by definition); capture runs on this arm too.
        CaptureContractSummary(func, compiledFunc, funcIdx);
        m_compiledModule.functions[funcIdx] = std::move(compiledFunc);
        return;
    }

    FuncContext ctx;
    InitFunctionContext(func, ctx, compiledFunc);

    AllocParamsAndDefaults(func, ctx, compiledFunc);
    CallSlotStats stats = ReserveReturnAndCallSlots(func, ctx, compiledFunc);

    BytecodeEmitter emitter;
    EmitBodyAndImplicitReturn(func, ctx, emitter);
    //v0.13.23 Task 6 (catch filters): `when` filter trampolines emit at
    //the tail (outside every tryBlocks range) and patch the rows'
    //filterPc before the bytecode is taken.
    EmitPendingFilterTrampolines(ctx, emitter);

    compiledFunc.bytecode = emitter.TakeBytes();
    compiledFunc.localsSize = ctx.nextOffset;

    //Size check before the drift tripwire: user-facing limit (logged)
    //outranks internal invariant (throws) when both fire.
    CheckFunctionBytecodeSize(func, compiledFunc.bytecode);
    CheckEvalAreaWalkerDrift(func, ctx, stats);
    CheckLineTableInvariants(func, compiledFunc);
    BuildEvalAreaHandleMask(compiledFunc, ctx);

    m_currFunc = nullptr;
    //v2.37: the record is final here — capture its summary content and
    //direct effect face (blocking settles at FinalizeContractSummaries).
    CaptureContractSummary(func, compiledFunc, funcIdx);
    m_compiledModule.functions[funcIdx] = std::move(compiledFunc);
}

//Per-function emission context: the FuncContext fields the return-
//boundary checks read, plus the backend members that must not leak the
//previous function's state — the current context pointer; the defer
//block depth (0 by construction, functions emit sequentially — the
//reset only guards a mid-emission exception leaving it stale); and the
//current emitter, nulled so AllocLocal (which runs for params before
//body emission) reads a defined null instead of the previous function's
//destroyed emitter and records declPc 0 ("live from entry") for
//params/__this.
void VmBackend::InitFunctionContext(SnFunction& func, FuncContext& ctx,
                                    CompiledFunction& compiledFunc) {
    ctx.func = &compiledFunc;
    ctx.nextOffset = 0;
    //v0.12.7 Task 3: the return-boundary rank check reads the declared
    //return type's annotation (the resolved type expr's Field() is the
    //interned token).
    auto* pRetType = func.ReturnType();
    ctx.pDeclaredReturnType = pRetType ? pRetType->Field() : nullptr;
    ctx.bDeclaredReturnRef = pRetType && pRetType->ContainFlags(NF_Ref);
    m_currFunc = &ctx;
    m_deferBlockDepth = 0;
    m_pCurrEmitter = nullptr;
}

//Finalize-time limit check: the executor reads a jump operand as an
//absolute in-function uint16 pc (VmExecutor::OpJump: ReadUint16 then
//Seek), and the debug line table records the same offsets — so a function
//whose code reaches kMaxFunctionBytecodeBytes has branch targets that
//silently wrap to low addresses (the differential-fixture silent-exit
//family: a 65 KiB main skipped its tail with no error anywhere). Reject
//the build with a named diagnostic instead of emitting corrupt bytecode;
//the artifact stays unwritten because BuildUnitImages gates on HasError.
void VmBackend::CheckFunctionBytecodeSize(
    const SnFunction& func, const std::vector<uint8_t>& bytecode) {
    if (bytecode.size() < kMaxFunctionBytecodeBytes)
        return;
    m_pEnv->Log(CLL_Error, func.Location(),
        "function '%s' compiled to %u bytes of bytecode, over the %u-byte "
        "limit for jump offsets in one function (split it into smaller "
        "functions)",
        func.Name().c_str(), static_cast<unsigned>(bytecode.size()),
        static_cast<unsigned>(kMaxFunctionBytecodeBytes - 1));
}

//GenerateFunction's native arm. A FuncContext lets FillNativeFunctionRecord
//call AllocLocal (frame-layout locals for the kind-裁决 chain); null the
//emitter so AllocLocal reads a defined null (not the previous function's
//destroyed emitter).
void VmBackend::EmitNativeFunctionRecord(SnFunction& func,
                                        CompiledFunction& compiledFunc) {
    FuncContext ctx;
    ctx.func = &compiledFunc;
    ctx.nextOffset = 0;
    m_currFunc = &ctx;
    m_pCurrEmitter = nullptr;
    FillNativeFunctionRecord(func, compiledFunc);
    StampIntrinsicChannel(func, compiledFunc);
    m_currFunc = nullptr;
}

//GenerateFunction's abstract arm (0.13.1c): the same FuncContext dance —
//AllocLocal needs a live context — but no intrinsic stamp (abstract has
//no intrinsic channel; the resolve-time contracts reject anything else
//body-less, and the grammar exempts native spellings from creating).
void VmBackend::EmitAbstractFunctionRecord(SnFunction& func,
                                           CompiledFunction& compiledFunc) {
    FuncContext ctx;
    ctx.func = &compiledFunc;
    ctx.nextOffset = 0;
    m_currFunc = &ctx;
    m_pCurrEmitter = nullptr;
    FillAbstractFunctionRecord(func, compiledFunc);
    m_currFunc = nullptr;
}

//GenerateFunction's body-less dispatch: native (host table + binding-table
//stamp) vs abstract (plain obligation record).
void VmBackend::EmitBodylessFunctionRecord(SnFunction& func,
                                           CompiledFunction& compiledFunc) {
    if (func.ContainFlags(NF_Native))
        EmitNativeFunctionRecord(func, compiledFunc);
    else
        EmitAbstractFunctionRecord(func, compiledFunc);
}

//The intrinsic-channel owner of a native declaration. Owner-of-CONTEXT,
//not the flat tag: class members carry no owner tag of their own (the
//IsOwnUnit contract), so a declared prelude ctor/method would read
//NO_OWNER from the flat tag and never stamp. A generic template's
//native members sit in the tree under their owning unit, so the context
//walk resolves them like every other member.
uint32_t VmBackend::IntrinsicChannelOwnerOf(const SnFunction& func) const
{
    return m_pRegistry->OwnerOfContext(func);
}

//StampIntrinsicChannel: the binding-table arm of the native record
//(builtin-decls source-of-truth design §4.5). A declaration whose
//OWNING unit's package has binding-table rows flips onto the intrinsic
//channel — isNative=false + intrinsicId, signature metadata kept
//(cross-module stubs rebuild from it). Identity is the owning unit's
//module path alone, never the library flag (K3: the concurrent project packs
//thread.n as a project unit). Two arms: package-level free functions
//key "pkg.func" (the thread channel as today); type members key
//"Class.method" / constructors "Class" — declared methods must stamp
//so the intrinsicId dispatch sites stay live. Keys outside the table
//keep host-native dispatch (the ordinary native channel).
void VmBackend::StampIntrinsicChannel(SnFunction& func,
                                      CompiledFunction& compiledFunc) {
    const SyntaxNode* pParent = func.Parent();
    const bool bTypeMember = pParent
        && (pParent->Kind() == NK_ClassDecl
            || pParent->Kind() == NK_InterfaceDecl
            || pParent->Kind() == NK_EnumDecl
            || pParent->Kind() == NK_StructDecl);
    const uint32_t owner = IntrinsicChannelOwnerOf(func);
    if (owner == ModuleRegistry::NO_OWNER)
        return;
    const std::string packagePath = m_pRegistry->ModulePathOf(owner);
    if (!IsStampedBindingPackage(packagePath))
        return;
    //Constructor spelling mirrors AppendClassMemberMethods'
    //classification (same-name non-static member), so the stamping gate
    //and the method tables cannot drift. The four enclosing kinds are
    //all SnField-derived; the cast is the name/flag accessor.
    const SnField& parentField = static_cast<const SnField&>(*pParent);
    std::string key;
    if (!bTypeMember)
        key = packagePath + "." + func.Name();
    else if (func.Name() == parentField.Name()
        && !func.ContainFlags(NF_Static))
    {
        //Arity-aware ctor key: a zero-formal ctor keys bare (the shape
        //every single-ctor prelude class relied on), an N-formal ctor
        //keys "Class/N" — two same-named ctor overloads need two
        //distinct binding keys (Channel's unbounded/bounded pair).
        key = func.Params().size() == 0
            ? parentField.Name()
            : parentField.Name() + "/"
              + std::to_string(func.Params().size());
    }
    else
        key = parentField.Name() + "." + func.Name();
    const uint16_t intrinsicId = LookupIntrinsicId(packagePath, key);
    if (intrinsicId != INTR_None) {
        compiledFunc.isNative = false;
        compiledFunc.intrinsicId = intrinsicId;
    }
}

//Phase 6 per-unit build (VmBackend.h contract): one image per unit, every
//cross-unit reference left as a placeholder slot + import record — nothing
//external is merged in; the load-time linker resolves the placeholders
//from the peer images.

//Stage-2 emit gate helper: rank of the expression's resolved array token.
uint8_t VmBackend::EmitGateRankOf(const SnExpression& expr)
{
    auto* pType = expr.IsResolved() ? expr.EvalDataType() : nullptr;
    if (!pType || pType->Kind() != NK_ArrayTypeToken)
        return 0;
    return static_cast<SnArrayTypeToken*>(pType)->Rank();
}

//The whole-tree passes that must precede per-unit codegen: the
//entry-ambiguity refusal (its concern spans units, so it is not
//judgeable from inside the per-unit loop — library TUs never reach
//codegen, and each unit's entry scan only sees its own candidates;
//the refusal logs and fails the build), the §6.8 shadowed-prelude set
//(which prelude unqualified names a foreign declaration claims — the
//registration walks below consult the set; it must precede
//ShadowRegisterUnits: the shadow replays the registration sequence to
//archive producer function-table indices, and a set-less shadow would
//apply the §6.8 gate differently from the real pass, drifting every
//archived ordinal — the replay is the cross-unit import record's
//selector; nlink rejects the drifted record at load), and the
//producer function-table archive (Slots.cpp reads the authoritative
//index from these archives — same-name type overloads across units
//single-select through it).
bool VmBackend::PrepareUnitTree(SnNamespace& root)
{
    if (RejectAmbiguousUnitEntries(root))
        return false;
    ComputeShadowedPreludeNames(root);
    ShadowRegisterUnits(root);
    return true;
}

VmBackend::UnitBuildResult VmBackend::GenerateUnits(
    SnNamespace& root, const std::vector<uint32_t>& unitIdxs) {
    if (!PrepareUnitTree(root))
        return {};
    UnitBuildResult out;
    for (uint32_t unitIdx : unitIdxs) {
        BeginUnit(unitIdx, m_pRegistry->ModulePathOf(unitIdx));
        RegisterUnitTables(root);
        //0.9.10 D5 / 0.10.14: the interface and enum-method tables index
        //the function records RegisterUnitTables created and precede
        //bytecode generation (body emission can append placeholder
        //records whose indices must stay out of the own region).
        GenerateAllBytecode(root);
        //v2.37: every record is final (the intrinsic channel has stamped
        //its flags) — close the summaries' blocking bit over the
        //own-unit call graph, then clear the per-unit capture map.
        FinalizeContractSummaries();
        //Entry collection: the pre-check above already refused a unit
        //set with two executable mains, so at most one unit owns an
        //entry and first-wins needs no tie-break — the per-unit gate in
        //ResolveEntryPoint routes the entry to its owning unit's image
        //only.
        if (!m_entryKey.empty())
            out.entryKey = m_entryKey;
        out.units.push_back(std::move(m_compiledModule));
    }
    //Drop the unit selection so a reused instance cannot leak the last
    //unit's filter into a later walk.
    m_currentUnitIdx = NO_UNIT;
    return out;
}

//K2 slice 5: root class for one RTK kind byte. The kinds mirror
//MarkFrameLocals' routing exactly — string slots carry store handles,
//the reference kinds carry heap indices, everything else is scalar.
//A T slot's representation depends on the instantiation (store handle,
//heap index or inline scalar), unknowable at compile time, so it takes
//the conservative both-domain class: over-marking is safe in a non-
//moving GC, a miss would dangle.
uint8_t VmBackend::EvalSlotClassOfKind(uint8_t rtk) {
    switch (rtk) {
    case RTK_String:
        return ESC_StrHandle;
    case RTK_Struct:
    case RTK_Class:
    case RTK_Array:
    case RTK_ArrayView:   //v0.12.7: runtime-only view kind — never declared today, mapped for kind-table completeness
    case RTK_Func:
    case RTK_Byref:       //v0.13.9 phase ③: the pair's base handle is always a heap-domain record (single domain — no Dual)
    case RTK_ByrefCell:   //Task 11: the cell-addressed & family — same low-half base handle
    case RTK_Promoted:    //Task 11: the promoted slot's low half is its box handle (same single domain)
        return ESC_HeapIndex;
    case RTK_TypeParam:
        return ESC_Dual;
    default:
        return ESC_None;
    }
}

//K2 slice 5: pack the per-slot root classes for the frame band
//[paramCount, localsSize). Union semantics, layered by slot ownership:
//every slot starts None (nothing live claimed it); the fixed scratch
//region [band start, evalAreaBase) — temp pool plus callParam staging,
//whose values are heterogeneous or transient — is forced to the
//conservative Dual; named locals and the return slot are ASSIGNED their
//declared kind (each exclusively owns its slot); claim classes OR in,
//which can only widen (the same slot serves many claims across the
//function — union, not last-wins, and never narrower than any one
//claim). OR-merging into a Dual-initialized array would make every
//claim a no-op — the None start is what makes claim precision carry.
//Params are not in the band — their kinds are declared and
//MarkFrameLocals keeps scanning them precisely.
void VmBackend::BuildEvalAreaHandleMask(CompiledFunction& cf,
                                        const FuncContext& ctx) {
    const size_t totalSlots = cf.localsSize / kFrameSlotBytes;
    if (totalSlots <= cf.paramCount) {
        cf.evalAreaHandleMask.clear();  //bandless (native/builtin records)
        return;
    }
    const size_t bandSlots = totalSlots - cf.paramCount;
    std::vector<uint8_t> classes(bandSlots, ESC_None);
    const size_t scratchEnd = ctx.evalAreaBase / kFrameSlotBytes
        - cf.paramCount;
    for (size_t i = 0; i < scratchEnd && i < bandSlots; ++i)
        classes[i] = ESC_Dual;
    for (const auto& ld : cf.locals) {
        if (ld.isParam)
            continue;
        const size_t idx = ld.offset / kFrameSlotBytes - cf.paramCount;
        if (idx < bandSlots)  //defensive vs. multi-slot descriptors
            classes[idx] = EvalSlotClassOfKind(ld.typeKind);
    }
    if (cf.returnTypeKind != RTK_Void) {
        const size_t idx = ctx.returnSlot / kFrameSlotBytes - cf.paramCount;
        if (idx < bandSlots)
            classes[idx] = EvalSlotClassOfKind(
                static_cast<uint8_t>(cf.returnTypeKind));
    }
    for (const auto& rec : ctx.claimClasses) {
        const size_t first = rec.baseOffset / kFrameSlotBytes
            - cf.paramCount;
        for (size_t i = 0; i < rec.slots; ++i)
            if (first + i < bandSlots)
                classes[first + i] |= rec.slotClass;
    }
    cf.evalAreaHandleMask.assign((bandSlots + 3) / 4, 0);
    for (size_t i = 0; i < bandSlots; ++i)
        cf.evalAreaHandleMask[i >> 2] |=
            static_cast<uint8_t>(classes[i] << ((i & 3) * 2));
}

} //namespace nlang
