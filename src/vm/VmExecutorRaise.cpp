/*---
    VmExecutorRaise.cpp — exception raising and backtrace
    formatting: FormatBacktrace/FormatBacktraceFrame plus the
    RaiseNlangException/BuildNlangException raise family and the
    RaiseAbstractMethodError corruption raiser (0.13.1c, ported
    beside the family at the merge).
    Split out of VmExecutor.cpp (2026-11-12 source-size split,
    zero behavior change).
---*/
#include "VmExecutor.h"
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

namespace nlang {

std::string VmExecutor::FormatBacktrace() const {
    std::string out;
    std::string moduleName = m_currModule ? m_currModule->name : "<module>";
    //UnwindFrames() is innermost-first (innermost's destructor ran first).
    //v0.8.5: each frame names ITS compiled translation unit, not the
    //current module (single-file builds only looked right by accident).
    for (const auto& f : UnwindFrames())
        out += "  at "
            + FormatBacktraceFrame(f.funcName, f.sourceFile, f.line,
                                   moduleName)
            + "\n";
    return out;
}

//v0.8.5: see the header. std::string concatenation, not snprintf: paths
//on Windows exceed no buffer and need no truncation policy.
std::string FormatBacktraceFrame(const std::string& funcName,
    const std::string& file, uint32_t line,
    const std::string& fallbackModule) {
    //Legacy spelling: "<module>.n" — the fallback owns the suffix so
    //callers pass the bare module name.
    const std::string loc = !file.empty() ? file : fallbackModule + ".n";
    return funcName + " (" + loc + ":"
        + (line != 0 ? std::to_string(line) : std::string("?")) + ")";
}
//Phase 9d: build a fresh Exception instance of the requested subclass,
//populate message + backtrace, then throw NLangThrow to unwind to the
//nearest catch handler (or top-level if none).
[[noreturn]] void VmExecutor::RaiseNlangException(int16_t classIdx,
                                                   const std::string& msg) {
    //K8: the exception build self-locks (one Container section); the
    //guard stays for FireOnThrow — the throw-site checkpoint takes the
    //scheduler domain lock (same family as OpThrow/OpRethrow).
    GilEnsureGuard g(*this);
    //v0.13.6 I1: the creation+root span crosses the native-creator gate. A
    //raiser parked in a blocking native (or a host thread through the
    //bridge) builds the exception graph OUTSIDE the rendezvous
    //denominator, so an elected collection could sweep the fresh slots
    //between the creations and the root push — the same race the gate
    //closes for strings and arrays (see VmExecutor.h). The gate scope
    //must cover the whole graph (instance, message, backtrace): the
    //earlier handles only become durable at the single root push at
    //the end, so a collection slipping in between two creation calls with
    //the gate released would sweep them (review I2). The root push
    //itself registers only inside a blocking-native section; an
    //on-carrier raise keeps the bare handle, where the quiescence
    //contract already covers the span.
    int32_t heapIdx = 0;
    {
        NativeCreationGate creationGate(*this);
        heapIdx = BuildNlangException(classIdx, msg);
        RootCreatedNativeHandle(heapIdx);
    }
    //v0.13.6 I1 white-box seam: when armed, pause after the creation and let
    //real collections run against the raised exception before it reaches
    //a durable holder (the production window is the GIL gap on the
    //unwind path, so the pause drops the GIL through a handoff scope —
    //sleeping under the GIL would freeze the collectors this seam must
    //exercise and stall against an elected one mid-collection). After
    //the pause the seam scans the native-call root registry for the value-form
    //entry RootCreatedNativeHandle pushes for heapIdx. Presence is the
    //rooting contract itself and is GC-timing-independent, which survival
    //checking is not: the threshold backoff decides whether any
    //collection fires inside the window at all, and a resident root can
    //keep unrooted exception objects alive through value aliasing
    //(v0.13.6 review I1 forensics). Production never arms this knob.
    const int gapMs = m_creationRootGapMs.load(std::memory_order_relaxed);
    if (gapMs > 0) {
        {
            GilHandoffScope gapWindow(*this);
            std::this_thread::sleep_for(std::chrono::milliseconds(gapMs));
        }
        bool rooted = false;
        std::lock_guard<std::mutex> rg(m_rootRegistryMutex);
        for (const NativeCallRoot& r : m_nativeCallRoots) {
            if (!r.cells && r.value == heapIdx) {
                rooted = true;
                break;
            }
        }
        m_lastRaiseCreatedRootedForTests = rooted;
    }
    //Debugger checkpoint at the throw site, before unwinding starts
    //(the full NLang stack is still alive).
    FireOnThrow(heapIdx);
    //v0.12.4 D8: route the report through ThrownMessageOf so VM-raised
    //failures print the same "<Type>: <message>" top line as user
    //throws (the old raw msg lost the type name).
    throw NLangThrow(heapIdx, ThrownMessageOf(heapIdx, msg.c_str()));
}

//K2 slice 4: the building half of RaiseNlangException, split out so
//NativeRaiseException can root the fresh object before throwing —
//between the throw and the blocking arm's catch the GIL is away (the
//unwinding callback guard releases it), and a GC on another carrier
//must not sweep the in-flight exception.
int32_t VmExecutor::BuildNlangException(int16_t classIdx,
                                         const std::string& msg) {
    //K8: single Container-domain lock (the backtrace List slot); allocations and creations are forward.
    DomainGuard g(m_domainLocks, DomainId::Container);
    if (classIdx < 0)
        throw std::runtime_error("NLang VM: exception class not registered");
    int32_t heapIdx = AllocClassOnHeap(static_cast<uint16_t>(classIdx));

    //cell[1] = message. Create a string object, store its handle.
    //Do NOT hold a reference to m_structHeap[heapIdx] across the List
    //allocation below — AllocClassOnHeap may push_back to m_structHeap and
    //invalidate the reference (vector resize).
    int32_t msgHandle = CreateNewString(msg);
    m_structHeap[static_cast<size_t>(heapIdx)][1] = msgHandle;

    //cell[5] = cause (v0.12.4 D7): VM-raised exceptions wrap nothing,
    //so the field is explicitly null — never rely on allocation zeroing.
    m_structHeap[static_cast<size_t>(heapIdx)][5] = 0;

    //cell[3] = backtrace (field 1 under the uniform 2-cell stride):
    //one boxed frame string per active call entry, innermost-first
    //(CreateBacktraceList lives with the exception-formatting family in
    //VmExecutorOpsControl.cpp).
    int32_t listHeapIdx = CreateBacktraceList();
    //Now write listHeapIdx to cell[3] of the Exception. Safe because no
    //further allocations happen before the throw.
    if (listHeapIdx > 0)
        m_structHeap[static_cast<size_t>(heapIdx)][3] = listHeapIdx;
    //v0.17.4: cell[7] suppressed empty list; v0.17.5: cell[9] async.
    int32_t supHeapIdx = AllocClassOnHeap(
        static_cast<uint16_t>(m_listClassIdx));
    if (supHeapIdx > 0) {
        m_structHeap[static_cast<size_t>(supHeapIdx)][1] = AllocListHandle();
        m_structHeap[static_cast<size_t>(heapIdx)][7] = supHeapIdx;
    }
    int32_t asyncHeap = AllocClassOnHeap(
        static_cast<uint16_t>(m_listClassIdx));
    if (asyncHeap > 0) {
        m_structHeap[static_cast<size_t>(asyncHeap)][1] = AllocListHandle();
        m_structHeap[static_cast<size_t>(heapIdx)][9] = asyncHeap;
    }
    return heapIdx;
}

//v0.17.1: build the Cancelled object at the target's own entry. Layout
//matches the Cancelled ctor: cell[1]=message, cell[3]=backtrace,
//cell[5]=cause(null), cell[7]=suppressed, cell[9]=reason.
int32_t VmExecutor::BuildCancelled(const std::string& reason) {
    DomainGuard g(m_domainLocks, DomainId::Container);
    if (m_cancelledClassIdx < 0)
        throw std::runtime_error("NLang VM: Cancelled class not registered");
    int32_t heapIdx = AllocClassOnHeap(
        static_cast<uint16_t>(m_cancelledClassIdx));
    int32_t msgHandle = CreateNewString("task cancelled");
    int32_t reasonHandle = CreateNewString(reason);
    m_structHeap[static_cast<size_t>(heapIdx)][1] = msgHandle;
    m_structHeap[static_cast<size_t>(heapIdx)][5] = 0;
    m_structHeap[static_cast<size_t>(heapIdx)][11] = reasonHandle;
    int32_t listHeapIdx = CreateBacktraceList();
    if (listHeapIdx > 0)
        m_structHeap[static_cast<size_t>(heapIdx)][3] = listHeapIdx;
    int32_t supHeapIdx = AllocClassOnHeap(
        static_cast<uint16_t>(m_listClassIdx));
    if (supHeapIdx > 0) {
        m_structHeap[static_cast<size_t>(supHeapIdx)][1] = AllocListHandle();
        m_structHeap[static_cast<size_t>(heapIdx)][7] = supHeapIdx;
    }
    int32_t asyncHeap = AllocClassOnHeap(
        static_cast<uint16_t>(m_listClassIdx));
    if (asyncHeap > 0) {
        m_structHeap[static_cast<size_t>(asyncHeap)][1] = AllocListHandle();
        m_structHeap[static_cast<size_t>(heapIdx)][9] = asyncHeap;
    }
    return heapIdx;
}

//v0.17.1: one-shot delivery at entry/back-edge. Nested evaluation
//windows (toString, host bridge, `when`) never deliver — the inner VM
//operation is not a task step; the outer safe point delivers after the
//window retires.
void VmExecutor::DeliverCancelledIfPending() {
    const int id = m_spScheduler->CurrentContextId();
    if (id < 0)
        return;
    if (m_spScheduler->CarrierNestDepthRef() > 0)
        return;
    const ExecutionContext* ctx = m_spScheduler->Find(id);
    if (!ctx || !ctx->cancelRequested || ctx->cancelDelivered
        || ctx->cancelMaskDepth > 0)
        return;
    //v0.17.2: a committed handoff returns to script before cancellation;
    //its waker (or the recheck) armed this flag. Consume it once without
    //marking the sticky request delivered.
    if (ctx->suppressCancelOnce) {
        m_spScheduler->FindMutable(id)->suppressCancelOnce = false;
        return;
    }
    const std::string reason = ctx->cancelReason;
    m_spScheduler->MarkCancelDelivered(id);
    const int32_t excIdx = BuildCancelled(reason);
    m_spScheduler->SetCancelException(id, excIdx);
    throw NLangThrow(excIdx,
                     ThrownMessageOf(excIdx, "NLang VM: task cancelled"));
}

bool VmExecutor::MainCancelled() {
    const ExecutionContext* ctx
        = m_spScheduler->Find(VmScheduler::kMainThreadId);
    return ctx && ctx->state == ContextState::Cancelled;
}

//v0.13.23 Task 9 (D-1): the first-throw backtrace capture shared by
//OP_Throw/OP_Rethrow — shot once on the first throw, never re-shot. The
//Exception ctor intrinsic initializes cell[3] to a live but EMPTY List
//(the usable-empty contract), so "empty" is an empty list or the 0 a
//List-less artifact build leaves behind. The Container-domain lock is
//CreateBacktraceList's caller contract (the BuildNlangException K8
//shape); OP_Throw/OP_Rethrow already hold the store lock, so the lock
//nesting matches the raise path's exactly.
void VmExecutor::CaptureBacktraceOnFirstThrow(int32_t excHeapIdx) {
    if (excHeapIdx <= 0
        || static_cast<size_t>(excHeapIdx) >= m_structHeap.size()
        || m_structHeap[static_cast<size_t>(excHeapIdx)].size() <= 3)
        return;   //malformed or non-exception-shaped: nothing to write
    const int32_t bt =
        m_structHeap[static_cast<size_t>(excHeapIdx)][3];
    if (bt > 0 && static_cast<size_t>(bt) < m_structHeap.size()
        && m_slotKinds[static_cast<size_t>(bt)] == RTK_Class) {
        const int32_t handle = m_structHeap[static_cast<size_t>(bt)][1];
        if (handle >= 1 && static_cast<size_t>(handle) <= m_listStore.size()
            && !m_listStore[static_cast<size_t>(handle) - 1]
                  .elements.empty())
            return;   //already shot: rethrows keep the first snapshot
    }
    DomainGuard dg(m_domainLocks, DomainId::Container);
    const int32_t listHeapIdx = CreateBacktraceList();
    //CreateBacktraceList may grow m_structHeap (vector reallocation) —
    //write through the index, never a held reference.
    if (listHeapIdx > 0)
        m_structHeap[static_cast<size_t>(excHeapIdx)][3] = listHeapIdx;
}

//0.13.1c: a name-based dispatch landing on an abstract record means the
//artifact escaped the compiler's instantiation gate (third-party
//producer or tampering) — the record has no bytecode to run. Same
//corruption family as "method not found", named distinctly.
[[noreturn]] void VmExecutor::RaiseAbstractMethodError(
    const std::string& methodName) const {
    throw std::runtime_error("NLang VM: abstract method \"" + methodName
        + "\" has no implementation.");
}

//v0.13.23 Task 5: cause-chain walks shared by the replacement junction
//(VmExecutorOpsUnwind.cpp) and the unit tests (raw cell heap). Cell
//layout: cause slot is [5] (D7); heap idx 0 or below = chain end;
//malformed or out-of-range cells end the walk as a miss / no-op. The
//hop cap bounds the walk even on cycles closed by the shared-tail
//append (see kMaxCauseChainWalk in VmExecutor.h).
namespace {

template <class Heap>
bool CauseChainContainsImpl(const Heap& heap, int32_t fromHead,
                            int32_t target) {
    int32_t cur = fromHead;
    for (uint32_t hops = 0; cur > 0 && hops < kMaxCauseChainWalk; ++hops) {
        //Inclusive start: a chain always contains its own head (the
        //identity form of the guard).
        if (cur == target)
            return true;
        if (static_cast<size_t>(cur) >= heap.size())
            return false;
        const auto& cell = heap[static_cast<size_t>(cur)];
        if (cell.size() <= 5)
            return false;   //not exception-shaped: chain ends here
        cur = cell[5];
    }
    return false;   //null end, or cap hit without a hit
}

template <class Heap>
void AppendCauseChainTailImpl(Heap& heap, int32_t newerHead,
                              int32_t older) {
    if (newerHead <= 0 || older <= 0)
        return;
    int32_t cur = newerHead;
    for (uint32_t hops = 0; cur > 0 && hops < kMaxCauseChainWalk; ++hops) {
        if (static_cast<size_t>(cur) >= heap.size())
            return;
        auto& cell = heap[static_cast<size_t>(cur)];
        if (cell.size() <= 5)
            return;
        if (cell[5] <= 0) {
            cell[5] = older;   //terminal cell reached: hang older below
            return;
        }
        cur = cell[5];
    }
    //Cap hit (cyclic newer-chain) or malformed cell: skip the write
    //rather than corrupting the cycle.
}

} // namespace

bool CauseChainContains(const ChunkedArray<std::vector<int32_t>>& heap,
                        int32_t fromHead, int32_t target) {
    return CauseChainContainsImpl(heap, fromHead, target);
}

bool CauseChainContains(const std::vector<std::vector<int32_t>>& heap,
                        int32_t fromHead, int32_t target) {
    return CauseChainContainsImpl(heap, fromHead, target);
}

void AppendCauseChainTail(ChunkedArray<std::vector<int32_t>>& heap,
                          int32_t newerHead, int32_t older) {
    AppendCauseChainTailImpl(heap, newerHead, older);
}

void AppendCauseChainTail(std::vector<std::vector<int32_t>>& heap,
                          int32_t newerHead, int32_t older) {
    AppendCauseChainTailImpl(heap, newerHead, older);
}

} // namespace nlang
