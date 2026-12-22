/*---
    VmExecutorFrames.cpp — frame construction/pop of the frame machine
    (the ResolveFrame*Desc family, the PushFrameCore family,
    RecordUnwindAndPopFrame, FrameResultCell, SpliceResumedFrames).
    The exception-handler walk moved to VmExecutorOpsUnwind.cpp
    (the v0.13.23 search refactor).
    2026-10-18 并发 K1 从 VmExecutorOps.cpp 抽取（文件行数守卫），
    零行为变化。
---*/
#include "VmExecutor.h"
#include "FramePosition.h"
#include <nlang/runtime/StackDump.h>   //NLANG_ASSERT
#include <cstring>
#include <cstdio>
#include <exception>
#include <stdexcept>

namespace nlang {

namespace {

//Stage the parameter block into a freshly pushed frame. A malformed
//module (parameter block wider than the callee's frame) must fail
//loudly, not silently skip the copy — the delegate paths reject the
//same shape. The size check also guards the bound arm's shifted copy.
void StageFrameParams(CallFrame& fr, const CompiledFunction& callee,
    const uint8_t* callerLocals, uint16_t callParamBase,
    int32_t boundThisIdx)
{
    uint16_t paramBytes = callee.paramCount * kFrameSlotBytes;
    if (paramBytes > callee.localsSize)
        throw std::runtime_error(
            "NLang VM: callee locals smaller than the parameter "
            "block in PushFrameCore: " + callee.name);
    if (boundThisIdx > 0) {
        std::memcpy(fr.localsBuf.data(), &boundThisIdx, sizeof(boundThisIdx));
        uint16_t argBytes = paramBytes - kFrameSlotBytes;
        if (argBytes > 0)
            std::memcpy(fr.localsBuf.data() + kFrameSlotBytes,
                        callerLocals + callParamBase, argBytes);
    } else if (paramBytes > 0) {
        std::memcpy(fr.localsBuf.data(), callerLocals + callParamBase,
                    paramBytes);
    }
}

} // namespace

//0.13.1a: resolve the generic frame's descriptor cell BEFORE the push —
//the compose path reads the executing frame's context cell (the caller
//must still be the executing frame here) and a malformed composition throws
//without leaving a partial frame on the stack. The interned pool is
//host memory and never collected, so the resolved pointer is stable
//across the safepoint below and every later collection. Three-source
//rule: receiver head wins, kInstDescForwardCaller inherits the caller's
//owner-context cell, a table index composes against the caller's frame.
//Non-generic records skip the whole rule — one flag test, zero fill.
const GenericInstDescriptor* VmExecutor::ResolveFrameInstDesc(
    const CompiledFunction& callee, uint16_t descIdx,
    int32_t receiverHeapIdx, const GenericInstDescriptor* callerInstDesc)
{
    if (!callee.isGeneric)
        return nullptr;
    if (receiverHeapIdx > 0)
        return InstDescriptorOf(receiverHeapIdx);
    if (descIdx == kInstDescForwardCaller)
        return callerInstDesc;
    if (descIdx != kInstDescNone)
        return CastTargetDescriptor(descIdx);
    return nullptr;
}

//v0.13.20 Task 5: resolve the frame's second descriptor cell — the
//method-own table's row, mirroring the slot-one rule minus the receiver
//source (a method's own parameters never ride a receiver head). Gated
//on methodOwnGeneric, never isGeneric: a non-generic class's generic
//method is not an owner-context record, yet its own row must still
//land here. Records without a method-own table skip the rule — one
//flag test, zero fill. No compiler path writes kInstDescForwardCaller
//into an own-desc operand today (a body-open recursive call re-mints
//the row instead — the composition composes against the caller's
//frame at push, net-inheriting the caller's own row); the arm stays
//for hand-built streams.
const GenericInstDescriptor* VmExecutor::ResolveFrameOwnDesc(
    const CompiledFunction& callee, uint16_t ownDescIdx,
    const GenericInstDescriptor* callerOwnDesc)
{
    if (!callee.methodOwnGeneric)
        return nullptr;
    if (ownDescIdx == kInstDescForwardCaller)
        return callerOwnDesc;
    if (ownDescIdx != kInstDescNone)
        return CastTargetDescriptor(ownDescIdx);
    return nullptr;
}

//Shared push core. boundThisIdx > 0 selects bound-method staging (the
//captured receiver rides at slot 0, caller args shift one right);
//otherwise params copy verbatim from the caller's callParamBase cells.
//descIdx/receiverHeapIdx fill the generic record's owner-context frame
//descriptor cell (0.13.1a): receiver head wins, kInstDescForwardCaller
//inherits the caller's owner-context cell, a table index composes
//against the caller's frame (composition record rows read the caller
//context). ownDescIdx fills the method-own cell the same way minus the
//receiver source (v0.13.20 Task 5 — the two cells are independent: one
//frame can carry both rows).
uint8_t* VmExecutor::PushFrameCore(const CompiledFunction& callee,
    uint16_t callParamBase, int32_t boundThisIdx, uint16_t descIdx,
    uint16_t ownDescIdx, int32_t receiverHeapIdx)
{
    if (EvalStack().size() >= RECURSE_LIMIT)
        throw std::runtime_error("NLang VM: recursion limit exceeded");
    //Capture the caller's state BEFORE emplace_back: the CallFrame
    //reference does not survive vector growth, but its locals buffer
    //pointer does (per-frame vectors move-steal their buffer — that is
    //the move-stability invariant the whole frame machine rests on).
    const uint8_t* callerLocals = EvalStack().back().localsBuf.data();
    uint8_t* extResult = EvalStack().back().externalResult;
    int32_t resFrameIdx = EvalStack().back().resultFrameIdx;
    uint16_t resDstOff = EvalStack().back().resultDstOff;
    const GenericInstDescriptor* callerInstDesc
        = EvalStack().back().instDesc;
    const GenericInstDescriptor* frameInstDesc = ResolveFrameInstDesc(
        callee, descIdx, receiverHeapIdx, callerInstDesc);
    const GenericInstDescriptor* frameOwnDesc = ResolveFrameOwnDesc(
        callee, ownDescIdx, EvalStack().back().ownDesc);

    EvalStack().emplace_back();
    CallFrame& fr = EvalStack().back();
    fr.localsBuf.assign(callee.localsSize, 0);
    StageFrameParams(fr, callee, callerLocals, callParamBase, boundThisIdx);
    //Result-cell inheritance: the callee's return lands in the same cell
    //the caller's frame writes to (accumulator threading — a call's
    //result IS the current expression's result).
    fr.externalResult = extResult;
    fr.resultFrameIdx = resFrameIdx;
    fr.resultDstOff = resDstOff;
    fr.func = &callee;
    fr.instDesc = frameInstDesc;
    fr.ownDesc = frameOwnDesc;
    //Safepoint at function entry (same position as the recursive engine:
    //the new frame is on EvalStack() with staged/zeroed locals).
    CheckGCSafepoint();
    return fr.localsBuf.data();
}

uint8_t* VmExecutor::PushCalleeFrame(const CompiledFunction& callee,
    uint16_t callParamBase, uint16_t descIdx, uint16_t ownDescIdx,
    int32_t receiverHeapIdx)
{
    return PushFrameCore(callee, callParamBase, 0, descIdx, ownDescIdx,
                         receiverHeapIdx);
}

uint8_t* VmExecutor::PushBoundCalleeFrame(const CompiledFunction& callee,
    int32_t thisIdx, uint16_t callParamBase)
{
    //Bound shapes always carry a receiver — its head descriptor fills the
    //owner cell (descIdx stays none; the receiver source wins anyway).
    //The own cell stays none: an own-parameter method cannot bind to a
    //function value (the resolver's M2 rejection), so a bound frame with
    //a method-own table is a corrupt image.
    return PushFrameCore(callee, callParamBase, thisIdx,
                         kInstDescNone, kInstDescNone, thisIdx);
}

uint8_t* VmExecutor::PushRootFrame(const CompiledFunction& func,
    uint8_t* externalResult, bool deferSafepoint)
{
    //Window roots count against RECURSE_LIMIT too — the recursive engine's
    //depth counter covered every ExecuteFunction invocation, including
    //toString and host-bridge windows (a pathological native → CallByName
    //re-entry chain was bounded at 1000; keep that bound).
    if (EvalStack().size() >= RECURSE_LIMIT)
        throw std::runtime_error("NLang VM: recursion limit exceeded");
    EvalStack().emplace_back();
    CallFrame& fr = EvalStack().back();
    fr.localsBuf.assign(func.localsSize, 0);
    fr.externalResult = externalResult;
    fr.func = &func;
    if (!deferSafepoint)
        CheckGCSafepoint();
    return fr.localsBuf.data();
}

void VmExecutor::RecordUnwindAndPopFrame()
{
    CallFrame& frame = EvalStack().back();
    //v0.13.23 Task 5: the NLang unwind path asserts every entry
    //dispatched before popping (RunUnwindSearchStep) — pending defers
    //of a left region would surface there. The non-NLang catch(...)
    //path (RunFramesInner) intentionally drops pending defers: those
    //failures are VM-internal errors (unknown opcode, malformed
    //module), where running user deferred code would compound the
    //original fault. v0.13.22: the line recorded is the frame's
    //position where the unwinding reached it — the raising statement,
    //or the throw point inside a finally's rethrow (FramePosition.h).
    UnwindFrames().push_back({
        frame.func ? frame.func->name : std::string("<unknown>"),
        frame.func ? frame.func->sourceFile : std::string(),
        PositionOfFrame(frame).line});
    EvalStack().pop_back();
}

uint8_t* VmExecutor::FrameResultCell(const CallFrame& frame)
{
    if (frame.externalResult)
        return frame.externalResult;
    return EvalStack()[static_cast<size_t>(frame.resultFrameIdx)]
        .localsBuf.data() + frame.resultDstOff;
}

//RunContextWindow's resume head: move a parked context's frames back
//onto the carrier's evaluation stack and arm the rethrow. K7: the
//resume decision, the steal-back, the handshake-flag clear, and the
//rethrow arming write scheduler state the collector's scheduler-root
//scan reads — one lock scope covers the transition; RunFrames itself
//executes GIL-free and stays outside it.
bool VmExecutor::SpliceResumedFrames(ExecutionContext* info,
                                     size_t baseDepth) {
    GilEnsureGuard gil(*this);
    if (info->frames.empty())
        return false;
    if (baseDepth == 0) {
        //Carrier dispatch: the context owns the whole stack.
        EvalStack() = std::move(info->frames);
    } else {
        //Nested-pump serve (P2-4): splice ABOVE the outer frames
        //pinned below baseDepth — the served context runs on top of
        //them and the stack shrinks back to baseDepth.
        EvalStack().insert(EvalStack().end(),
            std::make_move_iterator(info->frames.begin()),
            std::make_move_iterator(info->frames.end()));
    }
    info->frames.clear();
    info->framesParked = false;
    ArmResumeRethrow(info);
    return true;
}

} // namespace nlang
