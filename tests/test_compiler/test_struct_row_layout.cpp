/*---
test_struct_row_layout.cpp - struct row layout table tests.

In-process coverage of the v0.13.21 row offset/width table: the
CompiledStruct row carries per-field cell offsets, per-field cell
widths, and the record's total cell count. Task 2's quota engine owns
the values (2 cells for the 8-byte scalar family, 1 cell for every
other scalar, enum and handle kind); these cases pin the loaded-module
shape — the mixed row the ops sweep must survive, the ordinal identity
the ops carry, and the RED-authored Mix case. The runtime arms are
exercised by the e2e families; this file pins the loaded-module shape.
---*/
#include "test_support/test_scratch.h"
#include <QtTest/QtTest>
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/Logger.h>
#include <nlang/compiler/CastInfo.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/core/CompiledModule.h>
#include <nlang/core/ModuleLoader.h>
#include <memory>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

using namespace nlang;

namespace {

//Collects error diagnostics in memory (same shape as
//test_array_property.cpp).
class MemLogger : public CompileLogger
{
public:
    const std::vector<std::string>& errorsText() const { return m_errors; }
protected:
    void WriteLog(CompileLogLevel level, const ISourceLocation*,
        const char* szMessage) override
    {
        if (level == CLL_Error || level == CLL_Fatal)
            m_errors.emplace_back(szMessage);
    }
private:
    std::vector<std::string> m_errors;
};

//Holds the params/logger/builder trio the outcome owns for as long as
//the caller touches the loaded module.
struct CompileOutcome
{
    std::unique_ptr<BuildParams> params;
    std::unique_ptr<MemLogger> logger;
    std::unique_ptr<ModuleBuilder> builder;
    bool ok = false;
    std::string ncuPath;
};

//Compile one source; ok=false means infrastructure or resolution
//failure. Uniquified output module names keep ModuleManager happy
//across cases (see test_array_property.cpp for the precedent).
CompileOutcome compileOne(const char* szBody)
{
    static uint32_t runCount = 0;
    const auto dir = nlang::test::ScratchDir("nlang_struct_row_layout_tests");
    std::error_code fsError;
    std::filesystem::create_directories(dir, fsError);
    const auto file = dir / "main.n";
    {
        std::ofstream stream(file, std::ios::binary);
        stream << szBody;
        if (!stream.good())
            return {};
    }
    CompileOutcome out;
    out.params = std::make_unique<BuildParams>();
    out.params->m_SourceFiles.push_back(file.string());
    out.params->m_sProjectDir = dir.string();
    out.params->m_sOutputModule =
        "struct_row_layout_" + std::to_string(++runCount);
    out.params->m_sOutputDir = dir.string();
    out.params->m_sTempDir = dir.string();
    out.params->m_sStdLibDir = STDLIB_DIR;
    out.logger = std::make_unique<MemLogger>();
    out.builder = std::make_unique<ModuleBuilder>(*out.params, *out.logger);
    try { out.ok = out.builder->BuildArtifacts(); }
    catch (const std::exception&) { out.ok = false; }
    if (out.ok)
        out.ncuPath = (dir
            / (out.params->m_sOutputModule + ".ncu")).string();
    return out;
}

//Find a struct row by name suffix so pins are qualification-proof
//(project-root main.n compiles under package "main"; uniquified test
//modules key differently).
int structRowOf(const CompiledModule& mod, const std::string& suffix)
{
    for (size_t i = 0; i < mod.structs.size(); ++i)
        if (mod.structs[i].name.size() >= suffix.size()
            && mod.structs[i].name.compare(
                   mod.structs[i].name.size() - suffix.size(),
                   suffix.size(), suffix) == 0)
            return static_cast<int>(i);
    return -1;
}

} //namespace

