/*---
    ModuleLoaderRecordsConstraints.cpp — .ncu 模板行约束块解析（v2.33，
    v0.13.19 Task 8），从 ModuleLoaderRecords.cpp 逐字搬移（源尺寸守卫
    拆分，零行为变化）。函数、类、接口三段共用（每段的 typeParamNames
    循环后接线）；装载校验四臂与原实现完全一致。声明经
    ModuleLoaderRecords.h 跨 TU 共享。
---*/
#include "ModuleLoaderRecords.h"
#include <nlang/core/TypeDesc.h>
#include <stdexcept>

namespace nlang {

//v2.33 (v0.13.19 Task 8): one template row's constraint block (see the
//saver's WriteTypeParamConstraintBlock for the layout). The count is
//all-or-none against the declared parameters: a partial block would
//leave entries' ordinal association undefined. A nominal entry must
//carry a real target descriptor — a len-0 read degrades to the
//NonSerialized sentinel, which the stub rebuild would silently drop.
std::vector<TypeParamConstraintDesc> ReadTypeParamConstraintBlock(
    std::istream& fs, uint16_t typeParamCount)
{
    uint8_t count = 0;
    fs.read(reinterpret_cast<char*>(&count), sizeof(count));
    if (!fs.good())
        throw std::runtime_error(
            "Invalid module: truncated type-parameter constraint count");
    if (count != 0 && count != typeParamCount)
        throw std::runtime_error(
            "Invalid module: type-parameter constraint entry count does "
            "not match the declared parameters");
    std::vector<TypeParamConstraintDesc> constraints;
    constraints.reserve(count);
    for (uint8_t j = 0; j < count; ++j) {
        TypeParamConstraintDesc constraint;
        uint8_t kindByte = 0;
        fs.read(reinterpret_cast<char*>(&kindByte), sizeof(kindByte));
        if (!fs.good() || kindByte > 2)
            throw std::runtime_error(
                "Invalid module: bad type-parameter constraint category");
        constraint.kind = static_cast<TypeParamConstraintKind>(kindByte);
        if (constraint.kind == TypeParamConstraintKind::Nominal) {
            constraint.target = ReadTypeDesc(fs);
            if (constraint.target.kind == RTK_NonSerialized)
                throw std::runtime_error(
                    "Invalid module: nominal type-parameter constraint "
                    "without a target descriptor");
        } else if (constraint.kind == TypeParamConstraintKind::Family) {
            uint8_t familyByte = 0;
            fs.read(reinterpret_cast<char*>(&familyByte),
                    sizeof(familyByte));
            if (!fs.good() || familyByte > 1)
                throw std::runtime_error(
                    "Invalid module: bad type-parameter constraint family");
            constraint.family =
                static_cast<TypeParamConstraintFamily>(familyByte);
        }
        constraints.push_back(std::move(constraint));
    }
    return constraints;
}

} //namespace nlang
