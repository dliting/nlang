/*---
test_contract_summary.cpp - v2.37 contract summary capture tests.

In-process ModuleBuilder coverage of the backend capture (0.16.31
design §3, S3-8/S3-9): the public face's contract clauses lower into
CompiledFunction::summary through the in-memory BuildUnitImages path
(no artifact written — the wire round-trip lives in test_nculoader's
v2.37 tests, the stub attachment in the T4 tests). Each test compiles
a small source and asserts on the unit's function records: the summary
faces (present, signature, clauses, writes, blocking) must reflect the
body's effect face — all-or-nothing lowering, native blocking by
definition, own-unit blocking closure with unknown-face callers.
Plain-main harness (no Qt): this tree builds the non-IDE test region,
so the QTest family is not configured here.
---*/
#include "test_support/test_scratch.h"
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/Logger.h>
#include <nlang/core/CompiledModule.h>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

using namespace nlang;

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg) \
    do { if (cond) ++g_pass; else { ++g_fail; \
        std::fprintf(stderr, "FAIL: %s\n", msg); } } while (0)

namespace {

class MemLogger : public CompileLogger
{
public:
    const std::vector<std::string>& errorsText() const { return m_errors; }

protected:
    void WriteLog(CompileLogLevel, const ISourceLocation*,
        const char* szMessage) override
    {
        m_errors.emplace_back(szMessage);
    }

private:
    std::vector<std::string> m_errors;
};

//Outcome of one in-process compile: build ok, error texts, unit images.
struct CompileOutcome
{
    bool ok = false;
    std::vector<std::string> errors;
    std::vector<CompiledModule> units;
};

CompileOutcome compile(const char* szTag, const char* szBody)
{
    const auto dir = nlang::test::ScratchDir("nlang_contract_summary_tests")
        / szTag;
    std::error_code fsError;
    std::filesystem::create_directories(dir, fsError);
    const auto file = dir / "main.n";
    {
        std::ofstream stream(file, std::ios::binary);
        stream << szBody;
    }
    BuildParams params;
    params.m_SourceFiles.push_back(file.string());
    params.m_sProjectDir = dir.string();
    params.m_sOutputModule = szTag;
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    CompileOutcome outcome;
    ModuleBuilder::UnitImages images;
    try { images = builder.BuildUnitImages(); }
    catch (const std::exception&) { }
    outcome.ok = !images.units.empty();
    outcome.units = std::move(images.units);
    outcome.errors = logger.errorsText();
    if (!outcome.ok)
    {
        for (const auto& error : outcome.errors)
            std::fprintf(stderr, "  error: %s\n", error.c_str());
    }
    return outcome;
}

//The named function's record in the first unit; null when absent.
//Records carry module-qualified names ("main.twice"), the match is by
//suffix so the tests stay module-name agnostic. Dumps the record names
//on a miss — a test debugging aid.
const CompiledFunction* findRecord(const CompileOutcome& outcome,
    const char* szName)
{
    if (outcome.units.empty())
        return nullptr;
    const std::string needle = std::string(".") + szName;
    for (const auto& record : outcome.units[0].functions)
    {
        if (record.name == szName || record.name.size() > needle.size()
            && record.name.compare(record.name.size() - needle.size(),
                needle.size(), needle) == 0)
            return &record;
    }
    std::fprintf(stderr, "  records:");
    for (const auto& record : outcome.units[0].functions)
        std::fprintf(stderr, " '%s'", record.name.c_str());
    std::fprintf(stderr, "\n");
    return nullptr;
}

void captureRoundTrip()
{
    std::fprintf(stderr, "=== captureRoundTrip ===\n");
    const auto outcome = compile("cs_roundtrip",
        "@requires(x > 0)\n"
        "@ensures(result > x)\n"
        "int twice(int x) {\n"
        "    return x * 2;\n"
        "}\n"
        "int main() { return 0; }\n");
    CHECK(outcome.ok, "compile failed");
    const CompiledFunction* record = findRecord(outcome, "twice");
    CHECK(record, "twice record missing");
    if (!record) return;
    CHECK(record->summary.present, "summary must be present");
    CHECK(record->summary.signature == "int twice(int x)",
        "signature spelling");
    CHECK(record->summary.clauses.size() == 2, "two clauses");
    CHECK(!record->summary.blocking, "pure face must not block");
    CHECK(record->summary.writes.empty(), "no writes");
    if (record->summary.clauses.size() != 2) return;
    //requires x > 0: [Ident x, Int 0, Binary >]  root 2, mode 1.
    const ContractSummaryClause& requires_ = record->summary.clauses[0];
    CHECK(requires_.mode == SummaryModeRequires, "requires mode");
    CHECK(requires_.rootIndex == 2, "requires root");
    CHECK(requires_.rows.size() == 3, "requires rows");
    if (requires_.rows.size() == 3) {
        CHECK(requires_.rows[0].kind == SummaryExprIdent
              && requires_.rows[0].text == "x", "row0 ident x");
        CHECK(requires_.rows[1].kind == SummaryExprIntLiteral
              && requires_.rows[1].text == "0", "row1 literal 0");
        CHECK(requires_.rows[2].kind == SummaryExprBinary
              && requires_.rows[2].op == SnBinaryExpr::OP_Greater
              && requires_.rows[2].a == 0 && requires_.rows[2].b == 1,
              "row2 binary gt(0,1)");
    }
    //ensures result > x: [Result, Ident x, Binary >]  root 2, mode 2.
    const ContractSummaryClause& ensures = record->summary.clauses[1];
    CHECK(ensures.mode == SummaryModeEnsures, "ensures mode");
    CHECK(ensures.rootIndex == 2, "ensures root");
    CHECK(ensures.rows.size() == 3, "ensures rows");
    if (ensures.rows.size() == 3) {
        CHECK(ensures.rows[0].kind == SummaryExprResult
              && ensures.rows[0].text.empty(), "row0 result kind");
        CHECK(ensures.rows[1].kind == SummaryExprIdent
              && ensures.rows[1].text == "x", "row1 ident x");
        CHECK(ensures.rows[2].kind == SummaryExprBinary
              && ensures.rows[2].a == 0 && ensures.rows[2].b == 1,
              "row2 binary gt(0,1)");
    }
}

void captureUnsupportedClauseDropsSummary()
{
    std::fprintf(stderr, "=== captureUnsupportedClauseDropsSummary ===\n");
    //The contract grammar's only legal invoke is an old(...) observation
    //(ContractChecker::Observation) — legal on the source-inline path,
    //outside the v2.37 canonical subset, so the whole summary must drop
    //(all-or-nothing: a silently omitted ensures would lie to callers).
    const auto outcome = compile("cs_drop",
        "class Reader {\n"
        "    private int head;\n"
        "    private int peek() {\n"
        "        return head;\n"
        "    }\n"
        "    @ensures(result == old(peek()))\n"
        "    public int take() {\n"
        "        head = head + 1;\n"
        "        return head;\n"
        "    }\n"
        "}\n"
        "int main() { return 0; }\n");
    CHECK(outcome.ok, "compile failed");
    const CompiledFunction* record = findRecord(outcome, "take");
    CHECK(record, "take record missing");
    if (!record) return;
    CHECK(!record->summary.present,
        "an old() observation clause must drop the whole summary");
}

void captureNativeDeclaration()
{
    std::fprintf(stderr, "=== captureNativeDeclaration ===\n");
    const auto outcome = compile("cs_native",
        "class Math2 {\n"
        "    @requires(x >= 0)\n"
        "    public native int absUp(int x);\n"
        "}\n"
        "int main() { return 0; }\n");
    CHECK(outcome.ok, "compile failed");
    const CompiledFunction* record = findRecord(outcome, "absUp");
    CHECK(record, "absUp record missing");
    if (!record) return;
    CHECK(record->summary.present, "native summary must be present");
    CHECK(record->summary.signature == "int absUp(int x)",
        "native signature spelling");
    CHECK(record->summary.clauses.size() == 1, "one clause");
    CHECK(record->summary.blocking, "native face must block");
    if (record->summary.clauses.size() == 1) {
        const ContractSummaryClause& clause = record->summary.clauses[0];
        CHECK(clause.mode == SummaryModeRequires, "requires mode");
        CHECK(clause.rootIndex == 2, "root index");
        CHECK(clause.rows.size() == 3
              && clause.rows[2].op == SnBinaryExpr::OP_GreaterEqual,
              "ge operator row");
    }
}

void captureWritesAndBlocking()
{
    std::fprintf(stderr, "=== captureWritesAndBlocking ===\n");
    const auto outcome = compile("cs_effects",
        "class Counter {\n"
        "    private int count;\n"
        "    private int bump(int d) {\n"
        "        count = count + d;\n"
        "        return count;\n"
        "    }\n"
        "    public int add(int d) {\n"
        "        count = this.bump(d);\n"
        "        return count;\n"
        "    }\n"
        "}\n"
        "int main() { return 0; }\n");
    CHECK(outcome.ok, "compile failed");
    const CompiledFunction* add = findRecord(outcome, "add");
    CHECK(add, "add record missing");
    if (!add) return;
    CHECK(add->summary.present, "public add must be captured");
    CHECK(add->summary.blocking,
        "private callee is an unknown face: blocking");
    CHECK(add->summary.writes.size() == 1
          && add->summary.writes[0] == "Counter.count",
        "owner-qualified write");
    const CompiledFunction* bump = findRecord(outcome, "bump");
    CHECK(bump, "bump record missing");
    if (!bump) return;
    CHECK(!bump->summary.present,
        "a private face stays out of the summary set");
}

void captureRecursiveDecreasesSkipped()
{
    std::fprintf(stderr, "=== captureRecursiveDecreasesSkipped ===\n");
    const auto outcome = compile("cs_decreases",
        "@decreases(n)\n"
        "int down(int n) {\n"
        "    if (n <= 0) { return 0; }\n"
        "    return down(n - 1);\n"
        "}\n"
        "int main() { return 0; }\n");
    CHECK(outcome.ok, "compile failed");
    const CompiledFunction* record = findRecord(outcome, "down");
    CHECK(record, "down record missing");
    if (!record) return;
    CHECK(record->summary.present,
        "decreases must not drop the summary");
    CHECK(record->summary.clauses.empty(),
        "decreases must not appear as a clause");
    CHECK(!record->summary.blocking,
        "a pure self-call cycle must not block");
}

} //namespace

int main() {
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();   //cast table (0.7.5)
    captureRoundTrip();
    captureUnsupportedClauseDropsSummary();
    captureNativeDeclaration();
    captureWritesAndBlocking();
    captureRecursiveDecreasesSkipped();
    std::fprintf(stderr, "=== Results: %d passed, %d failed ===\n",
        g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
