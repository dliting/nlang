#include <cstdio>
/*---
    Slots.cpp — phase 6 per-unit symbol slot resolution family:
    SlotFor family (own table lookup vs. cross-unit placeholder slot),
    BuildTypeDesc leaf callbacks, constructor slot discovery.
    从 Register.cpp 拆出（phase 6 B1 产码切换战役）。
---*/
#include "VmBackend.h"
#include "builder/BuiltinNames.h"
#include "builder/SymbolSlots.hpp"
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExtraTypes.h>
#include <nlang/compiler/SyntaxTree.h>
#include <nlang/core/TypeArgSpelling.h>
#include "builder/ModuleRegistry.h"
#include <stdexcept>
#include <string>

namespace nlang {

//Phase 6 cross-unit reference slots (SymbolSlots.hpp supplies the table
//mechanics). All four helpers discriminate by IsOwnUnit first and THROW
//when an own declaration misses its table: a silent placeholder would
//target the unit's own module path and could "link" to itself, hiding
//the registration-order bug. Imported ENUM stubs (0.10.14) never enter
//m_enumIndexMap: the created stub is NF_Imported and reaches
//EnumSlotFor's placeholder-slot branch (the own-miss throw only fires
//for own declarations), so the cross-unit EnumSymbolSlot channel —
//dead until the enum stub landed — is the live path.
//v0.12.3 dictionary model: an instantiation carries no compiled
//records — the template row in its owning unit does. FunctionSlotFor
//and ClassSlotFor resolve that compile-time alias to the record owner
//at their entry, so every downstream decision (own-table hit in the
//template's unit, import slot everywhere else) reads an ordinary
//tree-attached declaration with a real owner tag.
uint32_t VmBackend::OwnFunctionSlotFor(SnFunction& callee) {
    auto it = m_funcIndexMap.find(&callee);
    if (it == m_funcIndexMap.end())
        throw std::runtime_error(
            "NLang backend: own function missing from the unit table: "
            + KeyOf(callee));
    return static_cast<uint32_t>(it->second);
}

uint32_t VmBackend::FunctionSlotFor(SnFunction& callee) {
    //An instantiation member's record lives on the template member
    //(RecordOwnerOfMember, recorded at clone time). Recursing once
    //here puts the whole own/cross-unit classification on the record
    //owner; the map holds clones only, so the recursion bottoms out.
    if (SnField* pOwner = m_pRegistry->DeclaredGenerics()
            .RecordOwnerOfMember(&callee))
        return FunctionSlotFor(*static_cast<SnFunction*>(pOwner));
    if (IsOwnUnit(callee))
        return OwnFunctionSlotFor(callee);
    //v0.12.6 Task 8: a $staticInit stub member (imported class or
    //interface initializer) addresses the producer's function table as
    //a NAMESPACED record — the producer registers it under its
    //qualified key OUTSIDE methodIndices (AppendClassMemberMethods and
    //RegisterInterfaces exclude it), so the owner-keyed member-ordinal
    //path cannot see it. Route to the namespace branch: the stub's
    //m_iProducerFuncIdx single-selects, arity 0 matches the record.
    const bool isStaticInit = IsStaticInitName(callee.Name());
    //Cross-unit methods/constructors carry the owner metadata computed
    //below in the slot record. Arity follows the TABLE convention
    //(formals + this for class, struct, and enum instance methods,
    //mirroring AllocParamsAndDefaults): the import record must match the
    //owning unit's registration or nlink's owner-keyed resolution
    //reports a signature miss. Statics take no this slot (their producer
    //frame has none); class/struct statics still carry the owner key and
    //member ordinal — 0.9.12 D-new-8: same-name same-arity static
    //overloads need the ordinal to single out a record, staticness alone
    //no longer disambiguates.
    const SyntaxNode* pParent = callee.Parent();
    const bool isStatic = callee.ContainFlags(NF_Static);
    const bool needsThis = !isStaticInit
        && pParent
        && (pParent->Kind() == NK_ClassDecl
            || pParent->Kind() == NK_StructDecl
            || pParent->Kind() == NK_EnumDecl)
        && !isStatic;
    auto meta = isStaticInit ? OwnerMemberMeta{}
                             : CrossUnitOwnerMeta(callee);
    ReplayNamespaceBranchOrdinal(meta, callee);
    return FunctionSymbolSlot(m_compiledModule,
        SymbolSlotModulePath(*m_pRegistry, callee), KeyOf(callee),
        static_cast<uint32_t>(
            callee.Params().size() + (needsThis ? 1 : 0)),
        meta.ownerClassKey, isStatic, meta.ownerKind, meta.ownerOrdinal);
}

//FunctionSlotFor's namespace-branch tail: free functions, interface
//statics, enum methods — CrossUnitOwnerMeta leaves ownerKind 0 + an
//empty owner key — carry the stub's producer function-table index as
//the record's ordinal, so nlink single-selects the callee's record
//instead of scanning by name+arity. Class/struct members keep the
//replayed member ordinal. A same-build cross-unit callee (an inlined
//library source, or another user unit in a project) is no stub and
//carries no created index — replay it from the shared declaration
//tree; without it, same-name same-arity overloads (the tensor
//elementwise family) link ambiguously.
void VmBackend::ReplayNamespaceBranchOrdinal(OwnerMemberMeta &meta,
        SnFunction &callee) {
    if (meta.ownerClassKey.empty()) {
        meta.ownerOrdinal = callee.m_iProducerFuncIdx;
        if (meta.ownerOrdinal == 0xFFFF)
            meta.ownerOrdinal = ProducerIdxOfCrossUnitFunc(callee);
    }
}

//v2.6 owner metadata for the cross-unit import record (phase6 design
//section 2: bare table keys cannot disambiguate two same-named
//same-arity members of one unit). A class/struct member — instance
//method, static method, or constructor — carries the owner's qualified
//key, the table kind (1 = class, 2 = struct — a bare key cannot tell a
//struct ctor from a same-named class method), and its ordinal in the
//owner's member table; enum methods and 0.9.10 D5 interface statics
//keep the namespace branch (kind 0): KeyOf gives them the
//enclosure-qualified key and the linker resolves them against the
//per-unit tables' function records. 0.9.11 D2: struct constructors
//join the class rule (owner key = the struct's qualified key, arity
//carries this). Overloaded members share name+paramCount (Vec(int) vs
//Vec(float), f(int) vs f(string)), so every member carries its ordinal
//— 0.9.12 D-new-8 generalized the ctor-only ordinal to all members.
//The producer registers every implemented member plus every abstract
//class member (signature-only record) into methodIndices in declaration
//order (constructors additionally into the parallel constructorIndices),
//so the scan below replays that fill order and counts within the list the
//callee belongs to: constructors index the ctor list, methods and statics
//index the method list with ctor entries skipped. IsRegisteredMember is
//the producer's registration filter (RegisterFunctions) shared verbatim,
//and the stub rebuild replays it in order, so the ordinal computed here
//addresses the right record on the wire in both .nproj and .ncu modes —
//and in the source-shipped-package mode, where the member declarations
//come from the library source and only this predicate keeps an abstract
//member's row counted.
VmBackend::OwnerMemberMeta VmBackend::CrossUnitOwnerMeta(
        const SnFunction& callee) const {
    OwnerMemberMeta meta;
    const SyntaxNode* pParent = callee.Parent();
    if (!pParent
        || (pParent->Kind() != NK_ClassDecl
            && pParent->Kind() != NK_StructDecl))
        return meta;
    auto& owner = static_cast<const SnField&>(*pParent);
    meta.ownerClassKey = KeyOf(owner);
    meta.ownerKind = (pParent->Kind() == NK_ClassDecl) ? 1 : 2;
    auto& members = (pParent->Kind() == NK_ClassDecl)
        ? static_cast<const SnClassDecl&>(*pParent).Members()
        : static_cast<const SnStructDecl&>(*pParent).Members();
    //The ctor/method split replays the producer's classification
    //(0.9.10 D2.4: a same-name static is a method, not the
    //constructor); the ordinal counts within the callee's own list.
    const bool calleeIsCtor = callee.Name() == owner.Name()
        && !callee.ContainFlags(NF_Static);
    uint16_t ordinal = 0;
    for (auto& member : members) {
        if (member.Kind() != NK_Function)
            continue;
        auto& fn = static_cast<const SnFunction&>(member);
        //v0.12.6 Task 8: the consumer stub appends a $staticInit member
        //(the imported initializer gate's callee). The producer's
        //methodIndices exclude it by name, so the ordinal replay skips
        //it too — counting it would shift every later member's ordinal
        //into the wrong record.
        if (IsStaticInitName(fn.Name()))
            continue;
        //Unregistered members have no table record at all (the producer's
        //filter skips bodyless non-native non-abstract decls; stub members
        //pass by construction). An abstract class member owns a
        //signature-only record, so it occupies a row here too.
        if (!IsRegisteredMember(fn))
            continue;
        const bool memberIsCtor = fn.Name() == owner.Name()
            && !fn.ContainFlags(NF_Static);
        if (memberIsCtor != calleeIsCtor)
            continue;
        if (&fn == &callee) {
            meta.ownerOrdinal = ordinal;
            break;
        }
        ++ordinal;
    }
    return meta;
}

uint32_t VmBackend::ClassSlotFor(SnClassDecl& decl) {
    //An instantiation rides the template's class row (same bare key —
    //the erasure identity). Recursing once puts the classification on
    //the record owner: own-table hit in the template's unit, the
    //standard import slot (template's module path + bare key) in every
    //other unit of the build. Template rows are not instantiations, so
    //the recursion bottoms out.
    if (decl.IsGenericInstantiation()) {
        if (auto* pTemplate = m_pRegistry->DeclaredGenerics()
                .InstanceOf(&decl))
            return ClassSlotFor(*pTemplate);
    }
    if (IsOwnUnit(decl)) {
        int idx = m_compiledModule.FindClass(KeyOf(decl));
        if (idx < 0) {
            throw std::runtime_error(
                "NLang backend: own class missing from the unit table: "
                + KeyOf(decl));
        }
        return static_cast<uint32_t>(idx);
    }
    return ClassSymbolSlot(m_compiledModule,
        SymbolSlotModulePath(*m_pRegistry, decl), KeyOf(decl));
}

uint32_t VmBackend::StructSlotFor(SnStructDecl& decl) {
    //v0.13.21 (NCU 2.35): a struct instantiation slots to its OWN
    //synthesized row ("main.Pair<int,string>" or "lib.Pair<string,int>"
    //— per-instantiation layout is what allocation and the nested-field
    //ring resolve against). RegisterStructs registers every shell this
    //unit names — cross-unit templates included — so the lookup keys on
    //the shell alone; the shell node is ownerless and IsOwnUnit cannot
    //answer for it, but its canonical spelling already carries the
    //template's module path.
    if (decl.IsGenericInstantiation()) {
        if (m_pRegistry->DeclaredGenerics().InstanceOfStruct(&decl)) {
            int idx = m_compiledModule.FindStruct(KeyOf(decl));
            if (idx < 0)
                throw std::runtime_error(
                    "NLang backend: struct instantiation missing from the "
                    "unit table: " + KeyOf(decl));
            return static_cast<uint32_t>(idx);
        }
    }
    if (IsOwnUnit(decl)) {
        int idx = m_compiledModule.FindStruct(KeyOf(decl));
        if (idx < 0)
            throw std::runtime_error(
                "NLang backend: own struct missing from the unit table: "
                + KeyOf(decl));
        return static_cast<uint32_t>(idx);
    }
    return StructSymbolSlot(m_compiledModule,
        SymbolSlotModulePath(*m_pRegistry, decl), KeyOf(decl));
}

uint32_t VmBackend::EnumSlotFor(SnEnumDecl& decl) {
    //Own enums: the registration order IS the enum table order
    //(m_enumIndexMap). Cross-unit: named placeholder slot. The own-miss
    //throw mirrors the other slot helpers (see FunctionSlotFor).
    if (IsOwnUnit(decl)) {
        auto it = m_enumIndexMap.find(&decl);
        if (it == m_enumIndexMap.end())
            throw std::runtime_error(
                "NLang backend: own enum missing from the unit table: "
                + KeyOf(decl));
        return static_cast<uint32_t>(it->second);
    }
    return EnumSymbolSlot(m_compiledModule,
        SymbolSlotModulePath(*m_pRegistry, decl), KeyOf(decl));
}

uint32_t VmBackend::StructTemplateSlotFor(SnStructDecl& decl) {
    //TypeDesc tier: a struct instantiation anchors the TEMPLATE's row
    //(the consumer rebuilds the instantiation spelling from the
    //template; the shell's own row stays the storage tier's anchor
    //through StructSlotFor — the class family draws the same split
    //inside ClassSlotFor's recursion). The recursion bottoms out: a
    //template row is never itself an instantiation. A shell without a
    //registered template is an upstream construction bug — the same
    //own-miss throw doctrine as every slot helper.
    if (decl.IsGenericInstantiation()) {
        if (auto* pTemplate = m_pRegistry->DeclaredGenerics()
                .InstanceOfStruct(&decl))
            return StructTemplateSlotFor(*pTemplate);
        throw std::runtime_error(
            "NLang backend: struct instantiation shell has no "
            "registered template");
    }
    return StructSlotFor(decl);
}

TypeDesc VmBackend::StorageTierTypeDescOf(const TypeDesc& td,
                                          SnField* pType) {
    //Only a top-level struct-instantiation leaf changes form: the VM's
    //value tier reads the slot desc's TOP kind and the closed row's
    //layout (StoreStaticSlot's in-place copy walks the closed row's
    //cell table; nested descriptor leaves never route there). The
    //argument subtrees are spelling-tier payload — dropped here.
    if (td.kind != RTK_GenericClassStructInst || !pType
        || pType->Kind() != NK_StructDecl)
        return td;
    TypeDesc storage = td;
    storage.kind = RTK_Struct;
    storage.typeIdx = static_cast<uint16_t>(
        StructSlotFor(static_cast<SnStructDecl&>(*pType)));
    storage.headSpelling.clear();
    storage.elems.clear();
    return storage;
}

//BuildTypeDesc leaf wiring (TypeDesc.h): named leaves slot through the
//same helpers as every other table reference — the arms are kind-gated
//in TypeDesc.cpp, so a cross-unit field or signature type lands as an
//import placeholder instead of degrading to RTK_NonSerialized.
TypeLeafSlots VmBackend::LeafSlotResolvers(const SnClassDecl* pDescribed) {
    TypeLeafSlots slots;
    slots.structSlotOf = [this](SnField& typeNode) {
        return StructSlotFor(static_cast<SnStructDecl&>(typeNode));
    };
    //v0.13.21 Task 9 (NCU 2.35): the instantiation leaf's template-row
    //anchor (StructTemplateSlotFor) — the signature tier's struct slot.
    slots.structTemplateSlotOf = [this](SnField& typeNode) {
        return StructTemplateSlotFor(
            static_cast<SnStructDecl&>(typeNode));
    };
    slots.classSlotOf = [this](SnField& typeNode) {
        return ClassSlotFor(static_cast<SnClassDecl&>(typeNode));
    };
    //v0.13.9 Task 12 (D14): the identity tier's interface row — same
    //helpers as every other table reference (InterfaceSlotFor throws on
    //an unregistered own interface, the ClassSlotFor doctrine).
    slots.interfaceSlotOf = [this](SnField& typeNode) {
        return InterfaceSlotFor(static_cast<SnInterfaceDecl&>(typeNode));
    };
    //v2.30 (v0.13.16 D-3wire): the identity tier's enum row — EnumSlotFor
    //already owns the own-table lookup and the cross-unit FindEnum dedup
    //(the same helpers as every other table reference).
    slots.enumSlotOf = [this](SnField& typeNode) {
        return EnumSlotFor(static_cast<SnEnumDecl&>(typeNode));
    };
    //v0.13.1 D7: the placeholder leaf's declared position — the same
    //registry interning the descriptor spellings use (TypeArgSpelling),
    //so the wire ordinal matches every other ordinal surface.
    //v0.13.20 Task 5 (display channel): when the walk describes a
    //display class's members, the placeholder leaf spells its
    //composed-row position instead — the display instance's row is the
    //composed list, not the owning template's table.
    slots.typeParamOrdinalOf = [this, pDescribed](SnField& typeNode) {
        const int displayPos = pDescribed
            ? DisplayArgIndexOf(*pDescribed, typeNode) : -1;
        return displayPos >= 0
            ? static_cast<uint8_t>(displayPos)
            : TypeParamOrdinalOfType(typeNode);
    };
    //v0.13.16 (M-1): the generic-instantiation arm's qualified head —
    //DescriptorSpellingOf is the descriptor space's sole producer
    //(two-key contract: the row keys stay erasure-bare, the descriptor
    //vocabulary is qualified), so the wire spelling speaks the same
    //vocabulary the loader's edge converter reads.
    slots.genericHeadSpellingOf = [this](SnField& typeNode) {
        return DescriptorSpellingOf(*m_pRegistry, typeNode);
    };
    return slots;
}

uint16_t VmBackend::CtorSlotFor(SnClassDecl& decl, uint16_t classSlot) {
    //0.9.11 T6 (D10) invariant: callers reach this only when the
    //resolver recorded no selected ctor (every user-type call site
    //routes through the AST-selected ctor via FunctionSlotFor) — i.e.
    //builtin/generic types with their single intrinsic ctor, and
    //ctor-less types answering 0xFFFF.
    //Own/builtin record (invariant: own entries occupy 0..n-1): the
    //table carries the ctor indices — PopulateClassMethods writes user
    //ctors in declaration order, the builtin writers push the intrinsic
    //ctor. [0] = that intrinsic ctor.
    const uint32_t ownCount = static_cast<uint32_t>(
        m_compiledModule.classes.size()
        - m_compiledModule.classImports.size());
    if (classSlot < ownCount) {
        const auto& ctors =
            m_compiledModule.classes[classSlot].constructorIndices;
        return ctors.empty() ? 0xFFFF : ctors[0];
    }
    //Cross-unit placeholder: no metadata by design — discover the ctor
    //declaration in the AST (PopulateClassMethods' Name() rule) and
    //slot it through FunctionSlotFor, which carries the v2.6 ownerKind
    //+ ownerOrdinal record. Post-T6 a user-type call always gets a
    //resolver selection (stub classes rebuild their ctor members in
    //constructorIndices order, source-peer classes carry the full AST),
    //so the scan only answers ctor-less placeholders; the shared
    //IsRegisteredCtor filter keeps the answer in step with what
    //codegen could register.
    for (auto& member : decl.Members()) {
        if (member.Kind() != NK_Function
            || member.Name() != decl.Name())
            continue;
        auto& ctor = static_cast<SnFunction&>(member);
        //0.9.10 D2.4: a same-name static is not the constructor.
        if (ctor.ContainFlags(NF_Static))
            continue;
        if (!IsRegisteredCtor(ctor))
            continue;
        return static_cast<uint16_t>(FunctionSlotFor(ctor));
    }
    return 0xFFFF;
}

} //namespace nlang
