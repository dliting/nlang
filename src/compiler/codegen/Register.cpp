/*---
    Register.cpp — 函数注册族与入口点解析（类族在 RegisterClass.cpp、
    struct 族在 RegisterStructs.cpp、接口在 RegisterInterfaces.cpp、
    数组在 RegisterArrayTypes.cpp、枚举在 RegisterEnums.cpp）。
    从 VmBackend.cpp 抽取（2026-09-25 可维护性重构，零行为变化）。
---*/
#include "VmBackend.h"
#include <nlang/core/TypeArgSpelling.h>
#include "builder/SymbolSlots.hpp"
#include <string>
#include <nlang/compiler/SyntaxTree.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnStatements.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include <nlang/compiler/Logger.h>
#include <nlang/runtime/NodeConsts.h>
#include "builder/ModuleRegistry.h"
#include "builder/ThreadNamespace.h"
#include "BuildEnvironment.h"
#include <cassert>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang {
namespace {

//v1.9 (debugger): source file path recorded per function. Imported
//stubs carry a location whose TransUnit() is null and are normally
//filtered by the body-less check inside RegisterFunctions; the null
//guards are defensive cover for anything that slips through. Hoisted
//here (phase 5) so the entry-point scan can name candidate files too.
static std::string SourceFilePathOf(const SnFunction& func) {
    auto* pLoc = func.Location();
    if (!pLoc) return std::string();
    auto* pTu = pLoc->TransUnit();
    return pTu ? pTu->FilePath() : std::string();
}

} // namespace

//Codegen-side accessor: every name written into or looked up in the VM
//tables goes through here, so the spelling cannot drift from what the
//resolver reports. Requires the registry injected by ModuleBuilder.
//Two-key contract (0.13.8 item 8): THIS is the row-key space — the key
//rules (member/prelude/generic-erasure cases) live in LinkKeyOf
//(builder/TypeArgSpelling.cpp); descriptor rows and intern keys take
//DescriptorSpellingOf instead and must never route through here.
std::string VmBackend::KeyOf(const SnField& field) const {
    NLANG_ASSERT(m_pRegistry && "VmBackend::KeyOf before SetModuleRegistry");
    return LinkKeyOf(*m_pRegistry, field);
}

//Phase 6 per-unit codegen: reset the per-unit tables and select the unit
//the registration walks will see.
void VmBackend::BeginUnit(uint32_t unitIdx, const std::string& modulePath) {
    m_currentUnitIdx = unitIdx;
    m_compiledModule = CompiledModule{};
    m_compiledModule.modulePath = modulePath;
    m_compiledModule.name = modulePath;
    m_entryKey.clear();
    m_funcIndexMap.clear();
    //0.12.6: per-unit slot map (mirrors staticSlots' own reset above).
    m_staticSlotByField.clear();
    m_enumIndexMap.clear();
    m_structFieldTypes.clear();
    m_listClassIdx = -1;
    m_dictClassIdx = -1;
    m_defaultEmitting.clear();
}

//Own-unit test for the registration walks and the slot helpers. Stubs
//(NF_Imported) are never own — they resolve to placeholder slots.
bool VmBackend::IsOwnUnit(const SnField& member) const {
    if (member.ContainFlags(NF_Imported))
        return false;
    //Owner-of-CONTEXT (ancestor walk), never the flat owner tag: class
    //and enum members carry no tag of their own, so a foreign unit's
    //method would fall to the NO_OWNER fallback below and ghost-register
    //— fully bytecode-compile — into every unit image, silently bypassing
    //the nlink import path for methods and constructors. The contexts
    //that still resolve NO_OWNER are the built-ins: own in every unit by
    //design. (v0.12.3 dictionary-model instantiations never reach this
    //classification — the slot throats resolve them to their template
    //rows first, and the registration walks never see detached nodes.)
    const uint32_t owner = m_pRegistry->OwnerOfContext(member);
    //Prelude members are own in EVERY unit image too (builtin-decls
    //source-of-truth design §6.7): each prelude unit is a library TU
    //and never generates, so its declared records ride each project
    //image — the declared mirror of the ownerless-builtin semantics
    //above. The mirror channel is class-only today: the v2.26 marker
    //and the stub builder's skip exist only on class rows, so a
    //prelude package declaring a struct or interface would re-create
    //the re-attribution defect for that kind.
    return owner == m_currentUnitIdx || owner == ModuleRegistry::NO_OWNER
        || m_pRegistry->IsPreludeModule(owner);
}

