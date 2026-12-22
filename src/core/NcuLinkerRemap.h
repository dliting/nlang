/*---
    NcuLinkerRemap.h — nlink's bytecode operand remapping walk (internal).
    Instruction stride table plus in-place table-index operand rewrites
    (width unchanged). The compile-time merge path (backend/Import.cpp's
    RemapBytecode) was removed whole-chain in d2; this file is that
    kernel's only surviving copy (design §5, "the fate of Import.cpp").
---*/
#pragma once
#include <nlang/core/BytecodeOps.h>
#include <nlang/core/BytecodeStrides.h>
#include <nlang/core/LineTable.h>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace nlang
{

//一个单元的操作数重映射表：单元局部表下标（自有条目＋已解析的占位槽）
//→ 合并表全局下标。按构造全量覆盖，游走中查不到即映像损坏。
struct NcuOperandMaps
{
	std::unordered_map<uint32_t, uint32_t> strings;
	std::unordered_map<uint32_t, uint32_t> functions;
	std::unordered_map<uint32_t, uint32_t> classes;
	std::unordered_map<uint32_t, uint32_t> structs;
	std::unordered_map<uint32_t, uint32_t> arrayTypes;
	std::unordered_map<uint32_t, uint32_t> enums;
	//v0.12.6 Task 7 (D11): kind-1 class-init gates address the
	//interface table (runtime interface constants), so its merge needs
	//the same unit→merged operand map as the class table.
	std::unordered_map<uint32_t, uint32_t> interfaces;
	//v2.13 (v0.12.6): static slot indices are unit-local in bytecode
	//operands — each unit's own slots append to the merged storage table,
	//never deduped (a slot is storage identity, not a symbol).
	std::unordered_map<uint32_t, uint32_t> slots;
	//v2.15 (v0.13.1): descriptor-table indices are unit-local in OP_New's
	//descIdx operand — rows merge by full entry (spelling + composition), so
	//byte-identical rows from two units share one merged index.
	std::unordered_map<uint32_t, uint32_t> descriptors;
	//v2.29 (0.13.15): TypeDesc-constant-pool rows are unit-local in
	//OP_CheckCastFunc's operand. Rows merge remap-first (MergeTypeDescConstants
	//walks a row copy through the unit's complete maps, then dedups by the
	//remapped row's wire bytes — byte-identity after remap is true identity),
	//the same contract as the array-type table.
	std::unordered_map<uint32_t, uint32_t> typeDescs;
};

//原地改写全部表索引操作数（11 个重映射相关操作码族）。onUnmapped(
//tableKind, index) 在操作数查不到映射时触发。操作数偏移以
//BytecodeOps.h 的逐操作数注释为准。context 是所属函数记录名：流在指令
//中途截断时（corrupt image）以该名抛出，操作数读取不越界。
//When lineTable is passed, the same stride walk also validates the
//line table — each entry's pc must fall on an instruction boundary or
//a std::runtime_error is thrown (corrupt image; the message names
//functionName and the offending entry). pc is unchanged across the
//merge (each function's bytecode is self-contained), so entries need
//no remapping.
void NcuRemapBytecodeOperands(std::vector<uint8_t>& bytecode,
	const NcuOperandMaps& maps,
	const std::string& context,
	const std::function<void(const char* tableKind, uint16_t index)>&
		onUnmapped,
	const std::vector<LineTableEntry>* lineTable = nullptr,
	const char* functionName = nullptr);

} //namespace nlang
