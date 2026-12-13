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
    uint16_t opPc = 0;          //in-flight instruction offset (tryBlocks range test)
    uint16_t currentLine = 0;   //updated by OP_DebugInfo; 0 = unknown
    uint16_t currentPc = 0;     //ndb: pc of the current statement anchor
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
    //Phase 9d: per-frame stack of currently-caught exception heap idxs.
    //Pushed when a catch handler is entered, popped by OP_PopHandler at
    //catch-block exit. OP_Rethrow reads the top entry to re-raise. Per-
    //frame (not executor-global) so a cross-function call cannot leak a
    //parent's catch context into the callee.
    std::vector<int32_t> handlerExcStack;
};

//Frame record captured during exception unwinding, innermost-first
//(the innermost frame's destructor ran first). Only the uncaught path
//yields observable text — FormatBacktrace renders it. K7: lives at
//namespace scope (moved out of VmExecutor) so the carrier slot can own
//the record vector.
struct UnwindFrame {
    std::string funcName;
    std::string sourceFile;   //v0.8.5: the frame function's compiled translation unit
    uint16_t currentLine;
};

} // namespace nlang
