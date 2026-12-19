// --- shared disassembler (ndisasm CLI + ndb `x`): the driver and the
// printers that decode. DisassembleCode walks a function's bytecode by
// InstructionStride and prints each instruction through its row of the
// per-opcode printer table (DisassemblerTable.h); a printer reads
// operands only, so it can never desync the listing.

#include <nlang/core/Disassembler.h>
#include <nlang/runtime/StackDump.h>
#include "DisassemblerTable.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace nlang {

//--- operand-shape printers: one operand shape per function; the line
//is "head + formatted operands + newline" (head = "0042: name").

void PrintI32(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    char buf[48];
    snprintf(buf, sizeof(buf), " %d", r.ReadInt32());
    out << head << buf << "\n";
}

void PrintF32(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    char buf[48];
    snprintf(buf, sizeof(buf), " %g", r.ReadFloat());
    out << head << buf << "\n";
}

//Sign-extended int16 jump target printed as 4 hex digits ("->0042").
void PrintJumpTarget(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    int16_t target = r.ReadInt16();
    char buf[48];
    snprintf(buf, sizeof(buf), " ->%04x",
             static_cast<unsigned>(static_cast<int16_t>(target)));
    out << head << buf << "\n";
}

//int16 sign-extended hex target + uint16 local (conditional jump).
void PrintJumpCond(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    int16_t target = r.ReadInt16();
    uint16_t localOff = r.ReadUint16();
    char buf[48];
    snprintf(buf, sizeof(buf), " ->%04x %u",
             static_cast<unsigned>(static_cast<int16_t>(target)), localOff);
    out << head << buf << "\n";
}

//uint16 jump-to-next printed as 4 hex digits (switch case chains).
void PrintCaseNext(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    uint16_t next = r.ReadUint16();
    char buf[48];
    snprintf(buf, sizeof(buf), " ->%04x", static_cast<unsigned>(next));
    out << head << buf << "\n";
}

void PrintI64(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    char buf[48];
    snprintf(buf, sizeof(buf), " %lld",
             static_cast<long long>(r.ReadInt64()));
    out << head << buf << "\n";
}

void PrintF64(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    char buf[48];
    snprintf(buf, sizeof(buf), " %.17g", r.ReadDouble());
    out << head << buf << "\n";
}

//--- module-table printers: append the looked-up name when idx is in
//range.

void PrintConstString(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &module) {
    uint16_t idx = r.ReadUint16();
    out << head << " [" << idx << "]";
    if (idx < module.stringConstants.size())
        out << " \"" << module.stringConstants[idx] << "\"";
    out << "\n";
}

void PrintEnumToStr(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &module) {
    uint16_t enumDefIdx = r.ReadUint16();
    out << head << " enumDefIdx=" << enumDefIdx;
    if (enumDefIdx < module.enumNames.size())
        out << " (values=" << module.enumNames[enumDefIdx].size() << ")";
    out << "\n";
}

void PrintNew(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &module) {
    uint16_t dst = r.ReadUint16();
    uint16_t classIdx = r.ReadUint16();
    uint16_t descIdx = r.ReadUint16();
    out << head << " " << dst << " class=" << classIdx;
    if (classIdx < module.classes.size())
        out << " " << module.classes[classIdx].name;
    //v0.13.1: the instantiation descriptor row (0xFFFF = none; composition
    //rows compose at run time, so the spelling prints as a row tag).
    if (descIdx != 0xFFFF
        && descIdx < module.descriptorTable.size()) {
        const auto& row = module.descriptorTable[descIdx];
        if (row.composition.empty())
            out << " desc=" << row.spelling;
        else
            out << " desc=composition#" << descIdx;
    } else
        out << " desc=none";
    out << "\n";
}

//v0.13.1: dst is a frame offset, the ordinal the declared
//type-parameter position.
void PrintTypeNameArg(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    uint16_t dst = r.ReadUint16();
    uint8_t ordinal = r.ReadByte();
    out << head << " dst=" << dst << " ordinal="
        << static_cast<unsigned>(ordinal) << "\n";
}

//v0.13.21 Task 6: the mixed-pair guard — the parameter slot, the packed
//ordinal|form word (form in the high byte) and the parameter name's
//string-constant row.
void PrintCheckLiteralDomain(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    uint16_t slot = r.ReadUint16();
    uint16_t packed = r.ReadUint16();
    uint16_t nameIdx = r.ReadUint16();
    out << head << " slot=" << slot << " ordinal="
        << static_cast<unsigned>(packed & 0xFF) << " form="
        << static_cast<unsigned>(packed >> 8) << " name="
        << nameIdx << "\n";
}

namespace {

//"0042: name" — the head every printer starts its line with.
std::string LineHead(size_t pc, OpCode op) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%04zx: ", pc);
    return std::string(buf) + OpCodeName(op);
}

