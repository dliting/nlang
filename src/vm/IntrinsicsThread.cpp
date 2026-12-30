/*---
    IntrinsicsThread.cpp — K1 并发内在函数族：
      · thread.* 自由调用（129-133）：经 OP_CallStatic 的内建函数分支
        派发，参数自 callParamBase 槽 0 起（无 this）；
      · Mutex/Channel 方法（134-141）：接收者派发形态（槽 0 = this）。
    Slice 5 接入 yield/id，Slice 6 接入 spawn/join，Slice 7 接入 sleep，
    Slice 8 接入 Mutex 全族，Slice 9 接入 Channel 全族——K1 内在函数族
    至此全部落地；Slice 10 补 spawn 的载体在飞门（无载体窗口拒绝）。
    K3 接入 Future 族（isDone 先行，get 随任务 2）：spawn 依委托返回
    种类创建 Thread 或 Future 句柄。
    K8：家族在分派处拆锁——thread.* 与 Future 臂持调度器域锁，Mutex 臂
    落 Sync 域（两阶段停泊握手），Channel 臂同形（IntrinsicsChannel.cpp）。
---*/
#include "VmExecutor.h"
#include <chrono>
#include <cstring>
#include <stdexcept>

namespace nlang {

//v0.17.1: the thread.*/Thread-probe family predicate, split out to keep
//ExecuteIntrinsicThread under the size guard.
static bool IsThreadFamilyIntrinsic(uint16_t intrinsicId)
{
    switch (intrinsicId) {
    case INTR_Thread_Yield:
    case INTR_Thread_Id:
    case INTR_Thread_Spawn:
    case INTR_Thread_Join:
    case INTR_Thread_Sleep:
    case INTR_Thread_Cancel:
    case INTR_Thread_IsCancelled:
    case INTR_Thread_IsFailed:
    case INTR_Thread_Failure:
        return true;
    default:
        return false;
    }
}

bool VmExecutor::ExecuteIntrinsicThread(uint16_t intrinsicId,
    uint16_t callParamBase, uint8_t* locals, uint8_t* pResult)
{
    //K8: the family splits at the dispatch — the thread.*/Future arms
    //below hold the scheduler domain lock whole-body, while the
    //Mutex/Channel arms own the Sync domain and must never hold the
    //scheduler lock across their park/wake calls (domain-lock
    //invariant; see the file header).
    if (!IsThreadFamilyIntrinsic(intrinsicId))
        return ExecuteIntrinsicHandleMethods(intrinsicId, callParamBase,
                                             locals, pResult);
    GilEnsureGuard g(*this);
    switch (intrinsicId)
    {
    case INTR_Thread_Yield:
        //Explicit cooperative yield: the same Preempted signal as quota
        //preemption — the carrier steals the frames, requeues, and the
        //resume re-enters RunFrames at the advanced pc. [[noreturn]].
        RequestPark(ParkSignal::Reason::Preempted);
    case INTR_Thread_Id:
    {
        int32_t id = m_spScheduler->CurrentContextId();
        std::memcpy(pResult, &id, sizeof(id));
        return true;
    }
    case INTR_Thread_Spawn:
        return IntrinsicSpawn(callParamBase, locals, pResult);
    case INTR_Thread_Join:
        return IntrinsicJoin(callParamBase, locals);
    case INTR_Thread_IsFailed:
        return IntrinsicThreadIsFailed(callParamBase, locals, pResult);
    case INTR_Thread_Failure:
        return IntrinsicThreadFailure(callParamBase, locals, pResult);
    case INTR_Thread_Cancel:
        return IntrinsicThreadCancel(callParamBase, locals, pResult);
    case INTR_Thread_IsCancelled:
        return IntrinsicThreadIsCancelled(callParamBase, locals, pResult);
    case INTR_Thread_Sleep:
        return IntrinsicSleep(callParamBase, locals);
    default:
        return false;   //unreachable — filtered above
    }
}

//The receiver-dispatched Future family, split out to keep the handle
//dispatcher under the size guard.
bool VmExecutor::ExecuteIntrinsicFutureFamily(uint16_t intrinsicId,
    uint16_t callParamBase, uint8_t* locals, uint8_t* pResult)
{
    GilEnsureGuard g(*this);
    switch (intrinsicId) {
    case INTR_Future_IsDone:
        return IntrinsicFutureIsDone(callParamBase, locals, pResult);
    case INTR_Future_Get:
        return IntrinsicFutureGet(callParamBase, locals, pResult);
    case INTR_Future_Cancel:
        return IntrinsicFutureCancel(callParamBase, locals, pResult);
    default:
        return IntrinsicFutureIsCancelled(callParamBase, locals, pResult);
    }
}

//The receiver-dispatched concurrency builtins (slot 0 = the instance):
//Mutex (Slice 8), Channel (Slice 9), Future (K3). An unknown id returns
//false — ExecuteIntrinsic reaches the unknown-id throw.
bool VmExecutor::ExecuteIntrinsicHandleMethods(uint16_t intrinsicId,
    uint16_t callParamBase, uint8_t* locals, uint8_t* pResult)
{
    //K8: Future arms read registry state and park through the join path
    //— scheduler domain, same lock discipline as thread.* above.
    switch (intrinsicId)
    {
    case INTR_Future_IsDone:
    case INTR_Future_Get:
    case INTR_Future_Cancel:
    case INTR_Future_IsCancelled:
        return ExecuteIntrinsicFutureFamily(intrinsicId, callParamBase,
                                            locals, pResult);
    //The STATIC face rides the same Future family despite the no-
    //receiver ABI (slot 0 = the wait-set array): the whole call is
    //registry state and a possible park — the readers' domain.
    case INTR_Future_SelectAny:
    {
        GilEnsureGuard g(*this);
        return IntrinsicFutureSelectAny(callParamBase, locals, pResult);
    }
    //Promise arms are registry-state and heap creating only — the same
    //scheduler domain as the Future readers above.
    case INTR_Promise_Ctor:
    case INTR_Promise_Future:
    {
        GilEnsureGuard g(*this);
        return intrinsicId == INTR_Promise_Ctor
            ? IntrinsicPromiseCtor(callParamBase, locals, pResult)
            : IntrinsicPromiseFuture(callParamBase, locals, pResult);
    }
    case INTR_Promise_Complete:
    case INTR_Promise_CompleteExceptionally:
    {
        //The guard spans the WHOLE call: the undecided check, the state
        //transition, the result delivery and the wake form one atomic
        //first-wins sequence (two racing completes order themselves).
        GilEnsureGuard g(*this);
        return intrinsicId == INTR_Promise_Complete
            ? IntrinsicPromiseComplete(callParamBase, locals, pResult)
            : IntrinsicPromiseCompleteExceptionally(callParamBase, locals,
                                                    pResult);
    }
    default:
        return ExecuteIntrinsicSync(intrinsicId, callParamBase, locals,
                                    pResult);
    }
}

//K8: the Mutex/Channel family entry. The arms run their structural
//sections under the Sync domain and their scheduler calls between the
//sections; NLang raises inside a section defer (a reverse acquisition
//under Sync) and convert here, outside every guard.
bool VmExecutor::ExecuteIntrinsicSync(uint16_t intrinsicId,
    uint16_t callParamBase, uint8_t* locals, uint8_t* pResult)
{
    try
    {
        switch (intrinsicId)
        {
        case INTR_Mutex_Ctor:
            return IntrinsicMutexCtor(callParamBase, locals);
        case INTR_Mutex_Lock:
            return IntrinsicMutexLock(callParamBase, locals);
        case INTR_Mutex_Unlock:
            return IntrinsicMutexUnlock(callParamBase, locals);
        case INTR_Mutex_TryLock:
            return IntrinsicMutexTryLock(callParamBase, locals, pResult);
        case INTR_ReentrantMutex_Ctor:
            return IntrinsicReentrantMutexCtor(callParamBase, locals);
        case INTR_ReentrantMutex_Lock:
            return IntrinsicReentrantMutexLock(callParamBase, locals);
        case INTR_ReentrantMutex_Unlock:
            return IntrinsicReentrantMutexUnlock(callParamBase, locals);
        case INTR_ReentrantMutex_TryLock:
            return IntrinsicReentrantMutexTryLock(callParamBase, locals,
                                                  pResult);
        case INTR_Channel_Ctor:
            return IntrinsicChannelCtor(callParamBase, locals);
        case INTR_Channel_CtorUnbounded:
            return IntrinsicChannelCtorUnbounded(callParamBase, locals);
        case INTR_Channel_Send:
            return IntrinsicChannelSend(callParamBase, locals);
        case INTR_Channel_Recv:
            return IntrinsicChannelRecv(callParamBase, locals, pResult);
        case INTR_Channel_Close:
            return IntrinsicChannelClose(callParamBase, locals);
        default:
            //0.10.21/0.10.22: the ReentrantMutex, Semaphore and
            //AtomicInt families route through the shared Sync-family
            //dispatcher (IntrinsicsAtomic.cpp) — keeps this switch
            //under the 50-line function budget.
            return ExecuteIntrinsicAtomic(intrinsicId, callParamBase,
                                          locals, pResult);
        }
    }
    catch (DeferredNlangRaise& r)
    {
        RaiseNlangException(r.classIdx, r.message);   //[[noreturn]]
    }
}

//thread.spawn(f) -> Thread | Future<T>. The root frame is built AT spawn
//(plan decision 6): the delegate's target resolves now (virtual handles
//bind the receiver's runtime class), the receiver rides slot 0 for bound
//handles, and the whole frame parks in the new context — the precise
//frame-local scan covers it from the first GC, no extra root storage.
//K3: the delegate's return kind decides the handle face — void keeps
//the K1 Thread object, anything else creates a Future<T>; resultKind
//snapshots the same kind for the GC's finished-context root arm.
bool VmExecutor::IntrinsicSpawn(uint16_t callParamBase, uint8_t* locals,
                                uint8_t* pResult)
{
    //K1 Slice 10: without the carrier in flight nothing ever schedules
    //the new context. Two nested-window shapes differ: a host callback
    //taken mid-run (carrier active — the loop picks the context up after
    //the callback returns) and the embed call() window (no carrier —
    //spawn would silently create a never-run context whose Thread object
    //looks alive while join always rejects). Refuse the second at the
    //spawn site.
    if (m_spScheduler->ActiveCarrierCount() == 0)
        throw std::runtime_error(
            "NLang VM: thread.spawn requires an active scheduler carrier "
            "(a host call() window cannot schedule the new context)");
    //Argument 0: the func<void> delegate value (RTK_Func heap handle).
    int32_t handleIdx;
    std::memcpy(&handleIdx, locals + callParamBase, sizeof(handleIdx));
    if (handleIdx <= 0
        || static_cast<size_t>(handleIdx) >= m_structHeap.size()
        || m_slotKinds[static_cast<size_t>(handleIdx)] != RTK_Func)
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null function value in thread.spawn");
    int32_t receiverIdx = 0;
    const CompiledFunction& callee = ResolveSpawnTarget(
        m_structHeap[static_cast<size_t>(handleIdx)], receiverIdx);
    const int ctxId = m_spScheduler->RegisterContext();
    ExecutionContext* ctx = m_spScheduler->FindMutable(ctxId);
    //K3: the GC root arm classifies a Finished context's resultCell by
    //this kind — a reference-T Future would lose its value before get().
    ctx->resultKind = callee.returnTypeKind;
    CallFrame root;
    root.localsBuf.assign(callee.localsSize, 0);
    if (receiverIdx != 0)
        std::memcpy(root.localsBuf.data(), &receiverIdx,
                    sizeof(receiverIdx));
    //Result threads to the context's own cell (deque-stable across later
    //registrations — see VmScheduler.h). Writes are ≤ kFrameSlotBytes
    //memcpys, so the int64_t cell is a valid uniform result cell.
    root.externalResult = reinterpret_cast<uint8_t*>(&ctx->resultCell);
    root.func = &callee;
    ctx->frames.push_back(std::move(root));
    int32_t handleObj = (callee.returnTypeKind != RTK_Void)
        ? CreateFutureObject(ctxId) : CreateThreadObject(ctxId);
    ctx->threadObjHeapIdx = handleObj;
    std::memcpy(pResult, &handleObj, sizeof(handleObj));
    CheckGCSafepoint();
    return true;
}

//Validate the spawn delegate and resolve its target. Host-bound and
//intrinsic bodies have no bytecode frame to run — a spawned context of
//one would die instantly and confusingly; the resolver already rejects
//these shapes at compile time, this is the defense-in-depth backstop
//(same contract as delegate dispatch). Zero-argument contract: a free
//function takes no formals; a bound method takes exactly `this`.
const CompiledFunction& VmExecutor::ResolveSpawnTarget(
    const std::vector<int32_t>& handle, int32_t& receiverIdx)
{
    int funcIndex = ResolveDelegateTarget(handle);
    const CompiledFunction& callee
        = m_currModule->functions[static_cast<size_t>(funcIndex)];
    if (callee.isNative)
        throw std::runtime_error(
            "NLang VM: thread.spawn target cannot be a native function");
    if (callee.intrinsicId != INTR_None)
        throw std::runtime_error(
            "NLang VM: thread.spawn target cannot be an intrinsic function");
    receiverIdx = handle[1];
    if (callee.paramCount != (receiverIdx != 0 ? 1 : 0))
        throw std::runtime_error(
            "NLang VM: thread.spawn requires a zero-argument function");
    return callee;
}

//Create the Thread object for a registered context: __handle (slot 1,
//the first field) = context id. The context (with its frames) is
//already registered, so a GC at the caller's safepoint sees everything
//through the scheduler root arm.
int32_t VmExecutor::CreateThreadObject(int ctxId)
{
    if (m_threadClassIdx < 0)
        throw std::runtime_error("NLang VM: Thread class not registered");
    int32_t threadObj = AllocClassOnHeap(
        static_cast<uint16_t>(m_threadClassIdx));
    //Write by index — AllocClassOnHeap may have reallocated m_structHeap.
    m_structHeap[static_cast<size_t>(threadObj)][1] = ctxId;
    return threadObj;
}

//thread.join(Thread t). Finished → return at once (idempotent; multiple
//joins of one target all return). Failed → rethrow the target's original
//exception object into the joiner's frame. Otherwise park: ParkForJoin
//records state+target, RequestPark throws the signal the carrier turns
//into the frame steal.
bool VmExecutor::IntrinsicJoin(uint16_t callParamBase, uint8_t* locals)
{
    //Argument 0: the Thread instance; __handle (slot 1) = context id.
    int32_t threadObjIdx;
    std::memcpy(&threadObjIdx, locals + callParamBase,
                sizeof(threadObjIdx));
    if (threadObjIdx <= 0
        || static_cast<size_t>(threadObjIdx) >= m_structHeap.size())
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null reference in thread.join");
    const int32_t targetId =
        m_structHeap[static_cast<size_t>(threadObjIdx)][1];
    const ExecutionContext* target = m_spScheduler->Find(targetId);
    if (!target)
        throw std::runtime_error(
            "NLang VM: thread.join target is not a live context");
    const int selfId = m_spScheduler->CurrentContextId();
    if (targetId == selfId)
        throw std::runtime_error("NLang VM: a thread cannot join itself");
    if (target->state == ContextState::Finished)
        return true;
    if (target->state == ContextState::Failed) {
        m_spScheduler->MarkFailureObserved(targetId);
        ThrowJoinTargetFailure(target->failExcHeapIdx);
    }
    if (target->state == ContextState::Cancelled)
        ThrowJoinTargetFailure(target->cancelExcHeapIdx);
    //Gate BEFORE mutating scheduler state (decision 2 spec (a)): the
    //nested-window rejection must not leave a half-parked context.
    EnsureSuspensionAllowed();
    m_spScheduler->ParkForJoin(selfId, targetId);
    RequestPark(ParkSignal::Reason::Join);   //[[noreturn]]
}

//Shared prologue of the P2-2 probes: resolve the Thread argument to a
//live target context (the same validation shape as join).
const ExecutionContext& VmExecutor::ResolveProbeTarget(
    uint16_t callParamBase, uint8_t* locals)
{
    int32_t threadObjIdx;
    std::memcpy(&threadObjIdx, locals + callParamBase,
                sizeof(threadObjIdx));
    if (threadObjIdx <= 0
        || static_cast<size_t>(threadObjIdx) >= m_structHeap.size())
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null reference in thread probe");
    const int32_t targetId =
        m_structHeap[static_cast<size_t>(threadObjIdx)][1];
    const ExecutionContext* target = m_spScheduler->Find(targetId);
    if (!target)
        throw std::runtime_error(
            "NLang VM: thread probe target is not a live context");
    return *target;
}

//thread.isFailed(Thread t): true once the target finished with an
//uncaught exception; false while running and after a clean finish.
//Idempotent read — never marks the failure observed (the run-end
//"never joined" warning stays honest: only retrieving the failure
//reason counts as observation).
bool VmExecutor::IntrinsicThreadIsFailed(uint16_t callParamBase,
                                         uint8_t* locals, uint8_t* pResult)
{
    const ExecutionContext& target
        = ResolveProbeTarget(callParamBase, locals);
    const int32_t r = target.state == ContextState::Failed ? 1 : 0;
    std::memcpy(pResult, &r, sizeof(r));
    return true;
}

//thread.failure(Thread t): the target's original exception object (the
//same instance join rethrows), or null when the target has not failed
//("not yet" and "finished clean" read the same — pair with isFailed to
//tell them apart). Retrieval marks the failure observed, so a task
//whose failure was taken here no longer reports at run end.
bool VmExecutor::IntrinsicThreadFailure(uint16_t callParamBase,
                                        uint8_t* locals, uint8_t* pResult)
{
    const ExecutionContext& target
        = ResolveProbeTarget(callParamBase, locals);
    int32_t excIdx = 0;
    if (target.state == ContextState::Failed) {
        excIdx = target.failExcHeapIdx;
        m_spScheduler->MarkFailureObserved(target.id);
    }
    std::memcpy(pResult, &excIdx, sizeof(excIdx));
    return true;
}

//v0.17.1: cooperative cancel/observe. The target's own state machine
//decides acceptance; a terminal or already-requested target reports false.
bool VmExecutor::RequestCancelTarget(int id, const std::string& reason)
{
    const ExecutionContext* ctx = m_spScheduler->Find(id);
    if (!ctx)
        return false;
    switch (ctx->state) {
    case ContextState::ParkedMutex:
    case ContextState::ParkedSemaphore:
    case ContextState::ParkedChanRecv:
    case ContextState::ParkedChanSend: {
        const ContextState kind = ctx->state;
        m_spScheduler->SetCancelPending(id, reason);
        const bool removed = CancelSyncWaiter(id, kind);
        if (removed)
            m_spScheduler->RequestCancelState(id);
        else if (ExecutionContext* target = m_spScheduler->FindMutable(id))
            target->suppressCancelOnce = true;   //committed handoff
        return true;
    }
    default:
        return m_spScheduler->RequestCancel(id, reason);
    }
}

bool VmExecutor::IntrinsicThreadCancel(uint16_t callParamBase,
                                       uint8_t* locals, uint8_t* pResult)
{
    const ExecutionContext& target
        = ResolveProbeTarget(callParamBase, locals);
    const int32_t r = RequestCancelTarget(target.id, "thread cancelled")
        ? 1 : 0;
    std::memcpy(pResult, &r, sizeof(r));
    return true;
}

bool VmExecutor::IntrinsicThreadIsCancelled(uint16_t callParamBase,
                                            uint8_t* locals,
                                            uint8_t* pResult)
{
    const ExecutionContext& target
        = ResolveProbeTarget(callParamBase, locals);
    const int32_t r = (target.cancelRequested
                       || target.state == ContextState::Cancelled) ? 1 : 0;
    std::memcpy(pResult, &r, sizeof(r));
    return true;
}

//thread.sleep(ms)。steady_clock 截止时刻经 ParkForTimer 登记（状态 +
//定时器表），RequestPark 抛出信号、载体偷帧；恢复点由 OP_CallStatic 内建
//函数处理分支的 pc 推进不变量保证（同 yield/join）。sleep(0) 是纯让出：
//立即到期的定时器使载体先运行队列中的其他上下文。负时长是对语言层的
//误用——基础异常拒绝（同 spawn 目标拒绝形态）。
bool VmExecutor::IntrinsicSleep(uint16_t callParamBase, uint8_t* locals)
{
    //Argument 0: the millisecond count (int).
    int32_t ms;
    std::memcpy(&ms, locals + callParamBase, sizeof(ms));
    if (ms < 0)
        throw std::runtime_error(
            "NLang VM: thread.sleep requires a non-negative duration");
    //Gate BEFORE mutating scheduler state (decision 2 spec (a)): the
    //nested-window rejection must not leave a half-parked context.
    EnsureSuspensionAllowed();
    const auto wakeAt = std::chrono::steady_clock::now()
        + std::chrono::milliseconds(ms);
    m_spScheduler->ParkForTimer(m_spScheduler->CurrentContextId(), wakeAt);
    RequestPark(ParkSignal::Reason::Timer);   //[[noreturn]]
}

//Rethrow a failed join target's exception OBJECT (same heap idx — same
//message, same raise-time backtrace). Shared by the join intrinsic
//(target already Failed) and the resume path (RunFrames' entry throw).
[[noreturn]] void VmExecutor::ThrowJoinTargetFailure(int32_t excHeapIdx)
{
    if (excHeapIdx <= 0
        || static_cast<size_t>(excHeapIdx) >= m_structHeap.size())
        throw std::runtime_error(
            "NLang VM: join target failed without an exception object");
    throw NLangThrow(excHeapIdx,
                     ThrownMessageOf(excHeapIdx,
                                     "NLang VM: join target failed"));
}

} // namespace nlang
