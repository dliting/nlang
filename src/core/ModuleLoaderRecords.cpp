/*---
    ModuleLoaderRecords.cpp — .ncu composite record-table parsing (the
    functions segment), moved verbatim from ModuleLoader.cpp (source-size
    split, zero behavior change). Field order and error wording match the
    original exactly; the structs/array-types segment lives in
    ModuleLoaderRecordsStructs.cpp, the classes segment in
    ModuleLoaderRecordsClasses.cpp（2026-10-22 并发线合并后拆分，一表
    一 TU）。ReadTypeDesc / ReadDefaultValueDesc 是各段共用的流级
    适配器（u16 长度前缀 + TypeDesc.cpp 的字节层解析），0.9.12 (v2.7)
    起经头文件跨 TU 共享给接口段 ModuleLoaderRecordsInterfaces.cpp。
    v2.33 (v0.13.19 Task 8) 起约束块解析
    ReadTypeParamConstraintBlock 同因共享，独立成
    ModuleLoaderRecordsConstraints.cpp。
    0.9.12 (v2.7)：结构记录尾部读构造器访问。
---*/
#include "ModuleLoaderRecords.h"
#include "ContractSummaryWire.h"
#include <nlang/core/ExprDesc.h>
#include <nlang/runtime/NodeConsts.h>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace nlang {

//v2.37 (0.16.31 design §3): parse one summary payload into out. Strictly
//bounded and fully consuming — any defect (truncation, cap breach, row
//index past its clause, trailing bytes) returns false and the caller
//degrades to present=false. The fingerprint already matched, so a
//false here means the stamp was computed over a payload the stamping
//side never wrote: refuse to trust the shape, not to load the image.
bool ParseSummaryPayload(ContractSummary& out, const std::string& payload)
{
    std::size_t i = 0;
    auto take = [&](void* dst, std::size_t n) {
        if (i + n > payload.size())
            return false;
        std::memcpy(dst, payload.data() + i, n);
        i += n;
        return true;
    };
    auto takeString = [&](std::string& s) {
        uint32_t n = 0;
        if (!take(&n, sizeof(n)) || i + n > payload.size())
            return false;
        s.assign(payload, i, n);
        i += n;
        return true;
    };
    ContractSummary s;
    if (!takeString(s.signature))
        return false;
    uint16_t clauseCount = 0;
    if (!take(&clauseCount, sizeof(clauseCount))
        || clauseCount > kMaxPerFunctionRecords)
        return false;
    s.clauses.resize(clauseCount);
    for (ContractSummaryClause& clause : s.clauses) {
        if (!take(&clause.mode, sizeof(clause.mode))
            || !take(&clause.rootIndex, sizeof(clause.rootIndex)))
            return false;
        uint16_t rowCount = 0;
        if (!take(&rowCount, sizeof(rowCount))
            || rowCount > kMaxPerFunctionRecords
            || clause.rootIndex >= rowCount)
            return false;
        clause.rows.resize(rowCount);
        for (SummaryExprRow& row : clause.rows) {
            if (!take(&row.kind, sizeof(row.kind))
                || !take(&row.op, sizeof(row.op))
                || !take(&row.a, sizeof(row.a))
                || !take(&row.b, sizeof(row.b))
                || !takeString(row.text))
                return false;
            if ((row.kind == SummaryExprBinary && (row.a >= rowCount || row.b >= rowCount))
                || ((row.kind == SummaryExprUnary || row.kind == SummaryExprLength)
                    && row.a >= rowCount))
                return false;
        }
    }
    uint8_t blocking = 0;
    if (!take(&blocking, sizeof(blocking)))
        return false;
    s.blocking = blocking != 0;
    uint16_t writeCount = 0;
    if (!take(&writeCount, sizeof(writeCount))
        || writeCount > kMaxPerFunctionRecords)
        return false;
    s.writes.resize(writeCount);
    for (std::string& name : s.writes) {
        if (!takeString(name))
            return false;
    }
    if (i != payload.size())
        return false;
    s.present = true;
    out = std::move(s);
    return true;
}

//v1.12: read one length-prefixed type descriptor (u16 len + wire bytes).
//len==0 means "no descriptor" — the caller keeps the NonSerialized
//default. Throws on a bad length or a malformed wire form.
TypeDesc ReadTypeDesc(std::istream& fs)
{
    uint16_t len = 0;
    fs.read(reinterpret_cast<char*>(&len), sizeof(len));
    if (!fs.good() || len > kMaxTypeDescBytes)
        throw std::runtime_error("Invalid module: bad type descriptor length");
    if (len == 0)
        return TypeDesc{};
    std::vector<uint8_t> bytes(len);
    fs.read(reinterpret_cast<char*>(bytes.data()), len);
    if (!fs.good())
        throw std::runtime_error(
            "Invalid module: truncated type descriptor");
    return ParseTypeDescBytes(bytes.data(), bytes.size());
}

