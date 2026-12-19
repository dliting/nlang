/*---
    ModuleLoaderRecordsClasses.cpp — .ncu 类记录表解析（classes 段），
    从 ModuleLoaderRecords.cpp 分文件（2026-10-22 并发线合并后源尺寸
    守卫拆分，一表一 TU，零行为变化）。共用的流级适配器 ReadTypeDesc
    定义在 ModuleLoaderRecords.cpp，经 ModuleLoaderRecords.h 跨 TU 共享。
    0.9.12 (v2.7)：类记录改读自有字段＋方法访问/虚标志＋构造器访问；
    超类链终止/无环/深度校验在读毕统一执行。v2.13 (v0.12.6)：构造器访问
    之后追加静态字段块＋静态初始化器索引（槽位越界校验推迟到模块槽位表
    读毕统一执行）。
---*/
#include "ModuleLoaderRecords.h"
#include <nlang/runtime/NodeConsts.h>
#include <stdexcept>

namespace nlang {

void ReadClassRecords(std::istream& fs, CompiledModule& mod)
{
    uint32_t classCount;
    fs.read(reinterpret_cast<char*>(&classCount), sizeof(classCount));
    if (!fs.good() || classCount > (1u << 24))
        throw std::runtime_error("Invalid module: bad class count");
    mod.classes.resize(classCount);

    for (uint32_t i = 0; i < classCount; ++i) {
        auto& cc = mod.classes[i];

        uint32_t ccNameLen;
        fs.read(reinterpret_cast<char*>(&ccNameLen), sizeof(ccNameLen));
        if (!fs.good() || ccNameLen > (1u << 24))
            throw std::runtime_error("Invalid module: bad class name length");
        cc.name.resize(ccNameLen);
        fs.read(cc.name.data(), ccNameLen);

        fs.read(reinterpret_cast<char*>(&cc.fieldCount),
                sizeof(cc.fieldCount));
        fs.read(reinterpret_cast<char*>(&cc.superClassIdx),
                sizeof(cc.superClassIdx));

        //v2.27 (0.13.15): the generic-base edge (see the saver). A set
        //flag's descriptor must be a class instantiation leaf anchored
        //on the SAME row the erased link names, on a record that has a
        //link at all (the C1 wire invariant — the edge is the
        //declaration-shape witness OF that link); anything else is a
        //forged image. The anchor row's range rides the superclass
        //chain walk below; the descriptor's inner rows ride the
        //descriptor-surface pass.
        {
            uint8_t baseEdgeFlag = 0;
            fs.read(reinterpret_cast<char*>(&baseEdgeFlag),
                    sizeof(baseEdgeFlag));
            if (!fs.good() || baseEdgeFlag > 1)
                throw std::runtime_error(
                    "Invalid module: bad class base-edge flag");
            if (baseEdgeFlag) {
                cc.superClassEdge = ReadTypeDesc(fs);
                if (cc.superClassIdx < 0
                    || cc.superClassEdge.kind != RTK_GenericClassInst
                    || static_cast<int16_t>(cc.superClassEdge.typeIdx)
                        != cc.superClassIdx)
                    throw std::runtime_error(
                        "Invalid module: class base edge does not "
                        "anchor the superclass row");
            }
        }

        //v2.12 (v0.12.4): const-aggregate marker (see CompiledClass).
        fs.read(reinterpret_cast<char*>(&cc.isConstAggregate),
                sizeof(cc.isConstAggregate));

        cc.fieldNames.resize(cc.fieldCount);
        for (uint16_t j = 0; j < cc.fieldCount; ++j) {
            uint32_t fnLen;
            fs.read(reinterpret_cast<char*>(&fnLen), sizeof(fnLen));
            if (!fs.good() || fnLen > (1u << 24))
                throw std::runtime_error("Invalid module: bad class field name length");
            cc.fieldNames[j].resize(fnLen);
            fs.read(cc.fieldNames[j].data(), fnLen);
        }

        cc.fieldTypeKinds.resize(cc.fieldCount);
        for (uint16_t j = 0; j < cc.fieldCount; ++j) {
            fs.read(reinterpret_cast<char*>(&cc.fieldTypeKinds[j]),
                    sizeof(cc.fieldTypeKinds[j]));
        }

        cc.fieldStructIndices.resize(cc.fieldCount);
        for (uint16_t j = 0; j < cc.fieldCount; ++j) {
            fs.read(reinterpret_cast<char*>(&cc.fieldStructIndices[j]),
                    sizeof(cc.fieldStructIndices[j]));
        }

        cc.fieldClassIndices.resize(cc.fieldCount);
        for (uint16_t j = 0; j < cc.fieldCount; ++j) {
            fs.read(reinterpret_cast<char*>(&cc.fieldClassIndices[j]),
                    sizeof(cc.fieldClassIndices[j]));
        }

        //v1.12: per-field type descriptors (the gate is gone — the
        //v1.13 floor subsumes 12; see the function-record site).
        {
            cc.fieldTypeDescs.resize(cc.fieldCount);
            for (uint16_t j = 0; j < cc.fieldCount; ++j)
                cc.fieldTypeDescs[j] = ReadTypeDesc(fs);
        }

        cc.fieldAccess.resize(cc.fieldCount);
        for (uint16_t j = 0; j < cc.fieldCount; ++j) {
            fs.read(reinterpret_cast<char*>(&cc.fieldAccess[j]),
                    sizeof(cc.fieldAccess[j]));
            //0.9.12 (v2.7): access bytes are the compiler's AccessType
            //values; anything outside {FA_Private..FA_Public} is a
            //corrupt image (the consumer stub rebuilds visibility from
            //them, so a wild value would silently mis-gate members).
            if (!fs.good() || cc.fieldAccess[j] > FA_Public)
                throw std::runtime_error(
                    "Invalid module: bad class field access");
        }

        //Method indices. 0.9.12 (v2.7): the table carries every member
        //function (static included; staticness rides the function
        //record's isStatic flag) — the v2.4 publicStaticMethodIndices
        //block is gone.
        uint16_t methodCount = 0;
        fs.read(reinterpret_cast<char*>(&methodCount), sizeof(methodCount));
        if (!fs.good() || methodCount > (1u << 12))
            throw std::runtime_error(
                "Invalid module: bad class method count");
        cc.methodIndices.resize(methodCount);
        for (uint16_t j = 0; j < methodCount; ++j) {
            fs.read(reinterpret_cast<char*>(&cc.methodIndices[j]),
                    sizeof(cc.methodIndices[j]));
        }
        if (!fs.good())
            throw std::runtime_error(
                "Invalid module: truncated class method indices");
        //Every entry must address the function table: the consumer
        //stub rebuilds a member per index and nlink's Lookup faults on
        //an out-of-range entry — refusing here gives the precise
        //diagnostic at load time.
        for (auto idx : cc.methodIndices)
            if (idx >= mod.functions.size())
                throw std::runtime_error(
                    "Invalid module: class method index out of range");

        //0.9.12 (v2.7): declared access and virtuality per method,
        //parallel to methodIndices (counts ride on methodCount — the
        //saver writes exactly methodCount bytes of each).
        cc.methodAccess.resize(methodCount);
        for (auto& a : cc.methodAccess) {
            fs.read(reinterpret_cast<char*>(&a), sizeof(a));
            if (!fs.good() || a > FA_Public)
                throw std::runtime_error(
                    "Invalid module: bad class method access");
        }
        cc.methodVirtual.resize(methodCount);
        for (auto& v : cc.methodVirtual) {
            fs.read(reinterpret_cast<char*>(&v), sizeof(v));
            if (!fs.good() || v > 1)
                throw std::runtime_error(
                    "Invalid module: bad class method virtual flag");
        }

        //v2.6: constructor function indices in declaration order (see
        //ModuleSaver) — replaces the single constructor index of v2.5.
        uint16_t ctorCount = 0;
        fs.read(reinterpret_cast<char*>(&ctorCount), sizeof(ctorCount));
        if (!fs.good() || ctorCount > (1u << 12))
            throw std::runtime_error(
                "Invalid module: bad class constructor count");
        cc.constructorIndices.resize(ctorCount);
        for (uint16_t j = 0; j < ctorCount; ++j)
            fs.read(reinterpret_cast<char*>(&cc.constructorIndices[j]),
                    sizeof(uint16_t));
        if (!fs.good())
            throw std::runtime_error(
                "Invalid module: truncated class constructor indices");
        for (auto idx : cc.constructorIndices)
            if (idx >= mod.functions.size())
                throw std::runtime_error(
                    "Invalid module: class constructor index out of range");

        //0.9.12 (v2.7): declared access per ctor, parallel to
        //constructorIndices (count rides on ctorCount).
        cc.constructorAccess.resize(ctorCount);
        for (auto& a : cc.constructorAccess) {
            fs.read(reinterpret_cast<char*>(&a), sizeof(a));
            if (!fs.good() || a > FA_Public)
                throw std::runtime_error(
                    "Invalid module: bad class constructor access");
        }

        //v2.13 (v0.12.6): declared static fields in textual order (see
        //the saver's block comment). A DefaultValueDesc record follows
        //only when slotIdx == 0xFFFF — the folded arm carries its value
        //inline. slot bounds are validated after the module slot table
        //is read (it sits later in the stream).
        uint16_t staticFieldCount = 0;
        fs.read(reinterpret_cast<char*>(&staticFieldCount),
                sizeof(staticFieldCount));
        if (!fs.good() || staticFieldCount > (1u << 12))
            throw std::runtime_error(
                "Invalid module: bad class static field count");
        cc.staticFields.resize(staticFieldCount);
        for (uint16_t j = 0; j < staticFieldCount; ++j) {
            auto& sf = cc.staticFields[j];
            uint32_t sfNameLen = 0;
            fs.read(reinterpret_cast<char*>(&sfNameLen), sizeof(sfNameLen));
            if (!fs.good() || sfNameLen > (1u << 24))
                throw std::runtime_error(
                    "Invalid module: bad class static field name length");
            sf.name.resize(sfNameLen);
            fs.read(sf.name.data(), sfNameLen);
            sf.type = ReadTypeDesc(fs);
            fs.read(reinterpret_cast<char*>(&sf.access), sizeof(sf.access));
            if (!fs.good() || sf.access > FA_Public)
                throw std::runtime_error(
                    "Invalid module: bad class static field access");
            uint8_t constFlag = 0;
            fs.read(reinterpret_cast<char*>(&constFlag), sizeof(constFlag));
            if (!fs.good() || constFlag > 1)
                throw std::runtime_error(
                    "Invalid module: bad class static field const flag");
            sf.isConst = (constFlag != 0);
            fs.read(reinterpret_cast<char*>(&sf.slotIdx), sizeof(sf.slotIdx));
            if (sf.slotIdx == 0xFFFF)
                sf.foldedValue = ReadDefaultValueDesc(fs);
        }

        //v2.13 (v0.12.6): the class's lazy static-initializer function.
        //Functions were parsed before the class table, so the index is
        //bounds-checked here like methodIndices above.
        fs.read(reinterpret_cast<char*>(&cc.staticInitFuncIdx),
                sizeof(cc.staticInitFuncIdx));
        if (!fs.good())
            throw std::runtime_error(
                "Invalid module: truncated class static init index");
        if (cc.staticInitFuncIdx != 0xFFFF
            && cc.staticInitFuncIdx >= mod.functions.size())
            throw std::runtime_error(
                "Invalid module: class static init index out of range");

        //v0.13.1 (D7): the template marker + declared type-parameter
        //names (see the saver). The consumer stub rebuilds a generic
        //declaration from this tail; a wild flag or count is a corrupt
        //image — the stub would otherwise create a template with a
        //truncated parameter surface.
        uint8_t templateFlag = 0;
        fs.read(reinterpret_cast<char*>(&templateFlag),
                sizeof(templateFlag));
        if (!fs.good() || templateFlag > 1)
            throw std::runtime_error(
                "Invalid module: bad class template flag");
        cc.isTemplate = (templateFlag != 0);
        uint16_t typeParamCount = 0;
        fs.read(reinterpret_cast<char*>(&typeParamCount),
                sizeof(typeParamCount));
        if (!fs.good() || typeParamCount > (1u << 8))
            throw std::runtime_error(
                "Invalid module: bad class type-parameter count");
        cc.typeParamNames.resize(typeParamCount);
        for (uint16_t j = 0; j < typeParamCount; ++j) {
            uint32_t tpLen = 0;
            fs.read(reinterpret_cast<char*>(&tpLen), sizeof(tpLen));
            if (!fs.good() || tpLen > (1u << 24))
                throw std::runtime_error(
                    "Invalid module: bad type-parameter name length");
            cc.typeParamNames[j].resize(tpLen);
            fs.read(cc.typeParamNames[j].data(), tpLen);
            if (!fs.good())
                throw std::runtime_error(
                    "Invalid module: truncated type-parameter names");
        }

        //v2.33 (v0.13.19 Task 8): the constraint block, dense with the
        //names above (the saver writes it in the same position).
        cc.typeParamConstraints =
            ReadTypeParamConstraintBlock(fs, typeParamCount);

        //v2.20 (0.13.8 item 5): the class's declared access, the record's
        //trailing byte (same corrupt-image rule as the function record's —
        //FA_Default never reaches the wire, above-FA_Public is not an
        //access level).
        fs.read(reinterpret_cast<char*>(&cc.access), sizeof(cc.access));
        if (!fs.good() || cc.access == FA_Default || cc.access > FA_Public)
            throw std::runtime_error(
                "Invalid module: bad class access byte");

        //v2.25 (0.13.14 D3): the implements edges — u16 count + one
        //TypeDesc per edge, the record's true tail. Row indices are
        //validated in the surface pass below (they must name interface
        //rows), mirroring the field-desc surface discipline.
        uint16_t edgeCount = 0;
        fs.read(reinterpret_cast<char*>(&edgeCount), sizeof(edgeCount));
        if (!fs.good())
            throw std::runtime_error(
                "Invalid module: truncated implements-edge count");
        cc.implementsEdges.resize(edgeCount);
        for (uint16_t e = 0; e < edgeCount; ++e)
            cc.implementsEdges[e] = ReadTypeDesc(fs);

        //v2.26 (0.13.14): the prelude-mirror marker (see the saver). A
        //wild flag is a corrupt image — the marker decides the consumer
        //stub policy, so a garbage byte would silently drop or phantom
        //every class row.
        uint8_t mirrorFlag = 0;
        fs.read(reinterpret_cast<char*>(&mirrorFlag), sizeof(mirrorFlag));
        if (!fs.good() || mirrorFlag > 1)
            throw std::runtime_error(
                "Invalid module: bad class prelude-mirror flag");
        cc.isPreludeMirror = (mirrorFlag != 0);
    }

    //0.9.12 (v2.7): the class records carry OWN fields and join their
    //superclasses through superClassIdx, so a broken chain (dangling
    //index, cycle, or depth beyond the table) would silently corrupt
    //every derived layout — walk it once now that all records are in.
    //The depth bound doubles as the cycle detector: a chain that takes
    //more steps than there are classes must revisit a class.
    for (uint32_t i = 0; i < classCount; ++i) {
        int steps = 0;
        int16_t link = mod.classes[i].superClassIdx;
        while (link != -1) {
            if (link < 0 || static_cast<uint32_t>(link) >= classCount
                || ++steps > static_cast<int>(classCount))
                throw std::runtime_error(
                    "Invalid module: corrupt class superclass chain");
            link = mod.classes[static_cast<size_t>(link)].superClassIdx;
        }
    }

    //0.13.1a: derive the generic-record flags from the template rows —
    //a member of a template row reads the frame descriptor cell, and
    //the wire carries the flag on the CLASS (the producer's fill rides
    //its own AST owner), not per function. Constructors join too (a
    //template row's ctor body may reference T). Member indices were
    //bounds-checked above, so the re-walk is a pure stamp.
    for (uint32_t i = 0; i < classCount; ++i) {
        const auto& cc = mod.classes[i];
        if (!cc.isTemplate)
            continue;
        for (uint16_t idx : cc.methodIndices)
            if (idx < mod.functions.size()) {
                mod.functions[idx].isGeneric = true;
                mod.functions[idx].typeParamNames = cc.typeParamNames;
            }
        for (uint16_t idx : cc.constructorIndices)
            if (idx < mod.functions.size()) {
                mod.functions[idx].isGeneric = true;
                mod.functions[idx].typeParamNames = cc.typeParamNames;
            }
    }
}

} // namespace nlang
