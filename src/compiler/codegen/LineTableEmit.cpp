/*---
    LineTableEmit.cpp — the line table's emission and its debug check
    (v0.13.22; wire v2.35). A function's source positions are data: a
    record (pc, line) lands in the function's lineTable at every
    statement start (EmitStatementAnchor), at every exception handler
    entry and the other synthetic offsets no statement owns, and at
    every foreach loop head. Debug builds re-read the finished function
    and fail the compile when the table and the bytecode disagree (the
    compiler invariants of
    docs/dev/debugger_position_metadata_design.md, §三).
---*/
#include "VmBackend.h"
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/core/BytecodeOps.h>
#include <nlang/core/BytecodeStrides.h>
#include <nlang/core/LineTable.h>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace nlang {

#ifndef NDEBUG
namespace {

//The finished function as the stride walk reads it.
struct CodeWalk {
    std::vector<uint32_t> boundaries;   //every instruction's offset
    //Each OP_DebugInfo: (pc, its 16-bit line operand).
    std::vector<std::pair<uint32_t, uint32_t>> anchors;
    std::vector<uint32_t> rethrows;     //each OP_Rethrow's offset
};

CodeWalk WalkCode(const std::vector<uint8_t>& bytecode)
{
    CodeWalk walk;
    size_t pos = 0;
    while (pos < bytecode.size()) {
        const OpCode op = static_cast<OpCode>(bytecode[pos]);
        walk.boundaries.push_back(static_cast<uint32_t>(pos));
        if (op == OpCode::OP_DebugInfo) {
            walk.anchors.emplace_back(static_cast<uint32_t>(pos),
                static_cast<uint32_t>(bytecode[pos + 1]
                                      | (bytecode[pos + 2] << 8)));
        } else if (op == OpCode::OP_Rethrow) {
            walk.rethrows.push_back(static_cast<uint32_t>(pos));
        }
        pos += InstructionStride(op);
    }
    return walk;
}

bool HasRecordAt(const std::vector<LineTableEntry>& table, uint32_t pc)
{
    for (const LineTableEntry& e : table)
        if (e.pc == pc)
            return true;
    return false;
}

//Records and statement anchors advance in lockstep: every record sits
//on an instruction boundary, no pc descends, each anchor has a numbered
//record of its line right at its offset, and the numbered records no
//anchor carries are exactly the foreach loop-head records.
std::string AnchorDefect(const std::vector<LineTableEntry>& table,
                         const CodeWalk& walk, uint32_t loopHeadRecords)
{
    uint32_t heads = 0;
    size_t a = 0;   //the next statement anchor
    for (size_t r = 0; r < table.size(); ++r) {
        const LineTableEntry& e = table[r];
        const std::string where = "record " + std::to_string(r) + " (pc "
            + std::to_string(e.pc) + ", line " + std::to_string(e.line)
            + ")";
        if (!std::binary_search(walk.boundaries.begin(),
                                walk.boundaries.end(), e.pc))
            return where + " is not on an instruction boundary";
        if (r > 0 && e.pc < table[r - 1].pc)
            return where + " descends";
        if (e.line == 0)
            continue;
        if (a < walk.anchors.size() && walk.anchors[a].first == e.pc) {
            if (walk.anchors[a].second != (e.line & 0xFFFFu))
                return where + " disagrees with the statement anchor of "
                    "line " + std::to_string(walk.anchors[a].second);
            ++a;
        } else if (a < walk.anchors.size() && e.pc < walk.anchors[a].first) {
            ++heads;   //strictly between two anchors: a foreach loop head
        } else {
            return where + " has no statement anchor";
        }
    }
    if (a != walk.anchors.size())
        return "the statement anchor of line "
            + std::to_string(walk.anchors[a].second) + " (pc "
            + std::to_string(walk.anchors[a].first) + ") has no record";
    if (heads != loopHeadRecords)
        return std::to_string(heads) + " loop-head records for "
            + std::to_string(loopHeadRecords) + " foreach loop heads";
    return std::string();
}

//Every exception handler entry and every catch filter trampoline has a
//record at its offset (an entry that is a statement start uses that
//statement's record; any other is a line-0 record).
std::string HandlerDefect(const std::vector<LineTableEntry>& table,
                          const std::vector<TryBlock>& tryBlocks)
{
    for (const TryBlock& tb : tryBlocks) {
        if (!HasRecordAt(table, tb.handlerPc))
            return "the handler entry at pc " + std::to_string(tb.handlerPc)
                + " has no record";
        if (tb.filterPc != 0 && !HasRecordAt(table, tb.filterPc))
            return "the catch filter trampoline at pc "
                + std::to_string(tb.filterPc) + " has no record";
    }
    return std::string();
}

//Every rethrow is a statement start or sits in a line-0 interval.
//Transitional third arm: while the anchors are still instructions, a
//`throw;` statement's record sits at its anchor, 3 bytes ahead of the
//rethrow itself.
std::string RethrowDefect(const std::vector<LineTableEntry>& table,
                          const CodeWalk& walk)
{
    for (uint32_t pc : walk.rethrows) {
        const LineTablePosition pos = LookupLineTable(table, pc);
        const bool synthetic = pos.hasRecord && pos.line == 0;
        const bool start = std::any_of(
            table.begin(), table.end(),
            [pc](const LineTableEntry& e) { return e.line != 0 && e.pc == pc; });
        const bool anchored = std::any_of(
            walk.anchors.begin(), walk.anchors.end(),
            [pc](const std::pair<uint32_t, uint32_t>& a) {
                return a.first + 3 == pc;
            });
        if (!synthetic && !start && !anchored)
            return "the rethrow at pc " + std::to_string(pc)
                + " is neither a statement start nor in a line-0 interval";
    }
    return std::string();
}

} // namespace
#endif   //NDEBUG

