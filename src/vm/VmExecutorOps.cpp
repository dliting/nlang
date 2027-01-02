/*---
    VmExecutorOps.cpp — 操作码主分派（帧机：RunFrames 异常收尾 + DispatchFrames 纯分派 switch）
    从 VmExecutor.cpp 抽取（2026-09-26 可维护性重构）；2026-10-18 并发 K1
    改造为显式帧栈机（零行为变化：NLang 调用不再消耗 C++ 栈，语义/报错/回溯
    逐项保持）。帧构造/弹出/处理器走查在同日抽取至 VmExecutorFrames.cpp。
---*/
#include "VmExecutor.h"
#include <cstring>
#include <cstdio>
#include <exception>

namespace nlang {

//Frame machine core (contracts in VmExecutor.h): RunFrames = exception
//machinery; DispatchFrames = the per-segment path selector, and
//DispatchSegment<kDebug> = the instruction loop it selects between.

//K1 Slice 6: a joiner resumed over a FAILED target throws the target's
//original exception object HERE, inside RunFrames' handler-search try, so
//the handler walk covers the restored frames. Consumed once per resume.
void VmExecutor::ConsumeResumeThrow() {
    if (ResumeThrowExcIdxRef() == 0)
        return;
    const int32_t excIdx = ResumeThrowExcIdxRef();
    ResumeThrowExcIdxRef() = 0;
    ThrowJoinTargetFailure(excIdx);
}

void VmExecutor::RunFrames(size_t baseDepth)
{
    //K7: no window guard — every entry shape (carrier dispatch, host
    //bridge, nested toString/callback window) runs inside an enclosing
    //ExecutingScope/BridgeExecutingScope owning this thread's rendezvous
    //membership; nested windows stay suppressed by the poll-root gate.
    //Wrapper retained: the body below has zero headroom under the size guard.
    try {
        RunFramesInner(baseDepth);
    } catch (const NLangThrow&) {
        throw;
    } catch (const ParkSignal&) {
        throw;
    } catch (const ShutdownSignal&) {
        throw;
    } catch (...) {
        throw;
    }
}

void VmExecutor::RunFramesInner(size_t baseDepth)
{
    //v0.17.2: the entry safe point runs once per call, before the
    //handler-search loop; a committed ChannelClosedException reaches
    //its catch body before cancellation (later safe points are
    //back-edges).
    bool firstEntry = true;
    for (;;) {
        const bool atEntry = firstEntry;
        firstEntry = false;
        std::exception_ptr inflight;
        int32_t inflightExc = 0;
        CallFrame* searchOwner = nullptr;
        try {
            //Delivered inside the handler-search try so `catch (Cancelled)`
            //at the resume frame sees it; only the first iteration.
            if (atEntry)
                DeliverCancelledIfPending();
            ConsumeResumeThrow();
            DispatchFrames(baseDepth);
            return;
        } catch (NLangThrow& ex) {
            //Keep the original exception object alive across the handler
            //search (rethrown by pointer — heapIdx is the frame-walk payload).
            inflightExc = ex.heapIdx;
            inflight = std::current_exception();
            //v0.13.23 Task 5: route the throw through the search-state
            //junction — a throw from an armed deferred tail links its
            //predecessor as cause and continues the owner's search, a
            //fresh throw (or completion rethrow) starts/continues one.
            searchOwner = RouteThrowJunction(inflightExc);
        } catch (ParkSignal&) {
            //Suspension/preemption is not an error (K1 decision 2):
            //frames stay untouched — no unwind records, no handler
            //search — and the carrier loop routes by the signal's
            //reason. Must precede the catch-all below (it would corrupt
            //UnwindFrames() — the O2 audit's mandatory ordering).
            throw;
        } catch (ShutdownSignal&) {
            //K2 slice 4: parked frames, not an unwind — pass it on.
            throw;
        } catch (...) {
            //Non-NLang error (unknown opcode, malformed module, ...):
            //record one unwind entry per frame (innermost first) so the
            //uncaught-path backtrace covers them, then propagate unchanged.
            while (EvalStack().size() > baseDepth)
                RecordUnwindAndPopFrame();
            throw;
        }
        //NLang throw in flight: search handlers frame by frame without
        //dispatching instructions (v0.13.23 Task 5: the walk also arms
        //the crossed blocks' deferred chains — the search pauses while
        //the dispatch loop runs an armed tail). Innermost frame first —
        //the same order the recursive unwind visited frames in.
        while (EvalStack().size() > baseDepth) {
            const UnwindStep step =
                RunUnwindSearchStep(inflightExc, searchOwner);
            if (step != UnwindStep::kFramePopped) {
                inflight = nullptr;
                break;
            }
        }
        if (inflight)
            std::rethrow_exception(inflight);
        //else: a handler was entered or a deferred tail was armed —
        //resume dispatch on the top frame.
    }
}

//v0.13.22 Task 7 (design §双路径): the instruction loop is compiled
//twice — the debug path carries the statement-arrival check, the
//production path never sees it. A segment is one pass over the top
//frame; the selector samples the hook state at every segment edge
//and at every re-entry (a suspension unwinds out through here).
//Nothing flips the hooks mid-segment: the debug callbacks that
//toggle them run inside the debug path.
void VmExecutor::DispatchFrames(size_t baseDepth)
{
    for (;;) {
        //Window drained: every frame above baseDepth has returned.
        if (EvalStack().size() <= baseDepth) {
            return;
        }
        if (DebugHooksActive())
            DispatchSegment<true>(baseDepth);
        else
            DispatchSegment<false>(baseDepth);
    }
}

//One dispatch segment: capture the top frame, run instructions until
//the frame switches (a call pushed, the frame returned) or the
//bytecode ends, and hand control back to the selector. The
//definition lives in this TU; the explicit instantiations at the
//file end emit both paths.
template <bool kDebug>
void VmExecutor::DispatchSegment(size_t baseDepth)
{
    //Copy out everything the inner loop reads and let the CallFrame
    //reference die at the end of the block — NO reference may survive
    //across instructions. A false-returning op can still move
    //EvalStack(): a nested evaluation window (user toString via
    //collection formatting, native host callbacks) pushes frames and
    //vector growth frees the old element array; only the per-frame localsBuf
    //pointers are move-stable. locals/pResult survive by that
    //invariant; a CallFrame& would not (v0.10.0 final review: the
    //statement checkpoint read opPc through the stale one).
    uint8_t* locals;
    uint8_t* pResult;
    const CompiledFunction* func;
    uint16_t resumePc;
    [[maybe_unused]] bool resumeArrival;
    {
        CallFrame& entryFrame = EvalStack().back();
        locals = entryFrame.localsBuf.data();
        pResult = FrameResultCell(entryFrame);
        func = entryFrame.func;
        resumePc = entryFrame.pc;
        //v0.13.22 Task 6 (design §到达规则): a suspension that
        //parks mid-instruction pins pc at its own in-flight offset
        //(the blocking-native arm re-executes the call — net R7),
        //so the re-entry lands back on an instruction whose
        //statement the checkpoint already reported: exempt that
        //one arrival, exactly once, below. A fresh frame carries
        //the kNoOpPc sentinel instead — its first instruction is a
        //real arrival even at offset 0.
        resumeArrival = entryFrame.opPc == resumePc;
    }
    BytecodeReader reader(func->bytecode.data(),
                          func->bytecode.size());
    reader.Seek(resumePc);

    //frameDone = the top frame changed (call pushed / frame returned):
    //every pointer captured above is suspect — re-fetch next iteration.
    //Only the call-family handlers (true-returning) switch frames.
    bool frameDone = false;
    while (!reader.Eof() && !frameDone) {
        //Offset of the in-flight instruction: the tryBlocks range
        //test in the unwinding search (FindCatchCandidate) reads it
        //when an op throws, and the arrival check below consumes
        //it. Stored through a
        //FRESH back() each iteration (the comment above: even
        //false-returning ops may have reallocated) and kept in a
        //local so consumers never touch a stale frame reference.
        const uint16_t opPc =
            static_cast<uint16_t>(reader.CurrentOffset());
        EvalStack().back().opPc = opPc;
        //v0.13.22 Task 6: the arrival check — the line table says
        //where statements start, and arriving at one is the
        //debugger's statement checkpoint (the debug opcode this
        //replaces is gone). Task 7 gates it on the template
        //parameter: the selector already tested the hooks at the
        //segment edge, so the production path compiles this out
        //entirely and no per-instruction hook test is left.
        //resumeArrival is consumed inside the gate, so a
        //mid-statement re-entry skips only the offset it
        //re-lands on.
        if constexpr (kDebug) {
            if (!resumeArrival) {
                const std::vector<uint64_t>& stmtBits =
                    StatementStartBitsOf(*func);
                if ((stmtBits[opPc >> 6] >> (opPc & 63))
                    & static_cast<uint64_t>(1))
                    FireOnStatementArrival(opPc);
            }
            resumeArrival = false;
        }
        OpCode op = reader.ReadOp();

        switch (op) {
    case OpCode::OP_Return:
    case OpCode::OP_Stop:
        EvalStack().pop_back();
        frameDone = true;
        break;

    case OpCode::OP_AssertFail:
        OpAssertFail(reader);
        break;

    case OpCode::OP_ConstInt32:
        OpConstInt32(reader, pResult);
        break;

    case OpCode::OP_ConstFloat:
        OpConstFloat(reader, pResult);
        break;

    case OpCode::OP_ConstZero: {
        //Zero the full uniform frame cell so 8-byte kinds read 0.
        std::memset(pResult, 0, kFrameSlotBytes);
        break;
    }

    case OpCode::OP_ConstString:
        OpConstString(reader, pResult);
        break;

    case OpCode::OP_VarLocal:
        OpVarLocal(reader, locals, pResult);
        break;

    case OpCode::OP_Assign:
        OpAssign(reader, locals, pResult);
        break;

    case OpCode::OP_PrimCast:
        OpPrimCast(reader, pResult);
        break;

    case OpCode::OP_Prim_to_str:
        OpPrimToStr(reader, pResult);
        break;
    case OpCode::OP_Enum_to_str:
        OpEnum_to_str(reader, pResult);
        break;

    case OpCode::OP_Array_to_str:
        OpArray_to_str(pResult);
        break;

    //0.7.5 generalized numeric family: kind-immediate ops dispatched
    //through the registry tables (VmExecutorOpsPrim.cpp).
    case OpCode::OP_Add:
        OpAdd(reader, locals);
        break;

    case OpCode::OP_Sub:
        OpSub(reader, locals);
        break;

    case OpCode::OP_Mul:
        OpMul(reader, locals);
        break;

    case OpCode::OP_Div:
        OpDiv(reader, locals);
        break;

    case OpCode::OP_Mod:
        OpMod(reader, locals);
        break;

    case OpCode::OP_Shl:
        OpShl(reader, locals);
        break;

    case OpCode::OP_Shr:
        OpShr(reader, locals);
        break;

    case OpCode::OP_BitAnd: case OpCode::OP_BitOr:
    case OpCode::OP_BitXor: case OpCode::OP_BitNot:
        OpBitOp(reader, locals, op);
        break;

    case OpCode::OP_Neg:
        OpNeg(reader, locals);
        break;

    case OpCode::OP_Cmp:
        OpCmp(reader, locals);
        break;

    case OpCode::OP_ConstInt64:
        OpConstInt64(reader, pResult);
        break;

    case OpCode::OP_ConstDouble:
        OpConstDouble(reader, pResult);
        break;

    case OpCode::OP_LogicalNot:
        OpLogicalNot(reader, locals);
        break;

    case OpCode::OP_Jump:
        OpJump(reader);
        break;

    case OpCode::OP_JumpIfNot:
        OpJumpIfNot(reader, locals);
        break;

    case OpCode::OP_CallStatic:
        if (OpCallStatic(reader, locals, pResult))
            frameDone = true;
        break;

    // === Phase 13: first-class function values ===
    case OpCode::OP_MakeFunc:
        OpMakeFunc(reader, pResult);
        break;

    case OpCode::OP_CallDelegate:
        if (OpCallDelegate(reader, locals, pResult))
            frameDone = true;
        break;

    case OpCode::OP_MakeBoundFunc:
        OpMakeBoundFunc(reader, pResult);
        break;

    case OpCode::OP_MakeVFunc:
        OpMakeVFunc(reader, pResult);
        break;

    case OpCode::OP_Eq_func:
    case OpCode::OP_Ne_func:
        OpFuncEquality(reader, locals, op);
        break;

    case OpCode::OP_Eq_struct:
    case OpCode::OP_Ne_struct:
        OpStructEquality(reader, locals, op);
        break;

    case OpCode::OP_Func_to_str:
        OpFunc_to_str(pResult);
        break;

    case OpCode::OP_ParaEnd:
        break;

    case OpCode::OP_Switch:
        OpSwitch(reader);
        break;

    case OpCode::OP_Case:
        OpCase(reader);
        break;

    case OpCode::OP_AllocStruct:
        OpAllocStruct(reader, locals);
        break;

    case OpCode::OP_LoadField:
        OpLoadField(reader, locals);
        break;

    case OpCode::OP_StoreField:
        OpStoreField(reader, locals);
        break;

    case OpCode::OP_LoadStatic:
    case OpCode::OP_StoreStatic:
    case OpCode::OP_ClassInitGate:
    case OpCode::OP_ClassInitDone:
    case OpCode::OP_ClassInitFail:
    case OpCode::OP_SlotInitGate:
    case OpCode::OP_SlotInitDone:
    case OpCode::OP_SlotInitFail:
        //v0.12.6: the static-access family dispatches from its own
        //TU (VmExecutorOpsStaticInit.cpp).
        ExecuteStaticAccessOps(op, reader, locals);
        break;

    case OpCode::OP_New:
        OpNew(reader, locals);
        break;

    //v0.13.1: typeName arms (VmExecutorOpsDescriptor.cpp).
    case OpCode::OP_TypeNameArg:
        OpTypeNameArg(reader, locals);
        break;
    case OpCode::OP_TypeNameCompose:
        OpTypeNameCompose(reader, locals);
        break;

    //v0.13.1 D6: kind-dispatched T operations (same TU).
    case OpCode::OP_Eq_T:
    case OpCode::OP_Ne_T:
        OpTypeParamEquality(reader, locals, op);
        break;
    case OpCode::OP_TypeArg_to_str:
        OpTypeArgToStr(reader, locals, pResult);
        break;
    case OpCode::OP_As_TypeParam:
        OpAsTypeParam(reader, locals, pResult);
        break;

    //v0.13.19 D-3 (Task 6): the kind-dispatched arithmetic arms on a
    //number-constrained T (same TU).
    case OpCode::OP_Add_T:
    case OpCode::OP_Sub_T:
    case OpCode::OP_Mul_T:
    case OpCode::OP_Div_T:
    case OpCode::OP_Mod_T:
        OpTypeParamArithmetic(reader, locals, op);
        break;
    case OpCode::OP_Neg_T:
        OpTypeParamNegate(reader, locals);
        break;

    //v0.13.19 D-3 (Task 7): the kind-dispatched relational arms on
    //an ordered-family-constrained T (same TU).
    case OpCode::OP_Lt_T:
    case OpCode::OP_Le_T:
    case OpCode::OP_Gt_T:
    case OpCode::OP_Ge_T:
        OpTypeParamRelational(reader, locals, op);
        break;

    case OpCode::OP_CallMethodDirect:
        if (OpCallMethodDirect(reader, locals, pResult))
            frameDone = true;
        break;

    //v0.13.20 Task 10: the open arm of default(T)
    //(VmExecutorOpsCompose.cpp, beside the typeName arms).
    case OpCode::OP_Default_T:
        OpDefaultTypeParam(reader, locals);
        break;

    //v0.13.21 Task 6: the literal-domain guard and the T bitwise family
    //(the check arm in VmExecutorOpsLiteralDomain.cpp, the bitwise arms
    //in VmExecutorOpsDescriptor.cpp — the file-split discipline the
    //relational family above follows).
    case OpCode::OP_CheckLiteralDomain:
        OpCheckLiteralDomain(reader, locals);
        break;
    case OpCode::OP_BitAnd_T:
    case OpCode::OP_BitXor_T:
    case OpCode::OP_BitOr_T:
        OpTypeParamBitwise(reader, locals, op);
        break;
    case OpCode::OP_BitNot_T:
        OpTypeParamBitNot(reader, locals);
        break;

    case OpCode::OP_CallMethodSig:
        if (OpCallMethodSig(reader, locals, pResult))
            frameDone = true;
        break;

    case OpCode::OP_CallMethod:
        if (OpCallMethod(reader, locals, pResult))
            frameDone = true;
        break;

    case OpCode::OP_CallIntrinsic:
        OpCallIntrinsic(reader, locals, pResult);
        break;

    //Hard crash on null — consistent with Java NPE / C# NullReferenceException.
    //Safe-null (skip + default) was considered and rejected:
    //fail-fast surfaces bugs sooner.
    case OpCode::OP_NullCheck:
        OpNullCheck(reader, locals);
        break;

    case OpCode::OP_CopyStruct:
        OpCopyStruct(reader, locals);
        break;

    case OpCode::OP_CopyStructInPlace:
        OpCopyStructInPlace(reader, locals);
        break;

    //v0.13.9 phase ③: the byref slot representation — the RefOf*
    //family builds (base handle, cell offset) pairs, RefHandle
    //extracts the base handle, LoadRef/StoreRef dereference. All
    //lock-free, zero allocation (VmExecutorOpsRef.cpp).
    case OpCode::OP_RefOfLocal:
        OpRefOfLocal(reader, locals);
        break;
    case OpCode::OP_RefOfPromoted:
        OpRefOfPromoted(reader, locals);
        break;
    case OpCode::OP_RefOfField:
        OpRefOfField(reader, locals);
        break;
    case OpCode::OP_RefOfField_T:
        OpRefOfFieldTypeArg(reader, locals);
        break;
    case OpCode::OP_RefOfElement:
        OpRefOfElement(reader, locals);
        break;
    case OpCode::OP_RefOfElementN:
        OpRefOfElementN(reader, locals);
        break;
    case OpCode::OP_RefHandle:
        OpRefHandle(reader, locals);
        break;
    case OpCode::OP_LoadRef:
        OpLoadRef(reader, locals);
        break;
    case OpCode::OP_LoadRef_T:
        OpLoadRefTypeArg(reader, locals);
        break;
    case OpCode::OP_StoreRef:
        OpStoreRef(reader, locals);
        break;
    case OpCode::OP_StoreRef_T:
        OpStoreRefTypeArg(reader, locals);
        break;

    case OpCode::OP_AllocArrayN:
        OpAllocArrayN(reader, locals);
        break;

    case OpCode::OP_MakeArrayView:
        OpMakeArrayView(reader, locals);
        break;

    case OpCode::OP_AssembleArrayN:
        OpAssembleArrayN(reader, locals);
        break;

    case OpCode::OP_LoadElementN:
        OpLoadElementN(reader, locals);
        break;

    case OpCode::OP_StoreElementN:
        OpStoreElementN(reader, locals);
        break;

    case OpCode::OP_ArrayLength:
        OpArrayLength(reader, locals);
        break;
    case OpCode::OP_LoadElementFlat:
        OpLoadElementFlat(reader, locals);
        break;
    case OpCode::OP_ArrayShape:
        OpArrayShape(reader, locals);
        break;
    case OpCode::OP_CheckArrayRank:
        OpCheckArrayRank(reader, locals);
        break;
    case OpCode::OP_CheckArrayType:
        OpCheckArrayType(reader, locals);
        break;
    case OpCode::OP_LoadElementDyn:
        OpLoadElementDyn(reader, locals);
        break;
    case OpCode::OP_StoreElementDyn:
        OpStoreElementDyn(reader, locals);
        break;
    case OpCode::OP_AllocArrayDyn:
        OpAllocArrayDyn(reader, locals);
        break;

    //Phase 8e-1: primitive → Object boxing.
    //Layout: heap slot with m_slotKinds[idx] == RTK_Boxed, slot[0]=typeTag,
    //slot[1]=value bits. Type tag tells OP_Unbox how to unwrap and tells
    //GC what to trace: scalar/string payloads carry no child handles
    //(string: the store handle — MarkBoxedPayload marks it), while the
    //v0.13.15 struct payload ([RTK_Struct, structIdx, copyHandle]) traces
    //its record handle.
    case OpCode::OP_Box:
        OpBox(reader, pResult);
        break;

    //Phase 8e-1.5: Object → primitive unbox.
    //Reads the boxed-type-tag operand (RTK_Int32/RTK_Float/RTK_String).
    //Heap layout: slot[0] = boxed-type-tag, slot[1] = value bits.
    //Throws if the heap slot isn't boxed or the type tag mismatches.
    case OpCode::OP_Unbox:
        OpUnbox(reader, pResult);
        break;

    //0.13.1a Task 5: descriptor-dispatched container-boundary
    //normalization — the accumulator's value crosses the erased-
    //container boundary under the frame context's type-argument
    //kind (scalar kinds box/unbox, reference kinds pass through).
    case OpCode::OP_Box_TypeArg:
        OpBoxTypeArg(reader, pResult);
        break;
    case OpCode::OP_Unbox_TypeArg:
        OpUnboxTypeArg(reader, pResult);
        break;

    //v0.13.15: the struct unbox — identity check against the
    //operand's struct row, then a deep copy-out into the
    //accumulator; every mismatch raises the catchable
    //InvalidCastException (design D-H — no null form).
    case OpCode::OP_UnboxStruct:
        OpUnboxStruct(reader, pResult);
        break;

    //v0.13.15 D-K: the generic-body Object entry — the frame
    //context's type-argument kind decides (scalar/string box,
    //struct boxes as an independent copy, reference kinds pass
    //through).
    case OpCode::OP_Box_ObjectTypeArg:
        OpBoxObjectTypeArg(reader, pResult);
        break;

    //Phase 8e-1.5: class downcast check.
    //Reads the target classIdx operand. Verifies the heap object's
    //runtime class is operand-classIdx or a subclass thereof. Throws
    //on mismatch. Pushes the same heap idx back to pResult on success.
    case OpCode::OP_CheckCast:
        OpCheckCast(reader, locals, pResult);
        break;

    //v0.13.15 Task 11: the Object-slot outbound cast pair —
    //accumulator channel (the operand value sits in pResult, no dst
    //operand). Interface membership over the class chain's implements
    //edges, then the bound-argument proof for an instantiated target
    //(v0.13.16 Task 7); func signature match against the TypeDesc
    //constant pool.
    case OpCode::OP_CheckCastInterface:
        OpCheckCastInterface(reader, pResult);
        break;

    case OpCode::OP_CheckCastFunc:
        OpCheckCastFunc(reader, pResult);
        break;

    case OpCode::OP_IsType:
        OpIsType(reader, pResult);
        break;

    case OpCode::OP_Throw:
        OpThrow(reader, locals);

    case OpCode::OP_Rethrow:
        OpRethrow();

    case OpCode::OP_PopHandler:
        OpPopHandler();
        break;

    //v0.13.23 defer family (implementations in VmExecutorOpsDefer.cpp):
    //registration, block marks, the LIFO drain by tail replay, and the
    //tail-copy end. The drain handler never switches frames itself —
    //the tail copy's own call opcode does, through its standard arm
    //above, so none of these cases touch frameDone.
    case OpCode::OP_DeferPush:
        OpDeferPush(reader, locals);
        break;
    case OpCode::OP_DeferBlockEnter:
        OpDeferBlockEnter();
        break;
    case OpCode::OP_DeferBlockExit:
        OpDeferBlockExit(reader, locals);
        break;
    case OpCode::OP_DeferDone:
        OpDeferDone(reader);
        break;

    //v0.13.23 Task 6 (catch filters): the search armed this frame's
    //filter trampoline; the verdict completes the clause (handler
    //Seek) or rethrows the in-flight object (veto continuation).
    //The handler never switches frames.
    case OpCode::OP_FilterResult:
        OpFilterResult(reader);
        break;

    //String opcode family (implementations in VmExecutorOpsStrings.cpp
    //under the file-budget split): one-line forwarding cases keep the
    //single-switch dispatch — a sub-dispatch helper guarding the switch
    //made every opcode pay an extra cross-TU call (~2.4x on tight loops).
    case OpCode::OP_Concat_str:
        OpConcat_str(reader, locals);
        break;
    case OpCode::OP_Eq_str:
        OpEq_str(reader, locals);
        break;
    case OpCode::OP_Ne_str:
        OpNe_str(reader, locals);
        break;
    case OpCode::OP_Less_str:
        OpLess_str(reader, locals);
        break;
    case OpCode::OP_LessEqual_str:
        OpLessEqual_str(reader, locals);
        break;
    case OpCode::OP_Greater_str:
        OpGreater_str(reader, locals);
        break;
    case OpCode::OP_GreaterEqual_str:
        OpGreaterEqual_str(reader, locals);
        break;
    case OpCode::OP_StrLen:
        OpStrLen(reader, locals);
        break;
    case OpCode::OP_StrByteAt:
        OpStrByteAt(reader, locals);
        break;
    case OpCode::OP_StrForeachStep:
        OpStrForeachStep(reader, locals);
        break;

    default:
        throw std::runtime_error(
            std::string("NLang VM: unknown opcode ") +
            std::to_string(static_cast<int>(op)));
    }
    }
    //Fell off the end of bytecode (no explicit OP_Return). Normal
    //frame exit — same handling as OP_Return.
    if (!frameDone)
        EvalStack().pop_back();
}

//v0.13.22 Task 7: both paths of the dispatch template are emitted
//here — the template is never used outside this TU.
template void VmExecutor::DispatchSegment<true>(size_t baseDepth);
template void VmExecutor::DispatchSegment<false>(size_t baseDepth);

} // namespace nlang
