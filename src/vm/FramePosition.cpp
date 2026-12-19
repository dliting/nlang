/*---
    FramePosition.cpp — a call frame's source position from the line
    table (v0.13.22; the rules are FramePosition.h's). One table lookup
    per question: the last record at or below the offset opens the
    interval, and its group's line says whether a statement owns it.
---*/
#include "FramePosition.h"
#include <nlang/core/LineTable.h>

namespace nlang {

uint32_t ThrowPointLineOf(const CallFrame& frame, uint32_t pc)
{
    if (frame.func == nullptr)
        return 0;
    const LineTablePosition pos =
        LookupLineTable(frame.func->lineTable, pc);
    if (pos.line != 0)
        return pos.line;
    //Code before the first record has no position at all; the handler
    //stack only speaks for a line-0 interval.
    if (!pos.hasRecord || frame.handlerExcStack.empty())
        return 0;
    return frame.handlerExcStack.back().throwLine;
}

FramePosition PositionOfFrame(const CallFrame& frame)
{
    FramePosition fp;
    //kNoOpPc: the frame was pushed and no instruction has run in it
    //yet (an offset no instruction can occupy, see CallFrame.h).
    if (frame.func == nullptr || frame.opPc == kNoOpPc)
        return fp;
    const LineTablePosition pos =
        LookupLineTable(frame.func->lineTable, frame.opPc);
    if (!pos.hasRecord)
        return fp;   //before the first record, or a stripped artifact
    fp.hasRecord = true;
    fp.intervalStart = pos.intervalStart;
    if (pos.line != 0) {
        fp.line = pos.line;
        return fp;
    }
    if (frame.search.searchPc != kNoSearchPc)
        fp.line = ThrowPointLineOf(frame, frame.search.searchPc);
    else if (!frame.handlerExcStack.empty())
        fp.line = frame.handlerExcStack.back().throwLine;
    return fp;
}

} // namespace nlang
