/*---
    EmitExprShortCircuit.cpp — short-circuit emission for logical
    and/or (a three-function family: the two arm bodies and the entry
    dispatch). v0.13.21 Task 6: source-size guard-driven granularity
    split — moved out of EmitExprBinary.cpp (the mixed-literal face
    pushed it over the file cap), zero behavior change.
---*/
#include "VmBackend.h"
#include "EmitPrimOps.h"
#include <nlang/compiler/SnExpressions.h>

namespace nlang {

//&& arm: emit left, jump-if-false to the end, then emit + normalize right.
//Invariant: JumpIfNot only jumps when the slot's int32 is
//exactly 0, so the jump target lands with resultOffset
//already normalized to 0 — no store needed on the false
//path, and no trailing Jump (false path and end coincide).
void VmBackend::EmitShortCircuitAnd(SnExpression& leftChild,
                                    SnExpression& rightChild,
                                    BytecodeEmitter& emitter,
                                    uint16_t resultOffset) {
    EmitExpression(leftChild, emitter, resultOffset);
    emitter.Emit(OpCode::OP_JumpIfNot);
    size_t jumpToEndAnd = emitter.CurrentOffset();
    emitter.EmitUint16(0);  //placeholder
    emitter.EmitUint16(resultOffset);
    EmitExpression(rightChild, emitter, resultOffset);
    emitter.Emit(OpCode::OP_LogicalNot);
    emitter.EmitUint16(resultOffset);
    emitter.Emit(OpCode::OP_LogicalNot);
    emitter.EmitUint16(resultOffset);
    emitter.PatchUint16(jumpToEndAnd,
        static_cast<uint16_t>(emitter.CurrentOffset()));
}

//|| arm: normalize the left operand, jump to the right operand on false,
//else jump to the end; the right side emits + normalizes.
void VmBackend::EmitShortCircuitOr(SnExpression& leftChild,
                                   SnExpression& rightChild,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset) {
    EmitExpression(leftChild, emitter, resultOffset);
    emitter.Emit(OpCode::OP_LogicalNot);
    emitter.EmitUint16(resultOffset);
    emitter.Emit(OpCode::OP_LogicalNot);
    emitter.EmitUint16(resultOffset);
    emitter.Emit(OpCode::OP_JumpIfNot);
    size_t jumpToRight = emitter.CurrentOffset();
    emitter.EmitUint16(0);  //placeholder
    emitter.EmitUint16(resultOffset);
    emitter.Emit(OpCode::OP_Jump);
    size_t jumpToEndOr = emitter.CurrentOffset();
    emitter.EmitUint16(0);  //placeholder
    size_t rightStart = emitter.CurrentOffset();
    EmitExpression(rightChild, emitter, resultOffset);
    emitter.Emit(OpCode::OP_LogicalNot);
    emitter.EmitUint16(resultOffset);
    emitter.Emit(OpCode::OP_LogicalNot);
    emitter.EmitUint16(resultOffset);
    emitter.PatchUint16(jumpToRight,
        static_cast<uint16_t>(rightStart));
    emitter.PatchUint16(jumpToEndOr,
        static_cast<uint16_t>(emitter.CurrentOffset()));
}

//Short-circuit lowering (2026-08-31): && and || must not evaluate
//the skipped operand. Lowered entirely from existing primitives —
//OP_JumpIfNot for the branch and double OP_LogicalNot as the raw
//int32 -> {0,1} normalization. The logical node claims NO
//eval-area slot: both operands emit into resultOffset
//sequentially (the right one only on the fall-through path).
//ExprPeakDepth's BinaryExpr case mirrors this shape — keep them
//symmetric.
void VmBackend::EmitShortCircuitOp(SnBinaryExpr& bin,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset) {
    auto op = bin.Op();
    auto& logicChildren = bin.Children();
    auto logicIt = logicChildren.begin();
    auto& leftChild = static_cast<SnExpression&>(*logicIt);
    ++logicIt;
    auto& rightChild = static_cast<SnExpression&>(*logicIt);

    if (op == SnBinaryExpr::OP_LogicalAnd) {
        EmitShortCircuitAnd(leftChild, rightChild, emitter, resultOffset);
        return;
    }

    //op == OP_LogicalOr: normalize the LEFT operand first — the
    //true path keeps resultOffset = 1, but a raw truthy left value
    //(e.g. 5) must not leak out as the result.
    EmitShortCircuitOr(leftChild, rightChild, emitter, resultOffset);
}

} //namespace nlang
