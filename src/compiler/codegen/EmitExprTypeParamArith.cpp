/*---
    EmitExprTypeParamArith.cpp — v0.13.19 D-3 (Task 6) 类参派发算术发射：
    OP_Add_T/OP_Sub_T/OP_Mul_T/OP_Div_T/OP_Mod_T/OP_Neg_T 六op的发射体
    （约束放行在 ExprResolverTypeGates.cpp 的类型门，执行臂在
    VmExecutorOpsDescriptor.cpp）。从 EmitExprBinary.cpp 分离
    （source-size 守卫驱动的粒度拆分）。
    v0.13.19 D-3 (Task 7): the relational case's dispatch split and the
    OP_Lt_T..OP_Ge_T emission body live here too (the EmitExprBinary.cpp
    file cap rules out any growth there).
    v0.13.21 Task 6: the mixed-literal pair (a numeric literal against
    the constrained placeholder, either order) emits
    OP_CheckLiteralDomain before the T-op, and the bitwise family
    (OP_BitAnd_T/OP_BitXor_T/OP_BitOr_T/OP_BitNot_T) joins the
    emitters here.
---*/
#include "VmBackend.h"
#include "EmitPrimOps.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnExtraTypes.h>
#include <nlang/core/BytecodeOps.h>
#include <cassert>

