/*---
TypeDescIndices.cpp — consumer-side index handling for the recursive type
descriptors declared in TypeDesc.h: the post-load bounds check against the
module's declaration tables, and the import-merge rewrite of table indices
from producer to consumer numbering. The descriptor grammar itself
(append / parse / build) stays in TypeDesc.cpp.
---*/
#include "nlang/core/TypeDesc.h"
//RTK_* kind constants (the same family the field-type kind bytes use).
#include "nlang/core/CompiledModule.h"
#include <stdexcept>

namespace nlang {

//One row-index leaf arm: bound the leaf's table index against its table
//size, refusing a drifted image by the leaf family's own name (the
//per-family bounds and skip sentinels stay on the call sites below).
static void RequireRowLeafIndex(uint16_t typeIdx, size_t bound,
	const char* family)
{
	if (typeIdx >= bound)
		throw std::runtime_error(std::string(
			"Invalid module: type descriptor ") + family
			+ " index out of range");
}

void ValidateTypeDescIndices(const TypeDesc& td, size_t structCount,
	size_t classCount, size_t interfaceCount, size_t enumCount)
{
	if (td.kind == RTK_Struct)
		RequireRowLeafIndex(td.typeIdx, structCount, "struct");
	else if (td.kind == RTK_Class)
		RequireRowLeafIndex(td.typeIdx, classCount, "class");
	//v0.13.9 Task 12 (D14): the identity tier's row names the interfaces
	//table — validate against it (defaulted for host-built modules with
	//no interfaces table).
	else if (td.kind == RTK_Interface && interfaceCount != kNoInterfaceCount)
		RequireRowLeafIndex(td.typeIdx, interfaceCount, "interface");
	//v2.24 (0.13.14 D1): the instantiation leaves anchor template rows
	//of their own family's table — the class family rides the classes
	//table, the interface family the interfaces table (same
	//no-table default as RTK_Interface for host-built modules).
	//v2.36 (v0.13.21 Task 9): the struct family anchors the structs
	//table's template row.
	else if (td.kind == RTK_GenericClassInst)
		RequireRowLeafIndex(td.typeIdx, classCount, "generic class");
	else if (td.kind == RTK_GenericClassStructInst)
		RequireRowLeafIndex(td.typeIdx, structCount, "generic struct");
	else if (td.kind == RTK_GenericInterfaceInst
		&& interfaceCount != kNoInterfaceCount)
		RequireRowLeafIndex(td.typeIdx, interfaceCount,
			"generic interface");
	//v2.30 (v0.13.16 D-3wire): the enum identity leaf bounds against the
	//enumKeys table (kNoEnumCount skips; an empty table bounds normally).
	else if (td.kind == RTK_Enum && enumCount != kNoEnumCount &&
		td.typeIdx >= enumCount)
		throw std::runtime_error("Invalid module: type descriptor enum index out of range");
	for (const auto& elem : td.elems)
		ValidateTypeDescIndices(elem, structCount, classCount,
			interfaceCount, enumCount);
}

void RemapTypeDesc(TypeDesc& td,
	const std::unordered_map<uint32_t, uint32_t>& structMap,
	const std::unordered_map<uint32_t, uint32_t>& classMap,
	const std::unordered_map<uint32_t, uint32_t>& interfaceMap,
	const std::unordered_map<uint32_t, uint32_t>& enumMap)
{
	//The merge maps are total over each kind's producer indices (see the
	//note in TypeDesc.h) — a miss is an upstream construction bug, so
	//.at() throws instead of silently keeping a stale index.
	if (td.kind == RTK_Struct)
		td.typeIdx = static_cast<uint16_t>(structMap.at(td.typeIdx));
	else if (td.kind == RTK_Class)
		td.typeIdx = static_cast<uint16_t>(classMap.at(td.typeIdx));
	//v0.13.9 Task 12 (D14): the identity tier remaps through the
	//interfaces merge map when the caller provides one; an RTK_Interface
	//leaf with no map is a caller bug only when the unit declared one —
	//units without interface tables pass the empty default.
	else if (td.kind == RTK_Interface && !interfaceMap.empty())
		td.typeIdx = static_cast<uint16_t>(interfaceMap.at(td.typeIdx));
	//v2.24 (0.13.14 D1): instantiation leaves remap through their own
	//family's map — class rows through classMap (total, so .at()), the
	//interface family through interfaceMap when one is provided (same
	//empty-default doctrine as RTK_Interface above).
	else if (td.kind == RTK_GenericClassInst)
		td.typeIdx = static_cast<uint16_t>(classMap.at(td.typeIdx));
	//v2.36 (v0.13.21 Task 9): the struct family remaps through the
	//structs merge map (total, so .at()).
	else if (td.kind == RTK_GenericClassStructInst)
		td.typeIdx = static_cast<uint16_t>(structMap.at(td.typeIdx));
	else if (td.kind == RTK_GenericInterfaceInst && !interfaceMap.empty())
		td.typeIdx = static_cast<uint16_t>(interfaceMap.at(td.typeIdx));
	//v2.30 (v0.13.16 D-3wire): the enum identity leaf remaps through the
	//enums merge map when the caller provides one (MergeEnums rows plus
	//the import-placeholder tail make m.enums total, so .at() is the
	//loud-miss doctrine; units without enums pass the empty default).
	else if (td.kind == RTK_Enum && !enumMap.empty())
		td.typeIdx = static_cast<uint16_t>(enumMap.at(td.typeIdx));
	for (auto& elem : td.elems)
		RemapTypeDesc(elem, structMap, classMap, interfaceMap, enumMap);
}

} //namespace nlang
