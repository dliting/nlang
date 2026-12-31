/*---
    ModuleLoaderRecordsSummary.cpp — v2.37 (0.16.31 design §3) 契约
    摘要 payload 的读取侧解析，自 ModuleLoaderRecords.cpp 按记录族
    一表一 TU 的惯例拆出（源尺寸守卫触发，零行为变化）。写入侧在
    ModuleSaverRecordsFuncs.cpp 的 WriteFunctionSummary：读取侧只认
    payload 形状，指纹核验在装载侧先行。
---*/
#include "ModuleLoaderRecords.h"
#include <cstring>
#include <string>
#include <vector>

namespace nlang {

namespace {

//Bounded reader over one summary payload: every take advances the
//cursor only after the bounds check passes, so a truncated payload
//fails without consuming.
struct SummaryReader {
    const std::string& payload;
    std::size_t i = 0;

    bool take(void* dst, std::size_t n)
    {
        if (i + n > payload.size())
            return false;
        std::memcpy(dst, payload.data() + i, n);
        i += n;
        return true;
    }
    bool takeString(std::string& s)
    {
        uint32_t n = 0;
        if (!take(&n, sizeof(n)) || i + n > payload.size())
            return false;
        s.assign(payload, i, n);
        i += n;
        return true;
    }
};

//One clause: mode byte, root index (bounded by the clause's own row
//count), then the row table — binary rows bind both operands, unary
//and length rows bind one, every operand stays inside the table.
bool ParseSummaryClause(ContractSummaryClause& clause, SummaryReader& r)
{
    if (!r.take(&clause.mode, sizeof(clause.mode))
        || !r.take(&clause.rootIndex, sizeof(clause.rootIndex)))
        return false;
    uint16_t rowCount = 0;
    if (!r.take(&rowCount, sizeof(rowCount))
        || rowCount > kMaxPerFunctionRecords
        || clause.rootIndex >= rowCount)
        return false;
    clause.rows.resize(rowCount);
    for (SummaryExprRow& row : clause.rows) {
        if (!r.take(&row.kind, sizeof(row.kind))
            || !r.take(&row.op, sizeof(row.op))
            || !r.take(&row.a, sizeof(row.a))
            || !r.take(&row.b, sizeof(row.b))
            || !r.takeString(row.text))
            return false;
        if ((row.kind == SummaryExprBinary && (row.a >= rowCount || row.b >= rowCount))
            || ((row.kind == SummaryExprUnary || row.kind == SummaryExprLength)
                && row.a >= rowCount))
            return false;
    }
    return true;
}

} //namespace

//v2.37 (0.16.31 design §3): parse one summary payload into out. Strictly
//bounded and fully consuming — any defect (truncation, cap breach, row
//index past its clause, trailing bytes) returns false and the caller
//degrades to present=false. The fingerprint already matched, so a
//false here means the stamp was computed over a payload the stamping
//side never wrote: refuse to trust the shape, not to load the image.
bool ParseSummaryPayload(ContractSummary& out, const std::string& payload)
{
    SummaryReader r{payload};
    ContractSummary s;
    if (!r.takeString(s.signature))
        return false;
    uint16_t clauseCount = 0;
    if (!r.take(&clauseCount, sizeof(clauseCount))
        || clauseCount > kMaxPerFunctionRecords)
        return false;
    s.clauses.resize(clauseCount);
    for (ContractSummaryClause& clause : s.clauses) {
        if (!ParseSummaryClause(clause, r))
            return false;
    }
    uint8_t blocking = 0;
    if (!r.take(&blocking, sizeof(blocking)))
        return false;
    s.blocking = blocking != 0;
    uint16_t writeCount = 0;
    if (!r.take(&writeCount, sizeof(writeCount))
        || writeCount > kMaxPerFunctionRecords)
        return false;
    s.writes.resize(writeCount);
    for (std::string& name : s.writes) {
        if (!r.takeString(name))
            return false;
    }
    if (r.i != payload.size())
        return false;
    s.present = true;
    out = std::move(s);
    return true;
}

} //namespace nlang
