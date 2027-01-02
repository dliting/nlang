#pragma once
// --- the disassembler's printers ---
// One printer per operand shape. A printer reads its instruction's
// operands from a reader positioned after the opcode byte and appends
// one "head + operands\n" line (head = "0042: name"). It never moves
// past its own instruction: DisassembleCode owns the cursor and
// advances it by InstructionStride, so a printer that reads too few or
// too many bytes trips the driver's debug assert.
// DisassemblerTable.h binds every OpCode to its printer.

#include <nlang/core/BytecodeReader.h>
#include <nlang/core/CompiledModule.h>
#include "DisassemblerFormat.h"
#include <sstream>
#include <string>

namespace nlang {

//Reads one instruction's operands (the opcode byte is already
//consumed) and appends the instruction's line.
using DisasmPrinter = void (*)(BytecodeReader &r, std::ostringstream &out,
                               const std::string &head,
                               const CompiledModule &module);

//--- the fixed operand shapes: one named printer per (word count,
//format) pair the opcode table uses, over the shared formatters of
//DisassemblerFormat.h.

//No operands.
inline void PrintPlain(BytecodeReader &, std::ostringstream &out,
                       const std::string &head, const CompiledModule &) {
    EmitPlain(out, head);
}

#define NLANG_DISASM_U16(Name, Count, Fmt)                                  \
    inline void Name(BytecodeReader &r, std::ostringstream &out,            \
                     const std::string &head, const CompiledModule &)       \
    {                                                                       \
        DisasmU16xN(Count, r, out, head, Fmt);                              \
    }
#define NLANG_DISASM_TAG_U16(Name, Count, Fmt)                              \
    inline void Name(BytecodeReader &r, std::ostringstream &out,            \
                     const std::string &head, const CompiledModule &)       \
    {                                                                       \
        DisasmTagU16xN(Count, r, out, head, Fmt);                           \
    }
#define NLANG_DISASM_U8_TAG(Name, Label)                                    \
    inline void Name(BytecodeReader &r, std::ostringstream &out,            \
                     const std::string &head, const CompiledModule &)       \
    {                                                                       \
        EmitU8Tag(r, out, head, Label);                                     \
    }

//Two unnamed uint16 operands (the string pair), one unnamed (a local
//slot, a switch discriminant, a block count), and the named pairs the
//families share.
NLANG_DISASM_U16(PrintU16_One, 1, " %u")
NLANG_DISASM_U16(PrintU16_Two, 2, " %u %u")
NLANG_DISASM_U16(PrintU16_Src, 1, " src=%u")
NLANG_DISASM_U16(PrintU16_TryBlkSlot, 2, " tryBlk=%u slot=%u")
NLANG_DISASM_U16(PrintU16_DstStrIdx, 3, " dst=%u str=%u idx=%u")
NLANG_DISASM_U16(PrintU16_StrOffCondCh, 4,
                 " str=%u off=%u cond=%u ch=%u")
NLANG_DISASM_U16(PrintU16_DstComposition, 2, " dst=%u composition=%u")
NLANG_DISASM_U16(PrintU16_DstOrdinalLhsRhs, 4,
                 " dst=%u ordinal=%u lhs=%u rhs=%u")
NLANG_DISASM_U16(PrintU16_DstOrdinalLhs, 3, " dst=%u ordinal=%u lhs=%u")
NLANG_DISASM_U16(PrintU16_DstSrc, 2, " dst=%u src=%u")
NLANG_DISASM_U16(PrintU16_DstBaseCell, 3, " dst=%u base=%u cell=%u")
NLANG_DISASM_U16(PrintU16_DstArr, 2, " dst=%u arr=%u")
NLANG_DISASM_U16(PrintU16_DstArrFlat, 3, " dst=%u arr=%u flat=%u")
NLANG_DISASM_U16(PrintU16_DstArrIdxBaseRank, 4,
                 " dst=%u arr=%u idxBase=%u rank=%u")
NLANG_DISASM_U16(PrintU16_ClassIdxDesc, 2, " classIdx=%u desc=%u")
NLANG_DISASM_U16(PrintU16_Struct, 1, " struct=%u")
NLANG_DISASM_U16(PrintU16_InterfaceDesc, 2, " interface=%u desc=%u")
NLANG_DISASM_U16(PrintU16_TypeDesc, 1, " typeDesc=%u")
NLANG_DISASM_U16(PrintU16_NameSigOwnBaseOwnDesc, 4,
                 " %u sig=%u own=%u base=%u ownDesc=%u")
NLANG_DISASM_U16(PrintU16_DstStructFields, 3, " %u struct=%u fields=%u")
NLANG_DISASM_U16(PrintU16_DstObjOff, 3, " %u obj=%u off=%u")
NLANG_DISASM_U16(PrintU16_ObjOffSrc, 3, " obj=%u off=%u %u")
NLANG_DISASM_U16(PrintU16_DstSrcStruct, 3, " %u %u struct=%u")
//v0.12.6 static slots: the two lazy-init gates carry an absolute Done
//target, printed in the jump printers' "->%04x" convention.
NLANG_DISASM_U16(PrintU16_DstSlot, 2, " dst=%u slot=%u")
NLANG_DISASM_U16(PrintU16_SlotSrc, 2, " slot=%u src=%u")
NLANG_DISASM_U16(PrintU16_ClassTargetKind, 3, " class=%u ->%04x kind=%u")
NLANG_DISASM_U16(PrintU16_ClassKind, 2, " class=%u kind=%u")
NLANG_DISASM_U16(PrintU16_SlotTarget, 2, " slot=%u ->%04x")
NLANG_DISASM_U16(PrintU16_Slot, 1, " slot=%u")
NLANG_DISASM_U16(PrintU16_IdBase, 2, " id=%u base=%u")
NLANG_DISASM_U16(PrintU16_CalleeBase, 2, " callee=%u base=%u")
NLANG_DISASM_U16(PrintU16_LhsRhs, 2, " lhs=%u rhs=%u")
NLANG_DISASM_U16(PrintU16_DstTypeRankDimsBaseDesc, 5,
                 " dst=%u type=%u rank=%u dimsBase=%u desc=%u")
NLANG_DISASM_U16(PrintU16_DstTypeElemsCountDesc, 5,
                 " dst=%u type=%u elems=%u count=%u desc=%u")
NLANG_DISASM_U16(PrintU16_ArrIdxBaseSrcRank, 4,
                 " arr=%u idxBase=%u src=%u rank=%u")
NLANG_DISASM_U16(PrintU16_DstArrFlatIdx, 3, " dst=%u arr=%u flatIdx=%u")
NLANG_DISASM_U16(PrintU16_DstSrcExpect, 3, " dst=%u src=%u expect=%u")
NLANG_DISASM_U16(PrintU16_DstSrcExpectDesc, 4,
                 " dst=%u src=%u expect=%u desc=%u")
NLANG_DISASM_U16(PrintU16_DstTypeDimsDesc, 4,
                 " dst=%u type=%u dims=%u desc=%u")
NLANG_DISASM_U16(PrintU16_DstArrTypeRankParams, 5,
                 " dst=%u arr=%u type=%u rank=%u params=%u")

//A leading kind byte or type-argument ordinal, then the word operands.
NLANG_DISASM_TAG_U16(PrintTagU16_TypeTagDstSrc, 2,
                     " typeTag=%d dst=%u src=%u")
NLANG_DISASM_TAG_U16(PrintTagU16_OrdinalDstSrc, 2,
                     " ordinal=%d dst=%u src=%u")
NLANG_DISASM_TAG_U16(PrintTagU16_OrdinalDstBaseCell, 3,
                     " ordinal=%d dst=%u base=%u cell=%u")

//One byte: a type tag, or the frame's type-argument ordinal.
NLANG_DISASM_U8_TAG(PrintU8Tag_TypeTag, "typeTag")
NLANG_DISASM_U8_TAG(PrintU8Tag_Ordinal, "ordinal")

//--- the printers that decode (Disassembler.cpp): immediates, jump
//targets, and the operands resolved through the module tables.
void PrintI32(BytecodeReader &r, std::ostringstream &out,
              const std::string &head, const CompiledModule &module);
void PrintF32(BytecodeReader &r, std::ostringstream &out,
              const std::string &head, const CompiledModule &module);
void PrintI64(BytecodeReader &r, std::ostringstream &out,
              const std::string &head, const CompiledModule &module);
void PrintF64(BytecodeReader &r, std::ostringstream &out,
              const std::string &head, const CompiledModule &module);
void PrintJumpTarget(BytecodeReader &r, std::ostringstream &out,
                     const std::string &head, const CompiledModule &module);
void PrintJumpCond(BytecodeReader &r, std::ostringstream &out,
                   const std::string &head, const CompiledModule &module);
void PrintCaseNext(BytecodeReader &r, std::ostringstream &out,
                   const std::string &head, const CompiledModule &module);
void PrintConstString(BytecodeReader &r, std::ostringstream &out,
                      const std::string &head, const CompiledModule &module);
void PrintEnumToStr(BytecodeReader &r, std::ostringstream &out,
                    const std::string &head, const CompiledModule &module);
void PrintNew(BytecodeReader &r, std::ostringstream &out,
              const std::string &head, const CompiledModule &module);
void PrintTypeNameArg(BytecodeReader &r, std::ostringstream &out,
                      const std::string &head, const CompiledModule &module);
void PrintCheckLiteralDomain(BytecodeReader &r, std::ostringstream &out,
                             const std::string &head,
                             const CompiledModule &module);

//The kind-immediate family (DisassemblerPrim.cpp): "add<int> 12 20",
//"cmp<long> eq 4 8", "prim_cast long -> int", "prim_to_str<float>",
//"neg<byte> 6".
void PrintPrimBinOp(BytecodeReader &r, std::ostringstream &out,
                    const std::string &head, const CompiledModule &module);
void PrintPrimCmp(BytecodeReader &r, std::ostringstream &out,
                  const std::string &head, const CompiledModule &module);
void PrintPrimCast(BytecodeReader &r, std::ostringstream &out,
                   const std::string &head, const CompiledModule &module);
void PrintPrimToStr(BytecodeReader &r, std::ostringstream &out,
                    const std::string &head, const CompiledModule &module);
void PrintPrimNeg(BytecodeReader &r, std::ostringstream &out,
                  const std::string &head, const CompiledModule &module);

//The call and func-value family (DisassemblerCalls.cpp).
void PrintCallDirect(BytecodeReader &r, std::ostringstream &out,
                     const std::string &head, const CompiledModule &module);
void PrintCallMethodDirect(BytecodeReader &r, std::ostringstream &out,
                           const std::string &head,
                           const CompiledModule &module);
void PrintCallByName(BytecodeReader &r, std::ostringstream &out,
                     const std::string &head, const CompiledModule &module);
void PrintDeferPush(BytecodeReader &r, std::ostringstream &out,
                    const std::string &head, const CompiledModule &module);
void PrintMakeFuncDesc(BytecodeReader &r, std::ostringstream &out,
                       const std::string &head, const CompiledModule &module);
void PrintMakeFuncIdx(BytecodeReader &r, std::ostringstream &out,
                      const std::string &head, const CompiledModule &module);
void PrintMakeVFunc(BytecodeReader &r, std::ostringstream &out,
                    const std::string &head, const CompiledModule &module);

} // namespace nlang
