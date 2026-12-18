/*---
    RegisterClassEdges.cpp — 类注册族的三个延迟 wire 描述符填充：
    implements 边（v2.25）、类型参数约束描述符（v2.33）、泛型基类
    超类边（v2.27）。三者都从 ResolveClassMetadata 的晚期 pass 调用，
    且都可能经 BuildTypeDesc 的叶子解析器追加导入占位符。从
    RegisterClass.cpp 拆出（源尺寸守卫，零行为变化）；声明留在
    VmBackend.h（跨 TU 消费者）。
---*/
#include "VmBackend.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnData.h>
#include <nlang/runtime/StackDump.h>
#include <utility>
#include <vector>

namespace nlang {

//v2.25 (0.13.14 D3): the implements edges, one TypeDesc per edge — the
//deferred sibling of the field/static desc fills (same index-discipline:
//BuildTypeDesc's leaf slots can append import placeholders mid-loop).
//A bare edge leaf is RTK_Interface, an instantiated edge the
//RTK_GenericInterfaceInst leaf; open-T argument positions recurse as
//RTK_TypeParam with the owning row's ordinal (the D2 ruling).
void VmBackend::BuildClassImplementsEdges(SnClassDecl* pDecl,
    size_t classIdx) {
    for (SnInterfaceDecl* pIface : pDecl->ImplementsList()) {
        if (!pIface)
            continue;
        TypeDesc td = BuildTypeDesc(pIface, LeafSlotResolvers());
        m_compiledModule.classes[classIdx].implementsEdges.push_back(
            std::move(td));
    }
}

//v2.33 (v0.13.19 Task 8): one template row's constraint list to its
//wire descriptors — family entries copy their byte, nominal entries
//build the target descriptor from the RESOLVED declaration
//(pTargetDecl; the resolver pass binds it or the declaration already
//failed, so a null here is an internal ordering bug). Shared by the
//class, interface, struct and free-function fills; empty input (a
//non-template row, or a member record) takes the empty vector.
//v2.35 (v0.13.21 Task 9): every parameter carries its WHOLE conjunction
//— one output list per input list, one descriptor per constraint; an
//empty conjunction writes the empty list.
TypeParamConstraintLists
VmBackend::BuildTypeParamConstraintDescs(
    const std::vector<SnTypeConstraintList>& constraints)
{
    TypeParamConstraintLists out;
    out.reserve(constraints.size());
    for (const auto& list : constraints) {
        std::vector<TypeParamConstraintDesc> descs;
        descs.reserve(list.size());
        for (const auto& constraint : list) {
            TypeParamConstraintDesc desc;
            desc.kind = constraint.kind;
            desc.family = constraint.family;
            if (constraint.kind == TypeParamConstraintKind::Nominal) {
                NLANG_ASSERT(constraint.pTargetDecl);
                desc.target = BuildTypeDesc(constraint.pTargetDecl,
                    LeafSlotResolvers());
            }
            descs.push_back(std::move(desc));
        }
        out.push_back(std::move(descs));
    }
    return out;
}

//v2.27 (0.13.15): the generic-base edge — the superclass's declaration
//shape when the base is a generic instantiation, closed (Box<int>) or
//open (Box<T> with the class's own parameter as an RTK_TypeParam leaf).
//A plain base (or the implicit Object) keeps the empty desc — the wire
//writes just the flag byte. The erased link (superClassIdx, set above)
//rides the same ClassSlotFor row the descriptor anchors, so the
//loader's anchor==link verdict sees a matched pair by construction.
void VmBackend::BuildClassSuperclassEdge(SnClassDecl* pDecl,
    size_t classIdx) {
    SnClassDecl* pSuper = pDecl->SuperClass();
    if (!pSuper || !pSuper->IsGenericInstantiation())
        return;
    m_compiledModule.classes[classIdx].superClassEdge =
        BuildTypeDesc(pSuper, LeafSlotResolvers());
}

} //namespace nlang
