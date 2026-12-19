/*---
    VmExecutorOpsAsTypeParam.cpp — the `as T` machinery: OP_As_TypeParam
    and its operand-matching/spelling helpers (a scalar/string binding
    unboxes its box, a struct binding deep-copies out, a reference
    binding verifies its row/class/instantiation, an instantiated
    interface binding proves its edge arguments through the
    implements-edge environment walk — v0.13.16 Task 7, and a func
    binding proves the operand record's signature through the shared
    judgment body — v0.13.16 Task 8). Split from
    VmExecutorOpsDescriptor.cpp at the v0.13.15 size budget; zero
    behavior change — ContextTypeArgOf stays behind and is called
    across TUs.
---*/
#include "VmExecutor.h"
#include <nlang/core/CompiledModule.h>
#include <nlang/core/TypeDesc.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/RnTypes.h>
#include <cstring>
#include <exception>
#include <stdexcept>

namespace nlang {

//v0.13.1 D6: the boxed-operand arm of OP_As_TypeParam — a scalar/
//string/enum argument is met by the box whose type tag equals the
//argument's resolved kind; the payload extracts exactly as OP_Unbox
//(8-byte rows rebuild cells [1..2], narrow rows and string handles
//read cell [1]).
bool VmExecutor::AsBoxedToArg(const TypeArgDesc& arg, size_t slot,
                              uint8_t* pResult) {
    if (static_cast<uint8_t>(m_structHeap[slot][0]) != arg.resolvedKind)
        return false;
    //v0.13.15: a boxed struct record ([RTK_Struct, structIdx, copy])
    //deep-copies its payload out under the argument's row — the tag
    //match alone would fall to the scalar extraction below and hand
    //the structIdx cell out as the value (corruption). A wrong row
    //fails like every other tag mismatch (the caller raises with both
    //spellings).
    if (arg.resolvedKind == RTK_Struct) {
        if (static_cast<uint16_t>(m_structHeap[slot][1])
                != static_cast<uint16_t>(arg.rowRef))
            return false;
        const int32_t copyHeapIdx = DeepCopyStruct(
            m_structHeap[slot][2], static_cast<uint16_t>(arg.rowRef));
        std::memcpy(pResult, &copyHeapIdx, sizeof(copyHeapIdx));
        return true;
    }
    const int pi = ScalarPrimIndexOfRtk(arg.resolvedKind);
    if (pi >= 0 && kScalarPrims[pi].slotWidth == 8) {
        const uint64_t bits =
            static_cast<uint32_t>(m_structHeap[slot][1])
            | (static_cast<uint64_t>(
                static_cast<uint32_t>(m_structHeap[slot][2])) << 32);
        std::memcpy(pResult, &bits, sizeof(bits));
    } else {
        const int32_t val = m_structHeap[slot][1];
        std::memcpy(pResult, &val, sizeof(val));
    }
    return true;
}

//v0.13.1 D6, v0.13.16 Task 10 (D-2): the class operand's instantiation
//proof. A descriptor-carrying operand spells the argument's canonical
//form (the D6 rule); a BARE binding (nested empty) keeps the row-check
//passthrough for a descriptor-less operand — an ordinary subclass
//instance's identity is its row. An INSTANTIATED binding demands a
//positive proof from the descriptor-less shape too: an operand sitting
//at the anchor row itself (an erased builtin instantiation) mirrors
//CheckCastLeafAnchor — the row is the whole identity the runtime ever
//had — and any other operand walks the v0.13.15 F-C1 threaded
//superclass-edge environment (ResolveGenericEnvironment + BoundArgsMatch,
//CheckCastInstantiation's chain tail), so `Sub : Box<int>` resolves its
//closed edge to a match while `Sub : Box<string>` rejects against
//`Box<int>`; an open position the environment cannot resolve answers
//"no" — a catchable verdict, never a host error (the arm's stance). The
//old `!actual` passthrough admitted every descriptor-less operand
//against every instantiation — the review's C1 confusion hole (r6/r6b:
//a silent admission and, through the confused reference, a silent
//wrong-typed read).
bool VmExecutor::ClassInstantiationMatches(int32_t heapIdx,
                                           const TypeArgDesc& arg) {
    const GenericInstDescriptor* actual = InstDescriptorOf(heapIdx);
    if (actual)
        return actual->Spelling() == CanonicalArgSpelling(arg);
    if (arg.nested.empty())
        return true;  //bare binding: the row check is the identity
    const int32_t operandRow = CastOperandClassIndex(heapIdx);
    if (operandRow == static_cast<int32_t>(arg.rowRef))
        return true;  //leaf anchor: an erased row is the whole identity
    //The operand is descriptor-less (the branch above took those), so
    //the leaf seeding is empty; the anchor row sits on the erased chain
    //by construction (the row check passed before this helper ran).
    const std::vector<TypeArgDesc> noLeafBindings;
    std::vector<TypeArgDesc> anchorBindings;
    try
    {
        if (!ResolveGenericEnvironment(operandRow, noLeafBindings,
                static_cast<uint16_t>(arg.rowRef), anchorBindings))
            return false;
    }
    catch (const std::runtime_error&)
    {
        return false;  //an open position this environment cannot resolve
    }
    return BoundArgsMatch(arg.nested, anchorBindings);
}

//v0.13.16 Task 14: the func operand's own spelling for the as-T failure
//message — the same chain AsFuncMatchesArg renders through
//(ResolveFuncRecordTarget -> instantiation env -> RenderFuncRecordArgs),
//rotated to the user-facing order so the binding arm's "got" side is
//byte-identical with the direct OP_CheckCastFunc channel's. A non-func
//binding can reject a func record before any comparison chain ran, so
//the safety claim lives here: this renderer re-walks the guarded chain
//itself, and a corrupt record stays a host error on the message path
//exactly like on the matching path.
std::string VmExecutor::FuncRecordSpellingOf(
    const std::vector<int32_t>& rec) {
    const int32_t funcIdx = ResolveFuncRecordTarget(rec);
    const CompiledFunction& erased =
        m_currModule->functions[static_cast<size_t>(funcIdx)];
    const std::vector<TypeArgDesc> env =
        FuncRecordInstantiationEnv(rec, erased);
    std::vector<TypeArgDesc> gotArgs;
    RenderFuncRecordArgs(erased, env, gotArgs);
    return LeafSpellingOfArgs("func", FuncArgsUserFacingOrder(gotArgs));
}

//v0.13.1 D6: the as-T operand's own spelling for the failure message —
//boxed tags and the string kind through the scalar registry, struct/
//class records through their leaf names, arrays through the element
//spelling (ArrayElemSpellingOf), func records through their rendered
//signature (FuncRecordSpellingOf, v0.13.16 Task 14).
std::string VmExecutor::AsOperandSpellingOf(int32_t heapIdx) {
    const size_t slot = static_cast<size_t>(heapIdx);
    const uint8_t kind = m_slotKinds[slot];
    if (kind == RTK_Boxed) {
        const uint8_t tag =
            static_cast<uint8_t>(m_structHeap[slot][0]);
        if (tag == RTK_String)
            return "string";
        //0.13.15 (Task 12): a boxed struct spells its payload type's
        //leaf name — the structIdx rides cell 1 (AllocBoxedStruct's
        //layout; the box's own slotStructIdx stamp stays 0), and the
        //scalar registry has no struct row to fall through to.
        if (tag == RTK_Struct) {
            const uint16_t row =
                static_cast<uint16_t>(m_structHeap[slot][1]);
            return row < m_currModule->structs.size()
                ? LeafNameOfKey(
                    m_currModule->structs[static_cast<size_t>(row)].name)
                : "?";
        }
        const int pi = ScalarPrimIndexOfRtk(tag);
        return pi >= 0 ? kScalarPrims[pi].name : "?";
    }
    if (kind == RTK_String)
        return "string";
    if (kind == RTK_Struct) {
        const uint16_t row = m_slotStructIdx[slot];
        return row < m_currModule->structs.size()
            ? LeafNameOfKey(
                m_currModule->structs[static_cast<size_t>(row)].name)
            : "?";
    }
    if (kind == RTK_Class) {
        const int32_t row = m_structHeap[slot][0];
        return row >= 0
                && static_cast<size_t>(row) < m_currModule->classes.size()
            ? LeafNameOfKey(
                m_currModule->classes[static_cast<size_t>(row)].name)
            : "?";
    }
    if (kind == RTK_Array || kind == RTK_ArrayView)
        return ArrayElemSpellingOf(heapIdx) + "[]";
    //v0.13.16 Task 14: a func record spells its rendered signature in
    //the user-facing order; a boxed func tag keeps the "?" fall (D-7:
    //func never boxes, so the arm above stays unguarded).
    if (kind == RTK_Func)
        return FuncRecordSpellingOf(m_structHeap[slot]);
    return "?";
}

//v0.13.1 D6: the as-T failure — a catchable InvalidCastException whose
//message names the target's canonical name and the operand's.
void VmExecutor::RaiseAsTypeParamMismatch(const TypeArgDesc& arg,
                                          int32_t heapIdx) {
    RaiseNlangException(m_invalidCastExcClassIdx,
        "NLang VM: invalid cast - expected `"
        + CanonicalArgSpelling(arg) + "`, got `"
        + AsOperandSpellingOf(heapIdx) + "`");
}

//v0.13.16 Task 7 (D-2④): the anchor-edge argument comparison of the
//implements-edge walk — one edge's wire arguments substituted through
//the row's environment, then compared against the bound arguments per
//position by canonical spelling (BoundArgsMatch's channel). An open
//position this environment cannot resolve answers "no" — a cast
//verdict, never a host error; a kind no edge-argument position admits
//stays the host error (EdgeArgToTypeArg's stance, the arms pending).
bool VmExecutor::ImplementsEdgeArgsResolve(
    const TypeDesc& edge, const std::vector<TypeArgDesc>& env,
    const std::vector<TypeArgDesc>& bound) const {
    std::vector<TypeArgDesc> edgeArgs;
    edgeArgs.reserve(edge.elems.size());
    for (const TypeDesc& arg : edge.elems)
    {
        TypeArgDesc leaf = EdgeArgToTypeArg(arg);
        try
        {
            edgeArgs.push_back(SubstituteTypeArg(leaf, env));
        }
        catch (const std::runtime_error&)
        {
            return false;  //an unresolved open position answers "no"
        }
    }
    return BoundArgsMatch(edgeArgs, bound);
}

//v0.13.16 Task 7 (D-2④/D-7r8): the implements-edge environment walk —
//the instantiated interface binding's argument proof. Walks the
//operand's class chain (the erased walk ClassChainImplementsFace
//runs) threading the environment exactly like ResolveGenericEnvironment:
//the operand's own instantiation seeds from its per-object descriptor
//(OP_New's stamp — one erased row serves every instantiation, so the
//row alone says nothing), a plain base clears the bindings, a generic
//superclass edge substitutes its arguments into the entering row's
//environment. EVERY anchor edge — any edge resolving to the bound
//face row — gets its comparison: a mismatching one is no verdict (a
//row may carry several edges to the one face and an ancestor's edge
//may prove what a descendant's own cannot, rev-t7 F-1), so the walk
//keeps scanning the row's remaining edges and continues up the chain.
//Task 11/12 consume this same single-entry walk; the Task 10 class-arm
//proof reuses the same substitution rules through the superClassEdge
//chain instead (ResolveGenericEnvironment — the F-C1 walk, a sibling
//traversal, not this implements-edge table).
bool VmExecutor::ImplementsEdgeArgsMatch(int32_t heapIdx,
                                         const TypeArgDesc& bound) const {
    std::vector<TypeArgDesc> env;
    if (const GenericInstDescriptor* own = InstDescriptorOf(heapIdx))
        env = own->TypeArgs();
    const uint16_t faceRow = static_cast<uint16_t>(bound.rowRef);
    int32_t cur = m_structHeap[static_cast<size_t>(heapIdx)][0];
    while (cur >= 0
        && static_cast<size_t>(cur) < m_currModule->classes.size())
    {
        const CompiledClass& row =
            m_currModule->classes[static_cast<size_t>(cur)];
        for (const TypeDesc& edge : row.implementsEdges)
            if ((edge.kind == RTK_Interface
                 || edge.kind == RTK_GenericInterfaceInst)
                && edge.typeIdx == faceRow
                && ImplementsEdgeArgsResolve(edge, env, bound.nested))
                return true;   //this anchor edge proved the binding
        if (row.superClassEdge.elems.empty()
            && row.superClassEdge.kind == RTK_NonSerialized)
            env.clear();  //nothing flows across a plain base
        else
        {
            std::vector<TypeArgDesc> nextEnv;
            nextEnv.reserve(row.superClassEdge.elems.size());
            for (const TypeDesc& arg : row.superClassEdge.elems)
                nextEnv.push_back(
                    SubstituteTypeArg(EdgeArgToTypeArg(arg), env));
            env = std::move(nextEnv);
        }
        cur = row.superClassIdx;
    }
    return false;
}

//v0.13.16 Task 8 (D-2): the func binding's signature arm of `as T`. The
//operand must be a func record; its erased signature renders through
//the record's instantiation environment (a generic value carries its
//row by the MakeFunc pairing invariant) exactly like OP_CheckCastFunc,
//then the bound arguments compare per position through the shared
//judgment body (FuncRecordMatchesTarget — the one throat of every
//func-signature cast verdict). ORDER ADAPTATION happens here, and only
//here: the descriptor channel spells the func argument RETURN FIRST
//(D-1, MakeFuncType's order) while the record side and the TypeDesc
//wire format speak PARAMS IN DECLARATION ORDER with the return last —
//the bound nested tree [R, P1..Pn] reorders to [P1..Pn, R] to meet
//the rendered record side. The diagnostic sites rotate the same
//duality the other way for display only (FuncArgsUserFacingOrder:
//expected/got spell in the user's declaration order) — the compare
//keeps the wire order, the message keeps the user's. The synthesized
//target row carries the
//arity and an empty ref-flag vector — the descriptor channel has no &
//bits (the Task 5 gate keeps reference parameters out of type
//arguments), so every position reads as unmarked and a by-ref record
//honestly matches no func binding.
bool VmExecutor::AsFuncMatchesArg(const TypeArgDesc& bound,
                                   int32_t heapIdx, size_t slot) {
    if (m_slotKinds[slot] != RTK_Func)
        return false;
    //The record: {target, this, form, instantiation row} (AllocFuncRecord).
    const std::vector<int32_t>& rec = m_structHeap[slot];
    const int32_t funcIdx = ResolveFuncRecordTarget(rec);
    const CompiledFunction& erased =
        m_currModule->functions[static_cast<size_t>(funcIdx)];
    const std::vector<TypeArgDesc> env =
        FuncRecordInstantiationEnv(rec, erased);
    std::vector<TypeArgDesc> gotArgs;
    const size_t declaredParams =
        RenderFuncRecordArgs(erased, env, gotArgs);
    //The arity must settle before the reorder — the reordered argument
    //vector indexes against the synthesized target row inside the
    //judgment body.
    if (bound.nested.size() != declaredParams + 1)
        return false;
    std::vector<TypeArgDesc> targetArgs;
    targetArgs.reserve(bound.nested.size());
    targetArgs.insert(targetArgs.end(), bound.nested.begin() + 1,
        bound.nested.end());
    targetArgs.push_back(bound.nested[0]);
    TypeDesc target;
    target.kind = RTK_Func;
    target.elems.resize(declaredParams + 1);
    return FuncRecordMatchesTarget(target, targetArgs,
        erased.paramTypeDescs, gotArgs, declaredParams);
}

//v0.13.1 D6: the reference-operand arms of OP_As_TypeParam — a string
//argument accepts the direct string reference (it IS the handle),
//structs verify their row, classes walk the super chain and compare
//their own instantiation against the argument's canonical form,
//interfaces walk the operand's class chain for an implements edge to
//the bound face (v0.13.16 Task 6), arrays verify rank and the element
//key, func bindings prove the operand record's signature
//(v0.13.16 Task 8).
bool VmExecutor::AsReferenceMatchesArg(const TypeArgDesc& arg,
                                       int32_t heapIdx, size_t slot,
                                       uint8_t slotKind) {
    if (arg.resolvedKind == RTK_String)
        return slotKind == RTK_String;
    if (arg.resolvedKind == RTK_Struct)
        return slotKind == RTK_Struct
            && m_slotStructIdx[slot]
                == static_cast<uint16_t>(arg.rowRef);
    if (arg.resolvedKind == RTK_Class)
        return slotKind == RTK_Class
            && ClassMatchesTarget(m_structHeap[slot][0],
                static_cast<uint16_t>(arg.rowRef))
            && ClassInstantiationMatches(heapIdx, arg);
    if (arg.resolvedKind == RTK_Interface)
        //The interface binding's membership arm: the operand must be a
        //class record whose chain carries an implements edge to the
        //bound face — the same fact OP_CheckCastInterface walks. A
        //BARE binding stops at membership; an INSTANTIATED binding
        //(nested arguments, v0.13.16 Task 7) additionally proves the
        //edge's arguments through the implements-edge environment
        //walk. Every non-class citizen (string/array/func records)
        //fails as the catchable mismatch.
        return slotKind == RTK_Class
            && ClassChainImplementsFace(m_structHeap[slot][0],
                static_cast<uint16_t>(arg.rowRef))
            && (arg.nested.empty()
                || ImplementsEdgeArgsMatch(heapIdx, arg));
    if (arg.resolvedKind == RTK_Array)
        return (slotKind == RTK_Array || slotKind == RTK_ArrayView)
            && m_structHeap[slot][2] == static_cast<int32_t>(arg.rank)
            && arg.nested.size() == 1
            && ArrayElemArgMatchesTarget(heapIdx, arg.nested[0]);
    if (arg.resolvedKind == RTK_Func)
        return AsFuncMatchesArg(arg, heapIdx, slot);
    return false;
}

//v0.13.1 D6, 0.13.1a: OP_As_TypeParam — `x as T` decided by the frame
//context's ordinal-th type argument kind. The value rides the
//accumulator in and out: null passes through, boxed scalars/strings/
//enums unbox on a tag match, references dispatch on the argument's kind
//(the helpers above). A mismatch raises the catchable
//InvalidCastException naming both spellings.
void VmExecutor::OpAsTypeParam(BytecodeReader& reader,
                               const uint8_t* locals, uint8_t* pResult) {
    const TypeArgDesc& arg = ContextTypeArgOf(reader.ReadByte());
    int32_t heapIdx;
    std::memcpy(&heapIdx, pResult, sizeof(heapIdx));
    if (heapIdx == 0) {
        //v0.13.15: a struct binding is the one target that does not
        //accept null (design D-H — a struct unbox has no null form);
        //passing the raw 0 through would land a null sentinel in a
        //struct-typed frame cell. Raise the catchable mismatch like
        //the direct OP_UnboxStruct path does.
        if (arg.resolvedKind == RTK_Struct) {
            RaiseNlangException(m_invalidCastExcClassIdx, std::string(
                "NLang VM: invalid cast - struct unbox has no null form"));
            return;
        }
        return;  //null passes through — every other target accepts it
    }
    if (static_cast<size_t>(heapIdx) >= m_structHeap.size())
        throw std::runtime_error("NLang VM: cast on invalid reference");
    const size_t slot = static_cast<size_t>(heapIdx);
    const uint8_t slotKind = m_slotKinds[slot];
    //Boxed operands: a scalar/string/enum argument unboxes on a tag
    //match (AsBoxedToArg); every other pairing fails.
    if (slotKind == RTK_Boxed) {
        if (!AsBoxedToArg(arg, slot, pResult))
            RaiseAsTypeParamMismatch(arg, heapIdx);
        return;
    }
    //Scalar targets (enum rides the int32 row) are met only through a
    //box — a reference kind can never match.
    if (ScalarPrimIndexOfRtk(arg.resolvedKind) >= 0) {
        RaiseAsTypeParamMismatch(arg, heapIdx);
        return;
    }
    if (!AsReferenceMatchesArg(arg, heapIdx, slot, slotKind))
        RaiseAsTypeParamMismatch(arg, heapIdx);
}

} // namespace nlang
