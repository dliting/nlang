/*---
    EmitExprTypeParamArith.cpp — v0.13.19 D-3 (Task 6) 类参派发算术发射：
    OP_Add_T/OP_Sub_T/OP_Mul_T/OP_Div_T/OP_Mod_T/OP_Neg_T 六op的发射体
    （约束放行在 ExprResolverTypeGates.cpp 的类型门，执行臂在
    VmExecutorOpsDescriptor.cpp）。从 EmitExprBinary.cpp 分离
    （source-size 守卫驱动的粒度拆分）。
    v0.13.19 D-3 (Task 7): the relational case's dispatch split and the
    OP_Lt_T..OP_Ge_T emission body live here too (the EmitExprBinary.cpp
    file cap rules out any growth there).
---*/
#include "VmBackend.h"
#include "EmitPrimOps.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnExtraTypes.h>
#include <cassert>

namespace nlang {

//v0.13.19 D-3 (Task 6): the binary-tail emission of the kind-dispatched
//T arithmetic. The left operand already sits in resultOffset (the
//binary tail's convention), so dst and lhs alias on it and the handler
//folds the row impl in place; rightSlot holds the right operand. The
//ordinal comes from the LEFT operand's placeholder — the resolver
//admits only both-placeholder pairs of one parameter (the cross-
//parameter arm refuses different ones), so the left names the
//parameter the frame's descriptor cell answers for.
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
    SnField* pType = leftChild.EvalDataType();
    const uint8_t ordinal = TypeParamOrdinalEncodedOfType(*pType);
    NLANG_ASSERT(ordinal != SnTypeNameExpr::kNoTypeParamOrdinal);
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
//verdict, so the alias never observes a half-written result. The
//ordinal comes from the LEFT operand's placeholder (the resolver
//admits one-parameter pairs only).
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
    SnField* pType = leftChild.EvalDataType();
    const uint8_t ordinal = TypeParamOrdinalEncodedOfType(*pType);
    NLANG_ASSERT(ordinal != SnTypeNameExpr::kNoTypeParamOrdinal);
    emitter.Emit(opc);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(ordinal);
    emitter.EmitUint16(resultOffset);
    emitter.EmitUint16(rightSlot);
}

} //namespace nlang