namespace nlang {

//True when an EvalDataType() result is the type-parameter placeholder
//declaration of a generic (the dispatch key of the T families).
static bool IsTypeParamType(SnField* pType)
{
    return pType && pType->Kind() == NK_ClassDecl
        && static_cast<SnClassDecl*>(pType)->IsTypeParamPlaceholder();
}

//v0.13.21 Task 6: the literal form byte for OP_CheckLiteralDomain —
//the literal token kinds one-to-one (the wire constants live in
//BytecodeOps.h). The mixed-pair gate admits exactly these kinds.
static uint8_t FormOfLiteralKind(NodeKind kind)
{
    switch (kind)
    {
    case NK_Int32:  return kLiteralFormInt32;
    case NK_Long:   return kLiteralFormLong;
    case NK_ULong:  return kLiteralFormUlong;
    case NK_Float:  return kLiteralFormFloat;
    default:        return kLiteralFormDouble;
    }
}

//v0.13.21 Task 6: the mixed-pair guard emission — the literal side is
//validated and normalized against the instantiation kind before the
//T-op reads the pair (an integer literal on a double instantiation
//would otherwise be re-read as double bit patterns). ordinal is the
//placeholder side's encoded routing (the member emitters compute it);
//nameIdx is the parameter spelling's MODULE-pool index (the member
//emitters add it — the emitter-local pool has no harvest into the
//compiled module); literalSlot is the slot the literal parks in
//(resultOffset for a left literal, rightSlot for a right one).
static void EmitLiteralDomainCheck(BytecodeEmitter& emitter,
                                   SnExpression& literalSide,
                                   uint8_t ordinal,
                                   uint16_t nameIdx,
                                   uint16_t literalSlot)
{
    const uint8_t form =
        FormOfLiteralKind(literalSide.EvalDataType()->Kind());
    emitter.Emit(OpCode::OP_CheckLiteralDomain);
    emitter.EmitUint16(literalSlot);
    emitter.EmitUint16(static_cast<uint16_t>(ordinal)
        | static_cast<uint16_t>(form) << 8);
    emitter.EmitUint16(nameIdx);
}

//v0.13.19 D-3 (Task 6): the binary-tail emission of the kind-dispatched
//T arithmetic. The left operand already sits in resultOffset (the
//binary tail's convention), so dst and lhs alias on it and the handler
//folds the row impl in place; rightSlot holds the right operand.
//v0.13.21 Task 6: the ordinal is side-aware (the placeholder side
//names the parameter — the equality family's swap precedent), and a
//mixed pair emits the literal-domain guard BEFORE the T-op (in slot
//order, so the guard's rewrite lands before the op reads the pair).
void VmBackend::EmitTypeParamArithmeticOp(SnBinaryExpr& bin,
                                          BytecodeEmitter& emitter,
                                          uint16_t resultOffset,
                                          uint16_t rightSlot) {
    OpCode opc = OpCode::OP_Mod_T;
    switch (bin.Op()) {
    case SnBinaryExpr::OP_Add: opc = OpCode::OP_Add_T; break;
    case SnBinaryExpr::OP_Sub: opc = OpCode::OP_Sub_T; break;
    case SnBinaryExpr::OP_Mul: opc = OpCode::OP_Mul_T; break;
    case SnBinaryExpr::OP_Div: opc = OpCode::OP_Div_T; break;
    default: break;
    }
    auto childIt = bin.Children().begin();
    auto& leftChild = static_cast<SnExpression&>(*childIt);
    ++childIt;
    auto& rightChild = static_cast<SnExpression&>(*childIt);
    SnField* pLeft = leftChild.EvalDataType();
    SnField* pRight = rightChild.EvalDataType();
    const bool literalLeft = !IsTypeParamType(pLeft);
    SnField& paramType = literalLeft ? *pRight : *pLeft;
    const uint8_t ordinal = TypeParamOrdinalEncodedOfType(paramType);
    NLANG_ASSERT(ordinal != SnTypeNameExpr::kNoTypeParamOrdinal);
    const uint16_t nameIdx = AddStringConstant(paramType.Name());
    if (literalLeft)
        EmitLiteralDomainCheck(emitter, leftChild, ordinal, nameIdx,
                               resultOffset);
    else if (!IsTypeParamType(pRight))
        EmitLiteralDomainCheck(emitter, rightChild, ordinal, nameIdx,
                               rightSlot);
    emitter.Emit(opc);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(ordinal);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(rightSlot);
}

//v0.13.19 D-3 (Task 6): the unary-minus arm — the operand sits in
//resultOffset (dst and lhs alias, the concrete OP_Neg convention);
//no rhs operand.
void VmBackend::EmitTypeParamNegateOp(SnBinaryExpr& bin,
                                      BytecodeEmitter& emitter,
                                      uint16_t resultOffset) {
    auto childIt = bin.Children().begin();
    auto& leftChild = static_cast<SnExpression&>(*childIt);
    SnField* pType = leftChild.EvalDataType();
    const uint8_t ordinal = TypeParamOrdinalEncodedOfType(*pType);
    NLANG_ASSERT(ordinal != SnTypeNameExpr::kNoTypeParamOrdinal);
    emitter.Emit(OpCode::OP_Neg_T);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(ordinal);
    emitter.EmitUint16(resultOffset);
}

//v0.13.19 D-3 (Task 7): the relational case's dispatch split — a
//placeholder operand lifts to the kind-dispatched T relational
//(OP_Lt_T..OP_Ge_T), concrete operands keep the existing emission
//(mirrors EmitArithmeticCase in EmitExprBinary.cpp; the case body
//lives in this TU because that file sits at the source-size cap).
void VmBackend::EmitRelationalCase(SnBinaryExpr& bin, NodeKind numKind,
                                   bool isString, bool isTypeParam,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset,
                                   uint16_t rightSlot) {
    if (isTypeParam)
        EmitTypeParamRelationalOp(bin, emitter, resultOffset, rightSlot);
    else
        EmitBinaryRelationalOp(bin, numKind, isString, emitter,
                               resultOffset, rightSlot);
}

//v0.13.19 D-3 (Task 7): the relational emission of the kind-dispatched
//T comparison. Like the arithmetic emission the left operand parks in
//resultOffset and the right in rightSlot, and dst == lhs — the
//precedented binary-tail shape (the codegen below spells resultOffset
//twice). The handler reads both operands in full before writing the
//verdict, so the alias never observes a half-written result.
//v0.13.21 Task 6: side-aware ordinal + the mixed-pair guard, exactly
//the arithmetic emitter's shape.
void VmBackend::EmitTypeParamRelationalOp(SnBinaryExpr& bin,
                                          BytecodeEmitter& emitter,
                                          uint16_t resultOffset,
                                          uint16_t rightSlot) {
    OpCode opc = OpCode::OP_Lt_T;
    switch (bin.Op()) {
    case SnBinaryExpr::OP_Less:        opc = OpCode::OP_Lt_T; break;
    case SnBinaryExpr::OP_LessEqual:   opc = OpCode::OP_Le_T; break;
    case SnBinaryExpr::OP_Greater:     opc = OpCode::OP_Gt_T; break;
    default:                           opc = OpCode::OP_Ge_T; break;
    }
    auto childIt = bin.Children().begin();
    auto& leftChild = static_cast<SnExpression&>(*childIt);
    ++childIt;
    auto& rightChild = static_cast<SnExpression&>(*childIt);
    SnField* pLeft = leftChild.EvalDataType();
    SnField* pRight = rightChild.EvalDataType();
    const bool literalLeft = !IsTypeParamType(pLeft);
    SnField& paramType = literalLeft ? *pRight : *pLeft;
    const uint8_t ordinal = TypeParamOrdinalEncodedOfType(paramType);
    NLANG_ASSERT(ordinal != SnTypeNameExpr::kNoTypeParamOrdinal);
    const uint16_t nameIdx = AddStringConstant(paramType.Name());
    if (literalLeft)
        EmitLiteralDomainCheck(emitter, leftChild, ordinal, nameIdx,
                               resultOffset);
    else if (!IsTypeParamType(pRight))
        EmitLiteralDomainCheck(emitter, rightChild, ordinal, nameIdx,
                               rightSlot);
    emitter.Emit(opc);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(ordinal);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(rightSlot);
}

//v0.13.21 Task 6: the T bitwise family's emission (OP_BitAnd_T/
//OP_BitXor_T/OP_BitOr_T). The family admits both-placeholder pairs
//only — no literal mixing, so no domain guard rides this emission;
//the ordinal keys on the left placeholder like the other families.
void VmBackend::EmitTypeParamBitwiseOp(SnBinaryExpr& bin,
                                       BytecodeEmitter& emitter,
                                       uint16_t resultOffset,
                                       uint16_t rightSlot) {
    OpCode opc = OpCode::OP_BitOr_T;
    switch (bin.Op()) {
    case SnBinaryExpr::OP_BitAnd: opc = OpCode::OP_BitAnd_T; break;
    case SnBinaryExpr::OP_BitXor: opc = OpCode::OP_BitXor_T; break;
    default: break;
    }
    auto childIt = bin.Children().begin();
    auto& leftChild = static_cast<SnExpression&>(*childIt);
    const uint8_t ordinal = TypeParamOrdinalEncodedOfType(
        *leftChild.EvalDataType());
    NLANG_ASSERT(ordinal != SnTypeNameExpr::kNoTypeParamOrdinal);
    emitter.Emit(opc);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(ordinal);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(rightSlot);
}

//v0.13.21 Task 6: the complement arm (OP_BitNot_T) — the operand sits
//in resultOffset (dst and lhs alias, the OP_Neg_T convention); no rhs
//operand.
void VmBackend::EmitTypeParamBitNotOp(SnBinaryExpr& bin,
                                      BytecodeEmitter& emitter,
                                      uint16_t resultOffset) {
    auto childIt = bin.Children().begin();
    auto& leftChild = static_cast<SnExpression&>(*childIt);
    const uint8_t ordinal = TypeParamOrdinalEncodedOfType(
        *leftChild.EvalDataType());
    NLANG_ASSERT(ordinal != SnTypeNameExpr::kNoTypeParamOrdinal);
    emitter.Emit(OpCode::OP_BitNot_T);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(ordinal);
    emitter.EmitUint16(resultOffset);
}

//v0.13.1 D6 equality arm: a type-parameter operand compares through the
//receiver's instantiation kind (OP_Eq_T/OP_Ne_T); the null-literal side
//passes the 0xFFFF no-slot marker so the scalar-never-null rule stays
//reachable (a plain 0 slot would read as a zero scalar and match the
//identity fast path).
void VmBackend::EmitTypeParamEqualityOp(SnBinaryExpr& bin,
                                        BytecodeEmitter& emitter,
                                        uint16_t resultOffset,
                                        uint16_t rightSlot) {
    auto childIt = bin.Children().begin();
    auto& leftChild = static_cast<SnExpression&>(*childIt);
    //The ordinal comes from the type-parameter operand, which may sit
    //on either side (`b == null` / `null == b` — the null-first spelling
    //was rekeyed onto this arm in v0.13.9 phase 3).
    SnField* pType = leftChild.EvalDataType();
    ++childIt;
    auto& rightChild = static_cast<SnExpression&>(*childIt);
    SnField* pOther = rightChild.EvalDataType();
    if (!IsTypeParamType(pType))
        std::swap(pType, pOther);
    const uint8_t ordinal = TypeParamOrdinalEncodedOfType(*pType);
    NLANG_ASSERT(ordinal != SnTypeNameExpr::kNoTypeParamOrdinal);
    constexpr uint16_t kNoSlot = 0xFFFF;
    const uint16_t lhsSlot = bin.Left()->ContainFlags(NF_NullLiteral)
        ? kNoSlot : resultOffset;
    const uint16_t rhsSlot = bin.Right()
        && bin.Right()->ContainFlags(NF_NullLiteral)
        ? kNoSlot : rightSlot;
    emitter.Emit(bin.Op() == SnBinaryExpr::OP_Equal
        ? OpCode::OP_Eq_T : OpCode::OP_Ne_T);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(ordinal);
    emitter.EmitUint16(lhsSlot);
    emitter.EmitUint16(rhsSlot);
}

} //namespace nlang
