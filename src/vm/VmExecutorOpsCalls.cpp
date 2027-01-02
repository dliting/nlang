/*---
    VmExecutorOpsCalls.cpp — 函数调用/委托/函数句柄操作码与委托调用引擎
    从 VmExecutor.cpp 抽取（2026-09-26 可维护性重构，零行为变化）。
---*/
#include "VmExecutor.h"
#include <cstring>
#include <cstdio>
#include <exception>

namespace nlang {

bool VmExecutor::OpCallStatic(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult) {
    uint16_t funcIndex = reader.ReadUint16();
    uint16_t callParamBase = reader.ReadUint16();
    uint16_t descIdx = reader.ReadUint16();
    uint16_t ownDescIdx = reader.ReadUint16();
    if (funcIndex >= m_currModule->functions.size())
        throw std::runtime_error("NLang VM: invalid function index");
    const CompiledFunction& callee = m_currModule->functions[funcIndex];
    //Phase 9f: native declaration — dispatch to the host-registered
    //table instead of interpreting bytecode. The native reads args
    //directly from the caller's callParamBase cells (same ABI as
    //intrinsics) and writes its return into pResult.
    if (callee.isNative) {
        //v0.13.0 net R7: a blocking native may park mid-call (the
        //parkForIo path unwinds with ParkSignal). The re-entry contract
        //re-executes THIS call on resume, so pc must point AT this
        //instruction — the dispatch loop stores the in-flight offset in
        //frame.opPc every iteration (VmExecutorOps.cpp). Leaving pc
        //stale (the pre-park behavior) resumed at the last
        //call/intrinsic boundary and re-ran already-executed statements.
        EvalStack().back().pc = EvalStack().back().opPc;
        CallNative(callee, callParamBase, locals, pResult);
        return false;
    }
    //K1: thread.* intrinsic stubs — same ABI as natives (args at
    //callParamBase, return via pResult), dispatched to the intrinsic
    //table. pc must advance BEFORE ExecuteIntrinsic: a parking intrinsic
    //(yield) suspends mid-frame and resume re-enters at frame.pc, so
    //re-executing this call would loop forever.
    if (callee.intrinsicId != INTR_None) {
        EvalStack().back().pc = static_cast<uint16_t>(reader.CurrentOffset());
        ExecuteIntrinsic(callee.intrinsicId, callParamBase, locals, pResult);
        return false;
    }
    //Resume point = the instruction AFTER this call's immediates.
    EvalStack().back().pc = static_cast<uint16_t>(reader.CurrentOffset());
    //Receiver-less direct call — the owner-context cell fills from
    //descIdx (0.13.1a), the method-own cell from ownDescIdx (Task 5:
    //a free function's own parameters re-route to the second cell, so
    //the same row the old descIdx channel carried now lands there and
    //owner-less targets keep descIdx none); no receiver source exists.
    PushCalleeFrame(callee, callParamBase, descIdx, ownDescIdx, 0);
    return true;
}

void VmExecutor::OpMakeFunc(BytecodeReader& reader, uint8_t* pResult) {
    //Static-bound handle to a free function: {funcIdx, this=0,
    //form=0, descIdx}. Allocation always happens (no interning) so two
    //references to one function are distinct-but-equal records.
    //v2.23: a generic target carries its instantiation descriptor row
    //in the operand — the guard rejects only the descriptor-less form
    //(hand-built or linked images); a paired row resolves T at call
    //time through the callee frame cell.
    //K8: lock-free — AllocFuncRecord pops the calling carrier's
    //shard; the function table is link-time read-only.
    uint16_t funcIdx = reader.ReadUint16();
    uint16_t descIdx = reader.ReadUint16();
    if (funcIdx >= m_currModule->functions.size())
        throw std::runtime_error("NLang VM: invalid function index in MakeFunc");
    if (m_currModule->functions[funcIdx].isGeneric
        && descIdx == kInstDescNone)
        throw std::runtime_error(
            "NLang VM: a generic function value requires an "
            "instantiation descriptor row: "
            + m_currModule->functions[funcIdx].name);
    int32_t heapIdx = AllocFuncRecord(
        static_cast<int32_t>(funcIdx), 0, kFuncFormStatic,
        static_cast<int32_t>(descIdx));
    std::memcpy(pResult, &heapIdx, sizeof(heapIdx));
}

bool VmExecutor::OpCallDelegate(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult) {
    //K8: lock-free — the handle check is a benign heap read, and the
    //record reference survives callee-side allocation (ChunkedArray
    //addresses are stable across growth). Delegates never dispatch to
    //intrinsics (both ABI arms reject them), so the call body needs no
    //store serialization beyond what its own arms hold.
    uint16_t calleeLocal = reader.ReadUint16();
    uint16_t callParamBase = reader.ReadUint16();
    int32_t handleIdx;
    std::memcpy(&handleIdx, locals + calleeLocal, sizeof(handleIdx));
    if (handleIdx <= 0
        || static_cast<size_t>(handleIdx) >= m_structHeap.size()
        || m_slotKinds[static_cast<size_t>(handleIdx)] != RTK_Func)
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null function value in CallDelegate");
    EvalStack().back().pc = static_cast<uint16_t>(reader.CurrentOffset());
    return ExecuteDelegateCall(m_structHeap[static_cast<size_t>(handleIdx)],
                               callParamBase, locals, pResult);
}

void VmExecutor::OpMakeBoundFunc(BytecodeReader& reader, uint8_t* pResult) {
    //Bound non-virtual method: receiver was emitted to the
    //result slot first (receiver-first emission shape), so this
    //reads pResult BEFORE writing the handle. A null receiver
    //throws at BIND time — a handle materialized with this==0
    //would dispatch as a free function and silently misframe.
    //K8: lock-free — the receiver check is a benign heap read;
    //AllocFuncRecord pops the calling carrier's shard.
    uint16_t funcIdx = reader.ReadUint16();
    int32_t thisIdx;
    std::memcpy(&thisIdx, pResult, sizeof(thisIdx));
    if (thisIdx <= 0
        || static_cast<size_t>(thisIdx) >= m_structHeap.size())
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null receiver in method reference");
    if (funcIdx >= m_currModule->functions.size())
        throw std::runtime_error(
            "NLang VM: invalid function index in MakeBoundFunc");
    int32_t heapIdx = AllocFuncRecord(
        static_cast<int32_t>(funcIdx), thisIdx, kFuncFormStatic,
        kInstDescNone);
    std::memcpy(pResult, &heapIdx, sizeof(heapIdx));
}

void VmExecutor::OpMakeVFunc(BytecodeReader& reader, uint8_t* pResult) {
    //v0.14.32: virtual handle — name index, signature TypeDesc row,
    //own type-parameter count; call time resolves the runtime class by
    //signature. Cells 0/3/4/5 of the six-cell record carry the virtual
    //identity (see AllocFuncRecord). Same bind-time null guard.
    const uint16_t nameIdx = reader.ReadUint16();
    const uint16_t sigDescIdx = reader.ReadUint16();
    const uint16_t ownCount = reader.ReadUint16();
    int32_t thisIdx;
    std::memcpy(&thisIdx, pResult, sizeof(thisIdx));
    if (thisIdx <= 0
        || static_cast<size_t>(thisIdx) >= m_structHeap.size())
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null receiver in method reference");
    if (nameIdx >= m_currModule->stringConstants.size()
        || sigDescIdx >= m_currModule->typeDescConstants.size())
        throw std::runtime_error(
            "NLang VM: invalid virtual handle operands in MakeVFunc");
    int32_t heapIdx = AllocFuncRecord(
        0, thisIdx, kFuncFormVirtual, static_cast<int32_t>(nameIdx));
    auto& rec = m_structHeap[static_cast<size_t>(heapIdx)];
    rec[4] = static_cast<int32_t>(sigDescIdx);
    rec[5] = static_cast<int32_t>(ownCount);
    std::memcpy(pResult, &heapIdx, sizeof(heapIdx));
}

bool VmExecutor::OpCallMethodDirect(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult) {
    uint16_t funcIndex = reader.ReadUint16();
    uint16_t callParamBase = reader.ReadUint16();
    uint16_t ownDescIdx = reader.ReadUint16();
    if (funcIndex >= m_currModule->functions.size())
        throw std::runtime_error("NLang VM: invalid function index in CallMethodDirect");
    const CompiledFunction& callee = m_currModule->functions[funcIndex];
    //K1: pc must advance BEFORE ExecuteIntrinsic — a parking intrinsic
    //(Mutex.lock) suspends mid-frame and resume re-enters at frame.pc;
    //re-executing the call would re-park forever (OpCallStatic invariant).
    if (callee.intrinsicId != INTR_None) {
        EvalStack().back().pc = static_cast<uint16_t>(reader.CurrentOffset());
        ExecuteIntrinsic(callee.intrinsicId, callParamBase, locals, pResult);
        return false;
    }
    //Phase 9f: native method — same table dispatch, `this` rides
    //at args[0] per the bytecode calling convention.
    if (callee.isNative) {
        //v0.13.0 net R7: park re-entry re-executes this call
        //(OpCallStatic native-branch invariant).
        EvalStack().back().pc = EvalStack().back().opPc;
        CallNative(callee, callParamBase, locals, pResult);
        return false;
    }
    EvalStack().back().pc = static_cast<uint16_t>(reader.CurrentOffset());
    //0.13.1a: a generic instance callee's owner-context descriptor comes
    //from the receiver's head — read the staged receiver handle (slot 0 of
    //the call's staging area; the resolver guarantees its presence).
    //Task 5: the method-own cell fills from the call's own-row operand;
    //the owner channel keeps the receiver-head source unchanged.
    int32_t receiverHeapIdx = 0;
    if (callee.isGeneric && callee.isInstanceMethod)
        std::memcpy(&receiverHeapIdx, locals + callParamBase,
                    sizeof(receiverHeapIdx));
    PushCalleeFrame(callee, callParamBase, kInstDescNone, ownDescIdx,
                    receiverHeapIdx);
    return true;
}

int32_t VmExecutor::ResolveVirtualCallee(int32_t thisHeapIdx,
    const std::string& methodName)
{
    if (thisHeapIdx <= 0 || static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null reference in CallMethod");
    //Read classIdx from the receiver's header. Boxed receivers
    //dispatch on Object — their header slot holds a type tag
    //(see ReceiverClassIndex).
    int32_t classIdx = ReceiverClassIndex(thisHeapIdx);
    if (classIdx < 0 || static_cast<size_t>(classIdx) >= m_currModule->classes.size())
        throw std::runtime_error("NLang VM: invalid class index in object header");
    //Walk class hierarchy to find the method by name (helper
    //shared with virtual-dispatch delegate handles, Phase 13).
    int funcIndex = FindMethodByName(classIdx, methodName);
    if (funcIndex < 0)
        throw std::runtime_error("NLang VM: method not found: " + methodName);
    return funcIndex;
}

bool VmExecutor::OpCallMethod(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult) {
    //Virtual method dispatch — name-based lookup.
    //K8: lock-free — benign heap + read-only tables; intrinsic/native arms re-acquire internally.
    uint16_t methodNameIdx = reader.ReadUint16();
    uint16_t callParamBase = reader.ReadUint16();
    uint16_t ownDescIdx = reader.ReadUint16();
    if (methodNameIdx >= m_currModule->stringConstants.size())
        throw std::runtime_error("NLang VM: invalid method name string index");
    const std::string& methodName = m_currModule->stringConstants[methodNameIdx];
    //Get this from callParamBase[0].
    int32_t thisHeapIdx;
    std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
    const CompiledFunction& callee = m_currModule->functions[
        static_cast<size_t>(ResolveVirtualCallee(thisHeapIdx, methodName))];
    //K1: pc must advance BEFORE ExecuteIntrinsic — a parking intrinsic suspends
    //mid-frame and resume re-enters at frame.pc; re-executing re-parks forever.
    if (callee.intrinsicId != INTR_None) {
        EvalStack().back().pc = static_cast<uint16_t>(reader.CurrentOffset());
        ExecuteIntrinsic(callee.intrinsicId, callParamBase, locals, pResult);
        return false;
    }
    //Phase 9f: native method via virtual dispatch — same table dispatch, this at args[0].
    if (callee.isNative) {
        //v0.13.0 net R7: park re-entry re-executes this call (OpCallStatic invariant).
        EvalStack().back().pc = EvalStack().back().opPc;
        CallNative(callee, callParamBase, locals, pResult);
        return false;
    }
    EvalStack().back().pc = static_cast<uint16_t>(reader.CurrentOffset());
    //Virtual dispatch: the receiver is already read and validated —
    //its head descriptor fills a generic callee's owner cell (0.13.1a);
    //the method-own cell fills from the call's own-row operand (Task 5).
    PushCalleeFrame(callee, callParamBase, kInstDescNone, ownDescIdx,
                    thisHeapIdx);
    return true;
}

void VmExecutor::OpCallIntrinsic(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult) {
    //Emitted by VmBackend for string.getHashCode() / string.equals()
    //(strings are primitives without a class, so the call can't go
    //through OP_CallMethod's callee.intrinsicId path) and for the
    //static builtin faces (Future.selectAny — no receiver object).
    //Dispatch reuses the same ExecuteIntrinsic used by the method path.
    uint16_t intrinsicId = reader.ReadUint16();
    uint16_t callParamBase = reader.ReadUint16();
    //Parking: pc must advance BEFORE ExecuteIntrinsic — a parking
    //intrinsic (selectAny) suspends mid-frame and resume re-enters at
    //frame.pc; re-executing the call would re-park forever (the
    //OpCallStatic/OpCallMethod invariant). The non-parking string faces
    //are unaffected — their re-entry point is identical either way.
    EvalStack().back().pc = static_cast<uint16_t>(reader.CurrentOffset());
    ExecuteIntrinsic(intrinsicId, callParamBase, locals, pResult);
}

//Phase 13: allocate one function-handle heap record. Mirrors
//AllocBoxedValue's freelist discipline; 4 slots and RTK_Func kind.
//v2.23: cell 3 is the instantiation descriptor row (kInstDescNone
//sentinel for non-generic targets and for bound/virtual forms, whose
//descriptor rides the receiver-head channel instead).
int32_t VmExecutor::AllocFuncRecord(int32_t target, int32_t thisIdx,
                                    int32_t form, int32_t descIdx) {
    const int32_t heapIdx = TakeHeapSlot();
    //v0.14.32: six cells — virtual handles store name/signature/own
    //count in cells 3/4/5 (cell 0 unused); static and bound handles keep
    //their target/descriptor in cells 0/3.
    m_structHeap[static_cast<size_t>(heapIdx)].assign(6, 0);
    m_structHeap[static_cast<size_t>(heapIdx)][0] = target;
    m_structHeap[static_cast<size_t>(heapIdx)][1] = thisIdx;
    m_structHeap[static_cast<size_t>(heapIdx)][2] = form;
    m_structHeap[static_cast<size_t>(heapIdx)][3] = descIdx;
    m_slotKinds[static_cast<size_t>(heapIdx)] = RTK_Func;
    m_slotStructIdx[static_cast<size_t>(heapIdx)] = 0;
    NoteGcPressure();
    return heapIdx;
}

//Phase 13 Step 2: name-based method resolution on the runtime class.
//Walks methodIndices then up the superClassIdx chain — the lookup
//OP_CallMethod has always performed, extracted so virtual-dispatch
//handles share it. Returns a functions[] index or -1.
int VmExecutor::FindMethodByName(int classIdx,
    const std::string& methodName) const {
    int searchClassIdx = classIdx;
    while (searchClassIdx >= 0
        && searchClassIdx < static_cast<int>(m_currModule->classes.size())) {
        const auto& cc
            = m_currModule->classes[static_cast<size_t>(searchClassIdx)];
        for (uint16_t idx : cc.methodIndices) {
            //Unqualified-name method dispatch (D8): method keys never carry a
            //package prefix, so the receiver alone identifies the table.
            //0.9.10: static members are a separate namespace — a same-name
            //static must never capture an instance dispatch (its frame has
            //no __this slot, so the call would misread every argument).
            if (idx < m_currModule->functions.size()
                && !m_currModule->functions[idx].isStatic
                && m_currModule->functions[idx].name == methodName)
            {
                if (m_currModule->functions[idx].isAbstract)
                    RaiseAbstractMethodError(methodName);
                return static_cast<int>(idx);
            }
        }
        searchClassIdx = cc.superClassIdx;
    }
    return -1;
}

//Delegate-target resolution half of ExecuteDelegateCall. Virtual
//handles resolve by name on the receiver's runtime class (override
//chain); static handles are a range-checked functions[] index.
int VmExecutor::ResolveDelegateTarget(const std::vector<int32_t>& handle) {
    int32_t thisIdx = handle[1];
    if (handle[2] == kFuncFormVirtual) {
        //Virtual-dispatch handle: resolve the override chain by name on
        //the receiver's runtime class.
        if (thisIdx <= 0
            || static_cast<size_t>(thisIdx) >= m_structHeap.size())
            RaiseNlangException(m_nullPtrExcClassIdx,
                                "NLang VM: null receiver in virtual delegate");
        const int32_t nameIdx = handle[3];
        const int32_t sigIdx = handle[4];
        if (nameIdx < 0
            || static_cast<size_t>(nameIdx)
                >= m_currModule->stringConstants.size()
            || sigIdx < 0
            || static_cast<size_t>(sigIdx)
                >= m_currModule->typeDescConstants.size())
            throw std::runtime_error(
                "NLang VM: invalid virtual delegate handle");
        const std::string& methodName =
            m_currModule->stringConstants[static_cast<size_t>(nameIdx)];
        const TypeDesc& signature =
            m_currModule->typeDescConstants[static_cast<size_t>(sigIdx)];
        int32_t classIdx = ReceiverClassIndex(thisIdx);
        if (classIdx < 0
            || static_cast<size_t>(classIdx) >= m_currModule->classes.size())
            throw std::runtime_error(
                "NLang VM: invalid class index in object header");
        int funcIndex = FindMethodBySignature(classIdx, methodName,
            signature, static_cast<uint16_t>(handle[5]));
        if (funcIndex < 0)
            throw std::runtime_error(
                "NLang VM: method not found: " + methodName
                + " with the delegate's signature");
        return funcIndex;
    }
    int funcIndex = handle[0];
    if (funcIndex < 0
        || static_cast<size_t>(funcIndex) >= m_currModule->functions.size())
        throw std::runtime_error(
            "NLang VM: invalid function index in delegate handle");
    return funcIndex;
}

//Free-function ABI — identical to OP_CallStatic: natives read their args
//straight from the caller's callParamBase cells.
//v2.23: the handle's descriptor cell (cell 3) fills the callee frame —
//a generic value resolves T through its paired row. The guard rejects
//only the descriptor-less generic form (hand-built or linked images;
//MakeFunc already refuses it at bind time).
//v0.13.20 Task 5: the paired row lands the cell the callee's context
//reads, keyed on the record's own-table flag: for methodOwnGeneric (a
//free function with its own re-routed parameters — the direct-call
//twin) it fills the METHOD-OWN cell and the owner cell stays none;
//for a generic-CLASS static the paired row is the OWNER context row
//and fills the owner cell (the v2.23 landing).
bool VmExecutor::CallDelegateFree(const CompiledFunction& callee,
    int32_t handleDescIdx, uint16_t callParamBase, uint8_t* locals,
    uint8_t* pResult) {
    if (callee.isGeneric && handleDescIdx == kInstDescNone)
        throw std::runtime_error(
            "NLang VM: a generic function value requires an "
            "instantiation descriptor row: " + callee.name);
    if (callee.isNative) {
        //v0.13.0 net R7: park re-entry re-executes this call — undo the
        //past-the-call pc the delegate op staged (OpCallStatic native-
        //branch invariant; the handle cell is unchanged across a park).
        EvalStack().back().pc = EvalStack().back().opPc;
        CallNative(callee, callParamBase, locals, pResult);
        return false;
    }
    uint16_t paramBytes = callee.paramCount * kFrameSlotBytes;
    if (paramBytes > callee.localsSize)
        throw std::runtime_error(
            "NLang VM: callee locals smaller than the parameter "
            "block in CallDelegate");
    const bool bOwnCell = callee.methodOwnGeneric;
    PushCalleeFrame(callee, callParamBase,
                    bOwnCell ? kInstDescNone
                             : static_cast<uint16_t>(handleDescIdx),
                    bOwnCell ? static_cast<uint16_t>(handleDescIdx)
                             : kInstDescNone, 0);
    return true;
}

//Bound-method ABI: the receiver rides at callee slot 0, args shift
//right by one. Natives and intrinsics have no callee frame to hold
//the shifted receiver — the resolver rejects both forms at compile
//time; these guards are the defense-in-depth backstop.
bool VmExecutor::CallDelegateBound(const CompiledFunction& callee,
    int32_t thisIdx, uint16_t callParamBase, uint8_t* locals,
    uint8_t* pResult) {
    if (callee.isNative)
        throw std::runtime_error(
            "NLang VM: native method reached by delegate dispatch: "
            + callee.name);
    if (callee.intrinsicId != INTR_None)
        throw std::runtime_error(
            "NLang VM: intrinsic method reached by delegate dispatch: "
            + callee.name);
    //paramCount includes `this` for methods, matching the
    //OP_CallMethodDirect frame layout.
    uint16_t paramBytes = callee.paramCount * kFrameSlotBytes;
    if (paramBytes > callee.localsSize)
        throw std::runtime_error(
            "NLang VM: callee locals smaller than the parameter "
            "block in CallDelegate");
    PushBoundCalleeFrame(callee, thisIdx, callParamBase);
    return true;
}

//Phase 13 Step 2: shared OP_CallDelegate engine. Handle layout:
//[0]=target (funcIdx for form 0, nameIdx for form 1), [1]=this
//(0 ⟺ free function — the bind-time null guard establishes this
//invariant), [2]=form, [3]=descriptor row (v2.23; kInstDescNone for
//non-generic targets and bound/virtual forms). Frame layout differs
//by form:
//  - free function: args copy verbatim from callParamBase (OP_CallStatic
//    ABI; natives read straight from the caller's cells); the handle's
//    descriptor cell fills the callee frame;
//  - bound method: the captured receiver occupies callee slot 0 and the
//    caller's args (staged WITHOUT this) shift right by one.
bool VmExecutor::ExecuteDelegateCall(const std::vector<int32_t>& handle,
    uint16_t callParamBase, uint8_t* locals, uint8_t* pResult) {
    int32_t thisIdx = handle[1];
    int funcIndex = ResolveDelegateTarget(handle);
    const CompiledFunction& callee
        = m_currModule->functions[static_cast<size_t>(funcIndex)];
    if (thisIdx == 0)
        return CallDelegateFree(callee, handle[3], callParamBase, locals,
                                pResult);
    return CallDelegateBound(callee, thisIdx, callParamBase, locals,
                             pResult);
}

} // namespace nlang