class TestStructRowLayout : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() {
        Runtime::StaticInit();
        TypeCastInfo::StaticInit();
    }

    //The quota engine's shape on a mixed row: int a is a 1-cell
    //scalar, long b takes the 8-byte family's 2 cells, string c is a
    //1-cell handle — offsets {0, 1, 3}, widths {1, 2, 1}, totalCells 4.
    void quotaShapeScalarWideHandle() {
        auto out = compileOne(
            "struct S { int a; long b; string c; }\n"
            "int main() { S s; return 0; }\n");
        QVERIFY(out.ok);
        auto mod = ModuleLoader::Load(out.ncuPath);
        int row = structRowOf(mod, ".S");
        QVERIFY(row >= 0);
        const auto& cs = mod.structs[row];
        QCOMPARE(int(cs.fieldCount), 3);
        //v0.13.21 Task 2: the quota engine rides the loaded module
        //(the loader recomputes the table from the on-wire kinds).
        QCOMPARE(int(cs.fieldCellOffsets.size()), 3);
        QCOMPARE(int(cs.fieldCellOffsets[0]), 0);
        QCOMPARE(int(cs.fieldCellOffsets[1]), 1);
        QCOMPARE(int(cs.fieldCellOffsets[2]), 3);
        QCOMPARE(int(cs.fieldCellWidths.size()), 3);
        QCOMPARE(int(cs.fieldCellWidths[0]), 1);
        QCOMPARE(int(cs.fieldCellWidths[1]), 2);
        QCOMPARE(int(cs.fieldCellWidths[2]), 1);
        QCOMPARE(int(cs.totalCells), 4);
    }

    //Ordinal identity: the field's index in the row's own name vector
    //IS the ordinal the ops will carry; the offset the ordinal resolves
    //to is the quota walk's running sum (b, a long, follows a's single
    //cell at offset 1 — the uniform offset == 2*ordinal invariant is
    //gone with compaction).
    void fieldOrdinalMatchesDeclarationOrder() {
        auto out = compileOne(
            "struct S { int a; long b; string c; }\n"
            "int main() { S s; return 0; }\n");
        QVERIFY(out.ok);
        auto mod = ModuleLoader::Load(out.ncuPath);
        int row = structRowOf(mod, ".S");
        QVERIFY(row >= 0);
        const auto& cs = mod.structs[row];
        QCOMPARE(std::string(cs.fieldNames[1]), std::string("b"));
        QCOMPARE(int(cs.fieldCellOffsets[1]), 1);
    }

    //v0.13.21 Task 2: the compaction quota engine's anchor case (the
    //task's RED). Long/ULong/Double fields take 2 cells; every other
    //scalar and enum takes 1 cell; handle kinds (string here) stay
    //1-cell handles. So `struct Mix { int a; long b; byte c; }` lays
    //out as offsets {0, 1, 3}, widths {1, 2, 1}, totalCells 4
    //(1 + 2 + 1).
    void compactionQuotaEngine() {
        auto out = compileOne(
            "struct Mix { int a; long b; byte c; }\n"
            "int main() { Mix m; return 0; }\n");
        QVERIFY(out.ok);
        auto mod = ModuleLoader::Load(out.ncuPath);
        int row = structRowOf(mod, ".Mix");
        QVERIFY(row >= 0);
        const auto& cs = mod.structs[row];
        QCOMPARE(int(cs.fieldCellOffsets.size()), 3);
        QCOMPARE(int(cs.fieldCellOffsets[0]), 0);
        QCOMPARE(int(cs.fieldCellOffsets[1]), 1);
        QCOMPARE(int(cs.fieldCellOffsets[2]), 3);
        QCOMPARE(int(cs.fieldCellWidths.size()), 3);
        QCOMPARE(int(cs.fieldCellWidths[0]), 1);
        QCOMPARE(int(cs.fieldCellWidths[1]), 2);
        QCOMPARE(int(cs.fieldCellWidths[2]), 1);
        QCOMPARE(int(cs.totalCells), 4);
    }
    //v0.13.21 Task 4: the mint-dedup contract — two spellings of the
    //same instantiation synthesize ONE struct row (the template row
    //stays separate). The synthesized row's name carries the canonical
    //spelling (comma, no space — the descriptor form).
    void genericStructMintDedup() {
        auto out = compileOne(
            "struct Pair<K, V> { public K first; public V second; }\n"
            "int siteA() { Pair<int, string> p; p.first = 1; "
            "return p.first; }\n"
            "int siteB() { Pair<int, string> q; q.first = 2; "
            "return q.first; }\n"
            "int main() { return siteA() + siteB(); }\n");
        QVERIFY(out.ok);
        auto mod = ModuleLoader::Load(out.ncuPath);
        int spellings = 0;
        for (const auto& cs : mod.structs)
            if (cs.name.find("Pair<int,string>") != std::string::npos)
                ++spellings;
        QCOMPARE(spellings, 1);
    }
};

QTEST_GUILESS_MAIN(TestStructRowLayout)
#include "test_struct_row_layout.moc"
