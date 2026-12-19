/*---
    CallFrame.h — 帧机调用帧（并发 K1，2026-10-19 从 VmExecutor.h 抽取）
    调度器（VmScheduler.h 的 ExecutionContext）需要按值持有帧栈，独立
    成头避免与 VmExecutor.h 循环包含；内容零变化。
    K7: UnwindFrame 提升至命名空间作用域（曾是 VmExecutor 体内嵌套类）
    ——载体槽位（VmScheduler.h）持有解退记录，嵌套类无法前向声明。
---*/
#pragma once
#include "nlang/core/CompiledModule.h"
#include <nlang/core/GenericInstDescriptor.h>
#include <cstdint>
#include <string>
#include <vector>

namespace nlang {

//v0.13.23 defer drain-state sentinels (CallFrame fields below): 0xFFFF
//marks "no drain in flight". Bytecode offsets stay below it
//(kMaxFunctionBytecodeBytes caps a body under 0x10000 bytes, and a
//drain site is never the final byte of a body), so the armed
//deferResumePc always names an existing OP_DeferBlockExit.
constexpr uint16_t kNoDeferDrain = 0xFFFF;
constexpr uint16_t kNoDeferResume = 0xFFFF;
//v0.13.22: CallFrame::opPc's initial value — the frame was pushed and
//no instruction has run in it, so it has no position yet. Shares its
//value with the drain sentinels above — a different meaning, so each
//spelling names its own constant. No instruction can start at this
//offset: kMaxFunctionBytecodeBytes keeps a body's last byte at 0xFFFE
//at most.
constexpr uint16_t kNoOpPc = 0xFFFF;
//UnwindSearchState sentinel: no recorded search origin (bytecode
//offsets stay far below it, see kMaxFunctionBytecodeBytes).
constexpr uint32_t kNoSearchPc = 0xFFFFFFFF;
//UnwindSearchState sentinel: no filter arm in flight (names a tryBlocks
//row index otherwise). Shares its value with the catch-all guard row
//0xFFFF that lives inside TryBlock::typeIndices — a different meaning,
//so each spelling names its own constant.
constexpr uint16_t kNoFilterTry = 0xFFFF;

//v0.13.22: one entry of a frame's handler stack — the exception a
//handler runs for and the line it was thrown at. Handler code is
//compiler-generated (a line-0 interval of the line table); without the
//remembered throw point a finally's rethrow or a failed initializer
//would report whichever statement happens to precede it in the
//bytecode.
struct HandlerEntry {
    int32_t excHeapIdx = 0;
    uint32_t throwLine = 0;   //0 = the throw had no source position
};

//Call frame stack — the frame machine's substrate and the GC root
//set. One CallFrame per active NLang function invocation.
struct CallFrame {
    //Locals buffer owned by the frame. A per-frame vector: when
    //the owning stack grows, the element move steals the buffer, so every
    //frame's localsBuf.data() stays valid across pushes (raw pointers
    //into a shared buffer would dangle on reallocation).
    std::vector<uint8_t> localsBuf;
    //Result cell threading. externalResult != null → results go to a
    //caller-owned C++ cell (root Execute / toString / host bridge
    //windows). Otherwise resultFrameIdx + resultDstOff name a slot in
    //a frame of this stack — always the cell the CALLER'S frame uses
    //(calls thread the same result cell down), resolved fresh by
    //FrameResultCell.
    uint8_t* externalResult = nullptr;
    int32_t resultFrameIdx = -1;
    uint16_t resultDstOff = 0;
    const CompiledFunction* func = nullptr;
    uint16_t pc = 0;            //resume point: next instruction offset
    //In-flight instruction offset. The tryBlocks range test reads it,
    //and (v0.13.22) so does the frame's source position: the line
    //table's interval this offset lies in (FramePosition.h). Frames
    //carry no line of their own.
    uint16_t opPc = kNoOpPc;
    //0.13.1a: the frame's instantiation context — the descriptor every
    //T operation in this body reads. Filled at push for generic
    //records: instance shapes from the receiver's head descriptor,
    //receiver-less direct calls from the call-site descriptor row (or
    //the caller's own cell via kInstDescForwardCaller). Null = no
    //context (non-generic records; erased-row degradation reports the
    //named runtime error). Host memory — never GC-scanned.
    const GenericInstDescriptor* instDesc = nullptr;
    //v0.13.20 Task 5: the frame's method-own context — the descriptor
    //every METHOD-OWN type parameter operation in this body reads
    //(ordinal bit 7 routes here; plain ordinals stay on instDesc).
    //Filled at push from the call's own-row operand: a table index
    //composes against the caller's frame, kInstDescForwardCaller
    //inherits the caller's own cell, none = no own context (records
    //without a method-own table). Host memory — never GC-scanned.
    const GenericInstDescriptor* ownDesc = nullptr;
    //Phase 9d: per-frame stack of the exceptions currently caught in
    //this frame. Pushed when a catch handler is entered, popped by
    //OP_PopHandler at catch-block exit. OP_Rethrow reads the top entry
    //to re-raise. Per-frame (not executor-global) so a cross-function
    //call cannot leak a parent's catch context into the callee.
    std::vector<HandlerEntry> handlerExcStack;
    //v0.13.23 defer: one registered deferred call (tail replay). The
    //entry carries the registration-time snapshot of the staged call
    //window and the offset of the compiler-duplicated call-tail copy:
    //execution restages the window into its original slots and jumps
    //to tailPc, so the copy's own call opcode handles every call shape
    //with its existing pc semantics — no per-shape descriptor here.
    //Value params freeze at registration (the copy is the value); &
    //params ride their resolved byref pair and read the latest value at
    //execution (D-2). dispatched marks the entry as already dispatched:
    //the OP_DeferBlockExit re-entry (through OP_DeferDone) then retires
    //it instead of re-running the tail — exactly-once without deleting
    //the entry mid-flight (the cells stay rooted until retirement).
    //Per-frame like handlerExcStack: the chain migrates with the frame
    //across context park/resume, the existing frame-root surfaces scan
    //the entries (MarkFrameDeferred), and the frame boundary is the
    //chain baseline Task 5's unwind drain runs down to — a frame's own
    //chain starts at 0, no extra baseline field needed.
    struct DeferredEntry {
        uint16_t tailPc = 0;     //offset of the call-tail byte copy
        uint16_t slotBase = 0;   //slot index of the staged window
        std::vector<uint64_t> cells;
        bool dispatched = false;
    };
    //LIFO chain of registered defers (chain.back() = last registered =
    //first executed) and the block marks: OP_DeferBlockEnter pushes the
    //chain length, OP_DeferBlockExit unwinds marks and runs the entries
    //above each mark LIFO. The block identity rides the mark (I-6) —
    //nested blocks nest the marks exactly like the blocks nest.
    std::vector<DeferredEntry> deferredChain;
    std::vector<uint16_t> blockChainMarks;
    //v0.13.23 defer drain state, armed by OP_DeferBlockExit's first
    //execution and cleared when the drain completes: deferDrainCount
    //counts the block marks still to unwind, deferResumePc is the
    //offset of the OP_DeferBlockExit that dispatched the entry now
    //running (OP_DeferDone resumes there; sentinel = no drain in
    //flight — kNoDefer* above). The state lives on the frame, not in
    //the handler, because a deferred callee runs as a full frame push
    //and returns through the dispatch loop.
    uint16_t deferDrainCount = kNoDeferDrain;
    uint16_t deferResumePc = kNoDeferResume;
    //v0.13.23 Task 5: exception unwinding search state. One search walk
    //runs over a stack at a time; the walk arms one deferred entry of a
    //crossed block and the dispatch loop runs it (the armed-entry tail
    //replay is identical to the normal-exit drain — tailPc + window
    //restage). The state lives on the frame, not in the executor: it
    //survives every EvalStack reallocation, rides the existing
    //park/splice frame moves (context suspension needs no extra
    //plumbing), is per-stack by construction (multi-carrier safe), and
    //is rooted by the existing frame-root surfaces.
    //inflightExcHeapIdx doubles as the GC root for the propagating
    //exception through the deferred user-code window (MarkFrameDeferred
    //marks it) and as the OP_DeferDone discriminator: non-zero = the
    //drain is unwind-driven (retire-and-rescan / complete-and-rethrow),
    //zero = the ordinary block-exit drain.
    struct ExclusionEntry {
        const CompiledFunction* func = nullptr;
        uint32_t startPc = 0;
        uint32_t endPc = 0;
    };
    //v0.13.23 Task 6 (filters): one filter veto — clause pClause's
    //`when` filter already ran for exception object excHeapIdx in this
    //propagation, so the candidate scan skips the clause for that object
    //at most-once (spec: one filter evaluation per (object, type-hit
    //clause) per propagation). The clause identity is the record pointer
    //into func.tryBlocks (stable while the module executes), NOT the
    //group pair: the veto is clause-scoped, so a sibling clause of the
    //same try statement stays a candidate for the same object (C#
    //semantics — a vetoed clause does not shadow its siblings).
    struct FilterVeto {
        int32_t excHeapIdx = 0;
        const TryBlock* pClause = nullptr;
    };
    struct UnwindSearchState {
        int32_t inflightExcHeapIdx = 0;  //0 = no search state armed
        //Original throw offset (spec ③: the search continues at the
        //original opPc — frame.opPc moves when the armed tails dispatch).
        uint32_t searchPc = kNoSearchPc;
        bool drainActive = false;    //some entry is armed and running
        bool drainDoneFlag = false;  //drain completed: the completion
                                     //rethrow continues the same search
        //Chain index of the armed entry (-1 = none): OP_DeferDone
        //retires exactly that entry (chain erasures shift the back-
        //to-front arming order, so position, not "the back", is the
        //identity), then re-scans for the next crossed entry.
        int32_t drainEntryIdx = -1;
        //Replacement bookkeeping (spec ②): pendingExcl lists the
        //clause groups the armed search crossed at searchPc — the
        //candidates it visited before the handler (the transited
        //statements), which the replacement exception must not
        //re-catch at those clauses; it registers into exclusions
        //when that entry's dispatch throws a replacement (identity
        //counts too). exclusions accumulate the crossed-statement
        //facts of one propagation — they survive replacements and
        //identity rethrows and are rebuilt only by a new search
        //origin.
        std::vector<ExclusionEntry> pendingExcl;
        std::vector<ExclusionEntry> exclusions;
        //v0.13.23 Task 6 (catch filters): the filter-evaluation arm of
        //the search. A type hit on a clause with filterPc != 0 arms the
        //clause's trampoline instead of entering the handler (filter-
        //before-unwind): filterEvalPending marks this frame as the
        //throw-routing owner while the filter's user code runs (it
        //survives parking with the frame, and inflightExcHeapIdx roots
        //the propagating exception through the window exactly as the
        //drain arm does). filterTryIdx names the armed record (the
        //OP_FilterResult operand cross-check and the replacement's
        //exclusion pair). filterDoneFlag is the veto-completion marker:
        //the false arm rethrows the same object with the flag set, and
        //the routing consumes it once to continue the SAME search
        //(searchPc, exclusions and vetoes all intact — the drain-
        //completion pattern). filterVetoes accumulates the per-object
        //clause opinions of one propagation (rebuilt by a new search
        //origin, dropped when the propagation ends at a handler).
        bool filterEvalPending = false;
        bool filterDoneFlag = false;
        uint16_t filterTryIdx = kNoFilterTry;
        std::vector<FilterVeto> filterVetoes;
    };
    UnwindSearchState search;
    //v0.13.23 f14b: the exception the catch-all (finally) handler of
    //this frame is running its finally body for. A throw escaping a
    //call inside the finally body links it under the new propagator
    //when the unwinding search reaches this frame (the former loss
    //becomes a cause chain; the OP_Rethrow tail is the identity —
    //same object, just cleared).
    int32_t finallyPendingExc = 0;
};

//Frame record captured during exception unwinding, innermost-first
//(the innermost frame's destructor ran first). Only the uncaught path
//yields observable text — FormatBacktrace renders it. K7: lives at
//namespace scope (moved out of VmExecutor) so the carrier slot can own
//the record vector.
struct UnwindFrame {
    std::string funcName;
    std::string sourceFile;   //v0.8.5: the frame function's compiled translation unit
    //v0.13.22: the frame's position where it was popped (the throw
    //point inside a finally's rethrow); 0 = no source position.
    uint32_t line = 0;
};

} // namespace nlang
