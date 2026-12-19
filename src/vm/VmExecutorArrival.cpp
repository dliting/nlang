// --- VmExecutor statement-arrival checkpoints (v0.13.22) ---
// The dispatch loop's arrival check answers two questions per
// instruction while a debug front end is installed: does this offset
// open a statement (the cached bitmap built from the line table's
// numbered records), and if so it fires the OnStatement checkpoint.
// Separate TU by design: the arrival rules live together, apart from
// the frozen-time read view in VmExecutorDebug.cpp.

#include "VmExecutor.h"
#include "FramePosition.h"
#include "IDebugHooks.h"
#include <vector>

namespace nlang {

//v0.13.22 Task 6: the OnStatement checkpoint, fired by the dispatch
//loop's arrival check when the in-flight instruction opens a statement
//(its offset carries a numbered line-table record). The callback runs
//with the program frozen at this statement; returning resumes in
//place. K4: every context checkpoints (breakpoints and stepping cover
//spawned contexts; the stop payload identifies which one).
void VmExecutor::FireOnStatementArrival(uint16_t opPc) {
    if (!DebugHooksActive()) return;
    DebugStopInfo stop;
    stop.contextId = m_spScheduler->CurrentContextId();
    if (!EvalStack().empty()) {
        //The frame has already stored opPc, so PositionOfFrame reads
        //this statement's interval. The checkpoint pc is the arrival
        //offset itself — the record's pc, the statement's first
        //instruction; breakpoints bind to the same offsets.
        const FramePosition pos = PositionOfFrame(EvalStack().back());
        stop.pc = opPc;
        stop.line = pos.line;
    }
    stop.funcIdx = CurrentFuncIdx();
    stop.depth = EvalStack().size();
    m_pDebugHooks->OnStatement(stop, *this);
    SyncDebugFocus();
}

//The cold builder behind VmExecutor.h's inline StatementStartBitsOf
//lookup: one bit per instruction offset, set where the line table
//records a numbered statement start (line-0 records mark synthetic
//code — no statement arrives there). A stripped artifact (empty
//tables) yields an all-zero bitmap: no checkpoints, the
//--no-debug-info contract unchanged. v0.13.22 Task 7 moved the
//cache-hit path into the header (the dispatch loop queries it per
//instruction); this definition runs only at first use per function
//— RebuildStatementStartBits prebuilds every row at run start and
//on hook changes, so an inline dispatch segment never calls here.
const std::vector<uint64_t>& VmExecutor::BuildStatementStartBitsOf(
    const CompiledFunction& func) {
    static const std::vector<uint64_t> kNoBits;
    if (!m_currModule)
        return kNoBits;
    const auto& funcs = m_currModule->functions;
    const size_t idx = static_cast<size_t>(&func - funcs.data());
    if (funcs.empty() || idx >= funcs.size())
        return kNoBits;
    if (m_statementStartBits.size() <= idx)
        m_statementStartBits.resize(idx + 1);
    std::vector<uint64_t>& bits = m_statementStartBits[idx];
    if (bits.empty()) {
        bits.assign((func.bytecode.size() >> 6) + 1, 0);
        for (const LineTableEntry& e : func.lineTable) {
            if (e.line == 0 || e.pc >= func.bytecode.size())
                continue;
            bits[e.pc >> 6] |= static_cast<uint64_t>(1) << (e.pc & 63);
        }
    }
    return bits;
}

//Drop the cached bitmaps; the next use rebuilds them from the current
//module's line tables. With no front end installed the vector just
//stays empty (the dispatch loop never queries it). Called under the
//GIL or before any carrier runs — the cache is plain per-run state.
void VmExecutor::RebuildStatementStartBits() {
    m_statementStartBits.clear();
    if (!m_pDebugHooks || !m_currModule)
        return;
    for (const CompiledFunction& fn : m_currModule->functions)
        BuildStatementStartBitsOf(fn);
}

} // namespace nlang
