/*---
    ModuleLoaderRecords.h — .ncu 复合记录表解析器（读取侧内部实现）。
    ModuleLoader.cpp 拆分（源尺寸守卫触发的可维护性重构，零行为变化）：
    LoadFromBytes 的骨架与标量段留在 ModuleLoader.cpp，复合记录表的逐字段
    解析按一表一 TU 分文件——functions / structs 在
    ModuleLoaderRecords.cpp，interfaces 在 ModuleLoaderRecordsInterfaces.cpp
    （0.9.12 v2.7 拆分），classes 在 ModuleLoaderRecordsClasses.cpp
    （2026-10-22 并发线合并后拆分）。仅 vm 模块内部使用，不安装到 include/。
---*/
#pragma once
#include "nlang/core/CompiledModule.h"
#include <istream>

namespace nlang {

//Parse the functions section (funcCount entries) from the current stream
//position. Throws std::runtime_error on truncation or a bad count/length.
void ReadFunctionRecords(std::istream& fs, CompiledModule& mod);

//v2.36: parse one function's line table from the current stream
//position (u32 count + per record two u32: pc, line) into
//func.lineTable. `bytecodeSize` is the function's bytecode length: a
//record at or past it, a descending pc and a count over
//kMaxLineTableEntries are corrupt images. Defined in LineTable.cpp.
//Same failure contract.
void ReadLineTable(std::istream& fs, uint32_t bytecodeSize,
                   CompiledFunction& func);

//Parse the struct descriptors section. Same failure contract.
void ReadStructRecords(std::istream& fs, CompiledModule& mod);

//v2.37 (0.16.31 design §3): parse one function's contract-summary
//payload into out. Strictly bounded and fully consuming — any defect
//(truncation, cap breach, row index past its clause, trailing bytes)
//returns false and the caller degrades to present=false (unknown
//call), never guesses. Defined in ModuleLoaderRecordsSummary.cpp.
bool ParseSummaryPayload(ContractSummary& out, const std::string& payload);

//Parse the class descriptors section. Same failure contract.
void ReadClassRecords(std::istream& fs, CompiledModule& mod);

//0.9.10 v2.4: parse the interface statics section. Same failure contract.
void ReadInterfaceRecords(std::istream& fs, CompiledModule& mod);

//Parse the array-type section (elemKind/elemTypeIdx/rank rows); the
//v0.13.16 D-4 func rows validate their TypeDesc pool reference here.
//Same failure contract.
void ReadArrayTypeRecords(std::istream& fs, CompiledModule& mod);

//Stream-level adapters shared by the record TUs (defined in
//ModuleLoaderRecords.cpp): one length-prefixed type descriptor and one
//fixed default-value record. Same failure contract.
TypeDesc ReadTypeDesc(std::istream& fs);
DefaultValueDesc ReadDefaultValueDesc(std::istream& fs);

//v2.33 (v0.13.19 Task 8): parse one template row's constraint block —
//the count byte must be 0 or exactly the row's declared parameter
//count (the block is dense, entry i naming parameter i). Rejects a
//wild category or family byte and a nominal entry without a target
//descriptor; the target's row bounds join the family bounds pass.
//Same failure contract.
TypeParamConstraintLists ReadTypeParamConstraintBlock(
    std::istream& fs, uint16_t typeParamCount);

//v2.36 (v0.13.20 Task 5): parse one function record's method-own table
//— the gate flag, the own parameter names, and the own constraint block
//(defined in ModuleLoaderRecordsConstraints.cpp). Rejects a wild flag or
//count and a truncated name. Same failure contract.
void ReadMethodOwnTable(std::istream& fs, CompiledFunction& func);

} // namespace nlang
