/*---
    EmitMethodSignature.cpp — v0.14.32 signature virtual dispatch: the
    TypeDesc row (params + return leaf) and own type-parameter count of a
    method. Record-backed methods use their compiled record (producer
    identity across imports); interface members use the declaration.
---*/
#include "VmBackend.h"

namespace nlang {

namespace {

void AppendAstParams(TypeDesc& signature, SnFunction& callee,
                    const TypeLeafSlots& slots) {
    for (auto& param : callee.Params()) {
        uint8_t flags = 0;
        if (param.ContainFlags(NF_Ref))
            flags |= PTDF_Ref;
        if (param.ContainFlags(NF_Const))
            flags |= PTDF_Const;
        signature.elems.push_back(
            BuildTypeDesc(param.EvalDataType(), slots));
        signature.elemFlags.push_back(flags);
    }
}

void AppendRecordParams(TypeDesc& signature, const CompiledFunction& record) {
    for (const ParamTypeDesc& ptd : record.paramTypeDescs) {
        signature.elems.push_back(ptd.type);
        signature.elemFlags.push_back(static_cast<uint8_t>(
            ptd.flags & (PTDF_Ref | PTDF_Const)));
    }
}

} // namespace



void VmBackend::BuildMethodSignature(SnFunction& callee,
                                     TypeDesc& signature,
                                     uint16_t& ownTypeParamCount) {
    signature = TypeDesc();
    signature.kind = RTK_Func;
    ownTypeParamCount = static_cast<uint16_t>(
        callee.TypeParamNames().size());
    auto *pOwner = callee.Parent();
    const bool bInterfaceMember = pOwner
        && pOwner->Kind() == NK_InterfaceDecl;
    if (bInterfaceMember) {
        AppendAstParams(signature, callee, LeafSlotResolvers());
    } else {
        const uint32_t funcIdx = FunctionSlotFor(callee);
        if (funcIdx >= m_compiledModule.functions.size())
            throw std::runtime_error(
                "NLang backend: virtual callee has no function record: "
                + callee.Name());
        const CompiledFunction& record =
            m_compiledModule.functions[static_cast<size_t>(funcIdx)];
        ownTypeParamCount = static_cast<uint16_t>(
            record.methodOwnTypeParamNames.size());
        //An intrinsic/protocol face may carry no record descriptors; the
        //declaration's own formals are then the authority.
        if (record.paramTypeDescs.size() != callee.Params().size())
            AppendAstParams(signature, callee, LeafSlotResolvers());
        else
            AppendRecordParams(signature, record);
    }
    //The descriptor grammar requires a func row to end with its return;
    //the lookup ignores that last element (return is not slot identity).
    TypeDesc returnLeaf;
    returnLeaf.kind = RTK_Void;
    signature.elems.push_back(returnLeaf);
    signature.elemFlags.push_back(0);
}

} // namespace nlang
