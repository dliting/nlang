/*---
    EmitExprCastBox.cpp — the Object-slot emitters of the cast and as
    families: OP_Box / OP_Box_ObjectTypeArg on the way in,
    OP_Unbox / OP_UnboxStruct on the way out, and (Task 11) the outbound
    cast pair — OP_CheckCastInterface for an interface target,
    OP_CheckCastFunc against the TypeDesc constant pool. Split from
    EmitExprCast.cpp at the v0.13.15 size budget; the Access dispatchers
    stay behind and call across TUs.
---*/
#include "VmBackend.h"
#include "EmitPrimOps.h"
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SyntaxNodeConsts.h>

namespace nlang {

//Cast arm: primitive → Object implicit boxing — OP_Box with the source's
//type tag so the VM knows what to wrap.
void VmBackend::EmitCastBoxOp(SnCastExpr& cast, BytecodeEmitter& emitter,
                              uint16_t resultOffset) {
    //v0.13.15: a placeholder source (a generic body's own T) cannot
    //resolve a static tag — the executing frame's descriptor decides
    //through OP_Box_ObjectTypeArg (D-K). Returns without emitting when
    //the source is concrete.
    auto* sourceType = cast.Source()->EvalDataType();
    if (EmitCastBoxDynamic(sourceType, emitter, resultOffset))
        return;
    //0.7.5: registry-driven tag (string/enum/int32-carrier/scalar rows).
    //0.13.15: the Object-slot channel's struct arm — a struct source
    //boxes as an independent copy (ObjectSlotBoxTagOfKind, distinct
    //from the shared BoxTypeTagOfKind the container channels keep).
    //0xFF would mean a non-boxable kind reached boxing — the executor
    //raises a named error on it rather than boxing garbage.
    uint8_t typeTag = sourceType ? ObjectSlotBoxTagOfKind(sourceType->Kind())
                                 : RTK_Int32;
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_Box);
    emitter.EmitByte(typeTag);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
}

//v0.13.15: the dynamic arm of every TCK_Box emission — the source type
//is the calling generic body's own placeholder, so the static tag is
//unknowable at compile time. OP_Box_ObjectTypeArg dispatches on the
//frame's ordinal-th type argument at run time: scalar/string bindings
//box, a struct binding boxes as an independent deep copy, reference
//bindings pass the handle through. The EmitBoundaryBox
//dynamic-or-static duality is the precedent (the container boundary's
//OP_Box_TypeArg); this is the Object entry's twin, kept a separate
//opcode because the container element form of a struct binding stays
//the raw record (uniform with the static container path) while the
//Object form is the box. Returns false (nothing emitted) when the
//source is not a placeholder.
bool VmBackend::EmitCastBoxDynamic(SnField* sourceType,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset) {
    if (!(sourceType && sourceType->Kind() == NK_ClassDecl
        && static_cast<SnClassDecl*>(sourceType)->IsTypeParamPlaceholder()))
        return false;
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_Box_ObjectTypeArg);
    emitter.EmitByte(TypeParamOrdinalEncodedOfType(*sourceType));
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
    return true;
}

//As arm: TCK_Box — primitive → Object boxing, symmetric to NK_CastExpr's
//TCK_Box path. The null literal is exempt — boxing it would allocate a
//boxed 0 and destroy the null identity downstream
//(`oa[0] = null as Object` then compares unequal to null).
//Access(SnAsExpr) propagates NF_NullLiteral onto the as-expr
//for exactly this test. Same exemption as FixupExprType's
//null-literal skip and the element-store boxing guards.
void VmBackend::EmitAsBoxOp(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                            uint16_t resultOffset) {
    if (asExpr.ContainFlags(NF_NullLiteral))
        return;
    //v0.13.15: a placeholder operand rides the descriptor-dispatched
    //Object entry (see EmitCastBoxOp).
    auto* sourceType = asExpr.Operand()->EvalDataType();
    if (EmitCastBoxDynamic(sourceType, emitter, resultOffset))
        return;
    //0.7.5: registry-driven tag (see EmitCastBoxOp — the Object-slot
    //channel's struct arm included).
    uint8_t typeTag = sourceType ? ObjectSlotBoxTagOfKind(sourceType->Kind())
                                 : RTK_Int32;
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_Box);
    emitter.EmitByte(typeTag);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
}

