/*---
    EmitExprBinary.cpp — 二元运算表达式发射（含字符串拼接与比较的分派）。
    从 VmBackend.cpp 抽取（2026-09-25 可维护性重构，零行为变化）。
---*/
#include "VmBackend.h"
#include "EmitPrimOps.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnStatements.h>
#include <nlang/compiler/SnExtraTypes.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/runtime/NodeConsts.h>
#include <cassert>
#include <map>
#include <unordered_set>

namespace nlang {

//True when an EvalDataType() result is the type-parameter placeholder
//declaration of a generic (the dispatch key for the Eq_T/Ne_T family).
static bool IsTypeParamType(SnField* pType)
{
    return pType && pType->Kind() == NK_ClassDecl
        && static_cast<SnClassDecl*>(pType)->IsTypeParamPlaceholder();
}

//Unary arm: evaluate operand to resultOffset, then negate or bit-complement
//in-place (kind immediate keys on the operand's EvalDataType); LogicalNot
//normalizes to {0,1}. v0.13.19 D-3 (Task 6): a placeholder operand routes
//to OP_Neg_T — the kind rides the frame's descriptor cell, so no kind
//immediate exists to key on.
void VmBackend::EmitUnaryOp(SnBinaryExpr& bin, BytecodeEmitter& emitter,
                            uint16_t resultOffset) {
    auto op = bin.Op();
    EmitExpression(*bin.Left(), emitter, resultOffset);
    if (op == SnBinaryExpr::OP_Neg) {
        auto* evalType = bin.Left()->EvalDataType();
        if (IsTypeParamType(evalType)) {
            EmitTypeParamNegateOp(bin, emitter, resultOffset);
            return;
        }
        EmitNeg(emitter, BinNumericKindOf(
            evalType ? evalType->Kind() : NK_Int32), resultOffset);
    } else if (op == SnBinaryExpr::OP_BitNot) {
        //Resolver promotes the operand to its integer carrier before
        //emission, so the kind immediate keys on it like OP_Neg does.
        auto* evalType = bin.Left()->EvalDataType();
        EmitBitNot(emitter, BinNumericKindOf(
            evalType ? evalType->Kind() : NK_Int32), resultOffset);
    } else {
        emitter.Emit(OpCode::OP_LogicalNot);
        emitter.EmitUint16(resultOffset);
    }
}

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

//Binary tail: evaluate left to resultOffset, right to a different slot,
//then apply op. rightSlot must differ from resultOffset to avoid the
//right operand overwriting the left before the binary op executes.
//
//Phase 8e-8: iterate sn.Children() instead of Left()/Right() because
//resolver may wrap each operand in SnCastExpr for symmetric promotion,
//after which m_pLeft/m_pRight are stale (still point to the original
//expression inside the cast). Children()[0]/[1] always reflect the
//post-wrap tree. Dispatch on Children()[0]'s EvalDataType — for
//arithmetic with promotion this is the cast target (= T_result); for
//comparison (no wrap) this is the operand type, which selects the
//i32/f32/str variant (e.g. OP_Eq_str for string==string even though
//bin.EvalDataType() is Int32 for all comparisons).
//Phase 10 audit round-4: park the right operand in a per-level
//EvalAreaClaim instead of the PickTempSlot chain — the 4-slot chain
//wraps tempSlot4 → tempSlot at nesting depth 5, silently clobbering
//the outer parked left operand (`1+(2+(3+(4+(5+6))))` evaluated to
//25). Claim slots stack per nesting level, so right-nesting depth
//is unbounded, and claims never collide with resultOffset.
void VmBackend::EmitBinaryOp(SnBinaryExpr& bin, BytecodeEmitter& emitter,
                             uint16_t resultOffset) {
    auto& binChildren = bin.Children();
    auto binIt = binChildren.begin();
    auto& leftChild = static_cast<SnExpression&>(*binIt);
    ++binIt;
    auto& rightChild = static_cast<SnExpression&>(*binIt);
    //K2 slice 5: this claim stays Dual on purpose. Nested emissions use
    //this slot as their resultOffset, so it transitively parks every
    //intermediate of the subtree — e.g. the string LEFT operand of
    //`x + ((s1 + tag(s2)) == s3)` parks here across tag's entry
    //safepoint. A type-driven class keyed on the outer operand is
    //unsound; only a subtree-widest analysis could refine this site.
    EvalAreaClaim rightClaim(*this, 1);
    uint16_t rightSlot = rightClaim.base();
    EmitExpression(leftChild, emitter, resultOffset);
    EmitExpression(rightChild, emitter, rightSlot);

    auto* evalType = leftChild.EvalDataType();
    //v0.13.9 phase 3: the equality family rekeys on the TYPE-PARAMETER
    //operand when the other side is the null literal, so `null == b`
    //rides the same Eq_T/Ne_T dispatch as `b == null` (left-keying
    //alone sent it to cmp<int>, where an assigned zero scalar read
    //equal to the null literal).
    if ((bin.Op() == SnBinaryExpr::OP_Equal
            || bin.Op() == SnBinaryExpr::OP_NotEqual)
        && leftChild.ContainFlags(NF_NullLiteral)
        && IsTypeParamType(rightChild.EvalDataType()))
        evalType = rightChild.EvalDataType();
    //0.7.5: the numeric family keys on the LEFT operand's kind
    //(enum≡int32 normalized; string/func keep their dedicated opcodes).
    NodeKind numKind = BinNumericKindOf(
        evalType ? evalType->Kind() : NK_Int32);
    bool isString = numKind == NK_String;
    //Phase 13: func operands compare by handle content, not heap
    //index (no interning) — keyed LEFT like the other flags.
    bool isFunc = evalType && evalType->Kind() == NK_ClassDecl
        && static_cast<SnClassDecl*>(evalType)->IsFuncType();
    //v0.13.0 D2: struct operands compare by field value (OP_Eq_struct).
    //Same LEFT-keyed rule; the resolver gate admits same-type struct
    //pairs for ==/!= only.
    bool isStruct = evalType && evalType->Kind() == NK_StructDecl;
    //v0.13.1 D6: a type-parameter operand dispatches on the receiver's
    //instantiation kind at runtime (OP_Eq_T/OP_Ne_T). The resolver gate
    //admits only ==/!= and string concat for these operands.
    bool isTypeParam = IsTypeParamType(evalType);

    EmitBinaryOpCode(bin, numKind, isString, isFunc, isStruct, isTypeParam,
                     emitter, resultOffset, rightSlot);
}

//Opcode dispatch on the resolved left-operand kind; the family emitters
//below hold the arm bodies. Unsupported operators are an internal error.
//v0.13.19 D-3 (Task 6): the arithmetic case's dispatch split — a
//placeholder operand lifts to the kind-dispatched T arithmetic
//(OP_Add_T..OP_Mod_T; the body in EmitExprTypeParamArith.cpp). The
//resolver admits this shape only as a both-placeholder pair of one
//number-constrained parameter — the string-side + never reaches here
//as a placeholder: the resolver's concat admission wraps the T side
//in a cast-to-string node, so evalType is concrete by emission and
//this branch never hijacks the concat arm.
void VmBackend::EmitArithmeticCase(SnBinaryExpr& bin, NodeKind numKind,
                                    bool isString, bool isTypeParam,
                                    BytecodeEmitter& emitter,
                                    uint16_t resultOffset,
                                    uint16_t rightSlot) {
    if (isTypeParam)
        EmitTypeParamArithmeticOp(bin, emitter, resultOffset, rightSlot);
    else
        EmitBinaryArithmeticOp(bin, numKind, isString, emitter,
                               resultOffset, rightSlot);
}

void VmBackend::EmitBinaryOpCode(SnBinaryExpr& bin, NodeKind numKind,
                                 bool isString, bool isFunc, bool isStruct,
                                 bool isTypeParam, BytecodeEmitter& emitter,
                                 uint16_t resultOffset, uint16_t rightSlot) {
    auto op = bin.Op();
    switch (op) {
    case SnBinaryExpr::OP_Add:
    case SnBinaryExpr::OP_Sub:
    case SnBinaryExpr::OP_Mul:
    case SnBinaryExpr::OP_Div:
    case SnBinaryExpr::OP_Mod:
        EmitArithmeticCase(bin, numKind, isString, isTypeParam, emitter,
                           resultOffset, rightSlot);
        break;
    case SnBinaryExpr::OP_Less:
    case SnBinaryExpr::OP_LessEqual:
    case SnBinaryExpr::OP_Greater:
    case SnBinaryExpr::OP_GreaterEqual:
        EmitRelationalCase(bin, numKind, isString, isTypeParam, emitter,
                           resultOffset, rightSlot);
        break;
    case SnBinaryExpr::OP_Equal:
    case SnBinaryExpr::OP_NotEqual:
        EmitBinaryEqualityOp(bin, numKind, isString, isFunc, isStruct,
                             isTypeParam, emitter, resultOffset, rightSlot);
        break;
    //0.9.9 shifts / 0.13.7 bitwise family: resolver guarantees integer
    //carrier rows and casts both operands to it, so the kind-immediate
    //family applies as-is.
    case SnBinaryExpr::OP_Shl:
        EmitBinOp(emitter, OpCode::OP_Shl, numKind,
                  resultOffset, rightSlot);
        break;
    case SnBinaryExpr::OP_Shr:
        EmitBinOp(emitter, OpCode::OP_Shr, numKind,
                  resultOffset, rightSlot);
        break;
    case SnBinaryExpr::OP_BitAnd:
    case SnBinaryExpr::OP_BitOr:
    case SnBinaryExpr::OP_BitXor:
        EmitBitwiseOp(bin, numKind, emitter,
                      resultOffset, rightSlot);
        break;
    default:
        throw std::runtime_error(
            "NLang backend: unsupported binary operator");
    }
}

//Bitwise arm bodies: the resolver has already cast both operands to a
//shared integer carrier row; the opcode follows the node's operator.
void VmBackend::EmitBitwiseOp(SnBinaryExpr& bin, NodeKind numKind,
                              BytecodeEmitter& emitter,
                              uint16_t resultOffset, uint16_t rightSlot) {
    auto opc = bin.Op() == SnBinaryExpr::OP_BitAnd ? OpCode::OP_BitAnd
           : bin.Op() == SnBinaryExpr::OP_BitOr ? OpCode::OP_BitOr
                                                : OpCode::OP_BitXor;
    EmitBinOp(emitter, opc, numKind, resultOffset, rightSlot);
}

//Arithmetic arm bodies: Add string-folds to OP_Concat_str, the rest go
//through the kind-immediate EmitBinOp (registry-driven dispatch). %
//rides the same table family as every other op — integer rows use %,
//float/double rows are fmod (never resolver-rejected; see the Task 7
//2026-09-30 plan note: ≤0.7.4 silently mis-dispatched float %).
void VmBackend::EmitBinaryArithmeticOp(SnBinaryExpr& bin, NodeKind numKind,
                                       bool isString, BytecodeEmitter& emitter,
                                       uint16_t resultOffset,
                                       uint16_t rightSlot) {
    auto op = bin.Op();
    switch (op) {
    case SnBinaryExpr::OP_Add:
        if (isString)
        {
            emitter.Emit(OpCode::OP_Concat_str);
            emitter.EmitUint16(resultOffset);
            emitter.EmitUint16(rightSlot);
        }
        else
            EmitBinOp(emitter, OpCode::OP_Add, numKind,
                      resultOffset, rightSlot);
        break;
    case SnBinaryExpr::OP_Sub:
        EmitBinOp(emitter, OpCode::OP_Sub, numKind,
                  resultOffset, rightSlot);
        break;
    case SnBinaryExpr::OP_Mul:
        EmitBinOp(emitter, OpCode::OP_Mul, numKind,
                  resultOffset, rightSlot);
        break;
    case SnBinaryExpr::OP_Div:
        EmitBinOp(emitter, OpCode::OP_Div, numKind,
                  resultOffset, rightSlot);
        break;
    case SnBinaryExpr::OP_Mod:
        EmitBinOp(emitter, OpCode::OP_Mod, numKind,
                  resultOffset, rightSlot);
        break;
    default:
        break;
    }
}

//Relational arm bodies: string compares bytewise (Phase 11 Q4), the
//rest go through the kind-immediate OP_Cmp (bool 0/1 → lhs slot,
//same convention as the legacy family).
void VmBackend::EmitBinaryRelationalOp(SnBinaryExpr& bin, NodeKind numKind,
                                       bool isString, BytecodeEmitter& emitter,
                                       uint16_t resultOffset,
                                       uint16_t rightSlot) {
    auto op = bin.Op();
    if (isString)
    {
        //Phase 11 Q4: string relational compare is bytewise (UTF-8
        //byte order == code point order). isString keys on the LEFT
        //operand; the resolver guard rejects mixed non-null operands.
        OpCode strOp = OpCode::OP_Less_str;
        switch (op)
        {
        case SnBinaryExpr::OP_Less:        strOp = OpCode::OP_Less_str; break;
        case SnBinaryExpr::OP_LessEqual:   strOp = OpCode::OP_LessEqual_str; break;
        case SnBinaryExpr::OP_Greater:     strOp = OpCode::OP_Greater_str; break;
        default:                           strOp = OpCode::OP_GreaterEqual_str; break;
        }
        emitter.Emit(strOp);
        emitter.EmitUint16(resultOffset);
        emitter.EmitUint16(rightSlot);
        return;
    }
    uint8_t cmpOp = kCmpLess;
    switch (op)
    {
    case SnBinaryExpr::OP_Less:        cmpOp = kCmpLess; break;
    case SnBinaryExpr::OP_LessEqual:   cmpOp = kCmpLessEqual; break;
    case SnBinaryExpr::OP_Greater:     cmpOp = kCmpGreater; break;
    default:                           cmpOp = kCmpGreaterEqual; break;
    }
    EmitCmp(emitter, numKind, cmpOp, resultOffset, rightSlot);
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

//Equality arm bodies: struct values compare by field value (OP_*_struct,
//v0.13.0 D2), func handles by handle content (OP_*_func), strings by
//bytes, primitives by OP_Cmp Eq/Ne. v0.13.1 D6: a type-parameter operand
//compares through the receiver's instantiation kind (OP_Eq_T/OP_Ne_T).
void VmBackend::EmitBinaryEqualityOp(SnBinaryExpr& bin, NodeKind numKind,
                                     bool isString, bool isFunc, bool isStruct,
                                     bool isTypeParam,
                                     BytecodeEmitter& emitter,
                                     uint16_t resultOffset,
                                     uint16_t rightSlot) {
    auto op = bin.Op();
    if (isTypeParam)
    {
        EmitTypeParamEqualityOp(bin, emitter, resultOffset, rightSlot);
        return;
    }
    if (isStruct)
    {
        emitter.Emit(op == SnBinaryExpr::OP_Equal
            ? OpCode::OP_Eq_struct : OpCode::OP_Ne_struct);
        emitter.EmitUint16(resultOffset);
        emitter.EmitUint16(rightSlot);
        return;
    }
    if (isFunc)
    {
        emitter.Emit(op == SnBinaryExpr::OP_Equal
            ? OpCode::OP_Eq_func : OpCode::OP_Ne_func);
        emitter.EmitUint16(resultOffset);
        emitter.EmitUint16(rightSlot);
        return;
    }
    if (isString)
    {
        emitter.Emit(op == SnBinaryExpr::OP_Equal
            ? OpCode::OP_Eq_str : OpCode::OP_Ne_str);
        emitter.EmitUint16(resultOffset);
        emitter.EmitUint16(rightSlot);
        return;
    }
    EmitCmp(emitter, numKind,
            op == SnBinaryExpr::OP_Equal ? kCmpEqual : kCmpNotEqual,
            resultOffset, rightSlot);
}

void VmBackend::Access(SnBinaryExpr& expr) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
    uint16_t resultOffset = m_resultOffset;
    //v0.13.7: a tensor-flagged binary lowers through its bound callee
    //and emission plan via the standard invoke path — the bytecode is
    //identical to a hand-written tensor.* call. Routed before the
    //operator dispatch so OP_Neg takes the same arm. The TU-end sweep
    //guarantees the binding; this arm is the sole emission site.
    if (expr.ContainFlags(NF_TensorOp)) {
        auto* pCallee = expr.TensorCallee();
        auto* pPlan = expr.TensorCallPlan();
        if (!pCallee || !pPlan)
            throw std::runtime_error(
                "NLang backend: tensor array arithmetic reached codegen "
                "unbound");
        EmitCallArgs(*pPlan, pCallee, emitter, /*slotBase=*/0,
                     /*pArgPlans=*/nullptr, /*thisSlot=*/UINT16_MAX);
        EmitInvokeDispatch(*pPlan, pCallee, emitter, resultOffset);
        return;
    }
        auto& bin = static_cast<SnBinaryExpr&>(expr);
        auto op = bin.Op();

        if (op == SnBinaryExpr::OP_Neg || op == SnBinaryExpr::OP_LogicalNot
            || op == SnBinaryExpr::OP_BitNot) {
            EmitUnaryOp(bin, emitter, resultOffset);
            return;
        }

        if (op == SnBinaryExpr::OP_LogicalAnd || op == SnBinaryExpr::OP_LogicalOr)
        {
            EmitShortCircuitOp(bin, emitter, resultOffset);
            return;
        }

        EmitBinaryOp(bin, emitter, resultOffset);
        return;
}

//Round-12: this used to silently emit ConstZero, converting any
//unhandled expression kind into wrong-but-compiling code. Codegen only
//runs when the front-end saw no errors, so reaching here is an internal
//invariant break — surface it instead of emitting garbage.

} //namespace nlang
