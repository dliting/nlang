/*---
    EmitStmtDefer.cpp — v0.13.23 defer语句发射与延迟块包裹：
    注册（暂存＋调用尾复制＋DeferPush）、ContainsDefer游走器、
    EmitDeferBlock包裹器（裸单语句体）。
---*/
#include "VmBackend.h"
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/SnStatements.h>
#include <nlang/runtime/NodeConsts.h>
#include <algorithm>

namespace nlang {

//Defer registration. The call stages exactly as an invoke statement
//stages it (result in an evalArea claim — discarded, but intermediates
//must never park in temps), then the emission converts the staged call
//into a deferred one without re-describing it:
//
//   [staging bytes][Jump -> pushPc][ParaEnd filler: the dead original
//   tail][call-tail byte copy (tailPc)][DeferDone][DeferPush]
//
//The original tail region is neutralized by rewriting its head as a
//jump to the registration instruction (skipping the dead bytes), and a
//pristine copy of the region is appended for execution time. The drain
//(OP_DeferBlockExit) restages the snapshot window and jumps to tailPc,
//so the copy's own call opcode performs the deferred call with every
//existing call-shape semantic (parking natives, intrinsics, generic
//receivers, delegates) — the VM never re-classifies the call shape.
void VmBackend::Access(SnDeferStmt& stmt) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
    auto& ctx = *m_currFunc;
    //Isolate this expression's evalArea peak: reset the running max to
    //the cursor first, then read it back after emission — the snapshot
    //window below must cover every claim the defer expression used
    //(arguments, receiver/callable, result), and the function-wide
    //running max resumes from the larger of saved/restored afterwards.
    const uint16_t savedPeak = ctx.observedPeakCursor;
    ctx.observedPeakCursor = ctx.evalAreaCursor;
    EvalAreaClaim resultClaim(*this, 1);
    DeferTailTapGuard tapGuard(emitter);
    EmitExpression(*stmt.Call(), emitter, resultClaim.base());
    //The grammar already gates defer operands to calls (IsDeferrableCall
    //in nlang.y); an unrecorded tail here means a call shape whose
    //codegen has no Call*..ParaEnd tail to duplicate — reject with a
    //named diagnostic instead of emitting a defer that can never run.
    if (!tapGuard.Tap().recorded) {
        m_pEnv->Log(CLL_Error, stmt.Location(),
            "defer target not supported: the call shape has no compiled "
            "call tail (only direct call expressions can be deferred)");
        return;
    }
    ArmDeferRegistration(emitter, ctx, tapGuard.Tap(), savedPeak);
}

//Post-emission half of defer registration (layout: see the Access comment
//above): read back the isolated expression peak, append the pristine tail
//copy with OP_DeferDone and the OP_DeferPush descriptor, then neutralize
//the original tail bytes.
void VmBackend::ArmDeferRegistration(BytecodeEmitter& emitter,
    FuncContext& ctx, const DeferTailTap& tap, uint16_t savedPeak) {
    const uint16_t exprPeak = ctx.observedPeakCursor;
    ctx.observedPeakCursor = std::max(savedPeak, exprPeak);

    //Duplicate the pristine tail first (AppendBytes copies the snapshot,
    //so the rewrite below cannot corrupt it), then the copy's end
    //marker, then the registration instruction the jump targets.
    const uint16_t tailPc =
        static_cast<uint16_t>(emitter.CurrentOffset());
    emitter.AppendBytes(emitter.CopyByteRange(tap.tailStart, tap.tailEnd));
    emitter.Emit(OpCode::OP_DeferDone);
    const uint16_t pushPc =
        static_cast<uint16_t>(emitter.CurrentOffset());
    emitter.Emit(OpCode::OP_DeferPush);
    emitter.EmitUint16(tailPc);
    //slotBase is a slot index (the VM snapshot loop works in slots);
    //the window spans [callParamBase, evalAreaBase + exprPeak) — the
    //whole staging band. User locals sit above the evalArea and temps
    //below callParamBase, so the execution-time restage touches only
    //dead scratch of the registration frame.
    emitter.EmitUint16(static_cast<uint16_t>(
        ctx.callParamBase / kFrameSlotBytes));
    emitter.EmitUint16(static_cast<uint16_t>(
        (ctx.evalAreaBase + exprPeak - ctx.callParamBase)
        / kFrameSlotBytes));

    //Neutralize the original tail: OP_Jump is one opcode byte + u16
    //target, so the rewrite consumes the region's first 3 bytes; the
    //rest fills with OP_ParaEnd — the existing 1-byte no-op (there is
    //no OP_Nop) — so the disassembled stream stays well-formed.
    emitter.PatchByte(tap.tailStart, static_cast<uint8_t>(OpCode::OP_Jump));
    emitter.PatchUint16(tap.tailStart + 1, pushPc);
    for (size_t off = tap.tailStart + 3; off < tap.tailEnd; ++off)
        emitter.PatchByte(off, static_cast<uint8_t>(OpCode::OP_ParaEnd));
}

//Does this subtree contain a defer statement? The walk stops at lambda
//boundaries: a lambda body is its own function with its own frame and
//deferred chain (emitted separately), so its defers never count toward
//the enclosing block — the block would otherwise carry Enter/Exit marks
//for a chain that can never hold entries.
bool VmBackend::ContainsDefer(SyntaxNode& node) {
    if (node.Kind() == NK_DeferStmt)
        return true;
    if (node.Kind() == NK_LambdaExpr)
        return false;
    for (auto& child : node.Children()) {
        //Children() yields Node&; everything below the tree root is a
        //SyntaxNode in practice (the containment invariant).
        if (ContainsDefer(static_cast<SyntaxNode&>(child)))
            return true;
    }
    return false;
}

//Emit one statement body as a defer-bearing block when it contains a
//defer. Paragraph bodies self-wrap inside Access(SnParagraph) — this
//helper adds the block only for the bare single-statement shapes
//(`if (c) defer f();`), wrapping OUTSIDE the statement's own dispatch.
void VmBackend::EmitDeferBlock(SyntaxNode& stmt,
                               BytecodeEmitter& emitter) {
    if (stmt.Kind() == NK_Paragraph || !ContainsDefer(stmt)) {
        EmitStatement(static_cast<SnStatement&>(stmt), emitter);
        return;
    }
    const uint32_t blockStart =
        static_cast<uint32_t>(emitter.CurrentOffset());
    emitter.Emit(OpCode::OP_DeferBlockEnter);
    ++m_deferBlockDepth;
    EmitStatement(static_cast<SnStatement&>(stmt), emitter);
    --m_deferBlockDepth;
    //One block boundary: the normal-exit drain count is 1.
    emitter.Emit(OpCode::OP_DeferBlockExit);
    emitter.EmitUint16(1);
    //v0.13.23 Task 5: the block's pc region for the unwinding search
    //(see Access(SnParagraph) — same region contract, spanning Enter
    //through the Exit operand so the inline tail copy is inside).
    m_currFunc->func->deferredBlocks.push_back(
        {blockStart, static_cast<uint32_t>(emitter.CurrentOffset())});
}

} // namespace nlang