//v2.33 (v0.13.19 Task 8): one template row's constraint block — the
//function rows wire it in right after the typeParamNames loop; classes
//and interfaces share it from their own records TUs. The definition
//lives in ModuleLoaderRecordsConstraints.cpp (source-size split).

//Option B v1.3 fixed default-value record (see the saver's
//WriteDefaultValueDesc for the layout). Shared by the formal-default
//block, the struct field-default block and (via the header) the
//interface blocks in ModuleLoaderRecordsInterfaces.cpp.
DefaultValueDesc ReadDefaultValueDesc(std::istream& fs)
{
    DefaultValueDesc dv;
    fs.read(reinterpret_cast<char*>(&dv.tag), sizeof(dv.tag));
    fs.read(reinterpret_cast<char*>(&dv.intValue), sizeof(dv.intValue));
    fs.read(reinterpret_cast<char*>(&dv.floatValue),
            sizeof(dv.floatValue));
    fs.read(reinterpret_cast<char*>(&dv.stringIdx),
            sizeof(dv.stringIdx));
    fs.read(reinterpret_cast<char*>(&dv.longValue),
            sizeof(dv.longValue));
    fs.read(reinterpret_cast<char*>(&dv.doubleValue),
            sizeof(dv.doubleValue));
    uint16_t exprLen = 0;
    fs.read(reinterpret_cast<char*>(&exprLen), sizeof(exprLen));
    if (!fs.good() || exprLen > kMaxExprDescBytes)
        throw std::runtime_error(
            "Invalid module: bad default expression length");
    dv.exprBytes.resize(exprLen);
    if (exprLen > 0)
        fs.read(reinterpret_cast<char*>(dv.exprBytes.data()), exprLen);
    if (!fs.good())
        throw std::runtime_error(
            "Invalid module: truncated default expression");
    return dv;
}