//Phase 6 D5, per declaration: the host DLL is the first-dot segment
//(nlang_<seg>.dll), so a native in a multi-segment package cannot name
//one yet (phase 6 lifts the limit). Returns true (after logging) when
//the declaration must be refused.
bool VmBackend::RejectMultiSegmentNativePackage(SnFunction& func) {
    const std::string pkg = m_pRegistry->PackageOf(func);
    if (pkg.find('.') == std::string::npos)
        return false;
    m_pEnv->Log(CLL_Error,
        "native function '%s': multi-segment package '%s' cannot name a "
        "host DLL yet.", KeyOf(func).c_str(), pkg.c_str());
    return true;
}

//Phase 6 per-unit driver pre-check (VmBackend.h contract): the refusal
//above for every function in the tree. The whole-tree walk — not
//per-function codegen — is the call site because library TUs are
//excluded from codegen: an inlined library declaring a dotted native
//must be refused at the consumer's compile time, not surface as a
//load-time failure nobody diagnostically owns.
bool VmBackend::RejectMultiSegmentNatives(SnNamespace& root) {
    bool refused = false;
    ForEachDeclNode(root, [&](SnField& node) {
        if (node.Kind() != NK_Function || !node.ContainFlags(NF_Native))
            return;
        if (RejectMultiSegmentNativePackage(static_cast<SnFunction&>(node)))
            refused = true;
    });
    return refused;
}


//结构体登记族（RegisterStructDecl/RegisterStructs/ResolveStructClassRefs）
//位于 RegisterStructs.cpp（尺寸守卫触发的拆分，一族一 TU）。

//数组类型发现与注册族（RegisterArrayType/WalkArrayType*）位于
//RegisterArrayTypes.cpp（2026-10-02 尺寸守卫触发的拆分）。

//枚举登记族（RegisterEnums/RegisterEnumMethods）位于
//RegisterEnums.cpp（0.10.14 v2.9 尺寸守卫触发的拆分，一表一 TU）。

//v1.9 (debugger): the source-file spelling lives in SourceFilePathOf
//(anonymous namespace, top of file) — shared with the entry-point scan.

void VmBackend::RegisterFunctions(SnNamespace& root) {
    m_funcIndexMap.clear();
    //Two-phase fill: the unit's own declarations first, then the
    //prelude/builtin-owned ones. The function-table layout is a
    //cross-process contract — a library build's npkg table and a
    //consumer's shadow replay must interleave identically, but tree
    //insertion order does not survive the trip (a library build parses
    //the library unit before the prelude; a consumer inlines the
    //prelude first, so a single tree-order pass drifts every prelude
    //ordinal and nlink rejects the import record at load). Ownership
    //phase is the invariant both processes agree on.
    for (const bool preludePhase : { false, true }) {
        ForEachDeclNode(root, [&](SnField& node) {
            if (node.Kind() != NK_Function)
                return;
            auto& func = static_cast<SnFunction&>(node);
            //Per-unit: only this unit's functions register — cross-unit
            //calls resolve through FunctionSlotFor placeholders. The
            //body/native gate below already skips imported stubs. A prelude
            //declaration whose unqualified name a foreign declaration claims does
            //not register (spec §6.8 — the foreign declaration is the
            //visible winner; same rule as the class sites).
            if (!IsOwnUnit(func) || IsShadowedPreludeDecl(func))
                return;
            const uint32_t owner = m_pRegistry->OwnerOfContext(func);
            if ((owner != m_currentUnitIdx) != preludePhase)
                return;
            //v0.12.3 dictionary model: a generic template's members ARE
            //the records — the template row is the one implementation
            //every instantiation shares (erasure naming keeps one key;
            //the instantiation copies never register).
            //Phase 9f: natives register like normal functions (the record
            //carries isNative + signature); a body-less non-native gets
            //no record — except the abstract CLASS member (0.13.1c, see
            //IsAbstractClassMember): its signature-only record IS the
            //obligation the consumer stub rebuilds the surface from.
            //Shared filter: see IsRegisteredMember and CrossUnitOwnerMeta.
            if (!IsRegisteredMember(func))
                return;
            CompiledFunction cf;
            cf.name = KeyOf(func);
            cf.sourceFile = SourceFilePathOf(func);
            //v2.20 (0.13.8 item 5): the declared access rides the record —
            //a free function's only access carrier on the wire.
            cf.access = static_cast<uint8_t>(func.AccessType());
            m_compiledModule.functions.push_back(std::move(cf));
            m_funcIndexMap[&func] = m_compiledModule.functions.size() - 1;
        });
    }
}

