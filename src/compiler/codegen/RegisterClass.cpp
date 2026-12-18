/*---
    RegisterClass.cpp — 类注册族：自有字段收集、类元数据解析、
    隐式 Object 继承与类方法表（含访问级别/虚标志）填充。
    从 Register.cpp 拆出（2026-09-25 可维护性重构，零行为变化）。
    0.9.12 (v2.7)：字段列表改为仅自有字段，继承字段由运行期沿
    superClassIdx 链拼接（VmClassLayout），线格式不再重复携带。
    三个延迟 wire 描述符填充（implements 边/类型参数约束/泛型基类
    超类边）住在 RegisterClassEdges.cpp（源尺寸守卫拆分，零行为变化）。
---*/
#include "VmBackend.h"
#include "builder/ModuleRegistry.h"
#include "builder/BuiltinNames.h"
#include "builder/FieldInitializerChecks.hpp"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnStatements.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include <nlang/runtime/NodeConsts.h>
#include <nlang/runtime/StackDump.h>

namespace nlang {

//0.13.10 Task 8: a captured display field's declared kind follows its
//capture flavor, not the declared type — a reference capture's cell
//holds the (base, cell) pair (declared RTK_ByrefBase: the class mark
//phase routes the base half conservatively) and a promoted capture's
//cell holds its box handle (RTK_Promoted, same routing). The plain
//declared kind would leave both the pair's base record and the box
//unrooted: no record-side consumer routes them (the frame band's
//RTK_Byref/RTK_ByrefCell kinds and their handle-mask live on the
//locals table, never on fields).
uint16_t VmBackend::InstanceFieldSlotKind(const SnClassField& cf)
{
    if (cf.ContainFlags(NF_Captured) && cf.ContainFlags(NF_Ref))
        return RTK_ByrefBase;
    if (cf.ContainFlags(NF_Captured) && cf.ContainFlags(NF_Promoted))
        return RTK_Promoted;
    return RuntimeTypeKind(cf.EvalDataType());
}

//0.9.12 (v2.7): the class record carries OWN instance fields only.
//Inherited fields are no longer flattened here — the runtime view
//(VmClassLayout) joins the superClassIdx chain base-first, and the
//compile-time offset walk (FindClassFieldOffset) already reads the
//ancestor AST. The built-in Exception family's message/backtrace pair
//lives on the Exception base record (BuiltinClasses.cpp), so user
//subclasses see it through the chain instead of a per-subclass copy.
void VmBackend::CollectOwnClassFields(SnClassDecl& sn, CompiledClass& cc) {
    //A marked prelude class's record leads with the hidden __handle —
    //the fixed cell[1] slot the intrinsic stores and ctors write
    //(source-of-truth design §6.4). Not an AST member: FindField misses
    //it, so the post-registration passes keep the default (non-
    //serialized) descriptor, and the runtime layout view (VmClassLayout)
    //joins the slot through these very arrays.
    if (IsHandleClassDecl(sn)) {
        cc.fieldNames.push_back("__handle");
        cc.fieldTypeKinds.push_back(RTK_Int32);
        cc.fieldStructIndices.push_back(0xFFFF);
        cc.fieldClassIndices.push_back(0xFFFF);
        cc.fieldAccess.push_back(0);  //private / accessible via field ref
    }
    for (auto& member : sn.Members()) {
        if (member.Kind() == NK_ClassField) {
            auto& cf = static_cast<SnClassField&>(member);
            //v0.12.6 D1: static fields are module-slot-backed, not
            //instance layout — the instance arrays never see them.
            //Slot allocation (and the class record's staticFields
            //entry) happen here so the module table's declaration
            //order is exact: classes register in walk order, members
            //in textual order.
            if (cf.ContainFlags(NF_Static)) {
                AllocateStaticFieldSlot(cf, cc);
                continue;
            }
            cc.fieldNames.push_back(cf.Name());
            //0.7.3 B: array fields carry their interned token in
            //EvalDataType — RuntimeTypeKind files both arrays and
            //scalars (mirrors RegisterStructs).
            const uint16_t ftk = InstanceFieldSlotKind(cf);
            cc.fieldTypeKinds.push_back(ftk);
            cc.fieldStructIndices.push_back(0xFFFF);
            //v0.13.1 D3: a T-typed field records its type-parameter
            //ordinal in the class-index slot (0xFFFF otherwise) — the
            //serializer's T-field arm maps the field onto the receiver
            //instantiation's argument through it; the erased row alone
            //cannot know the runtime kind. v0.13.20 Task 5 (display
            //channel): a display class's row is its composed [class,
            //method-own] list, so its placeholder-typed fields record
            //their DISPLAY positions there.
            cc.fieldClassIndices.push_back(
                ftk == RTK_TypeParam
                    ? DisplayAwareFieldOrdinal(sn, *cf.EvalDataType())
                    : 0xFFFF);
            cc.fieldAccess.push_back(static_cast<uint8_t>(cf.AccessType()));
        }
    }
}

//v0.12.6 D1: one static class field -> one module slot + the class
//record's staticFields entry. Runs inside CollectOwnClassFields, so the
//module table's order IS declaration order (classes in walk order,
//members in textual order). Task 7 (D3/D12): a compile-time-folded
//static const takes NO slot — slotIdx 0xFFFF marks the entry, whose
//foldedValue the constant-read phase emits inline. The fold predicate
//is the same one the synthesis filter and emission consult.
//The TypeDesc fills in the ResolveClassMetadata phase — BuildTypeDesc
//needs all classes registered (leaf slots resolve through the table).
void VmBackend::AllocateStaticFieldSlot(SnClassField& cf, CompiledClass& cc) {
    CompiledStaticField sf;
    sf.name = cf.Name();
    sf.access = static_cast<uint8_t>(cf.AccessType());
    sf.isConst = cf.ContainFlags(NF_Const);
    if (StaticConstFoldsAtCompileTime(cf)) {
        sf.slotIdx = 0xFFFF;
        sf.foldedValue = ExtractDefaultValue(
            cf.Initializer(), RuntimeTypeKind(cf.EvalDataType()));
        cc.staticFields.push_back(std::move(sf));
        return;
    }
    sf.slotIdx =
        static_cast<uint16_t>(m_compiledModule.staticSlots.size());
    CompiledStaticSlot slot;
    slot.name = cf.Name();
    slot.ownerKey = cc.name;
    slot.ownerKind = 0;   //class
    slot.isRuntimeConst = 0;
    slot.hasInitializer = cf.Initializer() ? 1 : 0;
    m_staticSlotByField[&cf] = sf.slotIdx;
    m_compiledModule.staticSlots.push_back(std::move(slot));
    cc.staticFields.push_back(std::move(sf));
}

//Deferred TypeDesc fill for one class's static fields (the static
//sibling of BuildClassFieldTypeDescs). Index-based access throughout:
//BuildTypeDesc can append import placeholders to classes mid-loop.
void VmBackend::BuildStaticFieldTypeDescs(SnClassDecl* pDecl,
    size_t classIdx) {
    size_t si = 0;
    for (auto& member : pDecl->Members()) {
        if (member.Kind() != NK_ClassField
            || !member.ContainFlags(NF_Static))
            continue;
        if (si >= m_compiledModule.classes[classIdx]
                .staticFields.size())
            break;
        auto& cf = static_cast<SnClassField&>(member);
        TypeDesc td = BuildTypeDesc(cf.EvalDataType(),
                                    LeafSlotResolvers());
        //Folded consts (slotIdx 0xFFFF) own no slot row — the class
        //record's staticFields entry still carries the declared type.
        auto slotIt = m_staticSlotByField.find(&cf);
        if (slotIt != m_staticSlotByField.end())
            m_compiledModule.staticSlots.at(slotIt->second).type = td;
        m_compiledModule.classes[classIdx].staticFields[si].type =
            std::move(td);
        ++si;
    }
}

//Build one CompiledClass: own fields only (0.9.12 v2.7 — inherited
//fields ride the superClassIdx chain, not the record), then register
//in declMap for the post-registration resolution pass.
void VmBackend::RegisterClassDecl(SnClassDecl& sn,
    std::unordered_map<std::string, SnClassDecl*>& declMap) {
    CompiledClass cc;
    //Same-package duplicates are stopped by the compiler's
    //DuplicateFieldChecker before codegen runs, so the type tables keep
    //no second gate here; a cross-module same key IS the same type (the
    //load-time linker dedups peer images by qualified name).
    cc.name = KeyOf(sn);
    cc.superClassIdx = -1;
    //v2.20 (0.13.8 item 5): the class's declared access rides the record —
    //the consumer stub rebuilds the type declaration's visibility from it.
    cc.access = static_cast<uint8_t>(sn.AccessType());
    //v0.13.1 D7: the template row carries its declared parameters — the
    //consumer's stub rebuilds a generic declaration from them, so a
    //sourceless package stays instantiable (the erased row is the one
    //implementation every instantiation shares; the names are what
    //BindTypeParamPlaceholderIfAny matches member signatures against).
    if (sn.IsGenericDeclaration()) {
        cc.isTemplate = true;
        cc.typeParamNames = sn.TypeParamNames();
    }
    //v2.12 (v0.12.4): the declared own bit rides the record — the
    //chain query derives from superClassIdx at the consumer.
    cc.isConstAggregate = sn.IsDeclaredConstAggregate();
    //v2.26 (0.13.14): the prelude-mirror marker — a prelude member's
    //record rides every project image (IsOwnUnit's prelude arm), and
    //the consumer's stub builder must be able to tell it from this
    //unit's own declarations (it skips mirror rows: its own prelude
    //injection is the same declaration). The owner context is the
    //writer's exact knowledge; the consumer cannot re-derive it from
    //the bare row key (a user generic shadowing a prelude name keys
    // erased-bare too).
    cc.isPreludeMirror =
        m_pRegistry->IsPreludeModule(m_pRegistry->OwnerOfContext(sn));
    CollectOwnClassFields(sn, cc);
    cc.fieldCount = static_cast<uint16_t>(cc.fieldNames.size());
    declMap[cc.name] = &sn;   //key = the qualified name just written
    m_compiledModule.classes.push_back(std::move(cc));
}

//Resolve each field's struct/class table index through the AST field's
//resolved type. classIdx (not a CompiledClass&): slot resolution appends
//import placeholders to m_compiledModule.classes mid-loop, and a held
//element reference would dangle across the reallocation.
void VmBackend::ResolveClassFieldRefs(SnClassDecl* pDecl, size_t classIdx) {
    //SlotFor appends whole classes; an existing class's field lists are
    //never touched, so the field bound is stable across the loop.
    const size_t fieldCount =
        m_compiledModule.classes[classIdx].fieldNames.size();
    for (size_t i = 0; i < fieldCount; ++i) {
        auto* pField = pDecl->FindField(
            m_compiledModule.classes[classIdx].fieldNames[i]);
        if (pField && pField->Kind() == NK_ClassField) {
            auto* ft = pField->EvalDataType();
            //Per-unit: node-based slot resolution — a cross-unit field
            //type lands as an import placeholder instead of a silent
            //lookup miss. Kind-gated so the casts are safe; generic
            //instantiations are ownerless and resolve through the own
            //branch to the built-in entry. Slot computed before the
            //write statement so no receiver predates the append.
            if (m_compiledModule.classes[classIdx].fieldTypeKinds[i]
                    == RTK_Class
                && ft && ft->Kind() == NK_ClassDecl) {
                uint16_t slot = static_cast<uint16_t>(
                    ClassSlotFor(static_cast<SnClassDecl&>(*ft)));
                m_compiledModule.classes[classIdx]
                    .fieldClassIndices[i] = slot;
            } else if (m_compiledModule.classes[classIdx]
                    .fieldTypeKinds[i] == RTK_Struct
                && ft && ft->Kind() == NK_StructDecl) {
                uint16_t slot = static_cast<uint16_t>(
                    StructSlotFor(static_cast<SnStructDecl&>(*ft)));
                m_compiledModule.classes[classIdx]
                    .fieldStructIndices[i] = slot;
            }
        }
    }
}

//v1.12: field type descriptors piggyback on the resolution loop
//(all classes are registered, so BuildTypeDesc's name lookups
//succeed). 0.9.12 (v2.7): records are own-only, so every field name
//resolves to an own AST node (FindField checks own members before
//the ancestor chain); the degrade path that synthesized descriptors
//for inherited/Exception-family entries is gone. Cross-unit classes
//are placeholder records absent from declMap — they never reach
//here; their descriptors live in their own unit's image.
//classIdx instead of CompiledClass& for the same reallocation
//reason as ResolveClassFieldRefs.
void VmBackend::BuildClassFieldTypeDescs(SnClassDecl* pDecl, size_t classIdx) {
    const size_t fieldCount =
        m_compiledModule.classes[classIdx].fieldNames.size();
    for (size_t i = 0; i < fieldCount; ++i) {
        auto* pField = pDecl->FindField(
            m_compiledModule.classes[classIdx].fieldNames[i]);
        //Desc computed before the push_back statement: a leaf slot
        //inside BuildTypeDesc can append placeholders to classes,
        //and a member-call receiver must not predate that append.
        TypeDesc td;  //default = NonSerialized
        if (pField && pField->Kind() == NK_ClassField)
            //v0.13.20 Task 5: pDecl threads as the described class so a
            //display's placeholder-typed fields spell their composed-row
            //positions (the wire twin of the fieldClassIndices arm).
            td = BuildTypeDesc(pField->EvalDataType(),
                               LeafSlotResolvers(pDecl));
        m_compiledModule.classes[classIdx].fieldTypeDescs.push_back(td);
    }
}

//Resolve superClassIdx and fieldClassIndices (requires all classes registered).
void VmBackend::ResolveClassMetadata(
    std::unordered_map<std::string, SnClassDecl*>& declMap) {
    //Index loop bounded by the table size at entry: ClassSlotFor below
    //appends import placeholders to m_compiledModule.classes, so a
    //range-for's iterator would dangle and an unbounded index loop would
    //descend into the appended placeholders' (empty) metadata. The
    //snapshot bound also covers builtins — they miss declMap and
    //continue, unchanged semantics.
    const size_t registeredCount = m_compiledModule.classes.size();
    for (size_t ci = 0; ci < registeredCount; ++ci) {
        auto it = declMap.find(m_compiledModule.classes[ci].name);
        if (it == declMap.end()) continue;
        auto* pDecl = it->second;
        if (pDecl->SuperClass()) {
            //Per-unit: a cross-unit parent slots as an import
            //placeholder, keeping the subclass record's parent link
            //unit-local for nlink to resolve. Ownerless parents
            //(built-in Exception family, implicit Object) resolve
            //through the own branch as before.
            int16_t superIdx = static_cast<int16_t>(
                ClassSlotFor(*pDecl->SuperClass()));
            //C1 (0.13.15 generic bases): an explicit base — a plain
            //decl or an erased generic-instantiation shell reduced to
            //its template row — always slots to a real class record;
            //only the baseless/implicit-Object arm keeps -1.
            NLANG_ASSERT(superIdx >= 0);
            m_compiledModule.classes[ci].superClassIdx = superIdx;
        }
        ResolveClassFieldRefs(pDecl, ci);
        BuildClassFieldTypeDescs(pDecl, ci);
        BuildStaticFieldTypeDescs(pDecl, ci);
        BuildClassSuperclassEdge(pDecl, ci);
        BuildClassImplementsEdges(pDecl, ci);
        //v2.33 (v0.13.19 Task 8): the constraint block — deferred with
        //the siblings above so a nominal target declared later in the
        //unit slots after every row is registered. The local-then-move
        //shape keeps the element reference clear of the placeholder
        //appends the descriptor build can make mid-call.
        if (pDecl->IsGenericDeclaration()) {
            auto constraints = BuildTypeParamConstraintDescs(
                pDecl->TypeParamConstraints());
            m_compiledModule.classes[ci].typeParamConstraints =
                std::move(constraints);
        }
    }
}

//Phase 8e-1: implicit Object inheritance. Rows still at superClassIdx==-1
//after registration — the built-in rows and the declared Object itself —
//point at the declared prelude Object record, found by its bare key
//(prelude top-level members key bare: source-of-truth design §6.7).
//Classes NAMED "Object" keep -1: a root has no parent. User classes no
//longer pass through here — the resolver wires every baseless class to
//the declared Object via AST SuperClass(), which RegisterClassDecl slots
//directly (builtin-decls source-of-truth migration).
void VmBackend::ApplyImplicitObjectInheritance() {
    const int objectIdx = m_compiledModule.FindClass("Object");
    if (objectIdx >= 0) {
        for (auto& cc : m_compiledModule.classes) {
            //Unqualified-name guard: the prelude root — or a shadowing user
            //`class Object` — keys bare "Object"; neither gets a parent.
            //String/Array are the prelude face classes (v0.12.2 spec D10):
            //rootless by design. The unqualified name is safe here because only
            //the prelude's own rows can arrive baseless under it — a user
            //shadow keeps the prelude row out (IsShadowedPreludeDecl skips
            //registration) and the user's class carries the resolver's
            //implicit Object (superClassIdx != -1, never this branch).
            if (cc.superClassIdx == -1 && cc.name != "Object"
                && cc.name != "String" && cc.name != "Array") {
                cc.superClassIdx = static_cast<int16_t>(objectIdx);
            }
        }
    }
}

void VmBackend::RegisterClasses(SnNamespace& root) {
    //Map from class name to SnClassDecl* for post-registration resolution.
    std::unordered_map<std::string, SnClassDecl*> declMap;
    ForEachDeclNode(root, [&](SnField& node) {
        //Per-unit: foreign units' classes belong to their own images;
        //a cross-unit reference slots as a placeholder at its use site.
        //A shadowed prelude declaration does not register (spec §6.8 —
        //the same-name user declaration is the visible winner).
        if (node.Kind() != NK_ClassDecl || node.IsImported()
            || !IsOwnUnit(node) || IsShadowedPreludeDecl(node))
            return;
        //v0.12.3 dictionary model: a generic declaration registers ITS
        //OWN row (the unqualified-name erasure key) — the one implementation
        //every instantiation shares. T-typed fields classify through the
        //type-parameter label (one value slot whatever binds); the
        //instantiation copies are compile-time types and never register.
        RegisterClassDecl(static_cast<SnClassDecl&>(node), declMap);
    });
    ResolveClassMetadata(declMap);
    ApplyImplicitObjectInheritance();
}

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
    //(the dictionary model — the shell owns no records), but the shell row
    //is a standalone CompiledStruct: copy the template's ctor surfaces so
    //every consumer (import stub rebuilds, reflection channels) sees the
    //shared records. Runs after RegisterStructs: the shell rows are in.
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
