/*---
    FramePosition.h — a call frame's source position (v0.13.22)
    A frame carries no line of its own. It is where its in-flight
    instruction is (frame.opPc), and the function's line table names
    that interval (nlang/core/LineTable.h). The ordinary path never
    asks: the question comes up on exception paths (backtrace lists,
    unwind records) and in the debugger views, and the lookup lives out
    of line in FramePosition.cpp so the dispatch loop's TUs do not pull
    the table in.
---*/
#pragma once
#include "CallFrame.h"
#include <cstdint>

namespace nlang {

struct FramePosition {
    //false: the frame is in no record's interval — no instruction has
    //run in it yet, the instruction precedes the first record, or the
    //function carries no table (--no-debug-info).
    bool hasRecord = false;
    //Offset of the record group the in-flight instruction belongs to.
    uint32_t intervalStart = 0;
    //The frame's source line; 0 = no source position.
    uint32_t line = 0;
};

//The throw point of an exception raised at bytecode offset pc of this
//frame: the line of the interval the instruction sits in. A line-0
//interval has no statement, so the point is the one the frame's handler
//stack already remembers (a nested finally: the outer handler is
//entered by the inner rethrow); 0 when the stack is empty or no record
//precedes pc.
uint32_t ThrowPointLineOf(const CallFrame& frame, uint32_t pc);

//The frame's position. A numbered interval is its line. A line-0
//interval is compiler-generated code that runs for an exception — a
//handler entry, the finally rethrow, a catch filter's trampoline — so
//its position is that exception's throw point: the handler stack's top
//entry, or the search origin while a filter evaluation or an unwinding
//drain is armed (both run before any handler is entered).
FramePosition PositionOfFrame(const CallFrame& frame);

} // namespace nlang
