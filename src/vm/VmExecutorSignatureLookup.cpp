/*---
    VmExecutorSignatureLookup.cpp — v0.14.32 signature virtual dispatch:
    descriptor-identity matching, FindMethodBySignature and OP_CallMethodSig.
    Split from VmExecutorOpsCalls.cpp (size guard); the name-based lookup
    stays there for builtin/protocol fixed-signature paths.
---*/
#include "VmExecutor.h"
#include <cstring>
#include <string>

namespace nlang {

namespace {

constexpr uint8_t kParamQualMask = PTDF_Ref | PTDF_Const;

bool TypeDescsMatch(const TypeDesc& target, const TypeDesc& candidate,
                    bool placeholderWildcard);

bool OneChildMatches(const TypeDesc& target, const TypeDesc& candidate,
                     bool placeholderWildcard) {
    return target.elems.size() == 1 && candidate.elems.size() == 1
        && TypeDescsMatch(target.elems[0], candidate.elems[0],
                          placeholderWildcard);
}

bool CompositeDescsMatch(const TypeDesc& target, const TypeDesc& candidate,
                         bool placeholderWildcard) {
    if (target.typeIdx != candidate.typeIdx
        || target.elems.size() != candidate.elems.size())
        return false;
    if (!target.headSpelling.empty() && !candidate.headSpelling.empty()
        && target.headSpelling != candidate.headSpelling)
        return false;
    for (size_t i = 0; i < target.elems.size(); ++i)
        if (!TypeDescsMatch(target.elems[i], candidate.elems[i],
                            placeholderWildcard))
            return false;
    return true;
}

bool TypeDescsMatch(const TypeDesc& target, const TypeDesc& candidate,
                    bool placeholderWildcard) {
    //A degraded leaf cannot name a position; matching it keeps already
    //compiled calls working across the depth/defensive fallback.
    if (target.kind == RTK_NonSerialized
        || candidate.kind == RTK_NonSerialized)
        return true;
    if (target.kind == RTK_TypeParam || candidate.kind == RTK_TypeParam) {
        if (target.kind == RTK_TypeParam && candidate.kind == RTK_TypeParam)
            return target.typeParamOrdinal == candidate.typeParamOrdinal;
        return placeholderWildcard;
    }
    if (target.kind != candidate.kind)
        return false;
    switch (target.kind) {
    case RTK_Array:
        return target.rank == candidate.rank
            && OneChildMatches(target, candidate, placeholderWildcard);
    case RTK_Func: {
        if (target.elems.size() != candidate.elems.size()
            || target.elemFlags.size() != candidate.elemFlags.size())
            return false;
        for (size_t i = 0; i < target.elems.size(); ++i) {
            if ((target.elemFlags[i] & kParamQualMask)
                != (candidate.elemFlags[i] & kParamQualMask))
                return false;
            if (!TypeDescsMatch(target.elems[i], candidate.elems[i],
                                placeholderWildcard))
                return false;
        }
        return true;
    }
    case RTK_GenericClassInst:
    case RTK_GenericInterfaceInst:
    case RTK_GenericClassStructInst:
    case RTK_List:
    case RTK_Dict:
        return CompositeDescsMatch(target, candidate, placeholderWildcard);
    case RTK_Class:
    case RTK_Struct:
    case RTK_Interface:
    case RTK_Enum:
        return target.typeIdx == candidate.typeIdx;
    default:
        //Scalar primitives, string, void and reference-kind leaves carry
        //identity in the kind byte alone.
        return true;
    }
}

bool SignatureMatches(const CompiledFunction& candidate,
                      const TypeDesc& signature,
                      uint16_t ownTypeParamCount,
                      bool placeholderWildcard) {
    if (candidate.methodOwnTypeParamNames.size() != ownTypeParamCount)
        return false;
    //The row carries params then a return leaf (the descriptor grammar's
    //func shape); the loader may drop a trailing void return, so both
    //extents are valid. Return is not slot identity.
    const size_t paramCount = candidate.paramTypeDescs.size();
    if (signature.elems.size() != paramCount
        && signature.elems.size() != paramCount + 1)
        return false;
    if (signature.elemFlags.size() != signature.elems.size())
        return false;
    for (size_t i = 0; i < paramCount; ++i) {
        if ((signature.elemFlags[i] & kParamQualMask)
            != (candidate.paramTypeDescs[i].flags & kParamQualMask))
            return false;
        if (!TypeDescsMatch(signature.elems[i],
                            candidate.paramTypeDescs[i].type,
                            placeholderWildcard))
            return false;
    }
    return true;
}

int WalkForSignature(const CompiledModule& module, int classIdx,
                     const std::string& methodName,
                     const TypeDesc& signature,
                     uint16_t ownTypeParamCount,
                     bool placeholderWildcard) {
    int current = classIdx;
    while (current >= 0
        && current < static_cast<int>(module.classes.size())) {
        const auto& cls = module.classes[static_cast<size_t>(current)];
        for (uint16_t idx : cls.methodIndices) {
            if (idx >= module.functions.size())
                continue;
            const auto& fn = module.functions[idx];
            if (fn.isStatic || fn.name != methodName)
                continue;
            if (SignatureMatches(fn, signature, ownTypeParamCount,
                                 placeholderWildcard))
                return static_cast<int>(idx);
        }
        current = cls.superClassIdx;
    }
    return -1;
}

} // namespace

TypeDesc VmExecutor::SignatureDescOfFunction(uint16_t funcIdx) const {
    TypeDesc signature;
    signature.kind = RTK_Func;
    if (!m_currModule || funcIdx >= m_currModule->functions.size())
        return signature;
    const CompiledFunction& record =
        m_currModule->functions[funcIdx];
    for (const ParamTypeDesc& ptd : record.paramTypeDescs) {
        signature.elems.push_back(ptd.type);
        signature.elemFlags.push_back(
            static_cast<uint8_t>(ptd.flags & kParamQualMask));
    }
    TypeDesc returnLeaf;
    returnLeaf.kind = RTK_Void;
    signature.elems.push_back(returnLeaf);
    signature.elemFlags.push_back(0);
    return signature;
}

int VmExecutor::FindMethodBySignature(int classIdx,
                                      const std::string& methodName,
                                      const TypeDesc& signature,
                                      uint16_t ownTypeParamCount) {
    if (!m_currModule)
        return -1;
    int hit = WalkForSignature(*m_currModule, classIdx, methodName,
                               signature, ownTypeParamCount, false);
    if (hit < 0)
        hit = WalkForSignature(*m_currModule, classIdx, methodName,
                               signature, ownTypeParamCount, true);
    if (hit >= 0
        && m_currModule->functions[static_cast<size_t>(hit)].isAbstract)
        RaiseAbstractMethodError(methodName);
    return hit;
}

bool VmExecutor::OpCallMethodSig(BytecodeReader& reader, uint8_t* locals,
                                 uint8_t* pResult) {
    const uint16_t nameIdx = reader.ReadUint16();
    const uint16_t sigDescIdx = reader.ReadUint16();
    const uint16_t ownTypeParamCount = reader.ReadUint16();
    const uint16_t callParamBase = reader.ReadUint16();
    const uint16_t ownDescIdx = reader.ReadUint16();
    if (!m_currModule
        || nameIdx >= m_currModule->stringConstants.size()
        || sigDescIdx >= m_currModule->typeDescConstants.size())
        throw std::runtime_error(
            "NLang VM: invalid signature call operands");
    const std::string& methodName = m_currModule->stringConstants[nameIdx];
    const TypeDesc& signature = m_currModule->typeDescConstants[sigDescIdx];
    int32_t thisHeapIdx;
    std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
    if (thisHeapIdx <= 0
        || static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null reference in CallMethod");
    const int32_t classIdx = ReceiverClassIndex(thisHeapIdx);
    if (classIdx < 0 || static_cast<size_t>(classIdx)
            >= m_currModule->classes.size())
        throw std::runtime_error(
            "NLang VM: invalid class index in object header");
    const int hit = FindMethodBySignature(classIdx, methodName, signature,
                                          ownTypeParamCount);
    if (hit < 0)
        throw std::runtime_error(
            "NLang VM: method not found: " + methodName
            + " with the call-site signature");
    const CompiledFunction& callee =
        m_currModule->functions[static_cast<size_t>(hit)];
    if (callee.intrinsicId != INTR_None) {
        EvalStack().back().pc =
            static_cast<uint16_t>(reader.CurrentOffset());
        ExecuteIntrinsic(callee.intrinsicId, callParamBase, locals, pResult);
        return false;
    }
    if (callee.isNative) {
        EvalStack().back().pc = EvalStack().back().opPc;
        CallNative(callee, callParamBase, locals, pResult);
        return false;
    }
    EvalStack().back().pc = static_cast<uint16_t>(reader.CurrentOffset());
    PushCalleeFrame(callee, callParamBase, kInstDescNone, ownDescIdx,
                    thisHeapIdx);
    return true;
}

} // namespace nlang
