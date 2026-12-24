/*---
    DisassemblerCalls.cpp — the call and func-value printers (0.13.1a
    split from Disassembler.cpp; the printers decode the descriptor
    operand the frame-cell channel carries).
---*/
#include "DisassemblerPrinters.h"

namespace nlang {

void PrintCallDirect(BytecodeReader &r, std::ostringstream &out,    const std::string &head, const CompiledModule &module) {
    uint16_t funcIdx = r.ReadUint16();
    uint16_t base = r.ReadUint16();
    uint16_t descIdx = r.ReadUint16();
    uint16_t ownDescIdx = r.ReadUint16();
    out << head << " [" << funcIdx << "]";
    if (funcIdx < module.functions.size())
        out << " " << module.functions[funcIdx].name;
    out << " base=" << base << " desc=0x" << std::hex << descIdx
        << " own=0x" << ownDescIdx << std::dec;
    out << "\n";
}

//Bound-method direct call: "[i] name base=b" — no descriptor operand
//(the receiver fills the cell).
void PrintCallMethodDirect(BytecodeReader &r, std::ostringstream &out,    const std::string &head, const CompiledModule &module) {
    uint16_t funcIdx = r.ReadUint16();
    uint16_t base = r.ReadUint16();
    uint16_t ownDescIdx = r.ReadUint16();
    out << head << " [" << funcIdx << "]";
    if (funcIdx < module.functions.size())
        out << " " << module.functions[funcIdx].name;
    out << " base=" << base << " own=0x" << std::hex << ownDescIdx
        << std::dec;
    out << "\n";
}

//By-name method call: method=<string-pool idx> "name" base=b.
void PrintCallByName(BytecodeReader &r, std::ostringstream &out,    const std::string &head, const CompiledModule &module) {
    uint16_t methodIdx = r.ReadUint16();
    uint16_t base = r.ReadUint16();
    uint16_t ownDescIdx = r.ReadUint16();
    out << head << " method=" << methodIdx;
    if (methodIdx < module.stringConstants.size())
        out << " \"" << module.stringConstants[methodIdx] << "\"";
    out << " base=" << base << " own=0x" << std::hex << ownDescIdx
        << std::dec;
    out << "\n";
}

//v0.13.23 defer_push: tailPc, slotBase, argCells — the staged-cell window
//plus the offset of the compiler-duplicated call-tail copy the drain
//jumps into (the copy ends at defer_done).
void PrintDeferPush(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &) {
    uint16_t tailPc = r.ReadUint16();
    uint16_t slotBase = r.ReadUint16();
    uint16_t argCells = r.ReadUint16();
    out << head << " tail=" << tailPc
        << " base=" << slotBase << " cells=" << argCells << "\n";
}

//MakeFunc: funcIdx + descriptor row (v2.23) — the desc= token mirrors
//the direct-call lines (the descriptor table names the row).
void PrintMakeFuncDesc(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &module) {
    uint16_t funcIdx = r.ReadUint16();
    uint16_t descIdx = r.ReadUint16();
    out << head << " funcIdx=" << funcIdx;
    if (funcIdx < module.functions.size())
        out << " (" << module.functions[funcIdx].name << ")";
    out << " desc=0x" << std::hex << descIdx << std::dec;
    if (descIdx < module.descriptorTable.size()
        && !module.descriptorTable[descIdx].spelling.empty())
        out << " (" << module.descriptorTable[descIdx].spelling << ")";
    out << "\n";
}

//funcIdx line with "(name)" suffix (MakeBoundFunc only — MakeFunc
//carries the second descriptor word and renders above).
void PrintMakeFuncIdx(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &module) {
    uint16_t funcIdx = r.ReadUint16();
    out << head << " funcIdx=" << funcIdx;
    if (funcIdx < module.functions.size())
        out << " (" << module.functions[funcIdx].name << ")";
    out << "\n";
}

void PrintMakeVFunc(BytecodeReader &r, std::ostringstream &out,
    const std::string &head, const CompiledModule &module) {
    uint16_t nameIdx = r.ReadUint16();
    uint16_t sigDesc = r.ReadUint16();
    uint16_t ownCount = r.ReadUint16();
    out << head << " nameIdx=" << nameIdx;
    if (nameIdx < module.stringConstants.size())
        out << " (" << module.stringConstants[nameIdx] << ")";
    out << " sig=" << sigDesc << " own=" << ownCount << "\n";
}

} // namespace nlang