//--no-debug-info strips the anchors, and with them the records: a
//stripped artifact carries empty tables. A null env (no
//BuildEnvironment injected) keeps positions.
bool VmBackend::LineTableStripped() const
{
    return m_pEnv && m_pEnv->Params().m_bStripDebugInfo;
}

//The statement's source line, uncapped; 0 when it has no script
//location.
uint32_t VmBackend::StatementLine(const SyntaxNode& stmt) const
{
    const auto* pScript =
        dynamic_cast<const ScriptLocation*>(stmt.Location());
    if (!pScript)
        return 0;
    return static_cast<uint32_t>(pScript->m_nStartLine);
}

//Record (pc, line) at the current offset. The table stays minimal: a
//record replaces the line-0 record a handler entry left at the same
//offset once that entry turns out to be a statement start (the
//statement's record is the position's line), and a record equal to the
//last one is not written twice.
void VmBackend::EmitLineRecord(BytecodeEmitter& emitter, uint32_t line)
{
    if (LineTableStripped() || m_currFunc == nullptr)
        return;
    std::vector<LineTableEntry>& table = m_currFunc->func->lineTable;
    const uint32_t pc = static_cast<uint32_t>(emitter.CurrentOffset());
    if (!table.empty() && table.back().pc == pc) {
        if (table.back().line == 0)
            table.back().line = line;
        return;
    }
    table.push_back({pc, line});
}

//A line-0 record at the current offset unless the offset already names
//a position: compiler-generated code no statement owns starts here.
void VmBackend::EmitSyntheticRecord(BytecodeEmitter& emitter)
{
    if (LineTableStripped() || m_currFunc == nullptr)
        return;
    std::vector<LineTableEntry>& table = m_currFunc->func->lineTable;
    if (!table.empty() && table.back().pc == emitter.CurrentOffset())
        return;
    table.push_back({static_cast<uint32_t>(emitter.CurrentOffset()), 0});
}

//The foreach loop head — where the back-edge lands — keeps a record of
//the foreach line, so the instructions of every later iteration report
//that line (an exception in the loop's own code points there).
void VmBackend::EmitForeachLoopHeadRecord(SnForeachStmt& fe,
                                          BytecodeEmitter& emitter)
{
    const uint32_t line = StatementLine(fe);
    if (LineTableStripped() || m_currFunc == nullptr || line == 0)
        return;
    EmitLineRecord(emitter, line);
    ++m_currFunc->foreachHeadRecords;
}

//Debug-build tripwire: the finished function's table and its bytecode
//must agree (design §三 — a violation is a compiler error). Release
//builds compile it away.
void VmBackend::CheckLineTableInvariants(const SnFunction& func,
                                         const CompiledFunction& compiled,
                                         uint32_t loopHeadRecords) const
{
#ifdef NDEBUG
    (void)func;
    (void)compiled;
    (void)loopHeadRecords;
#else
    const std::vector<LineTableEntry>& table = compiled.lineTable;
    const CodeWalk walk = WalkCode(compiled.bytecode);
    std::string defect = AnchorDefect(table, walk, loopHeadRecords);
    //A stripped artifact has no records by design, so the handler and
    //rethrow rules — rules about source positions — do not apply to it.
    if (defect.empty() && !LineTableStripped()) {
        defect = HandlerDefect(table, compiled.tryBlocks);
        if (defect.empty())
            defect = RethrowDefect(table, walk);
    }
    if (!defect.empty())
        throw std::runtime_error("VmBackend: line table of function '"
                                 + func.Name() + "': " + defect);
#endif
}

} // namespace nlang