//The per-unit registration sequence — table layout only. Shared by the
//GenerateUnits loop (before bytecode emission) and the library shadow
//registration below; the order IS the layout contract.
void VmBackend::RegisterUnitTables(SnNamespace& root) {
    RegisterBuiltinClasses();
    //v0.13.9 Task 12 (D14): interface rows first — pure layout with no
    //table dependencies, so struct/class fieldTypeDescs and the
    //array-type pre-pass below can name interface rows
    //(BuildTypeDesc/RegisterArrayType identity tier).
    RegisterInterfaceRows(root);
    //v0.13.16 D-3: the enum table must precede every BuildTypeDesc
    //fill — its RTK_Enum arm slots own enums through it, and the
    //struct/class field descs and the superclass/implements edge fills
    //inside RegisterClasses/ResolveStructClassRefs below are all
    //enum-leaf sites (at the old late position those fills threw
    //"own enum missing from the unit table"). RegisterEnums is a pure
    //layout pass over the tree, so hoisting it changes no row order;
    //RegisterEnumMethods stays after RegisterFunctions (its walk
    //filters by the m_funcIndexMap that pass builds) and rebuilds the
    //own-enum prefix in front of the placeholder tail rows the passes
    //above appended through EnumSymbolSlot, so the five tables stay
    //parallel (see RegisterEnums.cpp).
    RegisterEnums(root);
    RegisterStructs(root);
    RegisterClasses(root);
    ResolveStructClassRefs();
    RegisterArrayTypes(root);
    RegisterFunctions(root);
    PopulateClassMethods(root);
    PopulateStructMethods(root);
    RegisterInterfaces(root);
    RegisterEnumMethods(root);
}

//Same-build cross-unit callees need their producer-side table index for
//the import record (nlink's authoritative selector) — inlined library
//sources AND sibling user units in a project build alike (same-name
//same-arity type overloads link ambiguously without it). The layout is
//built by this backend's own registration sequence, so the index is
//only knowable by RUNNING that sequence — a hand-replayed count would
//drift with every builtin change. Shadow-register every unit once
//(registration only, no bytecode, no image) and archive its function
//map AND static-slot map; the layout depends only on the unit's own
//declarations plus the constant builtin set, so it matches the producer
//exactly (staticSlots even more directly: the prelude declares no
//statics, so a unit's table is exactly its own declarations in order).
void VmBackend::ShadowRegisterUnits(SnNamespace& root) {
    const uint32_t count = m_pRegistry->ModuleCount();
    m_unitFuncIdxByModule.assign(count, {});
    m_unitStaticSlotIdxByModule.assign(count, {});
    for (uint32_t i = 0; i < count; ++i) {
        BeginUnit(i, m_pRegistry->ModulePathOf(i));
        RegisterUnitTables(root);
        auto& archived = m_unitFuncIdxByModule[i];
        archived.reserve(m_funcIndexMap.size());
        for (auto& kv : m_funcIndexMap)
            archived[kv.first] = static_cast<uint16_t>(kv.second);
        auto& archivedSlots = m_unitStaticSlotIdxByModule[i];
        archivedSlots.reserve(m_staticSlotByField.size());
        for (auto& kv : m_staticSlotByField)
            archivedSlots[kv.first] = kv.second;
    }
    //The shadow modules' tables must not leak into a real unit's image:
    //the first real BeginUnit resets every per-unit member anyway, but
    //an empty unit set would leave them standing — clear defensively.
    m_compiledModule = CompiledModule{};
}

uint16_t VmBackend::ProducerIdxOfCrossUnitFunc(const SnFunction& callee) {
    const uint32_t owner = m_pRegistry->OwnerOfContext(callee);
    if (owner == ModuleRegistry::NO_OWNER
        || owner >= m_unitFuncIdxByModule.size())
        return 0xFFFF;
    const auto& map = m_unitFuncIdxByModule[owner];
    const auto it = map.find(const_cast<SnFunction*>(&callee));
    return it != map.end() ? it->second : 0xFFFF;
}

//The static-slot mirror of ProducerIdxOfCrossUnitFunc: a same-build
//foreign static (an inlined library source's class static or interface
//runtime constant) needs the producer's staticSlots index as the import
//record rider. Folded consts answer 0xFFFF by design — they own no slot
//row in any image, and the constant-read phase consumes them before
//StaticSlotIndexOf ever asks.
uint16_t VmBackend::ProducerIdxOfCrossUnitStatic(
    const SnClassField& field) const {
    const uint32_t owner = m_pRegistry->OwnerOfContext(field);
    if (owner == ModuleRegistry::NO_OWNER
        || owner >= m_unitStaticSlotIdxByModule.size())
        return 0xFFFF;
    const auto& map = m_unitStaticSlotIdxByModule[owner];
    const auto it = map.find(const_cast<SnClassField*>(&field));
    return it != map.end() ? it->second : 0xFFFF;
}

//The single decision point for "which producer staticSlots index does
//this field address": the wire rider when the node carries one (a
//rebuilt .ncu stub), else the shadow-archive replay (a same-build
//foreign unit). Both rider-gated sites (StaticSlotIndexOf's foreign
//branch and EmitMemberStaticFieldRead's runtime-channel test) route
//through here so the two can never drift — the archive lookup for an
//imported stub is a no-op (empty archive row), so the unified query
//changes nothing for stub fields.
uint16_t VmBackend::EffectiveProducerSlotIdx(
    const SnClassField& field) const {
    if (field.m_iProducerSlotIdx != 0xFFFF)
        return field.m_iProducerSlotIdx;
    return ProducerIdxOfCrossUnitStatic(field);
}

