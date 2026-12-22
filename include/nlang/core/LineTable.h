/*---
    LineTable.h — the per-function line table (public header, v2.36).
    A function's source positions are data, not instructions: one
    (pc, line) record per statement start plus the synthetic intervals
    no statement owns, sorted by non-descending pc. The compiler writes
    the table beside the bytecode (LineTableEmit.cpp), the loader
    validates it with the function record and the linker checks that
    every record sits on an instruction boundary (both in LineTable.cpp's
    wire section and NcuLinkerRemap.cpp), and every position reader —
    the debugger, the error reporter — goes through the two lookups
    below: the single implementation of the lookup rules. The
    disassembler's statement-start annotation is a different question
    (a record exactly at the instruction's offset, not the covering
    interval) and has its own cursor merge in Disassembler.cpp. Design:
    docs/dev/debugger_position_metadata_design.md (§三).
---*/
#pragma once
#include <cstdint>
#include <vector>

namespace nlang {

//One record: from bytecode offset `pc` on, the executing instruction
//belongs to source `line`. line 0 is a synthetic interval — compiler-
//generated code no statement owns (an exception handler entry that is
//not a statement start, the finally exception path's rethrow, a catch
//filter trampoline). Several records may share one offset: they name
//one position, and the last numbered record (line != 0) of that group
//is its line.
struct LineTableEntry {
    uint32_t pc = 0;
    uint32_t line = 0;
};

inline bool operator==(const LineTableEntry& a, const LineTableEntry& b) {
    return a.pc == b.pc && a.line == b.line;
}
inline bool operator!=(const LineTableEntry& a, const LineTableEntry& b) {
    return !(a == b);
}

//The position of one bytecode offset. Instructions before the first
//record have none (hasRecord = false). A synthetic interval reports
//line 0 under hasRecord = true.
struct LineTablePosition {
    uint32_t intervalStart = 0;   //pc of the record group covering the offset
    uint32_t line = 0;            //the group's line; 0 = synthetic
    bool hasRecord = false;       //false: the offset precedes the first record
};

//Position of `pc` in a pc-sorted `table`: the group of records at the
//greatest record pc <= `pc`. The group's line is its last numbered
//record's line; a group without one is a synthetic interval.
LineTablePosition LookupLineTable(const std::vector<LineTableEntry>& table,
                                  uint32_t pc);

//Bytecode offsets of `line`'s numbered records, ascending and deduped —
//where a breakpoint on that line binds. Empty for line 0 and for a
//line without records.
std::vector<uint32_t> LineTableOffsetsForLine(
    const std::vector<LineTableEntry>& table, uint32_t line);

//True when any function's line table carries a numbered record: the
//module can host breakpoints and stepping. The records are the one
//source of truth for positions and checkpoints (v0.13.22).
struct CompiledModule;
bool ModuleHasSourcePositions(const CompiledModule& module);

//Corrupt-image ceiling on a function's record count: the wire count is
//a u32, and the loader rejects anything above this before it resizes.
//The largest real table (one record per statement and per handler
//entry of one function) is orders of magnitude below it.
constexpr uint32_t kMaxLineTableEntries = 1u << 20;

} // namespace nlang
