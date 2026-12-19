/*---
    ModuleLoaderValidation.cpp — 装载侧描述符面家族界校验 pass（v1.12 起，
    2026-12-10 自 ModuleLoader.cpp 逐字搬移并按家族分函数——源尺寸守卫
    拆分，零行为变化：面的遍历顺序、逐面版本注释与诊断措辞与原实现
    完全一致，仅循环归属从单块拆入各家族函数）。每个新描述符面追加
    在所属家族函数里。仅供 ModuleLoader.cpp 调用。
---*/
#include "ModuleLoaderValidation.h"
#include "nlang/core/TypeDesc.h"
#include <stdexcept>

namespace nlang {
namespace {

//v2.30: one wrapper per module — the four family table bounds ride once
//here instead of being spelled out at each surface below.
struct ModuleBounds
{
    size_t structs, classes, interfaces, enums;
};

void ValidateBounds(const TypeDesc& td, const ModuleBounds& b)
{
    ValidateTypeDescIndices(td, b.structs, b.classes, b.interfaces,
        b.enums);
}

//The functions' descriptor surfaces: param descs, the return desc, and
//the free-function rows' own constraint blocks.
void ValidateFunctionRows(const CompiledModule& mod, const ModuleBounds& b)
{
    for (const auto& func : mod.functions) {
        for (const auto& ptd : func.paramTypeDescs)
            ValidateBounds(ptd.type, b);
        ValidateBounds(func.returnTypeDesc, b);
        //v2.33 (v0.13.19 Task 8): the free-function rows' own
        //constraint blocks are descriptor surfaces too.
        for (const auto& list : func.typeParamConstraints)
            for (const auto& constraint : list)
                if (constraint.kind == TypeParamConstraintKind::Nominal)
                    ValidateBounds(constraint.target, b);
    }
}

void ValidateStructRows(const CompiledModule& mod, const ModuleBounds& b)
{
    for (const auto& st : mod.structs) {
        for (const auto& td : st.fieldTypeDescs)
            ValidateBounds(td, b);
        //v2.36 (v0.13.21 Task 9): the template row's constraint block
        //joined the descriptor surfaces (the class row's shape).
        for (const auto& list : st.typeParamConstraints)
            for (const auto& constraint : list)
                if (constraint.kind == TypeParamConstraintKind::Nominal)
                    ValidateBounds(constraint.target, b);
    }
}

//The class rows: five descriptor surfaces, each with its own history
//note — the bounds verdict is per-surface, the split loops keep each
//note with its surface.
void ValidateClassRows(const CompiledModule& mod, const ModuleBounds& b)
{
    for (const auto& cc : mod.classes)
        for (const auto& td : cc.fieldTypeDescs)
            ValidateBounds(td, b);
    //v2.25 (0.13.14 D3): the implements edges are a descriptor
    //surface like the field descs above. The pass is the family
    //bounds check: a forged row dies here, while an in-range
    //class-family leaf (edges are interface semantics only) flows
    //into the stub rebuild and dies at the consumer's edge-name
    //resolution with "is not an interface type" — the two stages
    //refuse every bad edge leaf.
    for (const auto& cc : mod.classes)
        for (const auto& td : cc.implementsEdges)
            ValidateBounds(td, b);
    //v2.27 (v0.13.15): the generic-base edge is a descriptor surface
    //like the implements edges above — its anchor row is already the
    //linked row (the read verdict), but a forged INNER row (an
    //argument leaf past a table) dies here with the family bounds
    //diagnostic.
    for (const auto& cc : mod.classes)
        if (cc.superClassEdge.kind != RTK_NonSerialized)
            ValidateBounds(cc.superClassEdge, b);
    //v2.25 (0.13.14 D3): the declared static fields are the one
    //descriptor surface the pass never covered — a class-row or
    //family-row leaf past the table would otherwise flow into the
    //consumer stub silently. Same loop, same verdict.
    for (const auto& cc : mod.classes)
        for (const auto& sf : cc.staticFields)
            ValidateBounds(sf.type, b);
    //v2.33 (v0.13.19 Task 8): the class rows' constraint blocks — a
    //nominal entry's target is a descriptor surface like the edges
    //above. (Function rows joined ValidateFunctionRows.)
    for (const auto& cc : mod.classes)
        for (const auto& list : cc.typeParamConstraints)
            for (const auto& constraint : list)
                if (constraint.kind == TypeParamConstraintKind::Nominal)
                    ValidateBounds(constraint.target, b);
}

//The interface rows: constants, instance-method signatures, and the
//rows' own constraint blocks.
void ValidateInterfaceRows(const CompiledModule& mod,
                           const ModuleBounds& b)
{
    //0.9.10 D3: interface constant declared types carry descriptors
    //like any other exported type. 0.9.12 (v2.7): so do the
    //instance-method signatures (formals and return).
    for (const auto& iface : mod.interfaces) {
        for (const auto& constant : iface.constants)
            ValidateBounds(constant.type, b);
        for (const auto& sig : iface.instanceMethods) {
            for (const auto& ptd : sig.paramTypeDescs)
                ValidateBounds(ptd.type, b);
            ValidateBounds(sig.returnType, b);
        }
    }
    //v2.33 (v0.13.19 Task 8): the interface rows' constraint blocks.
    for (const auto& iface : mod.interfaces)
        for (const auto& list : iface.typeParamConstraints)
            for (const auto& constraint : list)
                if (constraint.kind == TypeParamConstraintKind::Nominal)
                    ValidateBounds(constraint.target, b);
}

void ValidateTypeDescConstantPool(const CompiledModule& mod,
                                  const ModuleBounds& b)
{
    //v2.29 (v0.13.15): the TypeDesc constant pool — bytecode-addressed
    //descriptor surface; a forged leaf past a family table dies here
    //like every other descriptor surface above.
    for (const auto& td : mod.typeDescConstants)
        ValidateBounds(td, b);
}

} //namespace

void ValidateDescriptorSurfaces(const CompiledModule& mod)
{
    const ModuleBounds b{mod.structs.size(), mod.classes.size(),
        mod.interfaces.size(), mod.enumKeys.size()};
    ValidateFunctionRows(mod, b);
    ValidateStructRows(mod, b);
    ValidateClassRows(mod, b);
    ValidateInterfaceRows(mod, b);
    ValidateTypeDescConstantPool(mod, b);
}

} //namespace nlang
