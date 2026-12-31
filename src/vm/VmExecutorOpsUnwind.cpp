/*---
    VmExecutorOpsUnwind.cpp — v0.13.23 Task 5: the unwinding handler
    search — candidate clause walk (with crossed-statement exclusions
    and per-object filter vetoes), the crossed-block deferred-chain legs
    (arm/dispatch/retire), the `when` filter arms and completions, the
    cause-linked replacement junction with the bidirectional cycle
    guard, and the f14b finally linking hook. Split from the RunFrames
    search loop (file-budget precedent of the VmExecutorOpsDefer.cpp
    sibling).
---*/
#include "VmExecutor.h"
#include "FramePosition.h"
#include <nlang/runtime/StackDump.h>   //NLANG_ASSERT
#include <algorithm>
#include <cstring>
#include <stdexcept>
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

//Clause-scoped veto test (see CallFrame.h FilterVeto): the same object
//already got a filter verdict at this exact clause record in this
//propagation.
bool IsVetoedClause(const std::vector<CallFrame::FilterVeto>& vetoes,
        int32_t excHeapIdx, const TryBlock* pClause) {
    for (const auto& v : vetoes)
        if (v.excHeapIdx == excHeapIdx && v.pClause == pClause)
            return true;
    return false;
}

} // namespace

//One catch arm row's reachability: the object's runtime class row walks
//the superClassIdx chain — the table-bounds-break discipline the
//replaced IsInstanceOrSubclass member carried: a walk leaving the class
//table ends as a miss. Shared by the list-level matcher below and the
//per-arm gate in MatchesCatchTypes.
namespace {
bool CatchTypeRowMatch(const std::vector<CompiledClass>& classes,
                       int32_t actualClassIdx, uint16_t typeRow) {
    int32_t cur = actualClassIdx;
    while (cur >= 0 && static_cast<size_t>(cur) < classes.size()) {
        if (cur == static_cast<int32_t>(typeRow))
            return true;
        cur = classes[static_cast<size_t>(cur)].superClassIdx;
    }
    return false;
}
} // namespace

//v0.13.23 Task 7 (D-6): the handler-table matcher (declaration comment
//in VmExecutor.h). Per-arm superClassIdx walk from the object's runtime
//row. The walk itself answers shared template rows only; the closed-
//instantiation identity proof is layered by the member matcher below.
bool CatchTypeIndicesMatch(const std::vector<CompiledClass>& classes,
                           int32_t actualClassIdx,
                           const std::vector<uint16_t>& typeIndices) {
    if (IsCatchAllTypeList(typeIndices))
        return true;
    for (uint16_t row : typeIndices)
        if (CatchTypeRowMatch(classes, actualClassIdx, row))
            return true;
    return false;
}

bool VmExecutor::MatchesCatchTypes(const TryBlock& tb,
                                   int32_t excHeapIdx) {
    if (IsCatchAllRow(tb))
        return true;
    //Malformed exception slot matches no resolved arm (same bounds as
    //the replaced member walk).
    if (excHeapIdx <= 0
        || static_cast<size_t>(excHeapIdx) >= m_structHeap.size())
        return false;
    //v0.13.20 D-8 × v0.13.23 alternatives (merged in v0.13.24): the type
    //gate tests the object against every listed arm row, and an arm over
    //a CLOSED instantiation adds the identity proof on top. One
    //template's instantiations share the class row (erasure), so the
    //row walk cannot tell them apart; a mismatch declines this arm only
    //and the scan moves on to the next arm (a plain or differently
    //instantiated sibling stays eligible). The bound is the as-cast D6
    //shape (anchor row + the row's arguments), so the threaded-
    //environment walk answers subclass shapes the same way the cast
    //path does.
    const int32_t actualClassIdx =
        m_structHeap[static_cast<size_t>(excHeapIdx)][0];
    for (size_t n = 0; n < tb.typeIndices.size(); ++n) {
        if (!CatchTypeRowMatch(m_currModule->classes, actualClassIdx,
                               tb.typeIndices[n]))
            continue;
        if (tb.armDescRowIdxs[n] == kInstDescNone)
            return true;    //plain class arm: the row walk is the gate
        //v0.13.20 Task 9 (spec D-8), review F2: catch descriptor rows
        //are static by the resolver gate (open-leaf instantiations are
        //rejected before emission), so the cell must already hold a
        //pre-interned static row — reading it directly and failing on a
        //null or out-of-range cell keeps a corrupt image from composing
        //into the process-global intern pool mid-unwind.
        const GenericInstDescriptor* target =
            tb.armDescRowIdxs[n] < m_descCache.size()
                ? m_descCache[tb.armDescRowIdxs[n]] : nullptr;
        if (!target)
            throw std::runtime_error(
                "NLang VM: missing or invalid descriptor row "
                "in a catch clause arm");
        TypeArgDesc bound;
        bound.resolvedKind = RTK_Class;
        bound.rowRef = tb.typeIndices[n];
        bound.spelling = target->TemplateName();
        bound.nested = target->TypeArgs();
        if (ClassInstantiationMatches(excHeapIdx, bound))
            return true;
    }
    return false;
}