//K1's per-module intrinsic stub append (RegisterThreadNamespaceFunctions)
//is gone: K3 materialized the thread package as stdlib/thread.n native
//declarations, which register through RegisterFunctions like every other
//native and get stamped onto the intrinsic channel by GenerateFunction's
//package-identity branch (GenerateUnits.cpp).

//Entry-candidate collection shared by the per-unit scan and the unit-set
//ambiguity pre-check: every root-level (non-method) `main` declared by a
//PROJECT unit, regardless of which unit owns it. Libraries never provide
//the entry; an untagged node has no unit to be a project member of.
std::vector<SnFunction*> VmBackend::CollectEntryCandidates(
    SnNamespace& root) {
    std::vector<SnFunction*> candidates;
    for (auto& member : root.Members()) {
        if (member.Kind() != NK_Function)
            continue;
        auto& func = static_cast<SnFunction&>(member);
        if (func.Name() != "main")
            continue;
        //A method named main is never the entry: methods dispatch
        //through their receiver (IsTypeMember).
        if (IsTypeMember(func))
            continue;
        const uint32_t owner = m_pRegistry->OwnerOf(func);
        if (owner == ModuleRegistry::NO_OWNER
            || m_pRegistry->IsLibraryModule(owner))
            continue;
        candidates.push_back(&func);
    }
    return candidates;
}

//Shared reporter for the two ambiguity gates (the unit-set pre-check
//RejectAmbiguousUnitEntries and the invariant tripwire in
//FindEntryCandidate): every candidate is named by key and source file.
void VmBackend::LogAmbiguousEntries(
    const std::vector<SnFunction*>& candidates) {
    std::string msg = "entry point is ambiguous:";
    for (auto* pFunc : candidates) {
        msg += " '" + KeyOf(*pFunc) + "' ("
            + SourceFilePathOf(*pFunc) + ");";
    }
    msg += " keep exactly one main() in the project.";
    m_pEnv->Log(CLL_Error, "%s", msg.c_str());
}

//Entry = a root-level (non-method) `main` declared by a PROJECT unit.
//Libraries never provide the entry; a module with zero candidates keeps
//entryPoint = -1 and nvm reports "no entry point" instead of today's
//"no 'main' function found". Same-directory duplicates are rejected by
//the merged-namespace front end at resolve time, and different-directory
//mains by the RejectAmbiguousUnitEntries pre-check, so the >1 branch
//below is an invariant tripwire.
SnFunction* VmBackend::FindEntryCandidate(SnNamespace& root) {
    std::vector<SnFunction*> own;
    for (SnFunction* pFunc : CollectEntryCandidates(root)) {
        //Per-unit: each unit's image resolves only its own entry
        //candidate, so the entry lands in its owning unit's image and
        //every other unit's image stays entry-less.
        const uint32_t owner = m_pRegistry->OwnerOf(*pFunc);
        if (owner != m_currentUnitIdx)
            continue;
        own.push_back(pFunc);
    }
    if (own.empty())
        return nullptr;
    if (own.size() > 1) {
        LogAmbiguousEntries(own);
        return nullptr;
    }
    return own.front();
}

//Phase 6 per-unit driver pre-check (VmBackend.h contract): the per-unit
//owner gate in FindEntryCandidate cannot see sibling units' candidates,
//so the whole unit set is judged here before any image is built.
bool VmBackend::RejectAmbiguousUnitEntries(SnNamespace& root) {
    std::vector<SnFunction*> candidates = CollectEntryCandidates(root);
    if (candidates.size() < 2)
        return false;
    LogAmbiguousEntries(candidates);
    return true;
}

void VmBackend::ResolveEntryPoint(SnNamespace& root) {
    m_compiledModule.entryPoint = -1;
    m_entryKey.clear();
    SnFunction* pEntry = FindEntryCandidate(root);
    if (!pEntry)
        return;   //entryPoint stays -1: no entry point in this module
    if (pEntry->ContainFlags(NF_Native) || !pEntry->Body()) {
        //The native record exists, but executing the entry must not
        //silently dispatch through the host table; a body-less non-native
        //main registers no function record, so its key would dangle —
        //either way the entry is not executable. Name the key.
        m_pEnv->Log(CLL_Error,
            "entry point '%s' is not a compiled function: main must have"
            " a body and not be a host-table declaration.",
            KeyOf(*pEntry).c_str());
        return;
    }
    m_entryKey = KeyOf(*pEntry);
    m_compiledModule.entryPoint = m_compiledModule.FindFunction(m_entryKey);
}

} //namespace nlang
