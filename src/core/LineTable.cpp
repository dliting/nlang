/*---
    LineTable.cpp — the line table's lookups and its wire pair (v2.36).
    The lookup rules have one implementation and it is here: every
    reader of a source position goes through LookupLineTable /
    LineTableOffsetsForLine. The wire section mirrors the function
    record's layout: the table rides right after the bytecode array,
    written by WriteLineTable (ModuleSaverRecordsFuncs.cpp) and read by
    ReadLineTable (ModuleLoaderRecords.cpp). The loader validates what
    needs no code walk — the count, the pc order, the bytecode bounds —
    and the linker's stride walk checks the instruction boundaries
    (NcuRemapBytecodeOperands).
---*/
#include "nlang/core/LineTable.h"
#include "nlang/core/CompiledModule.h"
#include "ModuleLoaderRecords.h"
#include "ModuleSaverRecords.h"
#include <algorithm>
#include <stdexcept>
#include <string>

namespace nlang {

LineTablePosition LookupLineTable(const std::vector<LineTableEntry>& table,
                                  uint32_t pc)
{
    LineTablePosition pos;
    //The first record past `pc`; the one ahead of it is the last
    //record whose pc <= `pc`.
    auto next = std::upper_bound(
        table.begin(), table.end(), pc,
        [](uint32_t offset, const LineTableEntry& e) { return offset < e.pc; });
    if (next == table.begin())
        return pos;
    pos.hasRecord = true;
    size_t last = static_cast<size_t>(next - table.begin()) - 1;
    pos.intervalStart = table[last].pc;
    //The records at that offset are one position; its line is the last
    //numbered record's. Equal pcs are adjacent in a pc-sorted table.
    for (size_t i = last + 1;
         i-- > 0 && table[i].pc == pos.intervalStart;) {
        if (table[i].line != 0) {
            pos.line = table[i].line;
            break;
        }
    }
    return pos;
}

std::vector<uint32_t> LineTableOffsetsForLine(
    const std::vector<LineTableEntry>& table, uint32_t line)
{
    std::vector<uint32_t> offsets;
    if (line == 0)
        return offsets;
    for (const LineTableEntry& e : table) {
        if (e.line == line && (offsets.empty() || offsets.back() != e.pc))
            offsets.push_back(e.pc);
    }
    return offsets;
}

bool ModuleHasSourcePositions(const CompiledModule& module)
{
    for (const CompiledFunction& func : module.functions) {
        for (const LineTableEntry& e : func.lineTable)
            if (e.line != 0)
                return true;
    }
    return false;
}

//--- the wire pair ---------------------------------------------------------
//u32 count + per record two u32: pc, line. One width for all three
//fields keeps the section a plain run of u32; the line is the field
//that needs it (source lines are uncapped — the anchor operand
//truncates them to 16 bits). kMaxLineTableEntries is the corrupt-image
//ceiling a reader can check before allocating.

void WriteLineTable(std::ostream& fs, const std::vector<LineTableEntry>& table)
{
    uint32_t count = static_cast<uint32_t>(table.size());
    fs.write(reinterpret_cast<const char*>(&count), sizeof(count));
    for (const LineTableEntry& e : table) {
        fs.write(reinterpret_cast<const char*>(&e.pc), sizeof(e.pc));
        fs.write(reinterpret_cast<const char*>(&e.line), sizeof(e.line));
    }
}

void ReadLineTable(std::istream& fs, uint32_t bytecodeSize,
                   CompiledFunction& func)
{
    uint32_t count = 0;
    fs.read(reinterpret_cast<char*>(&count), sizeof(count));
    if (!fs.good() || count > kMaxLineTableEntries)
        throw std::runtime_error("Invalid module: bad line table count in '"
                                 + func.name + "'");
    std::vector<LineTableEntry> table;
    table.reserve(count);
    for (uint32_t j = 0; j < count; ++j) {
        LineTableEntry entry;
        fs.read(reinterpret_cast<char*>(&entry.pc), sizeof(entry.pc));
        fs.read(reinterpret_cast<char*>(&entry.line), sizeof(entry.line));
        if (!fs.good())
            throw std::runtime_error("Invalid module: truncated line table in '"
                                     + func.name + "'");
        if (entry.pc >= bytecodeSize
            || (j > 0 && entry.pc < table.back().pc)) {
            throw std::runtime_error(
                "Invalid module: line table entry " + std::to_string(j)
                + " (pc " + std::to_string(entry.pc) + ") is descending or"
                + " outside the bytecode in '" + func.name + "'");
        }
        table.push_back(entry);
    }
    func.lineTable = std::move(table);
}

} // namespace nlang
