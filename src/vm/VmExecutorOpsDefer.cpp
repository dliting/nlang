/*---
    VmExecutorOpsDefer.cpp — v0.13.23 defer opcode family: registration
    snapshot, block marks, and the LIFO drain by tail replay.
    Split from the call opcode file under the file-budget precedent
    (VmExecutorOpsControl.cpp siblings).
---*/
#include "VmExecutor.h"
#include <nlang/runtime/StackDump.h>   //NLANG_ASSERT
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>

namespace nlang {

//Registration: read the replay descriptor and snapshot the staged window
//locals[slotBase .. slotBase+cells) into a deferred entry. The compiler
//stages the defer's call exactly as a call site stages it (receiver pair,
//arguments, and every evalArea claim the expression used, all inside the
//window), then duplicates the original call-tail bytes at tailPc. The
//cells ride the entry, not the window: the window is scratch for the
//next staging, while the entry must hold the values frozen at
//registration time.
void VmExecutor::OpDeferPush(BytecodeReader& reader, uint8_t* locals) {
    CallFrame::DeferredEntry entry;
    entry.tailPc = reader.ReadUint16();
    entry.slotBase = reader.ReadUint16();
    const uint16_t argCells = reader.ReadUint16();
    entry.cells.resize(argCells);
    if (argCells > 0) {
        std::memcpy(entry.cells.data(),
                    locals + static_cast<size_t>(entry.slotBase)
                        * kFrameSlotBytes,
                    static_cast<size_t>(argCells) * kFrameSlotBytes);
    }
    //Frame-level chain (see CallFrame.h): a deferred call re-enters this
    //frame's bytecode (the tail copy) and any callee runs with its own
    //frame and chain — registrations never interleave across frames.
    EvalStack().back().deferredChain.push_back(std::move(entry));
}

void VmExecutor::OpDeferBlockEnter() {
    //Block identity rides the mark (I-6): the mark is the chain length at
    //block entry, so the exit below runs exactly this block's
    //registrations — nested blocks nest their marks exactly like the
    //blocks nest.
    CallFrame& frame = EvalStack().back();
    frame.blockChainMarks.push_back(
        static_cast<uint16_t>(frame.deferredChain.size()));
}

//Normal block exit (also return/break/continue drains via the drainCount
//operand): run each boundary's entries LIFO by tail replay. Design and
//re-entrancy reasoning: the defer-family comment in VmExecutor.h.
void VmExecutor::OpDeferBlockExit(BytecodeReader& reader, uint8_t* locals) {
    const uint16_t drainCount = reader.ReadUint16();
    CallFrame& frame = EvalStack().back();
    //First execution arms the drain; a re-entry through OP_DeferDone
    //finds it armed and skips this (the operand read above positions the
    //reader for the fall-through either way).
    if (frame.deferDrainCount == kNoDeferDrain) {
        frame.deferDrainCount = drainCount;
        frame.deferResumePc = frame.opPc;
    }
    CallFrame::DeferredEntry* pEntry = NextDeferEntry(frame);
    if (pEntry != nullptr) {
        pEntry->dispatched = true;
        //Restage the snapshot into its original window. The window is
        //scratch for one staged call at a time: entries sharing a window
        //(the compiler reuses freed claim slots) are still safe because
        //each restage copies that entry's own cells, and the chain
        //executes serially.
        if (!pEntry->cells.empty())
            std::memcpy(locals
                    + static_cast<size_t>(pEntry->slotBase)
                        * kFrameSlotBytes,
                pEntry->cells.data(),
                pEntry->cells.size() * kFrameSlotBytes);
        //Jump into the duplicated tail: the call opcode there consumes
        //the restaged window exactly as it did at the registration site,
        //then OP_DeferDone returns here.
        reader.Seek(pEntry->tailPc);
        return;
    }
    //Drain complete: clear the armed state. The reader already stands
    //past this instruction's operand, so execution falls through to the
    //statement that follows the exit site (block continuation, or the
    //finally copies / VarLocal+Return / Jump the compiler placed after
    //the return/break/continue drain).
    frame.deferDrainCount = kNoDeferDrain;
    frame.deferResumePc = kNoDeferResume;
}

//LIFO drain advance (see VmExecutor.h): retire entries already
//dispatched, pop block marks whose entries are exhausted, return the
//next undispatched entry to run.
CallFrame::DeferredEntry* VmExecutor::NextDeferEntry(CallFrame& frame) {
    while (frame.deferDrainCount > 0) {
        if (frame.blockChainMarks.empty())
            throw std::runtime_error(
                "NLang VM: DeferBlockExit drains more blocks than "
                "were entered");
        const uint16_t mark = frame.blockChainMarks.back();
        if (frame.deferredChain.size() > mark) {
            CallFrame::DeferredEntry& entry = frame.deferredChain.back();
            if (!entry.dispatched)
                return &entry;
            //Re-entry after the tail completed: retire the entry and
            //take the next one LIFO.
            frame.deferredChain.pop_back();
        } else {
            //This block's entries are exhausted: unwind its mark and
            //continue with the next (outer) boundary.
            frame.blockChainMarks.pop_back();
            --frame.deferDrainCount;
        }
    }
    return nullptr;
}

//End of a duplicated call-tail copy: the dispatched entry's call has
//completed. Resume the armed drain (the OP_DeferBlockExit that dispatched
//it), which retires the entry and continues the LIFO chain. frame.pc is
//parked alongside the Seek for any later suspension resume and debugger
//step logic (the Exit itself never suspends — belt and braces).
void VmExecutor::OpDeferDone(BytecodeReader& reader) {
    CallFrame& frame = EvalStack().back();
    if (frame.deferResumePc == kNoDeferResume
        && frame.search.inflightExcHeapIdx == 0)
        throw std::runtime_error(
            "NLang VM: DeferDone without an armed defer drain");
    //v0.13.23 Task 5: an unwind-driven drain (the handler search armed
    //this entry; search.inflightExcHeapIdx is its discriminator) does
    //not resume a block-exit site — retire the entry and rescan at the
    //original search pc, exactly the search step's decision re-run on
    //the updated chain.
    if (frame.search.inflightExcHeapIdx != 0) {
        DeferDoneUnwind(frame, reader);
        return;
    }
    frame.pc = frame.deferResumePc;
    reader.Seek(frame.deferResumePc);
}

//The unwinding drain's tail completion (see OpDeferDone): rescan the
//crossed regions from the original search pc on the updated chain.
void VmExecutor::DeferDoneUnwind(CallFrame& frame, BytecodeReader& reader) {
    //Identity by index (not "the back"): the back-to-front arming
    //order shifts as entries retire. The armed index is owned by the
    //drain arm; a sentinel here would erase out of range (Debug catch).
    NLANG_ASSERT(frame.search.drainEntryIdx >= 0
                 && frame.search.drainEntryIdx
                        < static_cast<int32_t>(frame.deferredChain.size()));
    frame.deferredChain.erase(
        frame.deferredChain.begin() + frame.search.drainEntryIdx);
    frame.search.drainEntryIdx = -1;
    const uint32_t searchPc = frame.search.searchPc;
    const int32_t exc = frame.search.inflightExcHeapIdx;
    const TryBlock* pCand = FindCatchCandidate(
        *frame.func, exc, searchPc, frame.search.exclusions,
        frame.search.filterVetoes);
    size_t entryIdx = 0;
    CallFrame::DeferredEntry* pEntry =
        FindCrossedDeferredEntry(frame, searchPc, pCand, entryIdx);
    if (pEntry != nullptr) {
        //Next crossed entry (outer block, or a sibling the
        //replacement's exclusion just uncovered): run it the same way.
        ArmDeferredDrain(frame, *pEntry, entryIdx, exc, searchPc, pCand);
        reader.Seek(pEntry->tailPc);
        return;
    }
    //This frame's crossed regions are drained: the propagation
    //continues as the SAME search — searchPc and exclusions stay
    //in place (drainDoneFlag marks the owner and is consumed once
    //by the completion rethrow's routing). A normal block-exit drain
    //armed when the exception escaped stays too (single owner: the
    //block-exit protocol) — RetireInterruptedDrain disposes of it if
    //the search lands on a handler in this frame, and the state dies
    //with the frame otherwise. Not a fresh throw site: no
    //FireOnThrow checkpoint, and the rethrow needs no GIL
    //(ThrownMessageOf is a lock-free heap read under the sharing
    //model).
    frame.search.inflightExcHeapIdx = 0;   //the C++ payload carries it
    frame.search.drainActive = false;
    frame.search.drainDoneFlag = true;
    frame.search.drainEntryIdx = -1;
    throw NLangThrow(exc, ThrownMessageOf(exc, "deferred rethrow"));
}

namespace {

//The interrupted drain's boundary regions, innermost first: the region
//whose block exit armed the drain, then every region enclosing it (the
//bracket protocol nests regions, so the container chain is unique).
//The arm pc names the OP_DeferBlockExit that armed (CallFrame.h keeps
//that invariant), and the region record spans Enter through that
//exit's operand — so the containment test finds the armed region as
//the innermost match. The end match (endPc == armPc) is the
//adjacent-inner case: when the last inner bracket ends exactly at the
//arming exit, its endPc equals the arm pc and it joins the chain head
//— its mark retired with its own completed exit, and the mark-
//alignment skip in RetireInterruptedDrain drops it from the walk. An
//empty chain means the arm pc stands outside every region (defensive:
//nothing to retire).
std::vector<std::pair<uint32_t, uint32_t>> DrainBoundaryChain(
        const CallFrame& frame, uint32_t armPc) {
    uint32_t start = 0, end = 0;
    bool found = false;
    for (const auto& db : frame.func->deferredBlocks) {
        if (db.endPc != armPc
            && !(db.startPc <= armPc && armPc < db.endPc))
            continue;
        if (db.endPc == armPc || !found || db.startPc > start) {
            start = db.startPc;
            end = db.endPc;
            found = true;
            if (db.endPc == armPc)
                break;  //the armed block-exit region is unique
        }
    }
    std::vector<std::pair<uint32_t, uint32_t>> chain;
    while (found) {
        chain.push_back({start, end});
        uint32_t nextStart = 0, nextEnd = 0;
        found = false;
        for (const auto& db : frame.func->deferredBlocks) {
            //strict containers only (a region never contains itself):
            //the innermost container continues the chain outward.
            if (db.startPc > start || db.endPc < end
                || (db.startPc == start && db.endPc == end))
                continue;
            if (!found || db.startPc > nextStart) {
                nextStart = db.startPc;
                nextEnd = db.endPc;
                found = true;
            }
        }
        start = nextStart;
        end = nextEnd;
    }
    return chain;
}

} // namespace

//A normal block-exit drain that a propagating exception interrupted is
//never re-entered: the search ran the interrupted block's entries as
//crossed entries, and the handler resumes control elsewhere. Keeping
//the armed state let a later defer block in the handler find the drain
//already armed, ignore its own drainCount operand, and DeferDone seek
//back to the abandoned Exit — a pc in a region control permanently
//left (the hijack reviewed in Task 14). The mark rule: every boundary
//the interrupted drain had left to cross — innermost first down to the
//handler's innermost containing defer region — retires its mark with
//the boundary (a stale mark would absorb one decrement from an
//enclosing boundary's drain and skip that block's deferred calls
//there); the handler's own boundaries keep their marks, the drain
//walks to them later (Ruling 46). The marks stack holds the chain's
//outer suffix (mid-drain exits already retired theirs), so the walk
//starts where the stack starts and pops one mark per crossed boundary.
void VmExecutor::RetireInterruptedDrain(CallFrame& frame,
                                        uint32_t handlerPc) {
    if (frame.deferDrainCount == kNoDeferDrain)
        return;
    const auto chain = DrainBoundaryChain(frame, frame.deferResumePc);
    const size_t skip = chain.size() > frame.blockChainMarks.size()
        ? chain.size() - frame.blockChainMarks.size() : 0;
    const size_t live = std::min(
        static_cast<size_t>(frame.deferDrainCount),
        frame.blockChainMarks.size());
    for (size_t i = skip; i < skip + live && i < chain.size(); ++i) {
        if (handlerPc >= chain[i].first && handlerPc < chain[i].second)
            break;  //the handler lives in this boundary: stop retiring
        frame.blockChainMarks.pop_back();
    }
    frame.deferDrainCount = kNoDeferDrain;
    frame.deferResumePc = kNoDeferResume;
}

} // namespace nlang