const TryBlock* VmExecutor::FindCatchCandidate(
        const CompiledFunction& func, int32_t excHeapIdx, uint32_t pc,
        const std::vector<CallFrame::ExclusionEntry>& exclusions,
        const std::vector<CallFrame::FilterVeto>& vetoes) {
    //Declaration order, first match wins: the emitter writes nested
    //try statements' entries before the enclosing one's, so the scan
    //is innermost-first (JVM exception-table ordering, oss reference
    //temp/v23/oss_reference.md §JVM).
    for (const auto& tb : func.tryBlocks) {
        if (pc < tb.startPc || pc >= tb.endPc)
            continue;
        if (IsExcludedGroup(exclusions, func, tb.startPc, tb.endPc))
            continue;
        //v0.13.23 Task 7 (alternatives): the type gate tests the object
        //against every listed arm row; any hit admits the clause (the
        //guard row admits everything).
        if (!MatchesCatchTypes(tb, excHeapIdx))
            continue;
        //v0.13.23 Task 6 (filters): a clause whose filter already said
        //no to this object is skipped for it (at-most-once, spec §8) —
        //the scan moves on to the next clause, sibling included.
        if (tb.filterPc != 0 && IsVetoedClause(vetoes, excHeapIdx, &tb))
            continue;
        return &tb;
    }
    return nullptr;
}

void VmExecutor::EnterCatchHandler(CallFrame& frame, int32_t excHeapIdx,
                                   const TryBlock& tb, uint32_t originPc) {
    //Bind the catch var, push the handler exception with its throw
    //point (the declaration comment in VmExecutor.h has the origin
    //rules), and clear the unwind records so a later throw's backtrace
    //starts fresh.
    std::memcpy(frame.localsBuf.data() + tb.catchLocalOff, &excHeapIdx,
                sizeof(int32_t));
    frame.handlerExcStack.push_back(
        {excHeapIdx, ThrowPointLineOf(frame, originPc)});
    UnwindFrames().clear();
    //f14b: the catch-all entry (guard row) is only ever
    //emitted for the finally leg — record which exception this body is
    //running so a throw from a call inside the finally body links it
    //under the new propagator instead of losing it (the search visits
    //this frame below).
    if (IsCatchAllRow(tb))
        frame.finallyPendingExc = excHeapIdx;
    //The propagation that reached this handler is over: drop the
    //search state (its exclusions were per-propagation facts) and
    //retire a normal block-exit drain this propagation interrupted —
    //the search already ran the abandoned block's entries as crossed
    //entries, and a surviving armed state would hijack the handler's
    //continuation (RetireInterruptedDrain, VmExecutorOpsDefer.cpp).
    RetireInterruptedDrain(frame, tb.handlerPc);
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
        if (IsCatchAllRow(tb))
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

//v0.13.23 Task 6 (filters): arm a type-hit clause's filter trampoline
//instead of entering its handler (filter-before-unwind, spec §8 — the
//verdict lands before any frame is popped, so a true verdict unwinds
//nothing and a false one leaves the propagation untouched).
void VmExecutor::ArmFilterEval(CallFrame& frame, const TryBlock& tb,
                               uint32_t searchPc, int32_t excHeapIdx) {
    //The catch binding rides the runtime write the emitter's slot
    //contract promises (the same write EnterCatchHandler applies at
    //handler entry): the trampoline reads e from the frame slot, and
    //the true arm re-applies the identical write on the way in.
    std::memcpy(frame.localsBuf.data() + tb.catchLocalOff, &excHeapIdx,
                sizeof(int32_t));
    //The veto registers before the filter runs: the (object, clause)
    //fact pins the clause regardless of the window's exit shape (a
    //replacement propagator excludes the whole group anyway, and the
    //identity form never re-enters).
    frame.search.filterVetoes.push_back({excHeapIdx, &tb});
    //The propagating exception needs the GC root through the filter's
    //user-code window (calls, allocation, parking — MarkFrameDeferred
    //marks this field), and searchPc records the continuation offset
    //the false arm resumes (frame.opPc moves inside the trampoline).
    frame.search.inflightExcHeapIdx = excHeapIdx;
    frame.search.searchPc = searchPc;
    frame.search.filterEvalPending = true;
    frame.search.filterTryIdx = static_cast<uint16_t>(
        &tb - frame.func->tryBlocks.data());
    //Park alongside the dispatch resume point (the same belt-and-braces
    //as the defer arms: a suspension inside the filter resumes here,
    //and the debugger sees the frame running the clause's filter).
    frame.pc = tb.filterPc;
}

//v0.13.23 Task 6 (filters): a throw escaping the filter window. The new
//propagator takes over (spec D-5 — the filter's own failure replaces,
//it is not swallowed as a false verdict) and links the in-flight object
//as its cause; the identity form (the filter re-raised the same object)
//links nothing. The filter flag clears here: the routing consumed it
//(the drain arms' flags flip exactly once per completion — same
//discipline). The filtering clause's own group registers as crossed
//for the propagator: it must not land back in the clause that just
//filtered (E2 under an E1-typed clause is the everyday shape), and the
//sibling clauses of the same try statement go with it (group fact,
//spec §8). Unlike a drain-origin replacement the other visited groups
//stay candidates: the drain origin's E2 came out of the transited
//region's own deferred tail (the whole visited set is crossed), while a
//filter origin's E2 threw at the clause position itself — only that
//statement is crossed, and the per-object vetoes stay open for the new
//object (ledger ruling; filter_reread_outer pins it).
CallFrame* VmExecutor::RouteFilterThrow(CallFrame& owner,
                                        int32_t excHeapIdx) {
    if (owner.search.inflightExcHeapIdx != excHeapIdx) {
        LinkReplacementJunction(excHeapIdx,
                                owner.search.inflightExcHeapIdx);
        owner.search.inflightExcHeapIdx = excHeapIdx;
    }
    owner.search.filterEvalPending = false;
    const auto& blocks = owner.func->tryBlocks;
    if (owner.search.filterTryIdx < blocks.size()) {
        const TryBlock& tb = blocks[owner.search.filterTryIdx];
        if (!IsExcludedGroup(owner.search.exclusions, *owner.func,
                             tb.startPc, tb.endPc)) {
            CallFrame::ExclusionEntry fe;
            fe.func = owner.func;
            fe.startPc = tb.startPc;
            fe.endPc = tb.endPc;
            owner.search.exclusions.push_back(fe);
        }
    }
    return &owner;    //the search continues at owner.search.searchPc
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
        //v0.17.4: also record the displaced exception as suppressed.
        //The cause link is written first; the report skips suppressed
        //entries already reachable through the cause chain.
        AppendSuppressed(newer, older);
        return;
    }
    m_structHeap[static_cast<size_t>(newer)][5] = older;
    AppendSuppressed(newer, older);
}

