// OP_CheckCast's class-row walk (ClassMatchesTarget): the chain walk
// must start from any legitimate row. A user class declared before the
// builtins lands on row 0 — the first own row of a unit — and a
// subclass there must still walk to its base. The walk once skipped
// row 0 entirely (a `while (cur > 0)` sentinel confusion: heap slots
// use 0 as the null marker, class rows do not), so every as-cast to a
// base of a row-0 subclass falsely raised InvalidCastException while
// the same program with the base declared first admitted. These tests
// pin both orderings; the walk's sibling traversals
// (CatchTypeIndicesMatch, ResolveGenericEnvironment, the interface
// membership walks) already carry the correct >= 0 discipline.
#include "nlang/compiler/ModuleBuilder.h"
#include "nlang/compiler/BuildEnvironment.h"
#include "nlang/compiler/Logger.h"
#include "nlang/compiler/CastInfo.h"
#include "nlang/runtime/Runtime.h"
#include "nlang/core/CompiledModule.h"
#include "VmExecutor.h"
#include <nlang/core/GenericInstDescriptor.h>
#include "NcuLoader.h"
#include "NcuLinker.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

using namespace nlang;

static int g_pass = 0, g_fail = 0;

#define TEST(name) \
    do { std::cerr << "  " << #name << " ... "; } while(0)
#define PASS() \
    do { ++g_pass; std::cerr << "OK\n"; } while(0)
#define FAIL(msg) \
    do { ++g_fail; std::cerr << "FAIL: " << msg << "\n"; } while(0)
#define CHECK(cond, msg) \
    do { if (!(cond)) { FAIL(msg); return; } } while(0)
#define REQUIRE(cond) \
    do { if (!(cond)) { FAIL("precondition: " #cond); return; } } while(0)

static std::filesystem::path scratchDir()
{
    static const auto dir = std::filesystem::temp_directory_path()
        / "nlang_test_cast_chain";
    std::filesystem::create_directories(dir);
    return dir;
}

//Compile <tag>.n, load the closure, link, execute (the
//test_generic_runtime_info harness pattern, including its static-init
//contract). The exit code is main's return value.
static int runProgram(const std::string& tag, const std::string& source)
{
    const auto dir = scratchDir();
    const auto nPath = dir / (tag + ".n");
    const auto modPath = dir / (tag + ".ncu");
    std::filesystem::remove(modPath);
    {
        std::ofstream file(nPath, std::ios::binary);
        file << source;
    }
    BuildParams params;
    params.m_SourceFiles.push_back(nPath.string());
    params.m_sOutputModule = tag;
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);
    if (!builder.BuildArtifacts()) {
        for (auto it = logger.cbegin(); it != logger.cend(); ++it)
            std::cerr << "    " << (*it)->Message() << "\n";
        return -1;
    }
    NcuLoader::Options loaderOpts;
    loaderOpts.searchDirs = {dir.string(), STDLIB_DIR};
    NcuLoader::Result loaded =
        NcuLoader::LoadClosure(modPath.string(), loaderOpts);
    CompiledModule mod =
        NcuLinker::Link(std::move(loaded.units), loaded.entryKey);
    VmExecutor exec;
    return exec.Execute(mod);
}

//The cast verdict rides main's accumulator: 1 = the as-cast admitted,
//2 = it raised the catchable InvalidCastException, 4 = any other
//escapee. Deterministic asserts only (no timing, no environment).
static const char* const kAccBody =
    "int main() {\n"
    "    Use u = Use(41);\n"
    "    Object ou = u;\n"
    "    int acc = 0;\n"
    "    try {\n"
    "        Object r = ou as Box;\n"
    "        acc = acc + 1;\n"
    "    } catch (InvalidCastException e) {\n"
    "        acc = acc + 2;\n"
    "    } catch (Exception e) {\n"
    "        acc = acc + 4;\n"
    "    }\n"
    "    return acc;\n"
    "}\n";

//A PLAIN base declared before its subclass — the ordering every
//earlier corpus happened to use. The subclass sits above row 0 and
//the walk finds the base row: the control leg the row-0 legs below
//are judged against.
static void testPlainBaseSubclassAboveRowZeroAdmits()
{
    TEST(plainBaseSubclassAboveRowZeroAdmits);
    {
        const int rc = runProgram("cc_plain_high",
            "class Box {\n"
            "    public int value;\n"
            "    public Box(int v) { value = v; }\n"
            "}\n"
            "class Use : Box {\n"
            "    public Use(int v) { super(v); }\n"
            "}\n"
            + std::string(kAccBody));
        REQUIRE(rc != -1);
        CHECK(rc == 1, "as-cast to the plain base admits");
    }
    PASS();
}

//The same program with the subclass declared FIRST: Use is the unit's
//first own class and lands on row 0. The chain walk must still start
//there — row 0 is a class row, not a sentinel.
static void testPlainBaseSubclassAtRowZeroAdmits()
{
    TEST(plainBaseSubclassAtRowZeroAdmits);
    {
        const int rc = runProgram("cc_plain_row0",
            "class Use : Box {\n"
            "    public Use(int v) { super(v); }\n"
            "}\n"
            "class Box {\n"
            "    public int value;\n"
            "    public Box(int v) { value = v; }\n"
            "}\n"
            + std::string(kAccBody));
        REQUIRE(rc != -1);
        CHECK(rc == 1, "as-cast to the plain base admits from row 0");
    }
    PASS();
}

//The generic-base twin of the row-0 leg: after the row check passes,
//the instantiation tail resolves the base edge's bindings through the
//same chain (ResolveGenericEnvironment — already row-0-safe). Both
//walks must carry a row-0 subclass for the self-match to admit.
static void testGenericBaseSubclassAtRowZeroAdmits()
{
    TEST(genericBaseSubclassAtRowZeroAdmits);
    {
        const int rc = runProgram("cc_generic_row0",
            "class Use : Box<int> {\n"
            "    public Use(int v) { super(v); }\n"
            "}\n"
            "class Box<T> {\n"
            "    public T value;\n"
            "    public Box(T v) { value = v; }\n"
            "}\n"
            "int main() {\n"
            "    Use u = Use(41);\n"
            "    Object ou = u;\n"
            "    int acc = 0;\n"
            "    try {\n"
            "        Object r = ou as Box<int>;\n"
            "        acc = acc + 1;\n"
            "    } catch (InvalidCastException e) {\n"
            "        acc = acc + 2;\n"
            "    } catch (Exception e) {\n"
            "        acc = acc + 4;\n"
            "    }\n"
            "    return acc;\n"
            "}\n");
        REQUIRE(rc != -1);
        CHECK(rc == 1, "as-cast to the generic base admits from row 0");
    }
    PASS();
}

int main()
{
    //Static tables before any compiler work (the test_array_view_record
    //contract): the IdString intern tables and the cast table have no
    //lazy guards — in-process builds dereference both.
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();

    std::cerr << "=== cast chain walk tests ===\n";
    try {
        testPlainBaseSubclassAboveRowZeroAdmits();
        testPlainBaseSubclassAtRowZeroAdmits();
        testGenericBaseSubclassAtRowZeroAdmits();
    } catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }

    std::error_code ec;
    std::filesystem::remove_all(scratchDir(), ec);

    std::cerr << "\n=== Results: " << g_pass << " passed "
              << g_fail << " failed ===\n";
    return g_fail > 0 ? 1 : 0;
}
