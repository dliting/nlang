#pragma once
// --- the disassembler's per-opcode printer table ---
// Positional like the name table (OpCodeTable.cpp): the slot of an
// OpCode holds the printer of that opcode's operands. The rows below
// stay grouped by operand family (the shape comments ride with them);
// BuildPrinterTable scatters them into the positional array the driver
// indexes. The static_assert at the bottom fails the build when an
// OpCode has no row — a new opcode whose printer was never written —
// and a row listed twice is a constant-expression error of its own.

#include <nlang/core/BytecodeOps.h>
#include "DisassemblerPrinters.h"
#include <array>
#include <cstddef>

namespace nlang {

struct DisasmPrinterRow {
    OpCode op;
    DisasmPrinter printer;
};

namespace disasm {

constexpr size_t kOpCodeCount = static_cast<size_t>(OpCode::OP_Count);

constexpr DisasmPrinterRow kFlowPrinters[] = {
    {OpCode::OP_Return, PrintPlain},
    {OpCode::OP_Stop, PrintPlain},
    {OpCode::OP_ParaEnd, PrintPlain},
    {OpCode::OP_Rethrow, PrintPlain},
    {OpCode::OP_PopHandler, PrintPlain},
    //v0.13.23 defer: the block mark push and the call-tail-copy end
    //carry no operands (the block identity rides the mark itself, and
    //defer_done resumes through the frame's armed drain state).
    {OpCode::OP_DeferBlockEnter, PrintPlain},
    {OpCode::OP_DeferDone, PrintPlain},
    {OpCode::OP_Jump, PrintJumpTarget},
    {OpCode::OP_JumpIfNot, PrintJumpCond},
    {OpCode::OP_Switch, PrintU16_One},
    {OpCode::OP_Case, PrintCaseNext},
    {OpCode::OP_AssertFail, PrintU16_One},
    {OpCode::OP_Throw, PrintU16_Src},
    //v0.13.23 filters: the clause record the trampoline belongs to
    //and the verdict slot (the search's arm/completion pair).
    {OpCode::OP_FilterResult, PrintU16_TryBlkSlot},
};

constexpr DisasmPrinterRow kConstPrinters[] = {
    {OpCode::OP_ConstZero, PrintPlain},
    {OpCode::OP_ConstInt32, PrintI32},
    {OpCode::OP_ConstFloat, PrintF32},
    {OpCode::OP_ConstInt64, PrintI64},
    {OpCode::OP_ConstDouble, PrintF64},
    {OpCode::OP_ConstString, PrintConstString},
    {OpCode::OP_VarLocal, PrintU16_One},
    {OpCode::OP_Assign, PrintU16_One},
    //v0.13.23 defer: the drain driver's block-mark count.
    {OpCode::OP_DeferBlockExit, PrintU16_One},
};

//The kind-immediate family (0.7.5): a type-tag byte rendered as the
//language keyword.
constexpr DisasmPrinterRow kPrimPrinters[] = {
    //kind, dst, src (binary arithmetic)
    {OpCode::OP_Add, PrintPrimBinOp},
    {OpCode::OP_Sub, PrintPrimBinOp},
    {OpCode::OP_Mul, PrintPrimBinOp},
    {OpCode::OP_Div, PrintPrimBinOp},
    {OpCode::OP_Mod, PrintPrimBinOp},
    {OpCode::OP_Shl, PrintPrimBinOp},
    {OpCode::OP_Shr, PrintPrimBinOp},
    {OpCode::OP_BitAnd, PrintPrimBinOp},
    {OpCode::OP_BitOr, PrintPrimBinOp},
    {OpCode::OP_BitXor, PrintPrimBinOp},
    //kind, cmpOp, lhs, rhs (comparison)
    {OpCode::OP_Cmp, PrintPrimCmp},
    //kind, dst (unary)
    {OpCode::OP_Neg, PrintPrimNeg},
    {OpCode::OP_BitNot, PrintPrimNeg},
    {OpCode::OP_LogicalNot, PrintU16_One},
    {OpCode::OP_PrimCast, PrintPrimCast},
    {OpCode::OP_Prim_to_str, PrintPrimToStr},
};

constexpr DisasmPrinterRow kStringPrinters[] = {
    //lhs/or dst, rhs/or src
    {OpCode::OP_Concat_str, PrintU16_Two},
    {OpCode::OP_Eq_str, PrintU16_Two},
    {OpCode::OP_Ne_str, PrintU16_Two},
    {OpCode::OP_Less_str, PrintU16_Two},
    {OpCode::OP_LessEqual_str, PrintU16_Two},
    {OpCode::OP_Greater_str, PrintU16_Two},
    {OpCode::OP_GreaterEqual_str, PrintU16_Two},
    {OpCode::OP_StrLen, PrintU16_Two},
    //0.7.5 char bridge
    {OpCode::OP_StrByteAt, PrintU16_DstStrIdx},
    {OpCode::OP_StrForeachStep, PrintU16_StrOffCondCh},
    {OpCode::OP_Array_to_str, PrintPlain},
    {OpCode::OP_Enum_to_str, PrintEnumToStr},
};

//v0.13.1: the runtime type-argument opcodes — typeName arms (dst is a
//frame offset; the ordinal is the declared type-parameter position, the
//composition index a descriptor-table row) and the D6 kind-dispatched T
//operations (0xFFFF marks the null-literal side of an equality). The
//v0.13.19 D-3 arithmetic arms share the equality pair's operand layout
//(dst, ordinal, lhs, rhs); the unary minus arm drops rhs.
constexpr DisasmPrinterRow kTypeArgPrinters[] = {
    {OpCode::OP_TypeNameArg, PrintTypeNameArg},
    {OpCode::OP_TypeNameCompose, PrintU16_DstComposition},
    //v0.13.20 Task 10: the open arm of default(T) — the TypeNameArg
    //layout exactly (dst, ordinal with the routing bit).
    {OpCode::OP_Default_T, PrintTypeNameArg},
    {OpCode::OP_Eq_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_Ne_T, PrintU16_DstOrdinalLhsRhs},
    //v0.13.19 D-3 (Task 6): the kind-dispatched T arithmetic five.
    {OpCode::OP_Add_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_Sub_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_Mul_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_Div_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_Mod_T, PrintU16_DstOrdinalLhsRhs},
    //v0.13.19 D-3 (Task 6): the unary-minus arm (no rhs).
    {OpCode::OP_Neg_T, PrintU16_DstOrdinalLhs},
    //v0.13.19 D-3 (Task 7): the kind-dispatched T relational four.
    {OpCode::OP_Lt_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_Le_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_Gt_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_Ge_T, PrintU16_DstOrdinalLhsRhs},
    //v0.13.21 Task 6: the T bitwise three share the arithmetic layout;
    //the complement arm drops rhs like OP_Neg_T.
    {OpCode::OP_BitAnd_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_BitXor_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_BitOr_T, PrintU16_DstOrdinalLhsRhs},
    {OpCode::OP_BitNot_T, PrintU16_DstOrdinalLhs},
    //v0.13.21 Task 6: the mixed-pair guard (slot, packed ordinal|form,
    //name row).
    {OpCode::OP_CheckLiteralDomain, PrintCheckLiteralDomain},
    {OpCode::OP_TypeArg_to_str, PrintU8Tag_Ordinal},
    {OpCode::OP_As_TypeParam, PrintU8Tag_Ordinal},
};

//v0.13.9 phase ③: the byref slot family — dst/src pairs, the
//cell-offset builders, and the kind-tagged dereference pair.
constexpr DisasmPrinterRow kRefPrinters[] = {
    {OpCode::OP_RefOfLocal, PrintU16_DstSrc},
    {OpCode::OP_RefOfPromoted, PrintU16_DstSrc},
    {OpCode::OP_RefHandle, PrintU16_DstSrc},
    {OpCode::OP_RefOfField, PrintU16_DstBaseCell},
    //Task 13: the generic-body field bind — ordinal + three slots.
    {OpCode::OP_RefOfField_T, PrintTagU16_OrdinalDstBaseCell},
    {OpCode::OP_RefOfElement, PrintU16_DstArrFlat},
    {OpCode::OP_RefOfElementN, PrintU16_DstArrIdxBaseRank},
    {OpCode::OP_LoadRef, PrintTagU16_TypeTagDstSrc},
    {OpCode::OP_StoreRef, PrintTagU16_TypeTagDstSrc},
    //Task 8: the T& read/store — ordinal byte + two slot operands.
    {OpCode::OP_LoadRef_T, PrintTagU16_OrdinalDstSrc},
    {OpCode::OP_StoreRef_T, PrintTagU16_OrdinalDstSrc},
};

//v0.13.15 (v2.29 for the outbound pair): the Object-slot cast rows —
//the class-channel downcast, the struct outbound unbox, the interface
//membership walk's face row, and the func signature's TypeDesc pool
//row.
constexpr DisasmPrinterRow kCastPrinters[] = {
    //v0.13.1: classIdx + descIdx (0xFFFF = no descriptor check).
    {OpCode::OP_CheckCast, PrintU16_ClassIdxDesc},
    {OpCode::OP_UnboxStruct, PrintU16_Struct},
    //v2.31: the face row plus the target's instantiation descriptor
    //row (0xFFFF = the bare face).
    {OpCode::OP_CheckCastInterface, PrintU16_InterfaceDesc},
    //v2.29: the target signature's row in the TypeDesc pool.
    {OpCode::OP_CheckCastFunc, PrintU16_TypeDesc},
    {OpCode::OP_IsType, PrintU16_TypeDesc},
};

constexpr DisasmPrinterRow kObjectPrinters[] = {
    {OpCode::OP_AllocStruct, PrintU16_DstStructFields},
    {OpCode::OP_LoadField, PrintU16_DstObjOff},
    {OpCode::OP_StoreField, PrintU16_ObjOffSrc},
    {OpCode::OP_CopyStruct, PrintU16_DstSrcStruct},
    {OpCode::OP_CopyStructInPlace, PrintU16_DstSrcStruct},
    {OpCode::OP_New, PrintNew},
    {OpCode::OP_NullCheck, PrintU16_One},
    {OpCode::OP_Box, PrintU8Tag_TypeTag},
    {OpCode::OP_Unbox, PrintU8Tag_TypeTag},
    {OpCode::OP_Box_TypeArg, PrintU8Tag_TypeTag},
    {OpCode::OP_Unbox_TypeArg, PrintU8Tag_TypeTag},
    //v0.13.15: the byte is the frame's type-argument ordinal that
    //names the binding — not a type tag.
    {OpCode::OP_Box_ObjectTypeArg, PrintU8Tag_Ordinal},
};

//v0.12.6: the module-wide static-slot table and its two lazy-init
//state machines (the class initializer, the static-local slot).
constexpr DisasmPrinterRow kStaticPrinters[] = {
    {OpCode::OP_LoadStatic, PrintU16_DstSlot},
    {OpCode::OP_StoreStatic, PrintU16_SlotSrc},
    //classIdx, absolute Done target, owner kind (0 = class, 1 =
    //interface); the Done/Fail pair carries classIdx and the kind.
    {OpCode::OP_ClassInitGate, PrintU16_ClassTargetKind},
    {OpCode::OP_ClassInitDone, PrintU16_ClassKind},
    {OpCode::OP_ClassInitFail, PrintU16_ClassKind},
    //slotIdx and the absolute Done target; Done/Fail carry slotIdx.
    {OpCode::OP_SlotInitGate, PrintU16_SlotTarget},
    {OpCode::OP_SlotInitDone, PrintU16_Slot},
    {OpCode::OP_SlotInitFail, PrintU16_Slot},
};

constexpr DisasmPrinterRow kCallPrinters[] = {
    {OpCode::OP_CallStatic, PrintCallDirect},
    {OpCode::OP_DeferPush, PrintDeferPush},
    {OpCode::OP_CallMethodDirect, PrintCallMethodDirect},
    {OpCode::OP_CallMethod, PrintCallByName},
    {OpCode::OP_CallMethodSig, PrintU16_NameSigOwnBaseOwnDesc},
    {OpCode::OP_CallIntrinsic, PrintU16_IdBase},
    {OpCode::OP_CallDelegate, PrintU16_CalleeBase},
};

constexpr DisasmPrinterRow kFuncValuePrinters[] = {
    {OpCode::OP_MakeFunc, PrintMakeFuncDesc},
    {OpCode::OP_MakeBoundFunc, PrintMakeFuncIdx},
    {OpCode::OP_MakeVFunc, PrintMakeVFunc},
    {OpCode::OP_Eq_func, PrintU16_LhsRhs},
    {OpCode::OP_Ne_func, PrintU16_LhsRhs},
    {OpCode::OP_Eq_struct, PrintU16_LhsRhs},
    {OpCode::OP_Ne_struct, PrintU16_LhsRhs},
    {OpCode::OP_Func_to_str, PrintPlain},
};

//The array-record family (stage 2/3, 0.13.1 D5 element descriptors).
constexpr DisasmPrinterRow kArrayRecordPrinters[] = {
    {OpCode::OP_AllocArrayN, PrintU16_DstTypeRankDimsBaseDesc},
    {OpCode::OP_AssembleArrayN, PrintU16_DstTypeElemsCountDesc},
    {OpCode::OP_LoadElementN, PrintU16_DstArrIdxBaseRank},
    {OpCode::OP_LoadElementDyn, PrintU16_DstArrIdxBaseRank},
    {OpCode::OP_StoreElementN, PrintU16_ArrIdxBaseSrcRank},
    {OpCode::OP_StoreElementDyn, PrintU16_ArrIdxBaseSrcRank},
    {OpCode::OP_LoadElementFlat, PrintU16_DstArrFlatIdx},
    //v0.12.7 Task 3: the boundary rank check.
    {OpCode::OP_CheckArrayRank, PrintU16_DstSrcExpect},
    {OpCode::OP_CheckArrayType, PrintU16_DstSrcExpectDesc},
    {OpCode::OP_AllocArrayDyn, PrintU16_DstTypeDimsDesc},
    {OpCode::OP_ArrayShape, PrintU16_DstArr},
    {OpCode::OP_ArrayLength, PrintU16_DstArr},
    //Operand order dst/arr/typeIdx/rank/paramsBase.
    {OpCode::OP_MakeArrayView, PrintU16_DstArrTypeRankParams},
};

//Drop each row into its opcode's slot. Reached with a slot already
//filled, the throw ends constant evaluation: one opcode in two
//families does not compile.
template <size_t N>
constexpr void ScatterRows(std::array<DisasmPrinter, kOpCodeCount> &table,
                           const DisasmPrinterRow (&rows)[N]) {
    for (size_t i = 0; i < N; ++i) {
        DisasmPrinter &slot = table[static_cast<size_t>(rows[i].op)];
        if (slot != nullptr)
            throw "an OpCode listed in two disassembler printer families";
        slot = rows[i].printer;
    }
}

constexpr std::array<DisasmPrinter, kOpCodeCount> BuildPrinterTable() {
    std::array<DisasmPrinter, kOpCodeCount> table{};
    ScatterRows(table, kFlowPrinters);
    ScatterRows(table, kConstPrinters);
    ScatterRows(table, kPrimPrinters);
    ScatterRows(table, kStringPrinters);
    ScatterRows(table, kTypeArgPrinters);
    ScatterRows(table, kRefPrinters);
    ScatterRows(table, kCastPrinters);
    ScatterRows(table, kObjectPrinters);
    ScatterRows(table, kStaticPrinters);
    ScatterRows(table, kCallPrinters);
    ScatterRows(table, kFuncValuePrinters);
    ScatterRows(table, kArrayRecordPrinters);
    return table;
}

constexpr bool AllPrintersPresent(
    const std::array<DisasmPrinter, kOpCodeCount> &table) {
    for (const DisasmPrinter &printer : table)
        if (printer == nullptr)
            return false;
    return true;
}

} // namespace disasm

//Slot op = the printer of OpCode(op). The table's length is the enum's
//by construction (kOpCodeCount), so a new OpCode with no row leaves a
//null slot and fails the static_assert instead of printing
//"unknown_op" for a real instruction.
constexpr std::array<DisasmPrinter, disasm::kOpCodeCount> kDisasmPrinters =
    disasm::BuildPrinterTable();
static_assert(disasm::AllPrintersPresent(kDisasmPrinters),
    "every OpCode needs a printer row (DisassemblerTable.h)");

} // namespace nlang
