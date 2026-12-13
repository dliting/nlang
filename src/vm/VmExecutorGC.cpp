/*---
    VmExecutorGC.cpp — 垃圾回收（安全点会合＋标记阶段）
    从 VmExecutor.cpp 抽取（2026-09-26 可维护性重构，零行为变化）；
    容器元素追踪臂在 VmExecutorGCContainers.cpp（2026-10-20 拆出）；
    帧根扫描三件套在 VmExecutorGCRoots.cpp（2026-10-20 K2 slice 5 拆出）；
    清扫与释放族在 VmExecutorGCSweep.cpp（2026-10-24 K7 拆出）。
---*/
#include "VmExecutor.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <mutex>
#include <stdexcept>

namespace nlang {

//GC implementation.

//K7 sites 2/8: the real multiparty rendezvous. Poll gate: only windows
//at or below the innermost participation root poll (a window that flipped
//this thread's executing bit ON: carrier dispatch = depth 0, host
//outermost bridge entry, blocking-native callback re-entry). A raw
//"depth > 0" gate would silence host-outermost runs forever — they
//execute at depth >= 1 — and strand every stop that snapshots them
//executing. The generation guard ejects zombie carriers mid-bytecode
//(K6 excluded that shape by holding the GIL across every window).
//GIL-holding callers (spawn tail inside an intrinsic's store guard,
//guarded function entries) hand the lock off for the WHOLE sequence:
//the rendezvous contract parks on the cv holding no global lock; the
//elected collector reacquires the GIL only after the rendezvous
//completes (CollectAndComplete's GIL-before-gate order), and the
//epilogue touches no domain lock — only leaf arms (the quiescence
//gate, the root-registry iterations) plus one scheduler-domain guard
//(the registry scan).
void VmExecutor::CheckGCSafepoint() {
    if (m_spScheduler->CarrierRunGenerationStale())
        throw ShutdownSignal();   //zombie carrier from a torn-down run
    if (NestDepth() > GcPollRootDepth())
        return;   //suppressed above the innermost participation root —
                  //the window below polls on its own backedges
    GilHandoffScope handoff(*this);   //no-op unless the caller holds the GIL
    GcWorldStop& stop = m_spScheduler->GcStop();
    if (stop.StopInFlight()) {                  //somebody else initiated
        if (!stop.EndExecuting()) {             //Rule B: arrive, not last
            ++m_gcRendezvousParks;
            stop.WaitForCompletion();
            stop.BeginExecuting();   //Rule A — never under the global lock
        } else {
            CollectAndReenter(stop);   //K8: quiescence-gated collection
        }
        return;
    }
    if (!GcPressureExceeded())
        return;
    if (stop.InitiateAndArrive()) {
        //I'm (already) the last arriver. InitiateAndArrive flipped this
        //thread's executing bit off for the stop; bytecode continues
        //after the collection, so re-enter the denominator inside
        //CollectAndReenter.
        CollectAndReenter(stop);
    } else {
        ++m_gcRendezvousParks;
        stop.WaitForCompletion();
        stop.BeginExecuting();
    }
}

//The elected last arriver's collection plus its protocol tail: the
//caller's executing bit was flipped off by its arrival, so bytecode
//continuing afterwards must re-enter the denominator (BeginExecuting
//cannot block here — the stop completed — and no global lock is held:
//the safepoint's handoff released the GIL, and the epilogue released
//its own GIL and native-creator-gate holds on return). If the
//collection throws, the re-entry still runs
//BEFORE the unwind continues: a window teardown that parks would call
//EndExecuting on an already-off bit (protocol tripwire), and skipping
//it leaves this thread outside the denominator mid-bytecode. The
//completion guard inside CollectAndComplete already completed the
//epoch, so the re-open cannot race a collector.
void VmExecutor::CollectAndReenter(GcWorldStop& stop) {
    try {
        CollectAndComplete();
    } catch (...) {
        stop.BeginExecuting();
        throw;
    }
    stop.BeginExecuting();   //Rule A — never under the global lock
}

//K8 site 2 (Task 5): the last arriver's epilogue. The quiescence gate
//comes first: AssertAllArrived pins the constructive fact that every
//snapshot member is parked (no window can re-open mid-collection —
//Rule A waits out the epoch — so no bytecode and no store allocation
//can run; the mark and sweep arms touch the stores without any domain
//lock). The collector then takes the GIL and the exclusive
//native-creator gate, in that order: creation callbacks wait for the GIL
//before the gate, so a collector taking the gate first would hold it
//while the mark scans waited for a GIL a parked-at-the-gate creator
//holds — an ABBA deadlock (v0.13.6 review C1). The collector's GIL
//acquisition cannot cycle: parked members hold no GIL (the
//handoff released it), and a creation callback that does hold it never
//waits on this stop while holding it (safepoint polls hand the GIL
//off before waiting). Holding the GIL across the collection makes
//the mark scans' own GilEnsureGuards nest as no-ops. The scheduler
//registry scan keeps the scheduler domain (timer-thread state flips
//— MarkSchedulerRoots), and the two root registries iterate under
//their leaf mutex (their mutators — blocking-native arms, host
//threads — sit outside the rendezvous denominator). Completion is
//RAII (the K7 plan's deferred robustness item): every other snapshot
//member is parked on this epoch, so an exception escaping the
//collection (mark worklist bad_alloc, the injected test failure)
//must still complete it before unwinding — otherwise the waiters
//strand forever. An interrupted sweep only leaks free slots until
//the retry (the pressure flag below never cleared), never
//double-pushes. On the normal path the guard's destructor completes
//AFTER the pressure-flag clear, so every joiner wakes to a cleared
//flag — no collection storm.
void VmExecutor::CollectAndComplete() {
    m_spScheduler->GcStop().AssertAllArrived();
    struct CompletionFirstGuard {
        GcWorldStop& stop;
        ~CompletionFirstGuard() { stop.Complete(); }
    };
    CompletionFirstGuard completeFirst{m_spScheduler->GcStop()};
    if (m_gcThrowOnceForTests.exchange(false, std::memory_order_relaxed))
        throw std::runtime_error("injected collection failure");
    //C1 lock order (see VmExecutor.h): GIL before native-creator gate.
    //The mark scans retake the GIL internally; taking the gate first
    //would leave the collector gate-while-waiting-GIL against creators
    //that are GIL-while-waiting-gate (the gate-gap seam turned that
    //into a hang). This acquisition cannot cycle: the safepoint's
    //handoff released the GIL for every parked rendezvous member,
    //and a GIL holder outside the denominator (a creation callback)
    //hands the GIL off before any safepoint wait, so it never waits
    //on this collection while holding it.
    GilEnsureGuard collectorGil(*this);
    //Native-creator gate (see VmExecutor.h): out-of-denominator creators
    //— blocking-native callbacks, host bridge — allocate across their
    //own creation+root spans, invisible to the quiescence gate above.
    //Holding the gate exclusively here keeps a collection and such a
    //creation mutually exclusive: the creator's root lands before the sweep
    //or the sweep waits for it. Creators share the gate among
    //themselves — only the collection relation needs exclusion.
    std::unique_lock<std::shared_mutex> creationGate(m_nativeAllocGate);
    //C1 seam (test-only): sleep inside the exclusive gate so a
    //GIL-holding creation callback deterministically blocks here — the
    //lock-order window the pin exercises. Unarmed in production.
    const int gateGapMs =
        m_collectGateGapTimesForTests.load(std::memory_order_relaxed) > 0
            ? m_collectGateGapMsForTests.load(std::memory_order_relaxed) : 0;
    if (gateGapMs > 0) {
        m_collectGateGapTimesForTests.fetch_sub(1, std::memory_order_relaxed);
        std::this_thread::sleep_for(std::chrono::milliseconds(gateGapMs));
    }
    CollectGarbage();
    m_gcPressure.store(false, std::memory_order_release);
}

//K7 site 2: the allocation sites' trigger store (every caller holds the
//GIL — the store-size reads are safe there; the backedge poll only
//loads the flag).
void VmExecutor::NoteGcPressure() {
    m_gcPressure.store(
        m_structHeap.size() > m_gcThreshold
            || m_stringObjs.size() > m_strGcThreshold,
        std::memory_order_release);
}

bool VmExecutor::GcPressureExceeded() const {
    return m_gcPressure.load(std::memory_order_acquire);
}

void VmExecutor::CollectGarbage() {
    ++m_gcCollections;   //K6 D7: per-run collection count
    MarkPhase();
    SweepPhase();
    //String sweep runs after the heap sweep, with marking completed for
    //both stores (one mark phase fills both bit vectors).
    SweepStrings();
}

//2026-09-26 maintainability split: MarkPhase was a 233-line method; the
//root scans and per-kind trace arms below are its decomposition (bodies
//verbatim modulo the extracted mark+enqueue step and guard-to-early-return
//conversions at the arm heads). PushMarked is that shared final step.
void VmExecutor::PushMarked(int32_t idx, std::vector<int32_t>& worklist) {
    m_markBits[idx] = true;
    worklist.push_back(idx);
}

void VmExecutor::MarkPhase() {
    m_markBits.assign(m_structHeap.size(), false);
    m_strMarkBits.assign(m_stringObjs.size(), false);
    //Identify root references from all call frames and push to worklist.
    //K7 site 10: the registry arm covers every registered thread's
    //published evaluation stack — all quiescent by the rendezvous
    //guarantee (arrived threads block in WaitForCompletion; others can
    //only touch their stack again through BeginExecuting's Rule A gate).
    //K8 Task 7: both frame-root arms and the transfer-freeze bracket
    //live in ScanFrameRootSurfaces (see its invariant comment).
    std::vector<int32_t> worklist;
    ScanFrameRootSurfaces(worklist);
    //K2 slice 4 (§2.5): staged blocking-native cells (argument copies,
    //return slot) and callback-created handles — roots for as long as
    //their carrier's GIL is away.
    MarkNativeCallRoots(worklist);
    MarkHostRoots(worklist);
    //v0.12.6 Task 9: static-slot cells (class statics, interface runtime
    //constants, static locals) — module-lifetime roots.
    MarkStaticSlotRoots(worklist);
    //Iteratively trace references until worklist is empty.
    while (!worklist.empty()) {
        int32_t idx = worklist.back();
        worklist.pop_back();
        if (m_slotKinds[idx] == RTK_Func) {
            MarkFuncReceiver(idx, worklist);
        } else if (m_slotKinds[idx] == RTK_Boxed) {
            MarkBoxedPayload(idx, worklist);
        } else if (m_slotKinds[idx] == RTK_Class) {
            MarkClassFields(idx, worklist);
            MarkListElements(idx, worklist);
            MarkDictEntries(idx, worklist);
            MarkChannelElements(idx, worklist);
        } else if (m_slotKinds[idx] == RTK_Struct) {
            MarkStructFields(idx, worklist);
        } else if (m_slotKinds[idx] == RTK_Array) {
            MarkArrayElements(idx, worklist);
        } else if (m_slotKinds[idx] == RTK_ArrayView) {
            MarkArrayViewTarget(idx, worklist);
        }
    }
}

//K8 Task 7: the two frame-root arms run as ONE critical section
//against frame-ownership transfers. A context's frames sit on
//exactly one of two scan surfaces — the owning carrier slot's
//published vector (arm 1) or the registry ctx->frames (arm 2) —
//and every transfer between them (ParkContextFrames, RunContext-
//Window's restore, the blocking-native steal/restore pair) runs
//under the scheduler lock. Bracketing BOTH arms with that lock
//makes the pair indivisible: a stack parked after arm 1 is still
//in ctx->frames for arm 2, and a stack restored before arm 2 was
//already scanned from its slot by arm 1. Without the bracket a
//restore slipped between the arms escaped both scans — a parked
//recv's delivered handle then swept while its only anchor was in
//flight (the conc_waitgroup ASan flake). Scheduler→gcStop-leaf is
//the one legal order, so the nested leaf lock is fine, and
//MarkSchedulerRoots' own guard nests as a no-op.
void VmExecutor::ScanFrameRootSurfaces(std::vector<int32_t>& worklist) {
    VmScheduler::GilEnsureGuard rootScanTransferFreeze(*m_spScheduler);
    std::vector<std::pair<const uint8_t*, const uint8_t*>> frameRanges;
    m_spScheduler->GcStop().ScanRegisteredStacks(
        [&worklist, &frameRanges, this](std::vector<CallFrame>& stack) {
            for (CallFrame& frame : stack) {
                MarkFrameLocals(frame, worklist);
                MarkFrameResult(frame, worklist);
                MarkFrameBand(frame, worklist);
                MarkFrameDeferred(frame, worklist);
                const uint8_t* b = frame.localsBuf.data();
                frameRanges.emplace_back(b, b + frame.localsBuf.size());
            }
        });
    MarkSchedulerRoots(worklist);
    for (size_t ci = 0; ci < m_spScheduler->ContextCount(); ++ci) {
        const ExecutionContext* ctx = m_spScheduler->Find(
            static_cast<int>(ci));
        if (!ctx)
            continue;
        for (const CallFrame& frame : ctx->frames) {
            const uint8_t* b = frame.localsBuf.data();
            frameRanges.emplace_back(b, b + frame.localsBuf.size());
        }
    }
    AuditWaiterDestinationRanges(frameRanges);
}

//Extension point ③: host-registered roots (host-held reference Values).

//Root scan: one frame's result cell (same string-handle split as the
//locals scan above). FrameResultCell resolves the threading model
//(external C++ cell for root/toString/host windows, caller-frame slot
//for call-pushed frames); a null cell means the frame carries no
//result destination (defensive — never armed today).
void VmExecutor::MarkFrameResult(const CallFrame& frame,
                                 std::vector<int32_t>& worklist) {
    uint8_t* resultCell = FrameResultCell(frame);
    if (!resultCell)
        return;
    uint8_t retKind = frame.func->returnTypeKind;
    int32_t val;
    std::memcpy(&val, resultCell, sizeof(val));
    //String return slot: same handle-not-heap-index split as locals.
    //Deliberately conservative (adjudicated over-mark, spec D6
    //note): a pResult-resident string is also reachable from the
    //callee's own roots, so no source shape can pin this face red.
    //Kept as defense in depth — do not "tighten" it into an
    //under-mark.
    if (retKind == RTK_String) {
        MarkString(val);
    } else if (retKind == RTK_Class || retKind == RTK_Struct
        || retKind == RTK_Array || retKind == RTK_Func
        || retKind == RTK_Byref) {
        //v0.13.9 phase ③: an &-return cell holds the byref pair — the
        //low half IS the base record handle (MarkContextResultCell's
        //same split).
        if (val > 0 && static_cast<size_t>(val) < m_slotKinds.size()
            && !m_markBits[val]) {
            PushMarked(val, worklist);
        }
    }
}

//Phase 13: trace the captured receiver (slot[1]) of a bound
//handle; slot[0] is a function/name index, not a heap slot.
void VmExecutor::MarkFuncReceiver(int32_t idx,
                                  std::vector<int32_t>& worklist) {
    int32_t thisIdx = m_structHeap[idx][1];
    if (thisIdx > 0
        && static_cast<size_t>(thisIdx) < m_slotKinds.size()
        && m_slotKinds[static_cast<size_t>(thisIdx)] == RTK_Class
        && !m_markBits[static_cast<size_t>(thisIdx)]) {
        PushMarked(thisIdx, worklist);
    }
}

//v0.12.7: a view record owns no payload — element tracing stays on the
//owned record's own mark arm. The view's single reference edge is its
//target cell; keeping the target reachable is exactly what keeps the
//elements alive (reachability composes: view -> target -> elements).
//The tail read carries ArrayPayloadBase's rank guard (a tail reader on
//a corrupted record must not walk past it).
void VmExecutor::MarkArrayViewTarget(int32_t idx,
                                     std::vector<int32_t>& worklist) {
    const int32_t viewRank = m_structHeap[static_cast<size_t>(idx)][2];
    if (viewRank < 1 || viewRank > kMaxArrayRank)
        throw std::runtime_error(
            "NLang VM: corrupt view record (rank out of range)");
    const int32_t targetIdx = m_structHeap[static_cast<size_t>(idx)]
        [ArrayViewTargetCell(static_cast<uint8_t>(viewRank))];
    if (targetIdx > 0
        && static_cast<size_t>(targetIdx) < m_slotKinds.size()
        && m_slotKinds[static_cast<size_t>(targetIdx)] == RTK_Array
        && !m_markBits[static_cast<size_t>(targetIdx)]) {
        PushMarked(targetIdx, worklist);
    }
}

} // namespace nlang
