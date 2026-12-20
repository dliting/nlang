/*---
    ModuleLoaderRecordsStructs.cpp — .ncu struct-table and array-type
    section parsing (structs / array types), moved verbatim from
    ModuleLoaderRecords.cpp (v0.13.21 source-size guard split, zero
    behavior change); the classes section lives in
    ModuleLoaderRecordsClasses.cpp and the interfaces section in
    ModuleLoaderRecordsInterfaces.cpp, split for the same reason.
    Field order and error wording match the original implementation
    exactly; the stream-level adapters ReadTypeDesc /
    ReadDefaultValueDesc / ReadTypeParamConstraintBlock are shared
    across TUs through ModuleLoaderRecords.h.
---*/
#include "ModuleLoaderRecords.h"
#include <nlang/runtime/NodeConsts.h>
#include <stdexcept>
#include <vector>

namespace nlang {

void ReadStructRecords(std::istream& fs, CompiledModule& mod)
{
    uint32_t structCount;
    fs.read(reinterpret_cast<char*>(&structCount), sizeof(structCount));
    if (!fs.good() || structCount > (1u << 24))
        throw std::runtime_error("Invalid module: bad struct count");
    mod.structs.resize(structCount);

    for (uint32_t i = 0; i < structCount; ++i) {
        auto& st = mod.structs[i];

        uint32_t stNameLen;
        fs.read(reinterpret_cast<char*>(&stNameLen), sizeof(stNameLen));
        if (!fs.good() || stNameLen > (1u << 24))
            throw std::runtime_error("Invalid module: bad struct name length");
        st.name.resize(stNameLen);
        fs.read(st.name.data(), stNameLen);

        fs.read(reinterpret_cast<char*>(&st.fieldCount),
                sizeof(st.fieldCount));

        //v2.12 (v0.12.4): const-aggregate marker (see CompiledStruct).
        fs.read(reinterpret_cast<char*>(&st.isConstAggregate),
                sizeof(st.isConstAggregate));

        st.fieldNames.resize(st.fieldCount);
        for (uint16_t j = 0; j < st.fieldCount; ++j) {
            uint32_t fnLen;
            fs.read(reinterpret_cast<char*>(&fnLen), sizeof(fnLen));
            if (!fs.good() || fnLen > (1u << 24))
                throw std::runtime_error("Invalid module: bad struct field name length");
            st.fieldNames[j].resize(fnLen);
            fs.read(st.fieldNames[j].data(), fnLen);
        }

        st.fieldTypeKinds.resize(st.fieldCount);
        for (uint16_t j = 0; j < st.fieldCount; ++j) {
            fs.read(reinterpret_cast<char*>(&st.fieldTypeKinds[j]),
                    sizeof(st.fieldTypeKinds[j]));
        }

        st.fieldStructIndices.resize(st.fieldCount);
        for (uint16_t j = 0; j < st.fieldCount; ++j) {
            fs.read(reinterpret_cast<char*>(&st.fieldStructIndices[j]),
                    sizeof(st.fieldStructIndices[j]));
        }

        st.fieldClassIndices.resize(st.fieldCount);
        for (uint16_t j = 0; j < st.fieldCount; ++j) {
            fs.read(reinterpret_cast<char*>(&st.fieldClassIndices[j]),
                    sizeof(st.fieldClassIndices[j]));
        }

        //v1.12: per-field type descriptors (the gate is gone — the
        //v1.13 floor subsumes 12; see the function-record site).
        {
            st.fieldTypeDescs.resize(st.fieldCount);
            for (uint16_t j = 0; j < st.fieldCount; ++j)
                st.fieldTypeDescs[j] = ReadTypeDesc(fs);
        }

        //v2.6: constructor function indices in declaration order (see
        //ModuleSaver). The v2.6 floor guarantees the block; the count cap
        //is the usual corrupt-image guard.
        uint16_t ctorCount = 0;
        fs.read(reinterpret_cast<char*>(&ctorCount), sizeof(ctorCount));
        if (!fs.good() || ctorCount > (1u << 12))
            throw std::runtime_error(
                "Invalid module: bad struct constructor count");
        st.constructorIndices.resize(ctorCount);
        for (uint16_t j = 0; j < ctorCount; ++j)
            fs.read(reinterpret_cast<char*>(&st.constructorIndices[j]),
                    sizeof(uint16_t));
        if (!fs.good())
            throw std::runtime_error(
                "Invalid module: truncated struct constructor indices");
        //0.9.12 (v2.7): same function-table bound as the class ctor
        //indices — the consumer stub rebuilds a ctor per entry.
        for (auto idx : st.constructorIndices)
            if (idx >= mod.functions.size())
                throw std::runtime_error(
                    "Invalid module: struct constructor index out of range");

        //v2.6: per-field compile-time defaults, dense (RTK_Void = no
        //default). The count must equal fieldCount — a mismatch means the
        //record was written by a different layout and every byte after
        //this block would misparse, so refuse here.
        uint16_t defCount = 0;
        fs.read(reinterpret_cast<char*>(&defCount), sizeof(defCount));
        if (!fs.good() || defCount != st.fieldCount)
            throw std::runtime_error(
                "Invalid module: bad struct field default count");
        st.fieldDefaults.resize(defCount);
        for (uint16_t j = 0; j < defCount; ++j)
            st.fieldDefaults[j] = ReadDefaultValueDesc(fs);

        //0.9.12 (v2.7): declared access per ctor, parallel to
        //constructorIndices (count rides on ctorCount) — the consumer
        //stub rebuilds each struct ctor with its visibility.
        st.constructorAccess.resize(ctorCount);
        for (auto& a : st.constructorAccess) {
            fs.read(reinterpret_cast<char*>(&a), sizeof(a));
            if (!fs.good() || a > FA_Public)
                throw std::runtime_error(
                    "Invalid module: bad struct constructor access");
        }

        //v2.20 (0.13.8 item 5): the struct's declared access, the
        //record's trailing byte (same corrupt-image rule as the function
        //record's).
        fs.read(reinterpret_cast<char*>(&st.access), sizeof(st.access));
        if (!fs.good() || st.access == FA_Default || st.access > FA_Public)
            throw std::runtime_error(
                "Invalid module: bad struct access byte");

        //v2.35 (v0.13.21 Task 9): the row layout table rides the record
        //— the producer's exact cell offsets and widths, replacing the
        //2.34 back-fill recompute (which cannot reproduce a template
        //declaration row's placeholder widths). totalCells derives as
        //the width sum; the writer-side running-sum discipline makes
        //the derivation exact, and the offset check refuses an image
        //whose table drifted from it.
        st.fieldCellOffsets.resize(st.fieldCount);
        st.fieldCellWidths.resize(st.fieldCount);
        //Two passes in the wire order: the offsets block, then the
        //widths block (the saver's layout).
        for (uint16_t j = 0; j < st.fieldCount; ++j) {
            uint16_t offset = 0;
            fs.read(reinterpret_cast<char*>(&offset), sizeof(offset));
            if (!fs.good())
                throw std::runtime_error(
                    "Invalid module: truncated struct cell layout "
                    "offsets");
            st.fieldCellOffsets[j] = offset;
        }
        uint32_t cellOff = 0;
        for (uint16_t j = 0; j < st.fieldCount; ++j) {
            fs.read(reinterpret_cast<char*>(&st.fieldCellWidths[j]),
                    sizeof(st.fieldCellWidths[j]));
            if (!fs.good() || st.fieldCellOffsets[j] != cellOff)
                throw std::runtime_error(
                    "Invalid module: struct cell layout table does not "
                    "run sum");
            cellOff += st.fieldCellWidths[j];
        }
        st.totalCells = cellOff;

        //v2.35 (v0.13.21 Task 9): the template declaration tail — the
        //flag byte, the parameter names, the constraint block (one
        //conjunction list per parameter). Same shape as the class row's
        //tail; a non-template row writes flag=0 + the zero count.
        uint8_t templateFlag = 0;
        fs.read(reinterpret_cast<char*>(&templateFlag),
                sizeof(templateFlag));
        uint16_t typeParamCount = 0;
        fs.read(reinterpret_cast<char*>(&typeParamCount),
                sizeof(typeParamCount));
        if (!fs.good() || templateFlag > 1
            || typeParamCount > (1u << 8))
            throw std::runtime_error(
                "Invalid module: bad struct template tail");
        if (templateFlag == 0 && typeParamCount != 0)
            throw std::runtime_error(
                "Invalid module: struct template names without the "
                "flag");
        st.typeParamNames.resize(typeParamCount);
        for (uint16_t j = 0; j < typeParamCount; ++j) {
            uint32_t tpLen = 0;
            fs.read(reinterpret_cast<char*>(&tpLen), sizeof(tpLen));
            if (!fs.good() || tpLen > (1u << 12))
                throw std::runtime_error(
                    "Invalid module: bad struct type parameter name "
                    "length");
            st.typeParamNames[j].resize(tpLen);
            fs.read(st.typeParamNames[j].data(), tpLen);
            if (!fs.good())
                throw std::runtime_error(
                    "Invalid module: truncated struct type parameter "
                    "name");
        }
        st.typeParamConstraints = ReadTypeParamConstraintBlock(fs,
            typeParamCount);
    }
}

//Array type rows (elemKind/elemTypeIdx/rank); v0.13.16 (D-4) func rows
//validate their TypeDesc pool reference here — the pool section loads
//before this call, so the three forged shapes die at load like every
//other descriptor surface: the sentinel (a bare func element is not
//expressible — the grammar always spells func<...>), a pool index past
//the table, and a valid index naming a non-func row. The sentinel stays
//legal for the kinds with no named element.
void ReadArrayTypeRecords(std::istream& fs, CompiledModule& mod)
{
    uint32_t arrayTypeCount;
    fs.read(reinterpret_cast<char*>(&arrayTypeCount), sizeof(arrayTypeCount));
    if (!fs.good() || arrayTypeCount > (1u << 24))
        throw std::runtime_error("Invalid module: bad array type count");
    mod.arrayTypes.resize(arrayTypeCount);
    for (uint32_t i = 0; i < arrayTypeCount; ++i) {
        fs.read(reinterpret_cast<char*>(&mod.arrayTypes[i].elemKind),
                sizeof(mod.arrayTypes[i].elemKind));
        fs.read(reinterpret_cast<char*>(&mod.arrayTypes[i].elemTypeIdx),
                sizeof(mod.arrayTypes[i].elemTypeIdx));
        //Stage-2: rank rides the record (v2.10).
        fs.read(reinterpret_cast<char*>(&mod.arrayTypes[i].rank),
                sizeof(mod.arrayTypes[i].rank));
    }
    for (const CompiledArrayType& at : mod.arrayTypes)
        if (at.elemKind == RTK_Func) {
            if (at.elemTypeIdx == 0xFFFF)
                throw std::runtime_error(
                    "Invalid module: array type func row without its pool row");
            if (at.elemTypeIdx >= mod.typeDescConstants.size())
                throw std::runtime_error(
                    "Invalid module: array type func row past the pool");
            if (mod.typeDescConstants[at.elemTypeIdx].kind != RTK_Func)
                throw std::runtime_error(
                    "Invalid module: array type func row does not name a func signature");
        }
}

} //namespace nlang
