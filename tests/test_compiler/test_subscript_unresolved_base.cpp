// --- Subscript over a type-less base (v0.16.21) crash regression ---
// A function whose return type fails to resolve leaves its later
// parameters untyped (the signature stops at the failed return type),
// and a subscript over such a parameter used to walk the null
// EvalDataType into ArrayInstantiationElem's unguarded Kind() -- the
// access violation behind the standalone compiles of
// stdlib/regex/charset.n and stdlib/web/form/body.n (the base types
// RENode / FormData are package-internal and missing outside their
// package). v0.16.21 rejects the type-less base once, at the
// expression-resolution entry, with the standard base-kind wording.
//
// The sample keeps the corpus's original shape: an import of the
// owning package, an unresolved return type, a List<int> parameter
// and a subscript over it (charset.n parseClass, lines 19-25).
#include "nlang/compiler/ModuleBuilder.h"
#include "nlang/compiler/BuildEnvironment.h"
#include "nlang/compiler/CastInfo.h"
#include "nlang/compiler/Logger.h"
#include "nlang/runtime/Runtime.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

using namespace nlang;

//Collects error diagnostics in memory; the overridable hook of
//CompileLogger is WriteLog (same shape as test_module_import's
//MemLogger).
namespace {

class MemLogger : public CompileLogger
{
public:
    const std::vector<std::string>& errorsText() const
    {
        return m_errors;
    }

protected:
    void WriteLog(CompileLogLevel level, const ISourceLocation* pLocation,
        const char* szMessage) override
    {
        if (level == CLL_Error || level == CLL_Fatal)
            m_errors.emplace_back(szMessage);
    }

private:
    std::vector<std::string> m_errors;
};

//One in-process resolve over a single written source file. The scratch
//root follows the house rule (temp_directory_path()/nlang_test_<X> with
//a fixed name; the ctest wrapper stamps TEMP per tree).
struct ResolveOutcome
{
    bool built = false;
    std::vector<std::string> errors;
};

ResolveOutcome ResolveOne(const char* szName, const char* szBody)
{
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "nlang_test_subscript_unresolved";
    std::error_code fsError;
    std::filesystem::create_directories(dir, fsError);
    const std::filesystem::path file = dir / szName;
    {
        std::ofstream stream(file, std::ios::binary);
        stream << szBody;
    }

    BuildParams params;
    params.m_SourceFiles.push_back(file.string());
    params.m_sProjectDir = ".";
    //The module name is the file's stem: the builder refuses a name
    //with an extension ("Create module failed, invalid module name").
    params.m_sOutputModule = file.stem().string();
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    ResolveOutcome outcome;
    try
    {
        ModuleBuilder::UnitImages images = builder.BuildUnitImages();
        outcome.built = !images.units.empty();
    }
    catch (const std::exception&)
    {
        //Codegen internal errors throw (the ncc main contract); the
        //resolve phase under test reports through the logger instead.
    }
    outcome.errors = logger.errorsText();
    return outcome;
}

bool containsError(const std::vector<std::string>& errors,
    const char* szNeedle)
{
    for (const auto& error : errors)
    {
        if (error.find(szNeedle) != std::string::npos)
            return true;
    }
    return false;
}

} //namespace

//The corpus shape: unresolved return type poisons the parameter types,
//the subscript over it must produce the standard base-kind diagnostic
//instead of crashing inside ArrayInstantiationElem. Reaching the
//asserts at all is the fix's proof (the pre-fix build died inside
//BuildUnitImages).
static void TestSubscriptOverUntypedBase() {
    ResolveOutcome outcome = ResolveOne("untyped_base.n",
        "import regex.nodes;\n"
        "protected RENode parseClass(List<int> cps, int& pos) {\n"
        "    RENode n = RENode(RENode.kClass);\n"
        "    int c = cps[pos];\n"
        "    return n;\n"
        "}\n");
    //The unresolved-type diagnostics survive unchanged.
    CHECK(containsError(outcome.errors, "Cannot resolve the field: RENode"));
    //The subscript is rejected by name instead of crashing.
    CHECK(containsError(outcome.errors,
        "subscript requires an array, string, List or Dict base"));
    CHECK(!outcome.built);
}

//A typed List<int> subscript in the same file keeps resolving (the
//entry gate only rejects the type-less base, never the typed one).
static void TestTypedSubscriptStillResolves() {
    ResolveOutcome outcome = ResolveOne("typed_base.n",
        "public int pick(List<int> cps, int pos) {\n"
        "    return cps[pos];\n"
        "}\n");
    CHECK(outcome.built);
    CHECK(outcome.errors.empty());
}

//A cleanly resolved void call as the base is a different shape from an
//error-unresolved base: the expression resolved, its value type is null
//by the null-means-void convention, and the diagnostic names that shape
//(v0.17.6, carried from the dev line's wording split) instead of
//reporting a missing type.
static void TestVoidResultSubscriptWording() {
    ResolveOutcome outcome = ResolveOne("void_base.n",
        "void emit() { }\n"
        "int main() { return emit()[0]; }\n");
    CHECK(containsError(outcome.errors,
        "cannot subscript the result of void function"));
    CHECK(!outcome.built);
}

int main() {
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();   //cast table (0.7.5: no longer inside Runtime::StaticInit)
    TestSubscriptOverUntypedBase();
    TestTypedSubscriptStillResolves();
    TestVoidResultSubscriptWording();
    if (g_failures > 0) {
        std::printf("%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
