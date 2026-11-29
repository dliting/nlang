/*---
test_null_actual.cpp - null-literal actuals bound to reference-typed
formals (v0.13.13b D-2).

The grammar desugars the null literal to an Int32 zero value carrying
NF_NullLiteral; argument binding must read the marker to decide
tolerance and distance instead of judging the desugared Int32.

Accept arms: class, interface and function-typed formals (function
types are modelled as class func<...>, so one arm covers all three)
now compile clean. Array and Object arms are pre-existing behaviour
pinned as regression guards.

Distance scoring: the null-to-reference acceptance contributes one
implicit-conversion hop, so an exact int overload keeps winning over a
class overload, and the array arm (0 hops, pre-existing) keeps winning
over the class arm (1 hop). Two same-kind reference overloads
(unrelated classes, or unrelated interfaces) tie at one hop and must
report the ambiguity diagnostic, not a per-candidate mismatch note.

Diagnostic guards: a bare Int32 actual against a class formal still
reports its per-argument mismatch line (the null bypass must not
swallow real mismatches), a string formal keeps the dedicated
"cannot be null" arm at its measured two-line shape, and a mixed call
whose only failing argument is the non-null one must not emit a
"has type \"Int32\"" line for the null argument.
---*/
#include "test_support/test_scratch.h"
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/Logger.h>
#include <nlang/compiler/CastInfo.h>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace nlang;

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

static int g_pass = 0, g_fail = 0;

