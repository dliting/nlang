/*---
    ModuleLoaderRecordsConstraints.cpp — .ncu template-row constraint
    block parsing (v2.33, v0.13.19 Task 8). Born in this version's wire
    commit and split into its own TU in the same version's source-size
    guard pass (zero behavior change). The function, class and interface
    sections share the block (each wires it after its typeParamNames
    loop); the loader validation arms (entry count, category value,
    family byte, descriptor bounds) match the wire design exactly. The
    declaration is shared across TUs via ModuleLoaderRecords.h.
    v2.36 (v0.13.20 Task 5): the function record's method-own table
    parser joins this TU — it reads the same name+constraint-block
    shape, and the record TU had crossed the 500-line cap.
---*/
#include "ModuleLoaderRecords.h"
#include <nlang/core/TypeDesc.h>
#include <stdexcept>

namespace nlang {

namespace {

//v2.36 (v0.13.21 Task 9): one constraint record inside a parameter's
//conjunction list. The category byte gates the payload (nominal → the
//target descriptor, family → the family byte); a None record is
//meaningless (an unconstrained parameter writes the empty list) and is
//refused as a corrupt image. A nominal entry must carry a real target
//descriptor — a len-0 read degrades to the NonSerialized sentinel,
//which the stub rebuild would silently drop. Extracted from
//ReadTypeParamConstraintBlock (source-size guard).
TypeParamConstraintDesc ReadOneTypeParamConstraint(std::istream& fs)
{
    TypeParamConstraintDesc constraint;
    uint8_t kindByte = 0;
    fs.read(reinterpret_cast<char*>(&kindByte), sizeof(kindByte));
    if (!fs.good() || kindByte > 2
        || kindByte
            == static_cast<uint8_t>(
                TypeParamConstraintKind::None))
        throw std::runtime_error(
            "Invalid module: bad type-parameter constraint "
            "category");
    constraint.kind =
        static_cast<TypeParamConstraintKind>(kindByte);
    if (constraint.kind == TypeParamConstraintKind::Nominal) {
        constraint.target = ReadTypeDesc(fs);
        if (constraint.target.kind == RTK_NonSerialized)
            throw std::runtime_error(
                "Invalid module: nominal type-parameter "
                "constraint without a target descriptor");
    } else if (constraint.kind
        == TypeParamConstraintKind::Family) {
        uint8_t familyByte = 0;
        fs.read(reinterpret_cast<char*>(&familyByte),
                sizeof(familyByte));
        if (!fs.good() || familyByte > 1)
            throw std::runtime_error(
                "Invalid module: bad type-parameter constraint "
                "family");
        constraint.family =
            static_cast<TypeParamConstraintFamily>(familyByte);
    }
    return constraint;
}

} //namespace

//v2.33 (v0.13.19 Task 8): one template row's constraint block (see the
//saver's WriteTypeParamConstraintBlock for the layout). The count is
//all-or-none against the declared parameters: a partial block would
//leave entries' ordinal association undefined.
//v2.36 (v0.13.21 Task 9): each entry is one parameter's conjunction
//list (u8 count + that many records).
TypeParamConstraintLists ReadTypeParamConstraintBlock(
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
    TypeParamConstraintLists constraints;
    constraints.reserve(count);
    for (uint8_t j = 0; j < count; ++j) {
        uint8_t listCount = 0;
        fs.read(reinterpret_cast<char*>(&listCount), sizeof(listCount));
        if (!fs.good())
            throw std::runtime_error(
                "Invalid module: truncated type-parameter constraint "
                "list count");
        std::vector<TypeParamConstraintDesc> list;
        list.reserve(listCount);
        for (uint8_t k = 0; k < listCount; ++k)
            list.push_back(ReadOneTypeParamConstraint(fs));
        constraints.push_back(std::move(list));
    }
    return constraints;
}

//v2.36 (v0.13.20 Task 5): one function record's method-own table (the
//gate flag, the own parameter names, and the own constraint block — see
//the saver's WriteFunctionRecords for the layout). The frame machine's
//second-cell resolution gate (ResolveFrameOwnDesc) branches on the flag;
//a wild flag is a corrupt image — the frame would push an unfilled cell
//for a generic-method record and degrade the T reads to the named
//runtime error.
void ReadMethodOwnTable(std::istream& fs, CompiledFunction& func)
{
    uint8_t methodOwnFlag = 0;
    fs.read(reinterpret_cast<char*>(&methodOwnFlag),
            sizeof(methodOwnFlag));
    if (!fs.good() || methodOwnFlag > 1)
        throw std::runtime_error(
            "Invalid module: bad function method-own flag");
    func.methodOwnGeneric = (methodOwnFlag != 0);
    uint16_t ownCount = 0;
    fs.read(reinterpret_cast<char*>(&ownCount), sizeof(ownCount));
    if (!fs.good() || ownCount > (1u << 8))
        throw std::runtime_error(
            "Invalid module: bad method-own type-parameter count");
    func.methodOwnTypeParamNames.resize(ownCount);
    for (uint16_t j = 0; j < ownCount; ++j) {
        uint32_t tpLen = 0;
        fs.read(reinterpret_cast<char*>(&tpLen), sizeof(tpLen));
        if (!fs.good() || tpLen > (1u << 24))
            throw std::runtime_error(
                "Invalid module: bad method-own type-parameter name "
                "length");
        func.methodOwnTypeParamNames[j].resize(tpLen);
        fs.read(func.methodOwnTypeParamNames[j].data(), tpLen);
        if (!fs.good())
            throw std::runtime_error(
                "Invalid module: truncated method-own type-parameter "
                "names");
    }
    func.methodOwnTypeParamConstraints =
        ReadTypeParamConstraintBlock(fs, ownCount);
}

} //namespace nlang
