#pragma once
#include "CompiledModule.h"
#include "BytecodeOps.h"
#include "BytecodeStrides.h"
#include <cstdint>
#include <string>
#include <vector>

namespace nlang {

//One disassembled instruction: pc = bytecode offset; text = the
//"0042: name operands" line WITHOUT indent and WITHOUT trailing
//newline (consumers add their own). sourceLine = the line of the
//numbered record at this pc (0 = none: not a statement start — the
//ndisasm/`x` annotation prints only non-zero lines).
struct DisasmLine {
    uint32_t pc = 0;
    std::string text;
    uint32_t sourceLine = 0;
};

//Instruction-line printer shared by the ndisasm CLI and the ndb `x`
//command (pure functions over (func, module) — no I/O here).
std::vector<DisasmLine> DisassembleCode(const CompiledFunction& func,
    const CompiledModule& module);
std::string DisassembleTryBlocks(const CompiledFunction& func);

//Wire-kind display name for the descriptor surfaces (ndisasm's
//struct/class field types and function return kinds): i32-style short
//names for the 12 scalar registry rows, str/struct/... for the legacy
//kinds, "unknown" otherwise. The kind immediates inside instruction
//lines render the language keywords instead (DisassemblerPrim.cpp).
const char* DisasmTypeKindName(uint16_t kind);

} // namespace nlang