void ReadFunctionRecords(std::istream& fs, CompiledModule& mod)
{
    uint32_t funcCount = 0;
    fs.read(reinterpret_cast<char*>(&funcCount), sizeof(funcCount));
    if (!fs.good() || funcCount > (1u << 24))
        throw std::runtime_error("Invalid module: bad function count");
    mod.functions.resize(funcCount);

    for (uint32_t i = 0; i < funcCount; ++i) {
        auto& func = mod.functions[i];

        uint32_t fnameLen;
        fs.read(reinterpret_cast<char*>(&fnameLen), sizeof(fnameLen));
        if (!fs.good() || fnameLen > (1u << 24))
            throw std::runtime_error("Invalid module: bad function name length");
        func.name.resize(fnameLen);
        fs.read(func.name.data(), fnameLen);

        fs.read(reinterpret_cast<char*>(&func.localsSize),
                sizeof(func.localsSize));
        fs.read(reinterpret_cast<char*>(&func.paramCount),
                sizeof(func.paramCount));
        fs.read(reinterpret_cast<char*>(&func.returnTypeKind),
                sizeof(func.returnTypeKind));
        fs.read(reinterpret_cast<char*>(&func.intrinsicId),
                sizeof(func.intrinsicId));
        uint8_t nativeFlag = 0;
        fs.read(reinterpret_cast<char*>(&nativeFlag), sizeof(nativeFlag));
        func.isNative = (nativeFlag != 0);
        //0.9.10 v2.4: static-member flag (see ModuleSaver).
        uint8_t staticFlag = 0;
        fs.read(reinterpret_cast<char*>(&staticFlag), sizeof(staticFlag));
        func.isStatic = (staticFlag != 0);
        //v2.16: instance-method flag (see ModuleSaver).
        uint8_t instanceMethodFlag = 0;
        fs.read(reinterpret_cast<char*>(&instanceMethodFlag),
                sizeof(instanceMethodFlag));
        func.isInstanceMethod = (instanceMethodFlag != 0);
        //v2.18: abstract declaration (see ModuleSaver). A wild flag is a
        //corrupt image — the stub rebuild and dispatch defense branch on it.
        uint8_t abstractFlag = 0;
        fs.read(reinterpret_cast<char*>(&abstractFlag), sizeof(abstractFlag));
        if (!fs.good() || abstractFlag > 1)
            throw std::runtime_error(
                "Invalid module: bad function abstract flag");
        func.isAbstract = (abstractFlag != 0);
        //v2.17: generic-function declaration (see ModuleSaver). isGeneric
        //drives the frame descriptor cell fill at push
        //(ResolveFrameInstDesc); the names carry the declared parameter
        //surface. A wild flag or count is a corrupt image — the frame
        //machine would otherwise push a null cell for a generic record.
        uint8_t genericFlag = 0;
        fs.read(reinterpret_cast<char*>(&genericFlag), sizeof(genericFlag));
        if (!fs.good() || genericFlag > 1)
            throw std::runtime_error(
                "Invalid module: bad function generic flag");
        func.isGeneric = (genericFlag != 0);
        //v2.23: lambda record (see ModuleSaver). A wild flag is a
        //corrupt image — rendering branches on it.
        uint8_t lambdaFlag = 0;
        fs.read(reinterpret_cast<char*>(&lambdaFlag), sizeof(lambdaFlag));
        if (!fs.good() || lambdaFlag > 1)
            throw std::runtime_error(
                "Invalid module: bad function lambda flag");
        func.isLambda = (lambdaFlag != 0);
        uint16_t fnTypeParamCount = 0;
        fs.read(reinterpret_cast<char*>(&fnTypeParamCount),
                sizeof(fnTypeParamCount));
        if (!fs.good() || fnTypeParamCount > (1u << 8))
            throw std::runtime_error(
                "Invalid module: bad function type-parameter count");
        func.typeParamNames.resize(fnTypeParamCount);
        for (uint16_t j = 0; j < fnTypeParamCount; ++j) {
            uint32_t tpLen = 0;
            fs.read(reinterpret_cast<char*>(&tpLen), sizeof(tpLen));
            if (!fs.good() || tpLen > (1u << 24))
                throw std::runtime_error(
                    "Invalid module: bad type-parameter name length");
            func.typeParamNames[j].resize(tpLen);
            fs.read(func.typeParamNames[j].data(), tpLen);
            if (!fs.good())
                throw std::runtime_error(
                    "Invalid module: truncated type-parameter names");
        }

        //v2.33 (v0.13.19 Task 8): the record's OWN constraint block —
        //generic free functions carry it dense with their names;
        //member records (which name the owner's parameters) read the
        //lone 0 byte.
        func.typeParamConstraints =
            ReadTypeParamConstraintBlock(fs, fnTypeParamCount);

        //v2.36 (v0.13.20 Task 5): the method-own table — gate flag, own
        //parameter names, own constraint block (see ReadMethodOwnTable
        //for the layout and the validation arms; saver side is
        //WriteFunctionRecords).
        ReadMethodOwnTable(fs, func);

        //Option B v1.3: per-formal default-value descriptors.
        uint16_t defaultCount = 0;
        fs.read(reinterpret_cast<char*>(&defaultCount), sizeof(defaultCount));
        if (!fs.good() || defaultCount > 256)
            throw std::runtime_error("Invalid module: bad default count");
        func.defaultValues.resize(defaultCount);
        //The record layout lives in ReadDefaultValueDesc (shared with
        //the interface-constant block below).
        for (uint16_t j = 0; j < defaultCount; ++j)
            func.defaultValues[j] = ReadDefaultValueDesc(fs);

        uint32_t bcSize;
        fs.read(reinterpret_cast<char*>(&bcSize), sizeof(bcSize));
        if (!fs.good() || bcSize > (1u << 26))
            throw std::runtime_error("Invalid module: bad bytecode size");
        func.bytecode.resize(bcSize);
        if (bcSize > 0)
            fs.read(reinterpret_cast<char*>(func.bytecode.data()), bcSize);
        ReadLineTable(fs, bcSize, func);   //v2.36: right after the bytecode array

        //Phase 9d v1.4: try/catch table (variable-shape rows since
        //v0.13.23 Task 7: the u16 typeIndices count precedes the type
        //rows; see the writer).
        uint16_t tryBlockCount = 0;
        fs.read(reinterpret_cast<char*>(&tryBlockCount), sizeof(tryBlockCount));
        if (!fs.good() || tryBlockCount > kMaxPerFunctionRecords)
            throw std::runtime_error("Invalid module: bad tryBlock count");
        func.tryBlocks.resize(tryBlockCount);
        for (uint16_t j = 0; j < tryBlockCount; ++j) {
            auto& tb = func.tryBlocks[j];
            fs.read(reinterpret_cast<char*>(&tb.startPc), sizeof(tb.startPc));
            fs.read(reinterpret_cast<char*>(&tb.endPc), sizeof(tb.endPc));
            fs.read(reinterpret_cast<char*>(&tb.handlerPc), sizeof(tb.handlerPc));
            uint16_t typeCount = 0;
            fs.read(reinterpret_cast<char*>(&typeCount), sizeof(typeCount));
            if (!fs.good() || typeCount == 0 || typeCount > kMaxCatchTypesPerClause)
                throw std::runtime_error("Invalid module: bad tryBlock type count");
            tb.typeIndices.assign(typeCount, kCatchAllTypeRow);
            for (uint16_t n = 0; n < typeCount; ++n)
                fs.read(reinterpret_cast<char*>(&tb.typeIndices[n]),
                        sizeof(uint16_t));
            fs.read(reinterpret_cast<char*>(&tb.catchLocalOff),
                    sizeof(tb.catchLocalOff));
            //v0.13.24 (per-arm identity): the arm vector is followed by
            //its parallel armDescRowIdxs row — same count, one identity
            //row per catch alternative (kNoInstDescriptor for plain
            //classes; see the writer). A mismatched count is a corrupt
            //image: the tail would misparse.
            {
                uint16_t armDescCount = 0;
                fs.read(reinterpret_cast<char*>(&armDescCount),
                        sizeof(armDescCount));
                if (!fs.good() || armDescCount != typeCount)
                    throw std::runtime_error(
                        "Invalid module: catch arm descriptor count mismatch");
                tb.armDescRowIdxs.assign(armDescCount, 0);
                for (uint16_t n = 0; n < armDescCount; ++n)
                    fs.read(reinterpret_cast<char*>(&tb.armDescRowIdxs[n]),
                            sizeof(uint16_t));
            }
            //v0.13.23 (filters): the clause's filter-trampoline offset
            //(0 = no filter; see the writer).
            fs.read(reinterpret_cast<char*>(&tb.filterPc),
                    sizeof(tb.filterPc));
        }

        //v0.13.23 Task 5: defer block regions
        //(see writer).
        uint16_t deferredBlockCount = 0;
        fs.read(reinterpret_cast<char*>(&deferredBlockCount),
                sizeof(deferredBlockCount));
        if (!fs.good() || deferredBlockCount > kMaxPerFunctionRecords)
            throw std::runtime_error(
                "Invalid module: bad deferredBlock count");
        func.deferredBlocks.resize(deferredBlockCount);
        for (uint16_t j = 0; j < deferredBlockCount; ++j) {
            auto& db = func.deferredBlocks[j];
            fs.read(reinterpret_cast<char*>(&db.startPc),
                    sizeof(db.startPc));
            fs.read(reinterpret_cast<char*>(&db.endPc),
                    sizeof(db.endPc));
        }

        //v1.5: local-variable descriptors (GC root scan, see VmBackend
        //writer side).
        {
            uint16_t localCount = 0;
            fs.read(reinterpret_cast<char*>(&localCount),
                    sizeof(localCount));
            if (!fs.good() || localCount > 4096)
                throw std::runtime_error("Invalid module: bad local count");
            func.locals.resize(localCount);
            for (uint16_t j = 0; j < localCount; ++j) {
                auto& ld = func.locals[j];
                fs.read(reinterpret_cast<char*>(&ld.offset),
                        sizeof(ld.offset));
                fs.read(reinterpret_cast<char*>(&ld.size),
                        sizeof(ld.size));
                fs.read(reinterpret_cast<char*>(&ld.isParam),
                        sizeof(ld.isParam));
                fs.read(reinterpret_cast<char*>(&ld.typeKind),
                        sizeof(ld.typeKind));
                //v1.14: declaration PC for debugger scope visibility
                //(the loader floor is already 14 — read unconditionally
                //like the v1.13 default-value channels above).
                fs.read(reinterpret_cast<char*>(&ld.declPc),
                        sizeof(ld.declPc));
                uint32_t lnameLen = 0;
                fs.read(reinterpret_cast<char*>(&lnameLen),
                        sizeof(lnameLen));
                if (!fs.good() || lnameLen > (1u << 16))
                    throw std::runtime_error("Invalid module: bad local name length");
                ld.name.resize(lnameLen);
                fs.read(ld.name.data(), lnameLen);
            }
        }

        //v1.9 (debugger): per-function source file path.
        {
            uint32_t sfileLen = 0;
            fs.read(reinterpret_cast<char*>(&sfileLen), sizeof(sfileLen));
            if (!fs.good() || sfileLen > (1u << 16))
                throw std::runtime_error(
                    "Invalid module: bad source file length");
            func.sourceFile.resize(sfileLen);
            fs.read(func.sourceFile.data(), sfileLen);
        }

        //v1.12: true formal / return type descriptors. The floor moved
        //past 12 in v1.13, so the gate is gone — the record position is
        //what documents the layout for readers diffing versions.
        {
            uint16_t paramDescCount = 0;
            fs.read(reinterpret_cast<char*>(&paramDescCount),
                    sizeof(paramDescCount));
            if (!fs.good() || paramDescCount > kMaxParamDescCount)
                throw std::runtime_error(
                    "Invalid module: bad param descriptor count");
            func.paramTypeDescs.resize(paramDescCount);
            for (uint16_t j = 0; j < paramDescCount; ++j) {
                auto& ptd = func.paramTypeDescs[j];
                fs.read(reinterpret_cast<char*>(&ptd.flags),
                        sizeof(ptd.flags));
                ptd.type = ReadTypeDesc(fs);
            }
            if (func.returnTypeKind != RTK_Void)
                func.returnTypeDesc = ReadTypeDesc(fs);
        }

        //K2 slice 5: eval-area handle mask, the record's trailing field.
        //The length must agree with the frame layout the same record
        //declares — a mismatch is module corruption, not a fallback
        //case (the GC's mask-length fallback only guards in-memory
        //records an embedder built by hand).
        {
            uint32_t maskBytes = 0;
            fs.read(reinterpret_cast<char*>(&maskBytes),
                    sizeof(maskBytes));
            if (!fs.good() || maskBytes > (1u << 16))
                throw std::runtime_error(
                    "Invalid module: bad handle-mask length");
            func.evalAreaHandleMask.resize(maskBytes);
            if (maskBytes > 0)
                fs.read(reinterpret_cast<char*>(
                    func.evalAreaHandleMask.data()), maskBytes);
            if (!fs.good())
                throw std::runtime_error(
                    "Invalid module: truncated handle mask");
            const size_t totalSlots = func.localsSize / kFrameSlotBytes;
            const size_t expected = totalSlots > func.paramCount
                ? (totalSlots - func.paramCount + 3) / 4 : 0;
            if (maskBytes != expected)
                throw std::runtime_error(
                    "Invalid module: handle mask length disagrees with "
                    "frame layout in '" + func.name + "'");
        }

        //v2.20 (0.13.8 item 5): the declared access byte, the record's
        //trailing field. FA_Default never reaches the wire (the
        //producer's OnAddedToParent resolves it at registration) and
        //anything above FA_Public is not an access level — both are
        //corrupt images, not silent public.
        fs.read(reinterpret_cast<char*>(&func.access),
                sizeof(func.access));
        if (!fs.good() || func.access == FA_Default
            || func.access > FA_Public)
            throw std::runtime_error(
                "Invalid module: bad function access byte in '"
                + func.name + "'");

        //v2.37 (0.16.31 design §3): the contract summary, the record's
        //trailing block after the access byte. The fingerprint is
        //recomputed from the record just read and compared to the
        //stamp; a mismatch — corrupted payload, transplanted summary,
        //changed bytecode — degrades to present=false and the load
        //continues (design §3: the consumer then reports an unknown
        //call). A corrupt payloadLen would break the framing of every
        //following record, so a truncated block still refuses the
        //image: framing damage follows the existing floor, trust
        //damage degrades locally.
        uint8_t summaryPresent = 0;
        fs.read(reinterpret_cast<char*>(&summaryPresent),
                sizeof(summaryPresent));
        if (!fs.good())
            throw std::runtime_error(
                "Invalid module: truncated function record in '"
                + func.name + "'");
        if (summaryPresent) {
            uint64_t stamped = 0;
            uint32_t payloadLen = 0;
            fs.read(reinterpret_cast<char*>(&stamped), sizeof(stamped));
            fs.read(reinterpret_cast<char*>(&payloadLen),
                    sizeof(payloadLen));
            if (!fs.good())
                throw std::runtime_error(
                    "Invalid module: truncated summary block in '"
                    + func.name + "'");
            std::string payload(payloadLen, '\0');
            if (payloadLen > 0)
                fs.read(payload.data(), payloadLen);
            if (!fs.good())
                throw std::runtime_error(
                    "Invalid module: truncated summary payload in '"
                    + func.name + "'");
            ContractSummary parsed;
            if (stamped == StampSummary(mod, func, payload)
                && ParseSummaryPayload(parsed, payload))
                func.summary = std::move(parsed);
            //else: mismatched or malformed — degraded, summary stays
            //empty, no error (design §3's degrade rule).
        }
    }
}

} // namespace nlang
