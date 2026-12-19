/*---
    FieldOffsets.cpp — 编译期字段偏移求解：struct/class 数据字段在堆记录内的字节偏移，
    是运行期 VmClassLayout 布局视图的编译期镜像（自有字段表沿超类链 base-first 拼接）。
    从 EmitExprMember.cpp 抽取（0.9.12 源尺寸守卫拆分，一职责一 TU，零行为变化）。
---*/
#include "VmBackend.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnData.h>
#include <nlang/runtime/NodeConsts.h>
#include <vector>

namespace nlang {

//Heap field addressing (0.7.5 Task 6 Step A2): class data fields are
//uniform 2-cell slots (kHeapFieldStrideBytes = 8) — class field i sits
//at cell 1+2i (cell 0 = classIdx), so the class walks here stay
//stride-arithmetical. Struct rows are quota-driven since v0.13.21: the
//byte offset of struct field i is fieldCellOffsets[i] * kHeapCellBytes
//— the walk below accumulates the same per-kind quotas the row table
//carries (CellQuotaOfRtk), so the compile-time value and the runtime
//table agree.
//v0.13.21 Task 2: FindFieldOffset stays the BYTE-offset solver — the
//byref pair's cell offsets (RefFieldCellOffset) derive from it (÷
//kHeapCellBytes). The field OPS on struct records carry the declaration
//ordinal instead (FindFieldOrdinal below); class records keep
//byte-offset operands.
int VmBackend::FindFieldOffset(SnStructDecl& structDecl, const std::string& fieldName) {
    uint32_t off = 0;
    for (auto& sf : structDecl.Fields()) {
        if (sf.Name() == fieldName)
            return static_cast<int>(off);
        auto* fieldType = sf.EvalDataType();
        off += CellQuotaOfRtk(RuntimeTypeKind(fieldType))
               * kHeapCellBytes;
    }
    return -1;
}

//v0.13.21 Task 1: the field's declaration ordinal — the index of the
//field's own entry in the row's field list. Struct-record slots carry
//this ordinal as their OP_LoadField/OP_StoreField operand and the VM
//resolves it through the row's layout table (fieldCellOffsets/
//fieldCellWidths); every other slot kind keeps the byte-offset
//operand contract. Same name walk as FindFieldOffset; -1 when absent.
int VmBackend::FindFieldOrdinal(SnStructDecl& structDecl, const std::string& fieldName) {
    int ordinal = 0;
    for (auto& sf : structDecl.Fields()) {
        if (sf.Name() == fieldName)
            return ordinal;
        ++ordinal;
    }
    return -1;
}

//v0.13.21 Task 1: the field-op operand for an implicit this.<field>
//access. A struct owner's `this` is a struct record — the operand is
//the declaration ordinal (the RTK_Struct slot contract); class owners
//keep the flattened byte offset (the legacy slot-kind contract).
//target.owner is the declaring type decl ResolveThisFieldTarget
//recorded, so every ThisField dispatch site routes through here.
int VmBackend::ThisFieldOperandOf(const BareIdTarget& target, SnField* field) {
    auto* pOwner = target.owner;
    if (pOwner && pOwner->Kind() == NK_StructDecl)
        return FindFieldOrdinal(static_cast<SnStructDecl&>(*pOwner),
                                field->Name());
    return target.fieldOff;
}

//v0.13.21 Task 2: the OP_LoadField operand of a ref-bind deref — the
//field ORDINAL for a struct-record receiver (the VM resolves it through
//the row's layout table), the flattened byte offset for a class
//receiver (FindClassFieldOffset; generated displays included). The
//uniform-phase halving of the cell offset is gone: compacted offsets
//are not 2*ordinal, so the operand comes from the owner decl directly.
int VmBackend::StructAwareLoadOperand(SyntaxNode& ownerDecl, SnField& field) {
    const auto kind = ownerDecl.Kind();
    if (kind == NK_StructDecl)
        return FindFieldOrdinal(static_cast<SnStructDecl&>(ownerDecl),
                                field.Name());
    if (kind == NK_ClassDecl)
        return FindClassFieldOffset(static_cast<SnClassDecl&>(ownerDecl),
                                    field.Name());
    throw std::runtime_error(
        "NLang backend: ref-bind deref through a non-record owner "
        "(resolver gate missed)");
}

//Returns class field offset in bytes (including +4 for classIdx slot), or -1.
//Object layout: [classIdx, root_ancestor_fields..., parent_fields..., own_fields...]
//Cell[0] = classIdx (1 cell, used for runtime virtual dispatch via OP_CallMethod).
//Data fields occupy cells 1, 3, 5, ... (2 cells each).
//v0.12.6 D1: static fields are module-slot-backed and never enter the
//instance layout — both walks skip NF_Static members, mirroring
//CollectOwnClassFields (a static field reads here as "not an instance
//field", which ResolveBareIdentifier's StaticSlot arm answers instead).
int VmBackend::FindClassFieldOffset(SnClassDecl& classDecl, const std::string& fieldName) {
    //Collect ancestor chain from root to direct parent
    std::vector<SnClassDecl*> ancestors;
    auto* pSuper = classDecl.SuperClass();
    while (pSuper) {
        ancestors.push_back(pSuper);
        pSuper = pSuper->SuperClass();
    }
    //Search from root ancestor to direct parent (reversed order)
    uint16_t off = kHeapCellBytes; //skip the classIdx cell
    for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it) {
        int found = ClassAncestorFieldOffset(**it, fieldName, off);
        if (found >= 0)
            return found;
    }
    //Search in this class (after all parent fields). A marked prelude
    //class reserves the first data slot for the hidden __handle (the
    //compile-time mirror of CollectOwnClassFields' insertion — the same
    //owner-gated predicate, so a name-sharing user class walks flat).
    if (IsHandleClassDecl(classDecl))
        off += kHeapFieldStrideBytes;
    for (auto& member : classDecl.Members()) {
        if (member.Kind() != NK_ClassField || member.ContainFlags(NF_Static))
            continue;
        if (member.Name() == fieldName)
            return off;
        off += kHeapFieldStrideBytes;
    }
    return -1;
}