#define TEST(name) \
    do { std::cerr << "  " << #name << " ... "; } while(0)
#define PASS() \
    do { ++g_pass; std::cerr << "OK\n"; } while(0)
#define FAIL(msg) \
    do { ++g_fail; std::cerr << "FAIL: " << msg << "\n"; } while(0)
#define CHECK(cond, msg) \
    do { if (!(cond)) { FAIL(msg); return; } } while(0)

//Collects error diagnostics in memory (same shape as
//test_default_exprdesc).
class MemLogger : public CompileLogger
{
public:
    void WriteLog(CompileLogLevel level, const ISourceLocation*,
        const char* szMessage) override
    {
        if (level == CLL_Error || level == CLL_Fatal)
            m_errors.emplace_back(szMessage);
    }
    const std::vector<std::string>& errors() const { return m_errors; }
private:
    std::vector<std::string> m_errors;
};

struct CompileOutcome
{
    std::unique_ptr<BuildParams> params;
    std::unique_ptr<MemLogger> logger;
    std::unique_ptr<ModuleBuilder> builder;
    bool ok = false;
};

//Compile one in-memory source through the real builder (diagnostics
//only; the written module is never read back). Module names are
//uniquified (ModuleManager refuses a second Create).
static std::unique_ptr<CompileOutcome> compileSource(const char* szBody)
{
    static uint32_t runCount = 0;
    const auto dir = nlang::test::ScratchDir("nlang_null_actual_tests");
    std::error_code fsError;
    std::filesystem::create_directories(dir, fsError);
    const auto file = dir / ("main" + std::to_string(++runCount) + ".n");
    {
        std::ofstream stream(file, std::ios::binary);
        stream << szBody;
    }
    auto out = std::make_unique<CompileOutcome>();
    out->params = std::make_unique<BuildParams>();
    out->params->m_SourceFiles.push_back(file.string());
    out->params->m_sProjectDir = dir.string();
    out->params->m_sOutputModule =
        "null_actual_" + std::to_string(runCount);
    out->params->m_sOutputDir = dir.string();
    out->params->m_sTempDir = dir.string();
    out->params->m_sStdLibDir = STDLIB_DIR;
    out->logger = std::make_unique<MemLogger>();
    out->builder = std::make_unique<ModuleBuilder>(*out->params,
        *out->logger);
    try {
        out->ok = out->builder->BuildArtifacts();
    } catch (const std::exception&) {
        out->ok = false;
    }
    return out;
}

static std::string joinErrors(const CompileOutcome& out)
{
    std::string all;
    for (const auto& e : out.logger->errors())
        all += e + "\n";
    return all;
}

static bool hasLineWith(const CompileOutcome& out, const char* needle)
{
    return std::any_of(out.logger->errors().begin(),
        out.logger->errors().end(),
        [needle](const std::string& line) {
            return line.find(needle) != std::string::npos;
        });
}

//A module compiled without any error. CHECK must stay at the test
//function level: a CHECK inside a helper only returns from the helper,
//which would print a PASS after a FAIL.
static bool compiledClean(const CompileOutcome& out)
{
    return out.ok && out.logger->errors().empty();
}

//--- accept arms -----------------------------------------------------

void accept_null_class_formal()
{
    TEST(accept_null_class_formal);
    auto out = compileSource(
        "class Node {\n"
        "    Node() {\n"
        "    }\n"
        "}\n"
        "int take(Node n) {\n"
        "    if (n == null) {\n"
        "        return 7;\n"
        "    }\n"
        "    return 1;\n"
        "}\n"
        "int main() {\n"
        "    return take(null);\n"
        "}\n");
    CHECK(compiledClean(*out),
        "class formal: clean compile expected: " + joinErrors(*out));
    PASS();
}

void accept_null_iface_formal()
{
    TEST(accept_null_iface_formal);
    auto out = compileSource(
        "interface Iface {\n"
        "}\n"
        "int takeI(Iface i) {\n"
        "    if (i == null) {\n"
        "        return 7;\n"
        "    }\n"
        "    return 1;\n"
        "}\n"
        "int main() {\n"
        "    return takeI(null);\n"
        "}\n");
    CHECK(compiledClean(*out),
        "interface formal: clean compile expected: " + joinErrors(*out));
    PASS();
}

void accept_null_func_formal()
{
    TEST(accept_null_func_formal);
    auto out = compileSource(
        "int takeF(func<int, int> f) {\n"
        "    if (f == null) {\n"
        "        return 7;\n"
        "    }\n"
        "    return f(1);\n"
        "}\n"
        "int main() {\n"
        "    return takeF(null);\n"
        "}\n");
    CHECK(compiledClean(*out),
        "function-typed formal: clean compile expected: " + joinErrors(*out));
    PASS();
}

void accept_null_array_formal()
{
    TEST(accept_null_array_formal);
    auto out = compileSource(
        "int takeA(int[] a) {\n"
        "    if (a == null) {\n"
        "        return 7;\n"
        "    }\n"
        "    return 1;\n"
        "}\n"
        "int main() {\n"
        "    return takeA(null);\n"
        "}\n");
    CHECK(compiledClean(*out),
        "array formal (pre-existing arm): clean compile expected: " + joinErrors(*out));
    PASS();
}

void accept_null_object_formal()
{
    TEST(accept_null_object_formal);
    auto out = compileSource(
        "int takeO(Object o) {\n"
        "    if (o == null) {\n"
        "        return 7;\n"
        "    }\n"
        "    return 1;\n"
        "}\n"
        "int main() {\n"
        "    return takeO(null);\n"
        "}\n");
    CHECK(compiledClean(*out),
        "Object formal (pre-existing arm): clean compile expected: " + joinErrors(*out));
    PASS();
}

//--- rejection guards --------------------------------------------------

void reject_bare_int_to_class()
{
    TEST(reject_bare_int_to_class);
    auto out = compileSource(
        "class Node {\n"
        "    Node() {\n"
        "    }\n"
        "}\n"
        "int take(Node n) {\n"
        "    return 1;\n"
        "}\n"
        "int main() {\n"
        "    return take(0);\n"
        "}\n");
    CHECK(!out->ok, "bare Int32 actual must stay rejected");
    CHECK(hasLineWith(*out, "not compatible with the declaration"),
        "call-level line expected: " + joinErrors(*out));
    CHECK(hasLineWith(*out,
        "has type \"Int32\"; \"class Node\" expected."),
        "per-argument mismatch line expected: " + joinErrors(*out));
    PASS();
}

void reject_string_null_dedicated()
{
    TEST(reject_string_null_dedicated);
    auto out = compileSource(
        "int takeS(string s) {\n"
        "    if (s.length() == 0) {\n"
        "        return 7;\n"
        "    }\n"
        "    return 1;\n"
        "}\n"
        "int main() {\n"
        "    return takeS(null);\n"
        "}\n");
    CHECK(!out->ok, "string formal must reject null");
    //Measured two-line shape: call-level line + dedicated arm line.
    CHECK(out->logger->errors().size() == 2,
        "exactly two error lines expected: " + joinErrors(*out));
    CHECK(hasLineWith(*out,
        "cannot be null: string is a value type"),
        "dedicated string arm line expected: " + joinErrors(*out));
    CHECK(hasLineWith(*out, "not compatible with the declaration"),
        "call-level line expected: " + joinErrors(*out));
    PASS();
}

//--- distance scoring ----------------------------------------------------

void rank_int_wins_over_class()
{
    TEST(rank_int_wins_over_class);
    auto out = compileSource(
        "class Node {\n"
        "    Node() {\n"
        "    }\n"
        "}\n"
        "int pick(int x) {\n"
        "    return 4;\n"
        "}\n"
        "int pick(Node n) {\n"
        "    return 5;\n"
        "}\n"
        "int main() {\n"
        "    return pick(null);\n"
        "}\n");
    CHECK(compiledClean(*out),
        "int overload must win (0 hops vs 1 hop): clean compile expected: " + joinErrors(*out));
    PASS();
}

void rank_tie_two_classes()
{
    TEST(rank_tie_two_classes);
    auto out = compileSource(
        "class Left {\n"
        "    Left() {\n"
        "    }\n"
        "}\n"
        "class Right {\n"
        "    Right() {\n"
        "    }\n"
        "}\n"
        "int pick(Left l) {\n"
        "    return 1;\n"
        "}\n"
        "int pick(Right r) {\n"
        "    return 2;\n"
        "}\n"
        "int main() {\n"
        "    return pick(null);\n"
        "}\n");
    CHECK(!out->ok, "two unrelated class overloads must tie");
    CHECK(hasLineWith(*out, "match with equal distance"),
        "ambiguity line expected: " + joinErrors(*out));
    PASS();
}

void rank_tie_two_ifaces()
{
    TEST(rank_tie_two_ifaces);
    auto out = compileSource(
        "interface IfaceA {\n"
        "}\n"
        "interface IfaceB {\n"
        "}\n"
        "int pick(IfaceA a) {\n"
        "    return 1;\n"
        "}\n"
        "int pick(IfaceB b) {\n"
        "    return 2;\n"
        "}\n"
        "int main() {\n"
        "    return pick(null);\n"
        "}\n");
    CHECK(!out->ok, "two unrelated interface overloads must tie");
    CHECK(hasLineWith(*out, "match with equal distance"),
        "ambiguity line expected: " + joinErrors(*out));
    PASS();
}

void rank_array_wins_over_class()
{
    TEST(rank_array_wins_over_class);
    auto out = compileSource(
        "class Node {\n"
        "    Node() {\n"
        "    }\n"
        "}\n"
        "int pick(int[] xs) {\n"
        "    return 4;\n"
        "}\n"
        "int pick(Node n) {\n"
        "    return 5;\n"
        "}\n"
        "int main() {\n"
        "    return pick(null);\n"
        "}\n");
    CHECK(compiledClean(*out),
        "array arm must win (0 hops vs 1 hop): clean compile expected: " + joinErrors(*out));
    PASS();
}

void no_spurious_line_mixed_fail()
{
    TEST(no_spurious_line_mixed_fail);
    auto out = compileSource(
        "class Node {\n"
        "    Node() {\n"
        "    }\n"
        "}\n"
        "int take(Node n, int k) {\n"
        "    return k;\n"
        "}\n"
        "int main() {\n"
        "    return take(null, \"s\");\n"
        "}\n");
    CHECK(!out->ok, "string actual into int formal must reject");
    CHECK(hasLineWith(*out, "not compatible with the declaration"),
        "call-level line expected: " + joinErrors(*out));
    //The null argument is tolerated: no Int32-typed mismatch line may
    //be emitted for it (the string actual's line reports "string").
    CHECK(!hasLineWith(*out, "has type \"Int32\""),
        "no spurious Int32 mismatch line for the null argument: "
        + joinErrors(*out));
    PASS();
}

int main()
{
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();   //cast table (0.7.5: no longer inside Runtime::StaticInit)
    accept_null_class_formal();
    accept_null_iface_formal();
    accept_null_func_formal();
    accept_null_array_formal();
    accept_null_object_formal();
    reject_bare_int_to_class();
    reject_string_null_dedicated();
    rank_int_wins_over_class();
    rank_tie_two_classes();
    rank_tie_two_ifaces();
    rank_array_wins_over_class();
    no_spurious_line_mixed_fail();
    std::cerr << "\nnull_actual: " << g_pass << " passed, "
        << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
