/*---
    VmExecutorOpsOutboundCast.cpp — the Object-slot outbound cast pair
    (v0.13.15 Task 11): OP_CheckCastInterface (interface membership over
    the operand class chain's implements edges, then the bound-argument
    proof for an instantiated target — v0.13.16 Task 7) and
    OP_CheckCastFunc (func record signature match against the TypeDesc
    constant pool).
    Split from VmExecutorOpsObjects.cpp at the v0.13.15 size budget.
    K8: lock-free like the parent family — the membership and signature
    walks are benign heap/table reads; the failure paths re-acquire
    inside RaiseNlangException.
---*/
#include "VmExecutor.h"
#include <cstring>
#include <nlang/core/CompiledModule.h>
#include <nlang/core/GenericInstDescriptor.h>
#include <nlang/core/TypeArgSpelling.h>
#include <nlang/core/TypeDesc.h>
#include <cstring>
#include <stdexcept>

namespace nlang {

//v2.29 (0.13.15): the shared catchable raise of the outbound pair —
//both spellings (the target's and what the operand turned out to be)
//ride one InvalidCastException, uniform with OpCheckCast's wording.
std::function<void(const std::string&)> VmExecutor::OutboundCastRejectTo(
    const std::string& expectedSpelling) {
    return [this, expectedSpelling](const std::string& got) {
        RaiseNlangException(m_invalidCastExcClassIdx, std::string(
            "NLang VM: invalid cast - expected `") + expectedSpelling
            + "`, got " + got);
    };
}

//v2.29 (0.13.15): the protocol-citizen reject arm both outbound ops
//share — a boxed/array/view operand answers the membership and
//signature questions with "no", spelled as the citizen identity
//OP_CheckCast's failure prints (the protocol rows carry no implements
//edges); a missing root row is a host error, not a membership fact.
void VmExecutor::RaiseProtocolCitizenReject(
    int32_t heapIdx,
    const std::function<void(const std::string&)>& fail) const {
    const int32_t protoIdx = CastOperandClassIndex(heapIdx);
    if (protoIdx < 0)
        throw std::runtime_error(
            "NLang VM: protocol root class row missing for cast");
    fail("`" + LeafNameOfKey(
        m_currModule->classes[static_cast<size_t>(protoIdx)].name)
        + "`");
}

//v2.29 (0.13.15): the membership fact the interface arm asks — does
//the operand's class chain (its own row and every ancestor's) carry an
//implements edge resolving to the target face, bare or instantiated
//alike (an instantiated edge implements the bare face; an interface's
//extends closure is itself, NLang interfaces declaring no extends
//clause, so edge.typeIdx==faceIdx is the whole fact)? The cycle-free
//guarantee is the binding throat's (3bc4bca8).
bool VmExecutor::ClassChainImplementsFace(int32_t classIdx,
                                          uint16_t faceIdx) const {
    int32_t cur = classIdx;
    while (cur >= 0
        && static_cast<size_t>(cur) < m_currModule->classes.size())
    {
        const CompiledClass& row =
            m_currModule->classes[static_cast<size_t>(cur)];
        for (const TypeDesc& edge : row.implementsEdges)
            if ((edge.kind == RTK_Interface
                 || edge.kind == RTK_GenericInterfaceInst)
                && edge.typeIdx == faceIdx)
                return true;
        const int16_t sup = row.superClassIdx;
        if (sup < 0)
            break;
        cur = static_cast<int32_t>(sup);
    }
    return false;
}

//v2.29 (0.13.15): the interface membership arm. The operand's class
//chain walks once; every non-class Object citizen (boxed/array/func)
//fails as the catchable InvalidCastException — membership is false,
//not a host error; null passes (an interface slot accepts null,
//OpCheckCast's rule); raw kinds admit no Object-slot cast and stay
//host errors (CastOperandClassIndex's stance).
//v2.31 (0.13.16 Task 7): an instantiated target (`o as Pred<int>`)
//carries its descriptor row as the second operand word — membership
//first, then the edge-args environment walk (the same single entry the
//as-T arm runs) proves the bound arguments; a bare face keeps the
//0xFFFF skip word.
void VmExecutor::OpCheckCastInterface(BytecodeReader& reader,
                                      uint8_t* pResult) {
    const uint16_t faceIdx = reader.ReadUint16();
    const uint16_t descIdx = reader.ReadUint16();
    if (faceIdx >= m_currModule->interfaces.size())
        throw std::runtime_error(
            "NLang VM: invalid interface index in OP_CheckCastInterface");
    int32_t heapIdx;
    std::memcpy(&heapIdx, pResult, sizeof(heapIdx));
    if (heapIdx == 0)
        return;   //null passes — no membership to check
    if (heapIdx < 0
        || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        throw std::runtime_error("NLang VM: cast on invalid reference");
    const auto fail = OutboundCastRejectTo(
        LeafNameOfKey(m_currModule->interfaces[faceIdx].name));
    const uint8_t slotKind = m_slotKinds[static_cast<size_t>(heapIdx)];
    if (slotKind == RTK_Boxed || slotKind == RTK_Array
        || slotKind == RTK_ArrayView)
    {
        RaiseProtocolCitizenReject(heapIdx, fail);
        return;
    }
    if (slotKind == RTK_Func)
    {
        fail("a func value");
        return;
    }
    if (slotKind != RTK_Class)
        throw std::runtime_error(
            "NLang VM: interface cast on a non-object value");
    const int32_t operandClassIdx =
        m_structHeap[static_cast<size_t>(heapIdx)][0];
    if (operandClassIdx < 0
        || static_cast<size_t>(operandClassIdx)
            >= m_currModule->classes.size())
        throw std::runtime_error(
            "NLang VM: invalid class index in object header");
    if (ClassChainImplementsFace(operandClassIdx, faceIdx))
    {
        CheckCastInterfaceInstantiation(
            descIdx, heapIdx, faceIdx, operandClassIdx);
        return;   //member — the same handle passes through
    }
    fail("`" + LeafNameOfKey(m_currModule->classes[
        static_cast<size_t>(operandClassIdx)].name) + "`");
}

//v2.31 (0.13.16 Task 7): the instantiated-target tail of the interface
//membership arm — the descriptor row's bound arguments prove through
//the implements-edge environment walk; a mismatch raises the
//catchable InvalidCastException naming the target's full spelling
//("Pred<int>", not the bare face name the membership failure prints).
void VmExecutor::CheckCastInterfaceInstantiation(uint16_t descIdx,
    int32_t heapIdx, uint16_t faceIdx, int32_t operandClassIdx) {
    if (descIdx == 0xFFFF)
        return;
    GenericInstDescriptor* target = CastTargetDescriptor(descIdx);
    TypeArgDesc bound;
    bound.resolvedKind = RTK_Interface;
    bound.rowRef = faceIdx;
    bound.nested = target->TypeArgs();
    if (!ImplementsEdgeArgsMatch(heapIdx, bound))
    {
        const auto instFail = OutboundCastRejectTo(target->Spelling());
        instFail("`" + LeafNameOfKey(m_currModule->classes[
            static_cast<size_t>(operandClassIdx)].name) + "`");
    }
}

//v2.29 (0.13.15): the func record's erased row — a static record
//addresses functions[] directly, a virtual record resolves the method
//name on the receiver's class chain. Bounds are host errors here (a
//corrupt record is never a cast verdict); the row is the ERASED
//declaration — the caller substitutes T leaves through the env.
int32_t VmExecutor::ResolveFuncRecordTarget(
    const std::vector<int32_t>& rec) {
    int32_t funcIdx;
    if (rec[2] == kFuncFormStatic) {
        funcIdx = rec[0];
        if (funcIdx < 0
            || static_cast<size_t>(funcIdx)
                >= m_currModule->functions.size())
            throw std::runtime_error(
                "NLang VM: func record target outside the function table");
    }
    else if (rec[2] == kFuncFormVirtual) {
        const int32_t thisIdx = rec[1];
        if (thisIdx <= 0
            || static_cast<size_t>(thisIdx) >= m_structHeap.size())
            throw std::runtime_error(
                "NLang VM: virtual func record has no receiver");
        const int32_t nameIdx = rec[3];
        const int32_t sigIdx = rec[4];
        if (nameIdx < 0
            || static_cast<size_t>(nameIdx)
                >= m_currModule->stringConstants.size()
            || sigIdx < 0
            || static_cast<size_t>(sigIdx)
                >= m_currModule->typeDescConstants.size())
            throw std::runtime_error(
                "NLang VM: invalid virtual func record");
        const std::string& methodName = m_currModule->stringConstants[
            static_cast<size_t>(nameIdx)];
        const TypeDesc& signature = m_currModule->typeDescConstants[
            static_cast<size_t>(sigIdx)];
        const int32_t classIdx = ReceiverClassIndex(thisIdx);
        if (classIdx < 0
            || static_cast<size_t>(classIdx)
                >= m_currModule->classes.size())
            throw std::runtime_error(
                "NLang VM: invalid class index in object header");
        funcIdx = FindMethodBySignature(classIdx, methodName, signature,
            static_cast<uint16_t>(rec[5]));
        if (funcIdx < 0)
            throw std::runtime_error(
                "NLang VM: method not found: " + methodName
                + " with the function value's signature");
    }
    else
        throw std::runtime_error(
            "NLang VM: func record form tag is corrupt");
    return funcIdx;
}

//v2.29 (0.13.15): the record's user-facing signature — one arg per
//descriptor plus the return slot. Instance-method rows count the
//implicit this slot in paramCount while the descriptors exclude it
//(CompiledModule.h's size contract; the native host reads the same
//flag, VmExecutorNativeHost.cpp), so the declared count comes from the
//descriptors and the size check keeps the contract honest per row
//form. The erased return keeps the RTK_NonSerialized default when the
//function declares no return — normalized to the void leaf (the target
//spells void as RTK_Void).
size_t VmExecutor::RenderFuncRecordArgs(const CompiledFunction& erased,
    const std::vector<TypeArgDesc>& env,
    std::vector<TypeArgDesc>& gotArgs) const {
    const size_t declaredParams = erased.paramTypeDescs.size();
    if (declaredParams + (erased.isInstanceMethod ? 1 : 0)
            != erased.paramCount)
        throw std::runtime_error(
            "NLang VM: function record signature diverges from the "
            "parameter count (corrupt image)");
    gotArgs.reserve(declaredParams + 1);
    for (const ParamTypeDesc& ptd : erased.paramTypeDescs)
        gotArgs.push_back(
            SubstituteTypeArg(EdgeArgToTypeArg(ptd.type), env));
    gotArgs.push_back(
        erased.returnTypeDesc.kind == RTK_NonSerialized
            ? EdgeArgToTypeArg(TypeDesc{RTK_Void})
            : SubstituteTypeArg(
                  EdgeArgToTypeArg(erased.returnTypeDesc), env));
    return declaredParams;
}

//v2.29 (0.13.15): a non-func operand of the signature arm — a class
//instance or protocol citizen answers "no" spelled as its identity;
//raw kinds admit no Object-slot cast and stay host errors.
void VmExecutor::RejectNonFuncOperand(
    int32_t heapIdx, uint8_t slotKind,
    const std::function<void(const std::string&)>& fail) const {
    if (slotKind == RTK_Class)
    {
        const int32_t classIdx =
            m_structHeap[static_cast<size_t>(heapIdx)][0];
        if (classIdx < 0
            || static_cast<size_t>(classIdx)
                >= m_currModule->classes.size())
            throw std::runtime_error(
                "NLang VM: invalid class index in object header");
        fail("`" + LeafNameOfKey(m_currModule->classes[
            static_cast<size_t>(classIdx)].name) + "`");
        return;
    }
    if (slotKind == RTK_Boxed || slotKind == RTK_Array
        || slotKind == RTK_ArrayView)
    {
        RaiseProtocolCitizenReject(heapIdx, fail);
        return;
    }
    throw std::runtime_error(
        "NLang VM: func cast on a non-object value");
}

//v2.29 (0.13.15): count first, then the per-position ref bits, then
//leaves by canonical spelling. The func-type channel carries only the
//& marks (a const formal is still by-ref), and a producer-side
//signature without qualifiers keeps elemFlags empty (v2.21), so
//missing positions read as unmarked. The return slot: by-ref returns
//are not declarable (the grammar has no ref arm in return position),
//so a target spelling & there matches nothing — the honest verdict.
bool VmExecutor::FuncRecordMatchesTarget(const TypeDesc& target,
    const std::vector<TypeArgDesc>& targetArgs,
    const std::vector<ParamTypeDesc>& paramDescs,
    const std::vector<TypeArgDesc>& gotArgs,
    size_t declaredParams) const {
    if (target.elems.size() != declaredParams + 1)
        return false;
    //v0.13.16 Task 9: a depth-capped position never matches, not even
    //against another capped one. This is the one judgment whose two
    //faces are both wire-carried (the pool row and the record's
    //descriptors), so both sides can degrade to the same never-match
    //sentinel spelling — the kind settles what the spelling cannot.
    for (size_t i = 0; i < targetArgs.size(); ++i)
        if (targetArgs[i].resolvedKind == RTK_NonSerialized
            || gotArgs[i].resolvedKind == RTK_NonSerialized)
            return false;
    const auto targetRefAt = [&target](size_t i) {
        return i < target.elemFlags.size()
            ? (target.elemFlags[i] & PTDF_Ref) : 0;
    };
    for (size_t i = 0; i < declaredParams; ++i)
    {
        if (targetRefAt(i) != (paramDescs[i].flags & PTDF_Ref)
            || CanonicalArgSpelling(targetArgs[i])
                != CanonicalArgSpelling(gotArgs[i]))
            return false;
    }
    return targetRefAt(declaredParams) == 0
        && CanonicalArgSpelling(targetArgs[declaredParams])
            == CanonicalArgSpelling(gotArgs[declaredParams]);
}

//v2.29 (0.13.15): the record's instantiation environment — the row
//the MakeFunc pairing invariant stamps (kInstDescNone = the
//non-generic form); a generic value without its row is a host error (a
//corrupt record is never a cast verdict).
std::vector<TypeArgDesc> VmExecutor::FuncRecordInstantiationEnv(
    const std::vector<int32_t>& rec, const CompiledFunction& erased) {
    std::vector<TypeArgDesc> env;
    //A virtual record's cell 3 is its method-name index, not a
    //descriptor row; its instantiation rides the receiver head.
    if (rec[2] == kFuncFormStatic && rec[3] != kInstDescNone)
        env = CastTargetDescriptor(
            static_cast<uint16_t>(rec[3]))->TypeArgs();
    if (erased.isGeneric && env.empty())
        throw std::runtime_error(
            "NLang VM: a generic function value requires an "
            "instantiation descriptor row: " + erased.name);
    return env;
}

//v0.13.16 Task 14: the display-only order rotation — the wire side (the
//TypeDesc pool row and RenderFuncRecordArgs) speaks PARAMS IN
//DECLARATION ORDER with the return last, while users declare a
//signature RETURN FIRST (func<string,int> = f(int) -> string, the
//D-1 descriptor-channel order). Every func diagnostic site rotates so
//both cast channels name one signature the same way; the comparison
//sites keep the wire order untouched — AsFuncMatchesArg's ORDER
//ADAPTATION note documents the same duality for the compare direction,
//and the two notes are each other's mirror. An empty vector passes
//through unchanged (the func arm's defense).
std::vector<TypeArgDesc> VmExecutor::FuncArgsUserFacingOrder(
    const std::vector<TypeArgDesc>& wireArgs) {
    if (wireArgs.empty())
        return {};
    std::vector<TypeArgDesc> userArgs;
    userArgs.reserve(wireArgs.size());
    userArgs.push_back(wireArgs.back());  //the return slot leads
    userArgs.insert(userArgs.end(), wireArgs.begin(), wireArgs.end() - 1);
    return userArgs;
}

//v2.29 (0.13.15): the func signature arm. The target row comes from
//the TypeDesc constant pool (the emitter registers only concrete
//RTK_Func rows — the descriptor spelling channel cannot carry the &
//qualifiers, which is why the pool exists); the operand record
//resolves its erased signature and a generic record substitutes its T
//leaves through the instantiation descriptor the MakeFunc pairing
//invariant carries. Every mismatch raises the catchable
//InvalidCastException with both signatures spelled (LeafSpellingOfArgs)
//in the USER-FACING order — return first, the declaration order — via
//FuncArgsUserFacingOrder's display-only rotation; null passes; raw
//kinds stay host errors.
void VmExecutor::OpCheckCastFunc(BytecodeReader& reader, uint8_t* pResult) {
    const uint16_t typeDescIdx = reader.ReadUint16();
    if (typeDescIdx >= m_currModule->typeDescConstants.size())
        throw std::runtime_error(
            "NLang VM: invalid TypeDesc index in OP_CheckCastFunc");
    const TypeDesc& target = m_currModule->typeDescConstants[typeDescIdx];
    //The emitter registers only func-signature rows — a pool row of any
    //other kind is a malformed image, not a cast failure.
    if (target.kind != RTK_Func || target.elems.empty())
        throw std::runtime_error(
            "NLang VM: OP_CheckCastFunc target row is not a func signature");
    int32_t heapIdx;
    std::memcpy(&heapIdx, pResult, sizeof(heapIdx));
    if (heapIdx == 0)
        return;   //null passes — no signature to check
    if (heapIdx < 0
        || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        throw std::runtime_error("NLang VM: cast on invalid reference");
    std::vector<TypeArgDesc> targetArgs;
    targetArgs.reserve(target.elems.size());
    for (const TypeDesc& leaf : target.elems)
        targetArgs.push_back(EdgeArgToTypeArg(leaf));
    const auto fail = OutboundCastRejectTo(LeafSpellingOfArgs("func",
        FuncArgsUserFacingOrder(targetArgs)));
    const uint8_t slotKind = m_slotKinds[static_cast<size_t>(heapIdx)];
    if (slotKind != RTK_Func)
    {
        RejectNonFuncOperand(heapIdx, slotKind, fail);
        return;
    }
    //The record: {target, this, form, instantiation row} (AllocFuncRecord).
    const std::vector<int32_t>& rec =
        m_structHeap[static_cast<size_t>(heapIdx)];
    const int32_t funcIdx = ResolveFuncRecordTarget(rec);
    const CompiledFunction& erased =
        m_currModule->functions[static_cast<size_t>(funcIdx)];
    //A generic function value carries its instantiation row by the
    //MakeFunc pairing invariant; kInstDescNone is the non-generic form.
    const std::vector<TypeArgDesc> env =
        FuncRecordInstantiationEnv(rec, erased);
    std::vector<TypeArgDesc> gotArgs;
    const size_t declaredParams =
        RenderFuncRecordArgs(erased, env, gotArgs);
    if (!FuncRecordMatchesTarget(target, targetArgs,
            erased.paramTypeDescs, gotArgs, declaredParams))
        fail("`" + LeafSpellingOfArgs("func",
            FuncArgsUserFacingOrder(gotArgs)) + "`");
    //Match — the same handle passes through.
}

//v0.14.31: OP_IsType — the reference-operand `is` test. The target rides
//a TypeDesc constant row; the predicate is the same one the as-T binder
//runs, so class chains, interface membership, struct rows, array rank and
//element identity and func signatures all agree with a cast. A null
//handle answers false. A boxed scalar compares its payload tag (only the
//static Object channel can reach that arm).
void VmExecutor::OpIsType(BytecodeReader& reader, uint8_t* pResult) {
    const uint16_t descIdx = reader.ReadUint16();
    int32_t heapIdx;
    std::memcpy(&heapIdx, pResult, sizeof(heapIdx));
    bool verdict = false;
    if (heapIdx > 0
        && static_cast<size_t>(heapIdx) < m_structHeap.size()
        && m_currModule
        && descIdx < m_currModule->typeDescConstants.size()) {
        const TypeArgDesc target = EdgeArgToTypeArg(
            m_currModule->typeDescConstants[descIdx]);
        const size_t slot = static_cast<size_t>(heapIdx);
        const uint8_t slotKind = m_slotKinds[slot];
        if (slotKind == RTK_Boxed) {
            const int32_t tag = m_structHeap[slot][0];
            if (tag == RTK_String) {
                verdict = target.resolvedKind == RTK_String;
            } else if (tag == RTK_Struct) {
                const int32_t inner = m_structHeap[slot][2];
                verdict = inner > 0
                    && static_cast<size_t>(inner) < m_structHeap.size()
                    && target.resolvedKind == RTK_Struct
                    && m_slotKinds[static_cast<size_t>(inner)] == RTK_Struct
                    && m_slotStructIdx[static_cast<size_t>(inner)]
                        == static_cast<uint16_t>(target.rowRef);
            } else if (target.resolvedKind == RTK_Class) {
                verdict = target.rowRef == ObjectRootClassIdx();
            } else {
                verdict = ScalarPrimIndexOfRtk(target.resolvedKind) >= 0
                    && tag == static_cast<int32_t>(target.resolvedKind);
            }
        } else if (target.resolvedKind == RTK_Class
                   && slotKind != RTK_Class) {
            //Arrays are Object citizens (face row has no super chain);
            //instantiated class targets stay class-only.
            const bool isObjectTarget =
                target.rowRef == ObjectRootClassIdx();
            const int32_t actualClassIdx = CastOperandClassIndex(heapIdx);
            verdict = target.nested.empty()
                && (isObjectTarget || (actualClassIdx >= 0
                    && ClassMatchesTarget(actualClassIdx,
                        static_cast<uint16_t>(target.rowRef))));
        } else {
            verdict = AsReferenceMatchesArg(target, heapIdx, slot, slotKind);
        }
    }
    const int64_t out = verdict ? 1 : 0;
    std::memcpy(pResult, &out, sizeof(out));
}

} // namespace nlang
