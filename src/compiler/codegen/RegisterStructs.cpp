/*---
    RegisterStructs.cpp — 结构体登记族：RegisterStructDecl/RegisterStructs
    （结构体表填充）与 ResolveStructClassRefs（类/类型描述回填）。
    从 Register.cpp 拆出（尺寸守卫触发的拆分，沿用一族一 TU 惯例；
    先例见 RegisterArrayTypes.cpp）。
---*/
#include "VmBackend.h"
#include <nlang/compiler/SyntaxTree.h>
#include <nlang/compiler/SnData.h>
#include "builder/ModuleRegistry.h"
#include <vector>

namespace nlang {

//v0.13.21 Task 2: fill the row layout table with the per-kind quota
//walk — each field takes CellQuotaOfRtk(fieldTypeKinds[i]) cells (2 for
//the long/ulong/double family, 1 for every other scalar, enum and
//handle kind), offsets are the running sum, totalCells the sum. The
//loader's back-fill arm recomputes the same values for rows that arrive
//over the wire (nothing rides the wire until NCU 2.35), so both
//creation paths agree.
static void FillRowLayoutTable(CompiledStruct& cs) {
    cs.fieldCellOffsets.reserve(cs.fieldCount);
    cs.fieldCellWidths.reserve(cs.fieldCount);
    uint32_t off = 0;
    for (uint16_t i = 0; i < cs.fieldCount; ++i) {
        const uint8_t quota = CellQuotaOfRtk(
            static_cast<uint8_t>(cs.fieldTypeKinds[i]));
        cs.fieldCellOffsets.push_back(off);
        cs.fieldCellWidths.push_back(quota);
        off += quota;
    }
    cs.totalCells = off;
}

//One field's row entries: name, runtime kind, the struct/class slot
//placeholders, and the folded default value. Extracted from
//RegisterStructDecl for the source-size cap (a member — the default
//fold and the kind classification are member functions; the field is
//the derived SnStructField, whose Initializer() the fold reads); the
//node pointer also lands in the parallel m_structFieldTypes list via
//`fieldTypes`.
void VmBackend::AppendFieldRecord(CompiledStruct& cs, SnStructField& field,
    std::vector<SnField*>& fieldTypes) {
    cs.fieldNames.push_back(field.Name());
    auto* fieldType = field.EvalDataType();
    //0.7.3 B: array fields bind EvalDataType to their interned
    //array token, so RuntimeTypeKind alone files them as
    //RTK_Array. (Pre-token, EvalDataType degraded to the element
    //type and mis-filed `int[]` as RTK_Int32 in writeStruct.)
    uint16_t ftk = RuntimeTypeKind(fieldType);
    cs.fieldTypeKinds.push_back(ftk);
    cs.fieldStructIndices.push_back(0xFFFF);
    //v0.13.21: a template row's placeholder field records its
    //parameter ordinal here (the class row's shape, plain form —
    //structs have no display channel); 0xFFFF stays the
    //concrete-type marker. ResolveStructClassRefs' RTK_Class gate
    //never rewrites a placeholder position.
    cs.fieldClassIndices.push_back(ftk == RTK_TypeParam
        ? static_cast<uint16_t>(TypeParamOrdinalOfType(*fieldType))
        : 0xFFFF);
    fieldTypes.push_back(fieldType);
    //0.9.11 D4: the field initializer folds through the same
    //ExtractDefaultValue channel as function defaults (nullptr →
    //RTK_Void sentinel; string literals intern into the producer's
    //pool and the import merge remaps them). The declaration-side
    //check (FieldInitializerChecks.hpp) admits only the constant-
    //foldable subset, so no RTK_Expr/RTK_Unfoldable tag can appear
    //here; the vector stays dense (one entry per field). ftk is the
    //declared carrier the materializer reads the slot back by.
    cs.fieldDefaults.push_back(
        ExtractDefaultValue(field.Initializer(),
                            static_cast<uint8_t>(ftk)));
}

void VmBackend::RegisterStructDecl(SnStructDecl& sn) {
    CompiledStruct cs;
    //Same-package duplicates are stopped by the compiler's
    //DuplicateFieldChecker before codegen runs, so the type tables keep
    //no second gate here; a cross-module same key IS the same type (the
    //load-time linker dedups peer images by qualified name).
    cs.name = KeyOf(sn);
    cs.fieldCount = static_cast<uint16_t>(sn.FieldCount());
    //v2.12 (v0.12.4): the const-struct marker rides the record — the
    //consumer stub rebuilds SetConstAggregate() from it.
    cs.isConstAggregate = sn.IsConstAggregate();
    //v2.20 (0.13.8 item 5): the struct's declared access rides the
    //record — the consumer stub rebuilds the type declaration's
    //visibility from it.
    cs.access = static_cast<uint8_t>(sn.AccessType());
    //v2.35 (v0.13.21 Task 9): the template declaration tail's sources —
    //a generic struct's own names and per-parameter conjunction lists
    //(the third template row kind; synthesized closed rows stay empty,
    //their wire tail writes the zeros).
    if (sn.IsGenericDeclaration()) {
        cs.typeParamNames = sn.TypeParamNames();
        cs.typeParamConstraints = BuildTypeParamConstraintDescs(
            sn.TypeParamConstraints());
    }
    std::vector<SnField*> fieldTypes;
    for (auto& field : sn.Fields())
        AppendFieldRecord(cs, field, fieldTypes);
    //v0.13.21 Task 2: the row layout table's quota walk — after the
    //field loop so the kinds are on the row; every row, including
    //future synthesized rows, carries its table from day one.
    FillRowLayoutTable(cs);
    m_compiledModule.structs.push_back(std::move(cs));
    m_structFieldTypes.push_back(std::move(fieldTypes));
}

void VmBackend::RegisterStructs(SnNamespace& root) {
    ForEachDeclNode(root, [&](SnField& node) {
        //Per-unit: foreign units' structs belong to their own images
        //(IsOwnUnit; stubs were already skipped by IsImported).
        if (node.Kind() == NK_StructDecl && !node.IsImported()
            && IsOwnUnit(node))
            RegisterStructDecl(static_cast<SnStructDecl&>(node));
    });
    //v0.13.21 (NCU 2.35): register the generic struct instantiations
    //minted at this unit's instantiation points. The shells live in the
    //registry, not in the tree, so the decl walk above never sees them;
    //the shell node is ownerless, so the own/cross split rides the
    //TEMPLATE's unit — and the split closes here: every shell registers
    //a row named by its canonical spelling ("lib.Pair<int,string>"),
    //cross-unit templates included. The consumer-minted row rides the
    //wire as an own entry, and nlink's qualified-name dedup folds it
    //with the template unit's own instantiations of the same arguments
    //(the cross-module same-key-is-same-type doctrine — both rows
    //derive from the same template, so the layouts agree).
    auto& generics = m_pRegistry->DeclaredGenerics();
    generics.ForEachStructInstance([&](SnStructDecl& shell) {
        if (!generics.InstanceOfStruct(&shell))
            return;
        RegisterStructDecl(shell);
    });
    //Resolve fieldStructIndices now that all structs are registered.
    //fieldClassIndices are resolved later by ResolveStructClassRefs
    //(after RegisterClasses, since classes are not yet registered here).
    //The node lists are parallel to the OWN struct entries only, so the
    //loop is bounded by them: slot resolution below appends placeholder
    //entries for cross-unit field types, growing structs past the list.
    //Element access is by fresh indexing per statement — StructSlotFor
    //can reallocate m_compiledModule.structs, and a held element
    //reference would dangle across it.
    for (size_t si = 0; si < m_structFieldTypes.size(); ++si) {
        auto& fieldTypes = m_structFieldTypes[si];
        for (size_t i = 0; i < fieldTypes.size(); ++i) {
            auto* ft = fieldTypes[i];
            if (m_compiledModule.structs[si].fieldTypeKinds[i]
                    == RTK_Struct
                && ft && ft->Kind() == NK_StructDecl) {
                uint16_t slot = static_cast<uint16_t>(
                    StructSlotFor(static_cast<SnStructDecl&>(*ft)));
                m_compiledModule.structs[si].fieldStructIndices[i] = slot;
            }
        }
    }
}


void VmBackend::ResolveStructClassRefs() {
    //Own-struct entries only (the node lists are parallel to them);
    //placeholder entries have no field data of their own. Fresh per-
    //statement indexing for the same reallocation reason as
    //RegisterStructs (ClassSlotFor appends to classes, and a struct
    //leaf inside BuildTypeDesc appends to structs).
    for (size_t si = 0; si < m_structFieldTypes.size(); ++si) {
        auto& fieldTypes = m_structFieldTypes[si];
        for (size_t i = 0; i < fieldTypes.size(); ++i) {
            auto* ft = fieldTypes[i];
            if (m_compiledModule.structs[si].fieldTypeKinds[i]
                    == RTK_Class
                && ft && ft->Kind() == NK_ClassDecl) {
                uint16_t slot = static_cast<uint16_t>(
                    ClassSlotFor(static_cast<SnClassDecl&>(*ft)));
                m_compiledModule.structs[si].fieldClassIndices[i] = slot;
            }
        }
        //v1.12: field type descriptors — built here because both the
        //struct and class tables are complete (BuildTypeDesc slots
        //leaves through them). The desc is computed before the
        //push_back statement: a struct leaf slots through
        // LeafSlotResolvers, and the member call's receiver must not be
        //a stale reference from before that append.
        for (size_t i = 0; i < fieldTypes.size(); ++i) {
            TypeDesc td = BuildTypeDesc(fieldTypes[i], LeafSlotResolvers());
            m_compiledModule.structs[si].fieldTypeDescs.push_back(td);
        }
    }
}

} // namespace nlang