//The search owner: the frame with an active (or just completed)
//search-drain arm, or the filter owner: the frame whose filter
//trampoline is running (or just completed its veto). At most one
//exists per stack (single search walk invariant; see CallFrame.h).
CallFrame* VmExecutor::FindSearchOwner() {
    auto& stack = EvalStack();
    for (size_t i = stack.size(); i-- > 0; ) {
        const CallFrame::UnwindSearchState& s = stack[i].search;
        if (s.drainActive || s.drainDoneFlag
            || s.filterEvalPending || s.filterDoneFlag)
            return &stack[i];
    }
    return nullptr;
}

CallFrame* VmExecutor::RouteThrowJunction(int32_t excHeapIdx) {
    CallFrame* pOwner = FindSearchOwner();
    if (pOwner == nullptr)
        return nullptr;   //new origin: fresh search at each opPc
    if (pOwner->search.drainDoneFlag) {
        //DeferDone's completion rethrow: the same search continues —
        //searchPc and exclusions were kept (the flag consumed once).
        pOwner->search.drainDoneFlag = false;
        return pOwner;
    }
    if (pOwner->search.filterDoneFlag) {
        //The false-arm veto rethrow: same object, no cause link, no
        //exclusion (the veto entry keeps the clause out; sibling
        //clauses stay candidates). The same search continues — searchPc,
        //exclusions and vetoes were kept (the flag consumed once).
        pOwner->search.filterDoneFlag = false;
        return pOwner;
    }
    if (pOwner->search.filterEvalPending)
        return RouteFilterThrow(*pOwner, excHeapIdx);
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

//f14b consumption on visit (see RunUnwindSearchStep): the finally body
//of this frame ran (or is running) for finallyPendingExc; the propagator
//reaching here replaced it (or is it, identity — just clear). The old
//loss becomes a cause link.
void VmExecutor::ConsumeFinallyPending(CallFrame& frame,
                                       int32_t excHeapIdx) {
    if (frame.finallyPendingExc == 0)
        return;
    if (frame.finallyPendingExc != excHeapIdx)
        LinkReplacementJunction(excHeapIdx, frame.finallyPendingExc);
    frame.finallyPendingExc = 0;
}

//Failed-search frame exit (see RunUnwindSearchStep): no candidate and
//nothing armable — every remaining chain entry is dispatched (the
//chain-emptiness invariant of the walk — pending entries of a left
//region can only live in regions that contain the search pc, and those
//were just drained or armed).
void VmExecutor::CompleteFrameUnwind() {
    for (const CallFrame::DeferredEntry& entry
             : EvalStack().back().deferredChain)
        NLANG_ASSERT(entry.dispatched);
    RecordUnwindAndPopFrame();
}

VmExecutor::UnwindStep VmExecutor::RunUnwindSearchStep(
        int32_t excHeapIdx, CallFrame* pSearchOwner) {
    CallFrame& frame = EvalStack().back();
    ConsumeFinallyPending(frame, excHeapIdx);
    //A new-origin search rebuilds the exclusion and veto facts frame by
    //frame (they are per-propagation); a drain- or filter-continuation
    //search keeps the owner's accumulated sets and fresh frames carry
    //none.
    if (pSearchOwner == nullptr) {
        frame.search.exclusions.clear();
        frame.search.filterVetoes.clear();
    }
    //Spec ③: the continuation search uses the original throw offset —
    //frame.opPc moved when the armed tails dispatched.
    const bool useSearchPc = pSearchOwner != nullptr
        && pSearchOwner == &frame && frame.search.searchPc != kNoSearchPc;
    const uint32_t pc = useSearchPc ? frame.search.searchPc
                                    : static_cast<uint32_t>(frame.opPc);
    const TryBlock* pCand = FindCatchCandidate(
        *frame.func, excHeapIdx, pc, frame.search.exclusions,
        frame.search.filterVetoes);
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
        //v0.13.23 Task 6 (filters): a type hit on a filtered clause
        //arms the trampoline before the unwind (the veto table already
        //excluded once-vetoed clauses in the candidate scan).
        if (pCand->filterPc != 0) {
            ArmFilterEval(frame, *pCand, pc, excHeapIdx);
            return UnwindStep::kFilterArmed;
        }
        EnterCatchHandler(frame, excHeapIdx, *pCand, pc);
        return UnwindStep::kHandlerEntered;
    }
    CompleteFrameUnwind();
    return UnwindStep::kFramePopped;
}