//As arm: TCK_Unbox — target type is primitive, derive RTK_* from target.
//0.13.15: a struct target rides the dedicated OP_UnboxStruct instead —
//the runtime verifies the boxed record's struct row (the tag byte alone
//cannot name it) and deep-copies the payload out (design D-H).
void VmBackend::EmitAsUnboxOp(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                              uint16_t resultOffset) {
    auto* targetType = asExpr.ResolvedTarget();
    if (targetType && targetType->Kind() == NK_StructDecl) {
        EmitPResultRefresh(emitter, resultOffset);
        emitter.Emit(OpCode::OP_UnboxStruct);
        emitter.EmitUint16(static_cast<uint16_t>(
            StructSlotFor(static_cast<SnStructDecl&>(*targetType))));
        emitter.Emit(OpCode::OP_Assign);
        emitter.EmitUint16(resultOffset);
        return;
    }
    //0.7.5: registry-driven tag (see EmitCastBoxOp).
    uint8_t typeTag = targetType ? BoxTypeTagOfKind(targetType->Kind())
                                 : RTK_Int32;
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_Unbox);
    emitter.EmitByte(typeTag);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
}

//v0.13.15 Task 11: the TypeDesc constant pool's registration helper —
//byte-identity (AppendTypeDescBytes) is row identity, the same dedup
//discipline the linker merge applies across units. Pools stay tiny
//(one row per distinct cast signature per unit), so the linear probe
//is enough.
uint16_t VmBackend::TypeDescConstantIndexFor(const TypeDesc& td) {
    std::vector<uint8_t> bytes;
    AppendTypeDescBytes(bytes, td);
    auto& pool = m_compiledModule.typeDescConstants;
    for (size_t i = 0; i < pool.size(); ++i) {
        std::vector<uint8_t> existing;
        AppendTypeDescBytes(existing, pool[i]);
        if (existing == bytes)
            return static_cast<uint16_t>(i);
    }
    pool.push_back(td);
    return static_cast<uint16_t>(pool.size() - 1);
}

//As arm: TCK_Downcast with an interface target, bare or instantiated —
//Object → the face. OP_CheckCastInterface walks the operand class
//chain's implements edges over the accumulator (null passes; a
//non-member raises the catchable InvalidCastException). The second
//word carries the target's instantiation row (v0.13.16 Task 7): the
//runtime's edge-args walk proves the bound arguments after the
//membership check, and a bare face emits the no-descriptor sentinel
//(DescriptorIndexFor's rule, the OP_CheckCast family shape).
bool VmBackend::EmitAsInterfaceDowncastOp(SnAsExpr& asExpr,
                                          BytecodeEmitter& emitter,
                                          uint16_t resultOffset) {
    auto* targetType = asExpr.ResolvedTarget();
    if (!(targetType && targetType->Kind() == NK_InterfaceDecl))
        return false;
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_CheckCastInterface);
    emitter.EmitUint16(static_cast<uint16_t>(
        InterfaceSlotFor(static_cast<SnInterfaceDecl&>(*targetType))));
    emitter.EmitUint16(DescriptorIndexFor(
        static_cast<SnInterfaceDecl&>(*targetType)));
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
    return true;
}

//As arm: TCK_Downcast with a func target — Object → func. The target
//signature serializes through the SAME builder the erased side used
//(BuildTypeDesc's func arm: params first, return last, ref flags
//position-flipped), registers in the TypeDesc constant pool, then
//OP_CheckCastFunc matches the operand record against the row (null
//passes; every mismatch raises the catchable InvalidCastException).
bool VmBackend::EmitAsFuncDowncastOp(SnAsExpr& asExpr,
                                     BytecodeEmitter& emitter,
                                     uint16_t resultOffset) {
    auto* targetType = asExpr.ResolvedTarget();
    if (!(targetType && targetType->Kind() == NK_ClassDecl
        && static_cast<SnClassDecl*>(targetType)->IsFuncType()))
        return false;
    const TypeDesc signature = BuildTypeDesc(targetType,
                                              LeafSlotResolvers());
    const uint16_t typeDescIdx = TypeDescConstantIndexFor(signature);
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_CheckCastFunc);
    emitter.EmitUint16(typeDescIdx);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
    return true;
}

} //namespace nlang
