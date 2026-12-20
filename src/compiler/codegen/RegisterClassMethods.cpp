/*---
    RegisterClassMethods.cpp — class/struct method-table population
    (AppendClassMemberMethods / PopulateClassMethods /
    PopulateStructMethods), moved verbatim from RegisterClass.cpp
    (v0.13.21 source-size guard split, zero behavior change). The
    member-table population semantics, keys and comments match the
    original implementation exactly; the deferred wire descriptor
    population still lives in RegisterClassEdges.cpp (same-cause
    split precedent).
---*/
#include "VmBackend.h"
#include "builder/ModuleRegistry.h"
#include "builder/BuiltinNames.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/runtime/NodeConsts.h>

namespace nlang {

//PopulateClassMethods worker: one class's method/ctor tables from its AST
//members in declaration order (keys on m_funcIndexMap, hence a member).
void VmBackend::AppendClassMemberMethods(SnClassDecl& sn, CompiledClass& cc) {
    for (auto& child : sn.Members()) {
        if (child.Kind() != NK_Function)
            continue;
        //v0.12.6 D2: the synthesized "$staticInit" member is not part
        //of the callable surface — a consumer stub must not rebuild it
        //as a ghost method. Its index rides staticInitFuncIdx instead.
        if (IsStaticInitName(child.Name())) {
            auto it = m_funcIndexMap.find(static_cast<SnFunction*>(&child));
            if (it != m_funcIndexMap.end())
                cc.staticInitFuncIdx = static_cast<uint16_t>(it->second);
            continue;
        }
        auto it = m_funcIndexMap.find(static_cast<SnFunction*>(&child));
        if (it == m_funcIndexMap.end())
            continue;
        uint16_t funcIdx = static_cast<uint16_t>(it->second);
        //0.9.12 (v2.7): the method table carries every member function —
        //static and instance — with its declared access and virtuality in
        //parallel byte arrays, so a consumer stub rebuilds the same
        //visibility the producer compiled. The v2.4 public-static index
        //block is gone: staticness already rides CompiledFunction
        //.isStatic, and private statics now travel on the wire for the
        //consumer's contract checks (they stay call-invisible through the
        //rebuilt stub's access).
        cc.methodIndices.push_back(funcIdx);
        cc.methodAccess.push_back(
            static_cast<uint8_t>(child.AccessType()));
        cc.methodVirtual.push_back(
            child.ContainFlags(NF_Virtual) ? 1 : 0);
        //0.9.10 D2.4: a same-name static method is not the constructor
        //(declaration order must not matter). 0.9.11 (v2.6): plural
        //record in declaration order — the ordinal within this vector is
        //the cross-module ownerOrdinal selector (overloads share the bare
        //name). 0.9.12 (v2.7): constructorAccess parallels it so the
        //consumer rebuilds each ctor with its declared access.
        if (child.Name() == sn.Name()
            && !child.ContainFlags(NF_Static))
        {
            cc.constructorIndices.push_back(funcIdx);
            cc.constructorAccess.push_back(
                static_cast<uint8_t>(child.AccessType()));
        }
    }
}

void VmBackend::PopulateClassMethods(SnNamespace& root) {
    ForEachDeclNode(root, [&](SnField& node) {
        if (node.Kind() != NK_ClassDecl)
            return;
        //Per-unit: a class stub has no AST methods, and foreign units'
        //classes keep their own image's method table — neither
        //contributes here. A shadowed prelude class skips entirely:
        //this pass CLEAR-AND-REFILLS the tables it touches, so letting a
        //shadowed prelude class through would replace the user class's
        //method table with the (retired) prelude one.
        if (node.IsImported() || !IsOwnUnit(node)
            || IsShadowedPreludeDecl(node))
            return;
        auto& sn = static_cast<SnClassDecl&>(node);
        int ccIdx = m_compiledModule.FindClass(KeyOf(sn));
        if (ccIdx < 0) return;
        auto& cc = m_compiledModule.classes[static_cast<size_t>(ccIdx)];
        cc.methodIndices.clear();
        cc.methodAccess.clear();
        cc.methodVirtual.clear();
        cc.constructorIndices.clear();
        cc.constructorAccess.clear();
        AppendClassMemberMethods(sn, cc);
    });
}

//0.9.11 D2: struct constructors are registered unqualified-name members (a
//struct declares no general methods), so the declaration-order ordinal
//within constructorIndices is the only stable cross-module selector
//(SymbolImport::ownerOrdinal). m_funcIndexMap is exactly the set of
//registered functions, so an unregistered ctor contributes nothing.
void VmBackend::PopulateStructMethods(SnNamespace& root) {
    ForEachDeclNode(root, [&](SnField& node) {
        if (node.Kind() != NK_StructDecl)
            return;
        //Per-unit: a struct stub has no AST members, and foreign units'
        //structs keep their own image's metadata — neither contributes.
        if (node.IsImported() || !IsOwnUnit(node))
            return;
        auto& sn = static_cast<SnStructDecl&>(node);
        int csIdx = m_compiledModule.FindStruct(KeyOf(sn));
        if (csIdx < 0) return;
        auto& cs = m_compiledModule.structs[static_cast<size_t>(csIdx)];
        cs.constructorIndices.clear();
        cs.constructorAccess.clear();
        for (auto& child : sn.Ctors()) {
            auto it = m_funcIndexMap.find(static_cast<SnFunction*>(&child));
            if (it != m_funcIndexMap.end()) {
                cs.constructorIndices.push_back(
                    static_cast<uint16_t>(it->second));
                //0.9.12 (v2.7): declared access parallel to the index
                //vector — a private struct ctor stays private across
                //the module border.
                cs.constructorAccess.push_back(
                    static_cast<uint8_t>(child.AccessType()));
            }
        }
    });
    //v0.13.21: an instantiation's ctor records stay on the template row
    //(the dictionary model — the shell owns no records); copy the
    //template's ctor surfaces to the shell row so consumers see them.
    //Own-unit templates only — a cross-unit template's ctor indices are
    //provider-unit function indices the shell row cannot carry (nlink
    //binds ctor records to the pushing unit's own function table); the
    //consumer resolves shell ctors through the owner-keyed import.
    auto& generics = m_pRegistry->DeclaredGenerics();
    generics.ForEachStructInstance([&](SnStructDecl& shell) {
        const SnStructDecl* pTemplate = generics.InstanceOfStruct(&shell);
        if (!pTemplate || !IsOwnUnit(*pTemplate))
            return;
        const int tmplIdx = m_compiledModule.FindStruct(KeyOf(*pTemplate));
        const int shellIdx = m_compiledModule.FindStruct(KeyOf(shell));
        if (tmplIdx < 0 || shellIdx < 0)
            return;
        auto& tmplRow = m_compiledModule.structs[static_cast<size_t>(tmplIdx)];
        auto& shellRow = m_compiledModule.structs[static_cast<size_t>(shellIdx)];
        shellRow.constructorIndices = tmplRow.constructorIndices;
        shellRow.constructorAccess = tmplRow.constructorAccess;
    });
}

} //namespace nlang
