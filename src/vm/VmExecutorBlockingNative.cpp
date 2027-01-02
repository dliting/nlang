/*---
    VmExecutorBlockingNative.cpp — the blocking-native arm (K2 slice 4)
    Extracted from VmExecutorNativeHost.cpp (K6 Task 2, 2026-10-22) so
    the K6 native-root ownership + run-generation changes land in a file
    with headroom under the source-size guard; zero behavior change.
---*/
#include "VmExecutor.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <exception>
#include <iterator>

namespace nlang {

namespace {
//K6 D11: per-blocking-arm identities (monotonic; 0 stays invalid).
std::atomic<uint64_t> g_nextNativeRootOwner{1};

//A native side holds NativeHost* equal to &vmNativeHost.c (the first
//member); restore the wrapper.
VmNativeHost* Wrap(NativeHost* self) {
    return reinterpret_cast<VmNativeHost*>(self);
}
}

//--- Native call bridge (K2 slice 4, §2.5) -----------------------------------
//The blocking protocol for natives that may wait on the outside world.

//K2 slice 4 thread-locals (declared in VmExecutor.h). K7: the GIL owner
//marker moved to VmScheduler.h (namespace scope, inline) — t_gilOwner
//references below resolve to it.
thread_local int VmExecutor::t_blockingNativeDepth = 0;
thread_local uint64_t VmExecutor::t_currentNativeRootOwner = 0;

void VmExecutor::RemoveNativeRoots(uint64_t owner) {
    //K8: registry mutations share the root-registry mutex — creating
    //callbacks push from outside any lock (blocking natives run with
    //the lock handed away).
    std::lock_guard<std::mutex> g(m_rootRegistryMutex);
    m_nativeCallRoots.erase(
        std::remove_if(m_nativeCallRoots.begin(), m_nativeCallRoots.end(),
            [owner](const NativeCallRoot& r) { return r.owner == owner; }),
        m_nativeCallRoots.end());
}

//K8: stage a blocking arm's ret/args cells into the root registry under
//its mutex (RunBlockingNative size-guard extraction).
void VmExecutor::StageNativeRoots(const uint8_t* ret, const uint8_t* args,
                                  uint32_t argCount, uint64_t owner) {
    std::lock_guard<std::mutex> g(m_rootRegistryMutex);
    m_nativeCallRoots.push_back({ret, 1u, 0, owner});
    if (argCount)
        m_nativeCallRoots.push_back({args, argCount, 0, owner});
}

//Compiler-side sanity ceiling for call parameter counts (SnData.h
//kMaxFuncParams — the VM must not include compiler AST headers, so the
//value is mirrored here and tied by this comment).
constexpr uint32_t kMaxNativeStagedParams = 64;

//Steal the carrier's frame stack into the context and mark it
//BlockedNative (invisible to PopNextRunnable, still GC-scanned).
//K7: the caller holds the GIL by protocol (CallNative's ensure guard;
//park before owner->Release, restore after owner.Acquire), so the
//inline steal into the registry stays serialized against the
//collector — ParkContextFrames's own guard is NOT taken here.
void VmExecutor::ParkFramesForBlockingNative(ExecutionContext* ctx)
{
    ctx->frames.insert(ctx->frames.end(),
        std::make_move_iterator(EvalStack().begin()),
        std::make_move_iterator(EvalStack().end()));
    EvalStack().clear();
    m_spScheduler->MarkBlockedNative(ctx->id);
    ++t_blockingNativeDepth;
    //K7: leave the rendezvous denominator for the whole blocking
    //section. A stop in flight makes this park the thread's Rule B
    //arrival; if it is the LAST one, collect inline (the GIL held
    //here makes the collector's guard a nested no-op). A re-entrant
    //callback inside the native re-enters executing through the
    //bridge scope and re-parks through this same path (LIFO balance).
    if (m_spScheduler->GcStop().EndExecuting())
        CollectAndComplete();
}

//Restore exactly the stolen frames (a re-entrant host callback may
//have parked more under this one) and mark the context Runnable-held
//(no requeue: the carrier resumes in place; FIFO governs queue
//members only). K7: runs under the reacquired GIL (FinishBlocking-
//Native's owner.Acquire) — the registry mutation is serialized.
void VmExecutor::RestoreStolenFrames(ExecutionContext* ctx,
                                     size_t stolenDepth)
{
    EvalStack().assign(
        std::make_move_iterator(ctx->frames.end()
            - static_cast<std::ptrdiff_t>(stolenDepth)),
        std::make_move_iterator(ctx->frames.end()));
    ctx->frames.erase(ctx->frames.end()
        - static_cast<std::ptrdiff_t>(stolenDepth), ctx->frames.end());
    m_spScheduler->MarkRunnableHeld(ctx->id);
}

//K2 slice 4 (§2.5) — the blocking-native arm. Stages args and the result
//cell onto the carrier's C++ stack (the native sees only staging — no
//concurrent read channel into frame storage remains), steals the frame
//stack into the context (BlockedNative; the empty stack is what the
//registry scan sees while this thread sits non-executing in the native),
//releases the GIL through the thread's current holder (a store-op
//guard or a re-entrant callback's ensure guard — nesting works either
//way), runs the native, reacquires, and
//removes its own root entries by owner identity UNDER the lock: while the
//GIL is away the roots must stay armed, since a GC another carrier runs
//before we get the lock has to see the staged cells (the native may
//already have written its result into them — retracting before
//reacquiring would open a collect-the-result window). Stop decides
//between ShutdownSignal passthrough (run over: frames stay parked, no
//result consumption) and restore. Exceptions from the native
//(raiseException's NLangThrow, or a host hook escaping despite the
//contract) are held and rethrown AFTER the restore, so RunFrames'
//handler walk sees the full frame stack.
bool VmExecutor::RunBlockingNative(const CompiledFunction& callee,
    uint16_t callParamBase, uint8_t* locals, uint8_t* pResult,
    const BlockingInvoke& invoke)
{
    const uint32_t paramCount = callee.paramCount;
    if (paramCount > kMaxNativeStagedParams)
        throw std::runtime_error(
            "NLang VM: native parameter count exceeds the staging ceiling");
    ExecutionContext* ctx = m_spScheduler->FindMutable(
        m_spScheduler->CurrentContextId());
    if (!ctx) {
        //Embed by-name bridge outside a run: run holding the GIL.
        return invoke(locals + callParamBase, paramCount, pResult);
    }
    //Before arming roots: a throw past here must not leave root cells.
    GilHolder* owner = t_gilOwner;
    if (!owner)
        throw std::runtime_error("NLang VM: no GIL holder for blocking native");
    uint8_t stagedArgs[kMaxNativeStagedParams * kFrameSlotBytes];
    if (paramCount)
        std::memcpy(stagedArgs, locals + callParamBase,
            static_cast<size_t>(paramCount) * kFrameSlotBytes);
    uint8_t stagedRet[kFrameSlotBytes] = {0};
    //K6 D11: entries carry the owning arm's id — the old size-watermark
    //truncation could erase a LIVE arm's staged roots on interleaving.
    const uint64_t rootOwner = g_nextNativeRootOwner.fetch_add(1,
        std::memory_order_relaxed);
    StageNativeRoots(stagedRet, stagedArgs, paramCount, rootOwner);
    const size_t stolenDepth = EvalStack().size();
    ParkFramesForBlockingNative(ctx);
    //Callback-created handles attribute to this arm (nested arms restore).
    const uint64_t savedRootOwner = t_currentNativeRootOwner;
    t_currentNativeRootOwner = rootOwner;
    owner->Release();
    std::exception_ptr nativeExc;
    bool handled = true;
    try {
        handled = invoke(stagedArgs, paramCount, stagedRet);
    } catch (...) {
        nativeExc = std::current_exception();
    }
    FinishBlockingNative(*owner, rootOwner, savedRootOwner, ctx,
                         stolenDepth);
    if (nativeExc)
        std::rethrow_exception(nativeExc);
    DeliverBlockingNativeCancel(ctx);
    std::memcpy(pResult, stagedRet, kFrameSlotBytes);
    return handled;
}

void VmExecutor::DeliverBlockingNativeCancel(ExecutionContext* ctx)
{
    //An aborted retry delivers now (the native released its claim); a
    //successful syscall that won the race is a committed handoff —
    //keep the result and let the next safe point cancel.
    if (ctx->ioAbortedForCancel) {
        ctx->ioAbortedForCancel = false;
        ctx->ioParkCancelled = false;
        ctx->ioResumePending = false;
        ctx->suppressCancelOnce = false;
        DeliverCancelledIfPending();
    } else if (ctx->ioParkCancelled) {
        ctx->ioParkCancelled = false;
        ctx->ioResumePending = false;
        ctx->suppressCancelOnce = false;
    } else {
        ctx->ioResumePending = false;
        DeliverCancelledIfPending();
    }
}

//K6: reacquire tail (see the header declaration comment for the split).
//K7 order: rejoin the executing set BEFORE taking the global lock —
//Rule A parks on the rendezvous cv until an in-flight stop completes,
//and the last arriver's collection needs the global lock, so waiting
//under it would deadlock. A zombie carrier's BeginExecuting returns
//false harmlessly (entry retired by the inter-run Reset).
void VmExecutor::FinishBlockingNative(GilHolder& owner, uint64_t rootOwner,
    uint64_t savedRootOwner, ExecutionContext* ctx, size_t stolenDepth)
{
    m_spScheduler->GcStop().BeginExecuting();
    owner.Acquire();
    t_currentNativeRootOwner = savedRootOwner;
    RemoveNativeRoots(rootOwner);
    --t_blockingNativeDepth;
    //K6 D9: run-generation mismatch — this carrier's run was torn down
    //while the native ran (a detached zombie). Own root entries are
    //already gone (they pointed at this thread's live stack); exit
    //without touching the new run: the context registry was cleared by
    //Reset and ctx is stale. The throw unwinds to the dispatch's (or
    //bridge's) scope destructor, which completes the executing flip-off.
    if (m_spScheduler->CarrierRunGeneration()
            != m_spScheduler->RunGeneration())
        throw ShutdownSignal();
    //Run over: frames stay parked in the registry for the shutdown;
    //the same scope destructor above flips this thread off.
    if (m_spScheduler->StopRequested())
        throw ShutdownSignal();
    //v0.13.0 net R7: the blocking native parked this context (its
    //parkForIo registered interest and asked for the unwind). Skip the
    //frame restore — the frames already live in ctx->frames
    //(ParkFramesForBlockingNative) and must stay there for the parked
    //context's GC scan; the carrier loop's ParkSignal catch performs
    //the queue decision exactly as on the intrinsic RequestPark path
    //(empty eval stack: nothing to move, only the decision).
    if (ctx->ioParkPending) {
        ctx->ioParkPending = false;
        throw ParkSignal(ParkSignal::Reason::Io);
    }
    RestoreStolenFrames(ctx, stolenDepth);
}

//K2 slice 4: creation rooting — see NativeCallRoot. Only roots inside a
//blocking section on this thread; callbacks on foreign threads stay
//unrooted (the ABI contract keeps callback results on the calling
//thread for the duration of the call).
void VmExecutor::RootCreatedNativeHandle(int32_t handle)
{
    if (t_blockingNativeDepth > 0 && handle != 0) {
        std::lock_guard<std::mutex> g(m_rootRegistryMutex);
        m_nativeCallRoots.push_back(
            {nullptr, 0, handle, t_currentNativeRootOwner});
    }
}

//Extension point ⑤: the host dispatch hook answers first — host
//registrations win over same-named DLL natives and never trigger a
//DLL load attempt (that is why this precedes EnsureNativeAvailable).
//K2 slice 4 (§2.5): host code is unauditable, so the hook always
//runs through the blocking protocol (staged cells + GIL release);
//a declined call merely wastes the (state-neutral) dance.
bool VmExecutor::DispatchHostFunction(const CompiledFunction& callee,
    uint16_t callParamBase, uint8_t* locals, uint8_t* pResult) {
    if (!m_pHostFunctions)
        return false;
    const CompiledFunction* cal = &callee;
    //K7: the blocking protocol hands the GIL over through the
    //thread's current holder — the guard supplies that holder
    //once the dispatch window is gone.
    GilEnsureGuard g(*this);
    return RunBlockingNative(callee, callParamBase, locals, pResult,
            [this, cal](const uint8_t* args, uint32_t argc, uint8_t* ret) {
                return m_pHostFunctions->Call(*cal, args, argc, ret);
            });
}

//--- scheduler-facing natives of the blocking protocol (v11) -----------
//The park/wake/context/work entries ride this protocol: parkForIo
//arms the context, FinishBlockingNative's ioParkPending catch performs
//the unwind, and wakeIoWaiters/currentContextId/submitWork stay
//callable from GIL-free worker threads.

int VmExecutor::NativeParkForIo(NativeHost* self, int fd, unsigned events,
    long long deadlineMs, int hasDeadline) {
    VmExecutor* e = Wrap(self)->executor;
    //Entered from a blocking-channel native: the protocol released the
    //GIL around invoke, so this guard re-takes it (R7 contract).
    GilEnsureGuard gil(*e);
    VmScheduler* sched = e->m_spScheduler.get();
    const int selfId = sched->CurrentContextId();
    ExecutionContext* ctx = sched->FindMutable(selfId);
    //v0.17.2: cancellation wins over a readiness retry — answer 2 so
    //the native cleans up without touching the fd again.
    if (ctx && ctx->ioParkCancelled) {
        ctx->ioParkCancelled = false;
        ctx->ioParkArmed = false;
        ctx->ioResumePending = false;
        ctx->ioAbortedForCancel = true;
        return 2;
    }
    //Re-entry after wake: WakeForIo armed this context; clear the flag
    //and answer 1 so the native retries its syscall.
    if (ctx && ctx->ioParkArmed) {
        ctx->ioParkArmed = false;
        ctx->ioResumePending = false;
        return 1;
    }
    if (!ctx)
        return 0;                        //embed path: nothing to park
    //v0.17.2: a stale resume flag would make a later cancel look like a
    //pending resume; clear it on every first entry.
    ctx->ioResumePending = false;
    //First entry: a park needs a carrier to release (same gate as the
    //intrinsic RequestPark path; throws before any state mutation —
    //the complete-or-park invariant).
    e->EnsureSuspensionAllowed();
    const bool has = hasDeadline != 0 && deadlineMs > 0;
    //No fd and no deadline: no readiness source and nothing to expire
    //— parking would hang with no possible wake. Answer ready instead
    //(the caller's wait is a programming error, not a deadlock;
    //final review M14).
    if (fd < 0 && !has)
        return 1;
    const std::chrono::steady_clock::time_point deadline{
        std::chrono::milliseconds(deadlineMs)};
    sched->ParkForIo(selfId, fd, events, deadline, has);
    //FinishBlockingNative sees the flag and unwinds with ParkSignal(Io)
    //instead of restoring frames: the carrier parks this context, and
    //the wake re-executes this CallNative with the same staged
    //arguments (R7).
    ctx->ioParkPending = true;
    return 0;
}

void VmExecutor::NativeWakeIoWaiters(NativeHost* self, int fd) {
    VmExecutor* e = Wrap(self)->executor;
    //R13: callable without the GIL (a worker thread closing a socket);
    //the scheduler method takes the lock internally.
    e->m_spScheduler->WakeIoWaitersForFd(fd);
}

int VmExecutor::NativeCurrentContextId(NativeHost* self) {
    VmExecutor* e = Wrap(self)->executor;
    //R14: the carrier-slot read needs no GIL. Stable across the park/
    //re-entry window: the re-executed CallNative re-dispatches on the
    //same context. -1 outside a blocking-channel native.
    return e->m_spScheduler->CurrentContextId();
}

int VmExecutor::NativeSubmitWork(NativeHost* self, void (*fn)(void*),
    void* arg, int ackFd, int priority) {
    VmExecutor* e = Wrap(self)->executor;
    //r1 note 4: the pool queue lock is independent of the GIL, so a
    //submit from a GIL-free blocking native (or a worker) is safe.
    return e->m_spScheduler->SubmitWork(fn, arg, ackFd, priority);
}

} // namespace nlang
