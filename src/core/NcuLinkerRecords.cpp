/*---
    NcuLinkerRecords.cpp — nlink Pass C的记录元数据收尾（NcuLinkerRecords.h）。
    各表记录在Pass A整体拷入合并映像，本遍逐记录把单元局部下标改写为
    合并下标：表索引经NcuOperandMaps、类型描述符经RemapTypeDesc（TypeDesc.h）、
    默认值字符串池同步改写；数组类型表按行键去重合并（消费同遍生成的
    表映射）。函数体2026-11-28自NcuLinker.cpp拆入，逐字未改。
---*/
#include "NcuLinkerRecords.h"
#include "NcuLinkerRemap.h"
#include <nlang/core/ExprDesc.h>
#include <nlang/core/TypeDesc.h>
#include <map>
#include <stdexcept>
#include <unordered_map>

namespace nlang {
namespace {

//全量表内查找；查不到即映像损坏（映射按构造覆盖单元全部下标）。
static uint32_t Lookup(const std::unordered_map<uint32_t, uint32_t>& m,
                       uint32_t idx) {
    auto it = m.find(idx);
    if (it == m.end())
        throw std::runtime_error("nlink: table index "
            + std::to_string(idx) + " has no mapping (corrupt image)");
    return it->second;
}

static void MergeArrayTypes(const CompiledModule& u, CompiledModule& merged,
                            NcuOperandMaps& m) {
    //elemTypeIdx 可能是占位槽下标：先经所属表映射，再按行键去重。
    for (uint32_t i = 0; i < u.arrayTypes.size(); ++i) {
        CompiledArrayType at = u.arrayTypes[i];
        //Row-identity remap: the element's named table picks the map;
        //interface rows (Task 12 D14 identity tier) and func rows
        // (v0.13.16 D-4, riding the TypeDesc pool map) dedup after it.
        if (at.elemTypeIdx != 0xFFFF) {
            const auto* rowMap = at.elemKind == RTK_Struct ? &m.structs
                : at.elemKind == RTK_Class ? &m.classes
                : at.elemKind == RTK_Interface ? &m.interfaces
                : at.elemKind == RTK_Func ? &m.typeDescs : nullptr;
            if (rowMap)
                at.elemTypeIdx = static_cast<uint16_t>(
                    Lookup(*rowMap, at.elemTypeIdx));
        }
        int existing = merged.FindArray(at.elemKind, at.elemTypeIdx, at.rank);
        if (existing >= 0) {
            m.arrayTypes[i] = static_cast<uint32_t>(existing);
            continue;
        }
        m.arrayTypes[i] = static_cast<uint32_t>(merged.arrayTypes.size());
        merged.arrayTypes.push_back(at);
    }
}

//v2.29 (0.13.15): the TypeDesc constant pool merges remap-first, like
//the array-type table above: a row copy remaps through THIS unit's
//complete maps (placeholder leaves — imported interfaces — are resolved
//by the time this pass runs), then dedups by the remapped row's wire
//bytes. Byte-identity after remap is true identity in the merged image;
//raw-byte dedup at Pass A would be unsound (unit-local indices from two
//units can spell different types). Rows are final at push — no record
//pass follows.
static void MergeTypeDescConstants(
    const CompiledModule& u, CompiledModule& merged, NcuOperandMaps& m,
    std::map<std::vector<uint8_t>, uint32_t>& interned) {
    for (uint32_t i = 0; i < u.typeDescConstants.size(); ++i) {
        TypeDesc td = u.typeDescConstants[i];
        RemapTypeDesc(td, m.structs, m.classes, m.interfaces, m.enums);
        std::vector<uint8_t> bytes;
        AppendTypeDescBytes(bytes, td);
        auto it = interned.find(bytes);
        if (it != interned.end()) {
            m.typeDescs[i] = it->second;
            continue;
        }
        m.typeDescs[i] =
            static_cast<uint32_t>(merged.typeDescConstants.size());
        merged.typeDescConstants.push_back(std::move(td));
        interned.emplace(std::move(bytes), m.typeDescs[i]);
    }
}

//v2.33 (v0.13.19 Task 8): the constraint block's nominal targets are
//unit-local rows — remap each like the edges. Shared by the class,
//struct, function and interface metadata arms. v2.36: the block is one
//conjunction list per parameter; every record's nominal target remaps.
static void RemapConstraintTargets(
    TypeParamConstraintLists& constraints,
    const NcuOperandMaps& m)
{
    for (auto& list : constraints)
        for (auto& constraint : list)
            if (constraint.kind == TypeParamConstraintKind::Nominal)
                RemapTypeDesc(constraint.target, m.structs, m.classes,
                    m.interfaces, m.enums);
}

//v2.13 (v0.12.6): declared static fields — slotIdx addresses the merged
//storage table, the type descriptor the merged type tables.
static void RemapStaticFieldRecords(
    std::vector<CompiledStaticField>& fields, const NcuOperandMaps& m)
{
    for (auto& sf : fields) {
        if (sf.slotIdx != 0xFFFF)
            sf.slotIdx = static_cast<uint16_t>(Lookup(m.slots, sf.slotIdx));
        RemapTypeDesc(sf.type, m.structs, m.classes, m.interfaces, m.enums);
    }
}

static void RemapClassMetadata(CompiledModule& merged,
                               const NcuOperandMaps& m,
                               const std::vector<uint32_t>& pushed) {
    for (uint32_t idx : pushed) {
        CompiledClass& cc = merged.classes[idx];
        if (cc.superClassIdx >= 0)
            cc.superClassIdx = static_cast<int16_t>(
                Lookup(m.classes, static_cast<uint32_t>(cc.superClassIdx)));
        for (auto& i : cc.fieldStructIndices)
            if (i != 0xFFFF) i = static_cast<uint16_t>(Lookup(m.structs, i));
        //v0.13.1 D3: a T-typed field carries its type-parameter ordinal
        //in the class-index slot — not a class row, nothing to remap.
        for (size_t fi = 0; fi < cc.fieldClassIndices.size(); ++fi)
            if (cc.fieldClassIndices[fi] != 0xFFFF
                && cc.fieldTypeKinds[fi] != RTK_TypeParam)
                cc.fieldClassIndices[fi] = static_cast<uint16_t>(
                    Lookup(m.classes, cc.fieldClassIndices[fi]));
        for (auto& i : cc.methodIndices)
            if (i != 0xFFFF) i = static_cast<uint16_t>(Lookup(m.functions, i));
        //v2.6: plural ctor record — every declaration-order index
        //remaps (the cross-unit ownerOrdinal addresses this list).
        for (auto& i : cc.constructorIndices)
            if (i != 0xFFFF) i = static_cast<uint16_t>(Lookup(m.functions, i));
        //v2.13 (v0.12.6): the synthesized $staticInit record address —
        //0xFFFF keeps its "no initializer machinery" meaning.
        if (cc.staticInitFuncIdx != 0xFFFF)
            cc.staticInitFuncIdx = static_cast<uint16_t>(
                Lookup(m.functions, cc.staticInitFuncIdx));
        for (auto& td : cc.fieldTypeDescs)
            RemapTypeDesc(td, m.structs, m.classes, m.interfaces, m.enums);
        //v2.27 (0.13.15): the generic-base edge rides the same recursive
        //remap machine (anchor and argument rows alike) as the erased link.
        if (cc.superClassEdge.kind != RTK_NonSerialized)
            RemapTypeDesc(cc.superClassEdge, m.structs, m.classes, m.interfaces, m.enums);
        //v2.13 (v0.12.6): declared static fields (RemapStaticFieldRecords).
        RemapStaticFieldRecords(cc.staticFields, m);
        //v2.25 (0.13.14 D3): the implements edges carry unit-local
        //interface/template row indices — remap each through the same
        //recursive machine as the field descriptors (the machine walks
        //into the instantiation leaves' argument rows itself).
        for (auto& edge : cc.implementsEdges)
            RemapTypeDesc(edge, m.structs, m.classes, m.interfaces, m.enums);
        //v2.33 (v0.13.19 Task 8): the constraint block (RemapConstraintTargets).
        RemapConstraintTargets(cc.typeParamConstraints, m);
    }
}

//v2.13 (v0.12.6): the static slot records the unit pushed carry
//unit-local type descriptors — remap them like the field descriptors.
static void RemapStaticSlotMetadata(CompiledModule& merged,
                                    const NcuOperandMaps& m,
                                    const std::vector<uint32_t>& pushed) {
    for (uint32_t idx : pushed)
        RemapTypeDesc(merged.staticSlots[idx].type, m.structs, m.classes, m.interfaces, m.enums);
}

//默认值的字符串通道持有生产者侧下标（CompiledModule.h 的
//DefaultValueDesc 契约）；v2.3 表达式默认值（RTK_Expr）的
//ED_Literal_String 臂同走字符串映射。字节流畸形则拒绝链接而非静默
//携带坏默认值。函数形参默认值、0.9.10 接口常量与 0.9.11 struct 字段
//默认值共用。
static void RemapDefaultValueStrings(DefaultValueDesc& dv,
                                     const NcuOperandMaps& m,
                                     const std::string& context) {
    if (dv.tag == RTK_String)
        dv.stringIdx = Lookup(m.strings, dv.stringIdx);
    if (!dv.exprBytes.empty()
        && !ExprDescRemapStrings(dv.exprBytes,
            [&m](uint32_t idx) { return Lookup(m.strings, idx); }))
        throw std::runtime_error("nlink: " + context
            + ": malformed default expression (corrupt image)");
}

static void RemapStructMetadata(CompiledModule& merged,
                                const NcuOperandMaps& m,
                                const std::vector<uint32_t>& pushed) {
    for (uint32_t idx : pushed) {
        CompiledStruct& cs = merged.structs[idx];
        for (auto& i : cs.fieldStructIndices)
            if (i != 0xFFFF) i = static_cast<uint16_t>(Lookup(m.structs, i));
        //v2.36 (v0.13.21 Task 9): a T-typed field of a template struct
        //row carries its parameter ordinal in the class-index slot (the
        //class arm's shape) — not a class row, nothing to remap.
        for (size_t fi = 0; fi < cs.fieldClassIndices.size(); ++fi)
            if (cs.fieldClassIndices[fi] != 0xFFFF
                && cs.fieldTypeKinds[fi] != RTK_TypeParam)
                cs.fieldClassIndices[fi] = static_cast<uint16_t>(
                    Lookup(m.classes, cs.fieldClassIndices[fi]));
        //v2.6: ctor indices are function-table indices (the ordinal
        //position in the list is the cross-unit ownerOrdinal).
        for (auto& i : cs.constructorIndices)
            if (i != 0xFFFF) i = static_cast<uint16_t>(Lookup(m.functions, i));
        for (auto& td : cs.fieldTypeDescs)
            RemapTypeDesc(td, m.structs, m.classes, m.interfaces, m.enums);
        //v2.36 (v0.13.21 Task 9): the template row's constraint block —
        //nominal targets remap like the class row's.
        RemapConstraintTargets(cs.typeParamConstraints, m);
        //v2.6: field defaults carry producer-pool string indices.
        const std::string context = "struct '" + cs.name + "'";
        for (auto& dv : cs.fieldDefaults)
            RemapDefaultValueStrings(dv, m, context);
    }
}

//v2.9 (0.10.14): enum method indices are producer function-table indices,
//remapped in the class/struct pass shape. The access bytes carry no indices.
static void RemapEnumMethodIndices(CompiledModule& merged,
                                   const NcuOperandMaps& m,
                                   const std::vector<uint32_t>& pushed) {
    for (uint32_t idx : pushed)
        for (auto& i : merged.enumMethodIndices[idx])
            if (i != 0xFFFF)
                i = static_cast<uint16_t>(Lookup(m.functions, i));
}

//合并记录已整体拷贝（含单元局部编码的 bytecode/描述符/默认值），这里
//以本单元映射原地重映射。
static void FinalizeFunction(CompiledFunction& f, const NcuOperandMaps& m) {
    NcuRemapBytecodeOperands(f.bytecode, m, f.name,
        [&f](const char* tableKind, uint16_t idx) {
            throw std::runtime_error(std::string("nlink: function '")
                + f.name + "': bytecode operand references " + tableKind
                + " index " + std::to_string(idx)
                + " outside the unit's table (corrupt image)");
        }, &f.lineTable, f.name.c_str());
    //The catch clause's arm vectors ride their own merge maps: every
    //listed type arm row remaps through the class map (the catch-all
    //guard row keeps its sentinel), and the parallel identity rows
    //through the descriptor map (kInstDescNone keeps its sentinel —
    //a closed-instantiation catch row is a descriptor-table index,
    //the same merge map as OP_New's descIdx operand).
    for (auto& tb : f.tryBlocks) {
        for (auto& idx : tb.typeIndices) {
            if (idx != kCatchAllTypeRow)
                idx = static_cast<uint16_t>(Lookup(m.classes, idx));
        }
        for (auto& idx : tb.armDescRowIdxs) {
            if (idx != kInstDescNone)
                idx = static_cast<uint16_t>(Lookup(m.descriptors, idx));
        }
    }
    for (auto& ptd : f.paramTypeDescs)
        RemapTypeDesc(ptd.type, m.structs, m.classes, m.interfaces, m.enums);
    RemapTypeDesc(f.returnTypeDesc, m.structs, m.classes, m.interfaces, m.enums);
    const std::string context = "function '" + f.name + "'";
    for (auto& dv : f.defaultValues)
        RemapDefaultValueStrings(dv, m, context);
    //v2.33 (v0.13.19 Task 8): a generic free function's own constraint
    //block carries unit-local target rows — remap like the param descs.
    RemapConstraintTargets(f.typeParamConstraints, m);
}

//0.9.10 v2.4: interface static indices are function-table indices —
//remapped like the class method block; D3 constants carry unit-local type
//descriptors and pooled string defaults, remapped through the same maps as
//function records. 0.9.12 (v2.7): instance-method signatures ride the same
//channels and carry no indices beyond the descriptors.
static void RemapInterfaceMetadata(CompiledInterface& iface,
                                   const NcuOperandMaps& m) {
    const std::string context = "interface '" + iface.name + "'";
    for (auto& i : iface.staticMethodIndices)
        i = static_cast<uint16_t>(Lookup(m.functions, i));
    //v2.13 (v0.12.6): reserved interface initializer record — remap
    //alongside the static methods when created.
    if (iface.staticInitFuncIdx != 0xFFFF)
        iface.staticInitFuncIdx = static_cast<uint16_t>(
            Lookup(m.functions, iface.staticInitFuncIdx));
    for (auto& constant : iface.constants) {
        RemapTypeDesc(constant.type, m.structs, m.classes, m.interfaces, m.enums);
        //v0.12.6 Task 7 (D11): a runtime constant's slot addresses the
        //merged storage table (the class staticFields shape); folded
        //constants keep their 0xFFFF marker untouched.
        if (constant.slotIdx != 0xFFFF)
            constant.slotIdx = static_cast<uint16_t>(
                Lookup(m.slots, constant.slotIdx));
        RemapDefaultValueStrings(constant.value, m, context);
    }
    for (auto& sig : iface.instanceMethods) {
        for (auto& ptd : sig.paramTypeDescs)
            RemapTypeDesc(ptd.type, m.structs, m.classes, m.interfaces, m.enums);
        RemapTypeDesc(sig.returnType, m.structs, m.classes, m.interfaces, m.enums);
        for (auto& dv : sig.defaultValues)
            RemapDefaultValueStrings(dv, m, context);
    }
    //v2.33 (v0.13.19 Task 8): the interface row's constraint block —
    //remap the nominal targets like the constants above.
    RemapConstraintTargets(iface.typeParamConstraints, m);
}

} //namespace

void FinalizeUnits(const std::vector<CompiledModule>& units,
                   CompiledModule& merged,
                   std::vector<NcuOperandMaps>& maps,
                   const std::vector<UnitPushes>& pushes) {
    std::map<std::vector<uint8_t>, uint32_t> internedTypeDescs;
    for (size_t ui = 0; ui < units.size(); ++ui) {
        //v0.13.16 Task 12 (D-4): the pool merge must precede the array
        // merge — a func-element row carries its signature's POOL index,
        // so the row dedup reads maps.typeDescs, and that map only
        // exists after this unit's pool rows merge (remap-first, the
        // pool's own discipline). The v2.29 contract survives the swap:
        // both merges still precede the function-bytecode loop below,
        // whose patches read both maps.
        MergeTypeDescConstants(units[ui], merged, maps[ui],
                               internedTypeDescs);
        MergeArrayTypes(units[ui], merged, maps[ui]);
        RemapClassMetadata(merged, maps[ui], pushes[ui].classes);
        RemapStructMetadata(merged, maps[ui], pushes[ui].structs);
        RemapEnumMethodIndices(merged, maps[ui], pushes[ui].enums);
        RemapStaticSlotMetadata(merged, maps[ui], pushes[ui].slots);
        for (uint32_t idx : pushes[ui].functions)
            FinalizeFunction(merged.functions[idx], maps[ui]);
        for (uint32_t idx : pushes[ui].interfaces)
            RemapInterfaceMetadata(merged.interfaces[idx], maps[ui]);
    }
}

void ResolveEntry(CompiledModule& merged, const std::string& entryKey) {
    if (entryKey.empty()) {
        merged.entryPoint = -1;
        return;
    }
    int idx = merged.FindFunction(entryKey);
    if (idx < 0)
        throw std::runtime_error("nlink: entry key '" + entryKey
            + "' names no function in the linked module");
    merged.entryPoint = idx;
}

} //namespace nlang
