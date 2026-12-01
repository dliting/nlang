/*---
    NcuLinkerRecords.h — nlink Pass C：合并记录的元数据收尾（内部件）。
    2026-11-28从NcuLinker.cpp拆出（尺寸守卫）：Pass A整体拷入合并映像
    的各表记录，这里逐记录把单元局部下标改写为合并下标（含v2.25的
    implements边描述符），数组类型表按行键去重合并，最后落定入口点。
    压表记录UnitPushes等共享契约见NcuLinkerInterfaces.h。
---*/
#pragma once
#include "NcuLinkerInterfaces.h"
#include <string>
#include <vector>

namespace nlang
{

//Pass C收尾主体：对每个单元的压表记录做元数据重映射（数组类型表的
//行键去重合并也在本遍，它消费同遍生成的表映射）。
void FinalizeUnits(const std::vector<CompiledModule>& units,
	CompiledModule& merged, std::vector<NcuOperandMaps>& maps,
	const std::vector<UnitPushes>& pushes);

//把入口键解析为合并函数表下标；空键＝无入口（-1）。查无此键即拒绝。
void ResolveEntry(CompiledModule& merged, const std::string& entryKey);

} //namespace nlang