//v0.13.23 Task 6 (filters): end of the filter trampoline (see
//ArmFilterEval). The frame is still the topmost — the filter ran before
//any unwinding — and its search arm identifies the window; anything
//else is corrupt bytecode reaching a FilterResult with no armed clause.
void VmExecutor::OpFilterResult(BytecodeReader& reader) {
    const uint16_t tryIdx = reader.ReadUint16();
    const uint16_t verdictSlot = reader.ReadUint16();
    CallFrame& frame = EvalStack().back();
    const int32_t exc = frame.search.inflightExcHeapIdx;
    if (!frame.search.filterEvalPending || exc == 0
        || tryIdx != frame.search.filterTryIdx
        || tryIdx >= frame.func->tryBlocks.size())
        throw std::runtime_error(
            "NLang VM: FilterResult without an armed filter evaluation");
    //The verdict is the concrete bool pattern (int32 0/1, same reading
    //as the comparison family's dst).
    int32_t verdict = 0;
    std::memcpy(&verdict, frame.localsBuf.data() + verdictSlot,
                sizeof(verdict));
    if (verdict != 0) {
        //True arm: enter the clause. The frame never left the stack, so
        //the handler-entry sequence runs as it would from the search
        //step (binding write again — same value, push for throw;, clear
        //the whole search: this propagation is over, vetoes included).
        const TryBlock& tb = frame.func->tryBlocks[tryIdx];
        //searchPc: the offset the evaluation was armed at (the throw point).
        EnterCatchHandler(frame, exc, tb, frame.search.searchPc);
        //Park alongside the Seek (suspension resume and debugger step
        //logic read frame.pc; the OpDeferDone convention).
        reader.Seek(tb.handlerPc);
        return;
    }
    //False arm: the clause is skipped as if the type had never matched.
    //The propagation continues as the SAME object and the SAME search:
    //arm the completion flag (consumed once by the routing) and
    //rethrow — searchPc, exclusions and the fresh veto all stay in
    //place, so the candidate scan moves to the next clause. The
    //in-flight root clears with the window: the routing and the frame
    //walk allocate nothing (no GC point until dispatch re-enters).
    frame.search.filterEvalPending = false;
    frame.search.filterDoneFlag = true;
    frame.search.inflightExcHeapIdx = 0;   //the C++ payload carries it
    frame.search.filterTryIdx = kNoFilterTry;
    throw NLangThrow(exc, ThrownMessageOf(exc, "filter veto rethrow"));
}

} // namespace nlang