//A byte no table row names: no printer, and no extent to advance by.
std::string UnknownOpText(size_t pc, OpCode op) {
    char buf[48];
    snprintf(buf, sizeof(buf), "%04zx: unknown_op(%d)\n", pc,
             static_cast<int>(op));
    return buf;
}

//The printers end their line with '\n'; DisasmLine carries none.
std::string TrimNewline(std::string text) {
    if (!text.empty() && text.back() == '\n')
        text.pop_back();
    return text;
}

//The line annotated on the instruction at `pc`: the last numbered
//record of the group AT that offset (the line table's own group rule).
//0 = no numbered record here — not a statement start, no annotation.
//Records are pc-sorted and the disassembly walk ascends, so one shared
//cursor makes the merge O(records + lines).
uint32_t SourceLineAt(const CompiledFunction& func, size_t pc,
                      size_t& recIdx) {
    const std::vector<LineTableEntry>& table = func.lineTable;
    while (recIdx < table.size() && table[recIdx].pc < pc)
        ++recIdx;
    uint32_t line = 0;
    for (size_t i = recIdx;
         i < table.size() && table[i].pc == pc; ++i) {
        if (table[i].line != 0)
            line = table[i].line;
    }
    return line;
}

} // namespace

std::vector<DisasmLine> DisassembleCode(const CompiledFunction& func,
    const CompiledModule& module) {
    std::vector<DisasmLine> lines;
    const std::vector<uint8_t>& bc = func.bytecode;
    size_t recIdx = 0;
    size_t pc = 0;
    while (pc < bc.size()) {
        const auto op = static_cast<OpCode>(bc[pc]);
        if (static_cast<size_t>(op) >= disasm::kOpCodeCount) {
            //A corrupt image ends the listing at the bad byte.
            lines.push_back({static_cast<uint32_t>(pc),
                             TrimNewline(UnknownOpText(pc, op)), 0});
            break;
        }
        const size_t stride = InstructionStride(op);
        //One instruction at a time, zero-padded to its full extent: a
        //printer can read neither into the next instruction nor past a
        //truncated tail.
        uint8_t image[kMaxInstructionStride] = {};
        std::memcpy(image, bc.data() + pc,
                    std::min(stride, bc.size() - pc));
        BytecodeReader reader(image, stride);
        reader.ReadOp();
        std::ostringstream out;
        kDisasmPrinters[static_cast<size_t>(op)](
            reader, out, LineHead(pc, op), module);
        //Printers read operands only; the cursor is the driver's.
        NLANG_ASSERT(reader.CurrentOffset() == stride);
        lines.push_back({static_cast<uint32_t>(pc),
                         TrimNewline(out.str()),
                         SourceLineAt(func, pc, recIdx)});
        pc += stride;
    }
    return lines;
}

std::string DisassembleTryBlocks(const CompiledFunction& func) {
    std::ostringstream out;
    //Phase 9d: dump tryBlocks exception-handling table. v0.13.20 Task 9
    //added the instantiation-identity row (desc=0xFFFF = class walk alone).
    if (!func.tryBlocks.empty()) {
        out << "  try blocks:\n";
        for (const auto& tb : func.tryBlocks) {
            out << "    [" << tb.startPc << ".." << tb.endPc
                << ") handler=" << tb.handlerPc
                << " class=";
            //v0.13.23 Task 7: catch alternatives list every arm's class
            //row (`|`-joined); the guard rows stay the bare 0xFFFF.
            for (size_t n = 0; n < tb.typeIndices.size(); ++n) {
                if (n != 0)
                    out << "|";
                out << tb.typeIndices[n];
            }
            //v0.13.20 D-8 × v0.13.23 alternatives (merged): the parallel
            //closed-instantiation rows print arm-aligned right after
            //the class list, `-` for the plain arms; the word is spelled
            //out only when some arm carries one, keeping the plain rows
            //at their pre-v0.13.20 shape.
            bool anyDesc = false;
            for (uint16_t d : tb.armDescRowIdxs)
                anyDesc = anyDesc || d != kInstDescNone;
            if (anyDesc) {
                out << " desc=";
                for (size_t n = 0; n < tb.armDescRowIdxs.size(); ++n) {
                    if (n != 0)
                        out << "|";
                    if (tb.armDescRowIdxs[n] == kInstDescNone)
                        out << "-";
                    else
                        out << tb.armDescRowIdxs[n];
                }
            }
            out << " catchLocal=" << tb.catchLocalOff;
            //v0.13.23 filters: only spelling out the word when set keeps
            //the filter-free rows at their pre-Task-6 shape.
            if (tb.filterPc != 0)
                out << " filter=" << tb.filterPc;
            out << "\n";
        }
    }
    return out.str();
}

} // namespace nlang
