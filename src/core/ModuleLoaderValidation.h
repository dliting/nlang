/*---
    ModuleLoaderValidation.h — 装载侧描述符面家族界校验 pass 的入口
    （vm 模块内部使用，不安装到 include/）。2026-12-10 随
    ModuleLoaderValidation.cpp 自 ModuleLoader.cpp 拆出（源尺寸守卫）。
---*/
#pragma once
#include "nlang/core/CompiledModule.h"

namespace nlang {

//v1.12: descriptors reference struct/class indices of THIS module — the
//records parse before the tables, so the bounds are only checkable after
//the reads. The pass bounds-checks every descriptor surface the module
//carries (fields, edges, constraint blocks, constant pool, signatures)
//against its family tables; any violation is a corrupt or hostile module
//and throws std::runtime_error naming the family.
void ValidateDescriptorSurfaces(const CompiledModule& mod);

} //namespace nlang
