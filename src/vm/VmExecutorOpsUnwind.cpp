/*---
    VmExecutorOpsUnwind.cpp — v0.13.23 Task 5: the unwinding handler
    search — candidate clause walk (with crossed-statement exclusions),
    the crossed-block deferred-chain legs (arm/dispatch/retire), the
    cause-linked replacement junction with the bidirectional cycle
    guard, and the f14b finally linking hook. Split from the RunFrames
    search loop (file-budget precedent of the VmExecutorOpsDefer.cpp
    sibling).
---*/
#include "VmExecutor.h"
#include <nlang/runtime/StackDump.h>   //NLANG_ASSERT
#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

namespace nlang {

namespace {

//The (func, startPc, endPc) triple identifies one clause group: every
//catch clause of one try statement shares the entry pair (EmitTryCatch-
//Clauses), and the entry pair is what the crossed-statement fact is
//keyed on (spec ②).
bool IsExcludedGroup(
        const std::vector<CallFrame::ExclusionEntry>& exclusions,
        const CompiledFunction& func, uint32_t startPc, uint32_t endPc) {
    for (const auto& e : exclusions)
        if (e.func == &func && e.startPc == startPc && e.endPc == endPc)
            return true;
    return false;
}

} // namespace

const TryBlock* VmExecutor::FindCatchCandidate(
        const CompiledFunction& func, int32_t excHeapIdx, uint32_t pc,
        const std::vector<CallFrame::ExclusionEntry>& exclusions) {
    //Declaration order, first match wins: the emitter writes nested
    //try statements' entries before the enclosing one's, so the scan
    //is innermost-first (JVM exception-table ordering, oss reference
    //temp/v23/oss_reference.md §JVM).
    for (const auto& tb : func.tryBlocks) {
        if (pc < tb.startPc || pc >= tb.endPc)
            continue;
        if (IsExcludedGroup(exclusions, func, tb.startPc, tb.endPc))
            continue;
        if (tb.exceptionClassIdx != 0xFFFF
            && !IsInstanceOrSubclass(excHeapIdx, tb.exceptionClassIdx))
            continue;
        return &tb;
    }
    return nullptr;
}

void VmExecutor::EnterCatchHandler(CallFrame& frame, int32_t excHeapIdx,
                                   const TryBlock& tb) {
    //Bind the catch var (the runtime write the emitter's slot contract
    //promises), push the handler exception (for throw;), and clear the
    //unwind records so a later throw's backtrace starts fresh.
    std::memcpy(frame.localsBuf.data() + tb.catchLocalOff, &excHeapIdx,
                sizeof(int32_t));
    frame.handlerExcStack.push_back(excHeapIdx);
    UnwindFrames().clear();
    //f14b: the catch-all entry (exceptionClassIdx 0xFFFF) is only ever
    //emitted for the finally leg — record which exception this body is
    //running so a throw from a call inside the finally body links it
    //under the new propagator instead of losing it (the search visits
    //this frame below).
    if (tb.exceptionClassIdx == 0xFFFF)
        frame.finallyPendingExc = excHeapIdx;
    //The propagation that reached this handler is over: drop the
    //search state (its exclusions were per-propagation facts). The
    //normal block-exit drain state (deferDrainCount/deferResumePc/
    //blockChainMarks) stays untouched: it belongs to the block-exit
    //protocol and may arm a still-live outer block (the function-body
    //paragraph wraps the handler itself); a stale armed boundary is a
    //pending-completion record whose DeferDone return re-runs the
    //interrupted Exit, retiring the entries the unwound drain already
    //ran — strictly monotone (entries popped, marks popped, count
    //decremented each pass).
    frame.search = CallFrame::UnwindSearchState{};
    frame.pc = tb.handlerPc;
}

CallFrame::DeferredEntry* VmExecutor::FindCrossedDeferredEntry(
        CallFrame& frame, uint32_t pc, const TryBlock* pCand,
        size_t& outIdx) {
    //Crossed = the block region contains the search pc but not the
    //candidate handler: a block holding both is still executing (the
    //handler runs inside it), and its registrations belong to that
    //region's normal tail, not to this unwinding walk. No candidate
    //means every region containing pc is crossed (the walk is leaving
    //the frame).
    std::vector<std::pair<uint32_t, uint32_t>> crossed;
    for (const auto& db : frame.func->deferredBlocks) {
        if (pc < db.startPc || pc >= db.endPc)
            continue;
        if (pCand != nullptr
            && pCand->handlerPc >= db.startPc
            && pCand->handlerPc < db.endPc)
            continue;
        crossed.push_back({db.startPc, db.endPc});
    }
    //Innermost block first: wrapper regions are properly nested, so
    //descending startPc orders them inside-out (the Go d.sp frame
    //attribution in pc-region isomorphic form, oss reference §Go).
    std::sort(crossed.begin(), crossed.end(),
              [](const std::pair<uint32_t, uint32_t>& a,
                 const std::pair<uint32_t, uint32_t>& b) {
                  return a.first > b.first;
              });
    for (const auto& b : crossed)
        for (size_t i = frame.deferredChain.size(); i-- > 0; ) {
            CallFrame::DeferredEntry& entry = frame.deferredChain[i];
            //Chain back-to-front within a block (registration LIFO);
            //dispatched entries were already run (normal-exit drain
            //or an earlier arm) and stay in the chain only for GC
            //rooting until the frame retires them.
            if (!entry.dispatched
                && entry.tailPc >= b.first && entry.tailPc < b.second) {
                outIdx = i;
                return &entry;
            }
        }
    return nullptr;
}

void VmExecutor::ArmDeferredDrain(CallFrame& frame,
        CallFrame::DeferredEntry& entry, size_t entryIdx,
        int32_t excHeapIdx, uint32_t searchPc, const TryBlock* pCand) {
    entry.dispatched = true;
    //Restage the registration-time window exactly as the normal-exit
    //drain does (the tail copy's call opcode consumes it unchanged).
    if (!entry.cells.empty())
        std::memcpy(frame.localsBuf.data()
                + static_cast<size_t>(entry.slotBase) * kFrameSlotBytes,
            entry.cells.data(),
            entry.cells.size() * kFrameSlotBytes);
    frame.pc = entry.tailPc;    //dispatch resumes at the tail copy
    frame.search.inflightExcHeapIdx = excHeapIdx;  //GC root + discriminator
    frame.search.searchPc = searchPc;
    frame.search.drainActive = true;
    frame.search.drainEntryIdx = static_cast<int32_t>(entryIdx);
    //Replacement bookkeeping (spec ②): the clause groups the crossed
    //propagation actually walked past at searchPc — replay the
    //candidate scan's visited set, everything before the handler
    //pCand (a null pCand means the scan ran dry: every covering group
    //was crossed). The replacement exception must not re-enter those
    //statements' clauses (their regions already carried this
    //propagation), while the handler's own group — and, in the
    //cross-frame shape, everything — stays eligible. The finally leg
    //is never a crossed group: the finally body must still run for
    //the replacement exception (a finally leg covering searchPc would
    //have matched the scan and become pCand itself).
    frame.search.pendingExcl.clear();
    for (const auto& tb : frame.func->tryBlocks) {
        if (pCand != nullptr && &tb == pCand)
            break;
        if (searchPc < tb.startPc || searchPc >= tb.endPc)
            continue;
        if (tb.exceptionClassIdx == 0xFFFF)
            continue;   //finally leg: stays eligible
        CallFrame::ExclusionEntry pe;
        pe.func = frame.func;
        pe.startPc = tb.startPc;
        pe.endPc = tb.endPc;
        if (!IsExcludedGroup(frame.search.pendingExcl, *frame.func,
                             pe.startPc, pe.endPc))
            frame.search.pendingExcl.push_back(pe);
    }
}

void VmExecutor::LinkReplacementJunction(int32_t newer, int32_t older) {
    if (newer <= 0 || older <= 0 || newer == older)
        return;
    //Bidirectional cycle guard (spec: either containment hit means the
    //chains already intersect — replace only, no link; the identity
    //and ancestor forms both hit here, and the replaced chain retires
    //from the report because only the propagator's chain renders).
    if (CauseChainContains(m_structHeap, newer, older)
        || CauseChainContains(m_structHeap, older, newer))
        return;
    if (static_cast<size_t>(newer) >= m_structHeap.size())
        return;
    const auto& cell = m_structHeap[static_cast<size_t>(newer)];
    if (cell.size() <= 5)
        return;
    if (cell[5] > 0) {
        //The new propagator already carries its own cause chain: hang
        //the replaced exception under the chain tail (a shared node
        //then extends both wrappers' report chains — the append form).
        AppendCauseChainTail(m_structHeap, newer, older);
        return;
    }
    m_structHeap[static_cast<size_t>(newer)][5] = older;
}

CallFrame* VmExecutor::RouteThrowJunction(int32_t excHeapIdx) {
    //The drain owner: the frame with an active (or just completed)
    //search-drain arm. At most one exists per stack (single search
    //walk invariant; see CallFrame.h).
    auto& stack = EvalStack();
    CallFrame* pOwner = nullptr;
    for (size_t i = stack.size(); i-- > 0; ) {
        if (stack[i].search.drainActive
            || stack[i].search.drainDoneFlag) {
            pOwner = &stack[i];
            break;
        }
    }
    if (pOwner == nullptr)
        return nullptr;   //new origin: fresh search at each opPc
    if (pOwner->search.drainDoneFlag) {
        //DeferDone's completion rethrow: the same search continues —
        //searchPc and exclusions were kept (the flag consumed once).
        pOwner->search.drainDoneFlag = false;
        return pOwner;
    }
    //Active drain: the armed dispatch either re-raised the same object
    //(identity form) or threw a new propagator that takes over.
    if (pOwner->search.inflightExcHeapIdx != excHeapIdx) {
        LinkReplacementJunction(excHeapIdx,
                                pOwner->search.inflightExcHeapIdx);
        //Re-root: the replaced exception now survives through the
        //cause link (or the guard's retire-from-report semantics);
        //the new propagator becomes the frame's rooted exception.
        pOwner->search.inflightExcHeapIdx = excHeapIdx;
    }
    //Register the crossed groups (spec ②: crossed is a fact — the
    //entries never clear on replacements or identity rethrows, and are
    //rebuilt only by a new search origin).
    for (const CallFrame::ExclusionEntry& pe
             : pOwner->search.pendingExcl) {
        if (pe.func != nullptr
            && !IsExcludedGroup(pOwner->search.exclusions, *pe.func,
                                pe.startPc, pe.endPc))
            pOwner->search.exclusions.push_back(pe);
    }
    return pOwner;    //the search continues at pOwner->search.searchPc
}

VmExecutor::UnwindStep VmExecutor::RunUnwindSearchStep(
        int32_t excHeapIdx, CallFrame* pSearchOwner) {
    CallFrame& frame = EvalStack().back();
    //f14b consumption on visit: the finally body of this frame ran (or
    //is running) for finallyPendingExc; the propagator reaching here
    //replaced it (or is it, identity — just clear). The old loss
    //becomes a cause link.
    if (frame.finallyPendingExc != 0) {
        if (frame.finallyPendingExc != excHeapIdx)
            LinkReplacementJunction(excHeapIdx, frame.finallyPendingExc);
        frame.finallyPendingExc = 0;
    }
    //A new-origin search rebuilds the exclusion facts frame by frame
    //(they are per-propagation); a drain-continuation search keeps the
    //owner's accumulated set and fresh frames carry none.
    if (pSearchOwner == nullptr)
        frame.search.exclusions.clear();
    //Spec ③: the continuation search uses the original throw offset —
    //frame.opPc moved when the armed tails dispatched.
    const bool useSearchPc = pSearchOwner != nullptr
        && pSearchOwner == &frame && frame.search.searchPc != kNoSearchPc;
    const uint32_t pc = useSearchPc ? frame.search.searchPc
                                    : static_cast<uint32_t>(frame.opPc);
    const TryBlock* pCand = FindCatchCandidate(
        *frame.func, excHeapIdx, pc, frame.search.exclusions);
    //Crossed-block deferred leg first: the defers of the regions being
    //left run before the handler takes over (defer-before-handler and
    //defer-before-finally orderings) and before the frame is popped.
    size_t entryIdx = 0;
    CallFrame::DeferredEntry* pEntry =
        FindCrossedDeferredEntry(frame, pc, pCand, entryIdx);
    if (pEntry != nullptr) {
        ArmDeferredDrain(frame, *pEntry, entryIdx, excHeapIdx, pc, pCand);
        return UnwindStep::kReArmed;   //dispatch runs the tail copy
    }
    if (pCand != nullptr) {
        EnterCatchHandler(frame, excHeapIdx, *pCand);
        return UnwindStep::kHandlerEntered;
    }
    //No candidate, nothing armable: every remaining chain entry is
    //dispatched (the chain-emptiness invariant of the walk — pending
    //entries of a left region can only live in regions that contain
    //the search pc, and those were just drained or armed).
    for (const CallFrame::DeferredEntry& entry : frame.deferredChain)
        NLANG_ASSERT(entry.dispatched);
    RecordUnwindAndPopFrame();
    return UnwindStep::kFramePopped;
}

} // namespace nlang