//FindClassFieldOffset arm: one ancestor in the root→parent walk. Returns
//the field offset when the field lives in this ancestor, else -1; `off`
//always advances past the ancestor's data fields.
int VmBackend::ClassAncestorFieldOffset(SnClassDecl& ancestor,
                                        const std::string& fieldName,
                                        uint16_t& off) {
    //A marked prelude ancestor contributes the hidden __handle slot
    //before its declared fields (same predicate as the record insertion;
    //a subclass of Mutex shares the base's handle layout).
    if (IsHandleClassDecl(ancestor))
        off += kHeapFieldStrideBytes;
    for (auto& member : ancestor.Members()) {
        if (member.Kind() != NK_ClassField || member.ContainFlags(NF_Static))
            continue;
        if (member.Name() == fieldName)
            return off;
        off += kHeapFieldStrideBytes;
    }
    return -1;
}

//0.13.13a D-1 review round 1: identity-keyed offset for generated
//display classes. A call-site display can hold two instance fields with
//the same simple name — a host formal's snapshot cell beside a
//same-named body local's capture mirror — and the name walk of
//FindClassFieldOffset would alias both names onto the first cell. The
//offset arithmetic is identical; generated displays carry no superclass
//(the "$outer" hops are fields, not inheritance) and are never handle
//classes, so the walk covers the class's own instance fields only. A
//miss returns -1 like the name-keyed family; the callers assert.
int VmBackend::FindDisplayFieldOffset(SnClassDecl& display,
                                      const SnClassField& field) {
    NLANG_ASSERT(display.ContainFlags(NF_Generated)
        && !display.SuperClass() && !IsHandleClassDecl(display));
    uint16_t off = kHeapCellBytes; //skip the classIdx cell
    for (auto& member : display.Members()) {
        if (member.Kind() != NK_ClassField || member.ContainFlags(NF_Static))
            continue;
        if (&static_cast<SnField&>(member) == &field)
            return off;
        off += kHeapFieldStrideBytes;
    }
    return -1;
}

//v0.12.6 D14: the declared-type companion of FindClassFieldOffset —
//same root→parent→own search order (statics skipped), returning the
//field's declared type node (EvalDataType) instead of its offset. The
//store sites need it to decide the struct deep-copy (manual 4.7.4); a
//miss returns null and the caller takes the plain store.
SnField* VmBackend::FindClassFieldDecl(SnClassDecl& classDecl,
                                      const std::string& fieldName) {
    std::vector<SnClassDecl*> ancestors;
    auto* pSuper = classDecl.SuperClass();
    while (pSuper) {
        ancestors.push_back(pSuper);
        pSuper = pSuper->SuperClass();
    }
    for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it) {
        for (auto& member : (*it)->Members()) {
            if (member.Kind() != NK_ClassField
                || member.ContainFlags(NF_Static))
                continue;
            if (member.Name() == fieldName)
                return static_cast<SnClassField&>(member)
                    .EvalDataType();
        }
    }
    for (auto& member : classDecl.Members()) {
        if (member.Kind() != NK_ClassField || member.ContainFlags(NF_Static))
            continue;
        if (member.Name() == fieldName)
            return static_cast<SnClassField&>(member).EvalDataType();
    }
    return nullptr;
}

} //namespace nlang
