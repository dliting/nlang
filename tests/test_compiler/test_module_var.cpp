/*---
test_module_var.cpp - module variables: holder shape, conflict arms,
and cross-unit visibility (v0.13.13b D-1).

A file-level variable declaration is promoted from a script-body
statement to a module variable: the parser builds a plain class field,
the CompileUnit action routes it into a hidden holder class ($mod_ +
sequence number, NF_ModuleHolder) that joins the merged tree root, and
bare-name resolution inside the module's own functions reaches it
through the module-variable arm after the body scopes miss. The holder
reuses the static-field machinery end to end (NF_Static is always on;
the spelling is redundant, the const modifier is not).

Accept arms pin the tree shape the pipeline depends on: the holder
class with its $mod_-prefixed name, the variable fields with
NF_Static|NF_ModuleVar (plus NF_Const for the const spelling), and —
for the declaration-only file — no synthesized entry at all, because a
module variable is a declaration and no longer starts a script
paragraph. The user-written main stays the entry with no NF_ScriptEntry
flag when statements and main coexist is pinned in test_script_wrap.

Conflict arms: a module variable and a same-name top-level function of
the same bare pool cannot coexist (the bare name is ambiguous); two
same-name variables of one module collide inside the holder's own
field-duplicate pass, and two same-name variables of two same-pool
units collide through the checker's cross-holder pair arm — all
through the generic redefinition wording. Two same-named variables in
different directories stay legal (the pool never spans directories).
Variable x type-name pairs stay legal (different name spaces, spec
§3.6): a class and a module variable may share one identifier, the type
position resolving the class and the value position the variable.
---*/
#include "test_support/test_scratch.h"
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/Logger.h>
#include <nlang/compiler/CastInfo.h>
#include <nlang/compiler/SyntaxTree.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnMisc.h>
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

//Collects error diagnostics in memory (same shape as test_field_init_fold).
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

//Compile one in-memory source through the real builder. Module names
//are uniquified (ModuleManager refuses a second Create).
static std::unique_ptr<CompileOutcome> compileSource(const char* szBody)
{
    static uint32_t runCount = 0;
    const auto dir = nlang::test::ScratchDir("nlang_module_var_tests");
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
        "module_var_" + std::to_string(runCount);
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

static bool compiledClean(const CompileOutcome& out)
{
    return out.ok && out.logger->errors().empty();
}

//First member of a container with this kind and name (members arrive
//as references; the container type varies per declaration node).
template<class Container_T>
static const SnField* findMember(Container_T &members, NodeKind kind,
    const std::string &name)
{
    for (auto &member : members)
        if (member.Kind() == kind && member.Name() == name)
            return &member;
    return nullptr;
}

//The merged-tree holder class of one compiled scenario (the root member
//carrying NF_ModuleHolder; nullptr when the build synthesized none).
static const SnClassDecl* holderOf(const CompileOutcome& out)
{
    const SnNamespace &root = out.builder->TreeRootView();
    for (auto &member : root.Members())
        if (member.Kind() == NK_ClassDecl
            && member.ContainFlags(NF_ModuleHolder))
            return static_cast<const SnClassDecl*>(&member);
    return nullptr;
}

//The p1 body: module variable + same-unit reader/writer + user main
//(shared by the accept arms; the exact sum is pinned at the e2e layer).
static const char* const kCounterBody =
    "int counter = 0;\n"
    "int bump() {\n"
    "    counter = counter + 1;\n"
    "    return counter;\n"
    "}\n"
    "int main() {\n"
    "    bump();\n"
    "    return bump();\n"
    "}\n";

//The variable field of the holder (kind + name checked).
static const SnClassField* holderField(const CompileOutcome& out,
    const std::string &name)
{
    const SnClassDecl* pHolder = holderOf(out);
    if (!pHolder)
        return nullptr;
    const SnField* pField = findMember(pHolder->Members(),
        NK_ClassField, name);
    return pField ? static_cast<const SnClassField*>(pField) : nullptr;
}

void holderSynthesized()
{
    TEST(holderSynthesized);
    auto out = compileSource(kCounterBody);
    CHECK(compiledClean(*out), "clean compile expected: "
        + joinErrors(*out));
    const SnClassDecl* pHolder = holderOf(*out);
    CHECK(pHolder != nullptr, "the merged tree root must carry an "
        "NF_ModuleHolder class");
    CHECK(pHolder->Name().rfind("$mod_", 0) == 0,
        "the holder name must carry the $mod_ prefix, found: "
        + pHolder->Name());
    const SnClassField* pCounter = holderField(*out, "counter");
    CHECK(pCounter != nullptr, "counter must live in the holder");
    CHECK(pCounter->ContainFlags(NF_Static),
        "the variable field must carry NF_Static (the static-field "
        "machinery rides it)");
    CHECK(pCounter->ContainFlags(NF_ModuleVar),
        "the variable field must carry NF_ModuleVar");
    const SnField* pMain = findMember(out->builder->TreeRootView()
        .Members(), NK_Function, "main");
    CHECK(pMain != nullptr, "the user main must stay a root member");
    CHECK(!pMain->ContainFlags(NF_ScriptEntry),
        "the main must be the user-written one, not a synthesized "
        "script entry");
    PASS();
}

void declOnlyNoEntry()
{
    TEST(declOnlyNoEntry);
    auto out = compileSource("int counter = 2;\n");
    CHECK(compiledClean(*out), "a module variable alone compiles: "
        + joinErrors(*out));
    CHECK(holderField(*out, "counter") != nullptr,
        "the holder must carry counter");
    CHECK(findMember(out->builder->TreeRootView().Members(),
        NK_Function, "main") == nullptr,
        "a variable declaration starts no script paragraph: no main "
        "may be synthesized");
    PASS();
}

void staticSpellingAccepted()
{
    TEST(staticSpellingAccepted);
    auto out = compileSource(
        "static int counter = 0;\n"
        "int bump() {\n"
        "    counter = counter + 1;\n"
        "    return counter;\n"
        "}\n"
        "int main() {\n"
        "    bump();\n"
        "    return bump();\n"
        "}\n");
    CHECK(compiledClean(*out), "clean compile expected: "
        + joinErrors(*out));
    const SnClassField* pCounter = holderField(*out, "counter");
    CHECK(pCounter != nullptr, "counter must live in the holder");
    CHECK(pCounter->ContainFlags(NF_Static),
        "the static spelling lands on the same NF_Static shape as the "
        "bare spelling (it is redundant, not a different kind)");
    CHECK(pCounter->ContainFlags(NF_ModuleVar),
        "the variable field must carry NF_ModuleVar");
    PASS();
}

void constModuleVar()
{
    TEST(constModuleVar);
    auto out = compileSource(
        "const int LIMIT = 5;\n"
        "int main() {\n"
        "    return LIMIT;\n"
        "}\n");
    CHECK(compiledClean(*out), "clean compile expected: "
        + joinErrors(*out));
    const SnClassField* pLimit = holderField(*out, "LIMIT");
    CHECK(pLimit != nullptr, "LIMIT must live in the holder");
    CHECK(pLimit->ContainFlags(NF_Const),
        "the const spelling must land on NF_Const (the modifier is "
        "effective, unlike static)");
    PASS();
}

void staticConstModuleVar()
{
    TEST(staticConstModuleVar);
    auto out = compileSource(
        "static const int LIMIT = 5;\n"
        "int main() {\n"
        "    return LIMIT;\n"
        "}\n");
    CHECK(compiledClean(*out), "the fixed `static const` spelling "
        "(same order as the statement family) must read as a module "
        "variable: " + joinErrors(*out));
    const SnClassField* pLimit = holderField(*out, "LIMIT");
    CHECK(pLimit != nullptr, "LIMIT must live in the holder");
    CHECK(pLimit->ContainFlags(NF_Const | NF_ModuleVar),
        "the combo spelling must land on NF_Const|NF_ModuleVar");
    PASS();
}

void funcConflictRejected()
{
    TEST(funcConflictRejected);
    auto out = compileSource(
        "int f = 3;\n"
        "int f() {\n"
        "    return 1;\n"
        "}\n");
    CHECK(!out->ok, "a module variable and a same-name top-level "
        "function must not coexist");
    CHECK(hasLineWith(*out,
        "conflicts with an existing definition"),
        "generic redefinition diagnostic expected, log: "
        + joinErrors(*out));
    PASS();
}

void dupVarRejected()
{
    TEST(dupVarRejected);
    auto out = compileSource(
        "int x = 1;\n"
        "int x = 2;\n");
    CHECK(!out->ok, "two same-name module variables must not coexist");
    CHECK(hasLineWith(*out,
        "conflicts with an existing definition"),
        "generic redefinition diagnostic expected, log: "
        + joinErrors(*out));
    PASS();
}

void privateSameUnitVisible()
{
    TEST(privateSameUnitVisible);
    auto out = compileSource(
        "private int s = 5;\n"
        "int main() {\n"
        "    return s;\n"
        "}\n");
    CHECK(compiledClean(*out), "a private module variable stays "
        "visible to its own module: " + joinErrors(*out));
    PASS();
}

void handleCallAccepted()
{
    TEST(handleCallAccepted);
    auto out = compileSource(
        "func<int> next = () -> 3;\n"
        "int main() {\n"
        "    return next();\n"
        "}\n");
    CHECK(compiledClean(*out), "a bare call of a func-typed module "
        "variable must bind as a delegate call (the invoke twin of the "
        "bare-value arm): " + joinErrors(*out));
    CHECK(holderField(*out, "next") != nullptr,
        "next must live in the holder");
    PASS();
}

//Task 4 (cross-unit surface): sealed two-file in-process compile —
//stage 1 builds the module-variable library into a .ncu, stage 2 builds
//a consumer that imports it. m_ImportDirs lists only the artifact dir
//(never the process CWD), mirroring the e2e runner's sealed staging.
//Module paths are the source stems (single-file naming), so every stem
//carries a per-case counter.
struct CrossCompileResult
{
    std::unique_ptr<CompileOutcome> consumer;
    std::string libLog;
    bool libOk = false;
};

//The shared single-source build behind both stages (the outcome shape
//compileSource already returns).
static std::unique_ptr<CompileOutcome> buildOneSource(
    const std::filesystem::path &dir, const std::string &stem,
    const char* szBody)
{
    const auto file = dir / (stem + ".n");
    {
        std::ofstream stream(file, std::ios::binary);
        stream << szBody;
    }
    auto out = std::make_unique<CompileOutcome>();
    out->params = std::make_unique<BuildParams>();
    out->params->m_SourceFiles.push_back(file.string());
    out->params->m_sProjectDir = dir.string();
    //Hermetic imports: the artifact dir is the only library dir, so a
    //consumer never finds the import by accident of the CWD.
    out->params->m_ImportDirs.clear();
    out->params->m_ImportDirs.push_back(dir.string());
    out->params->m_sOutputModule = stem;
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

//The shared library body: a public variable, a private one and the two
//public readers (the shapes the e2e corpora spell as lib1g).
static const char* const kCrossLibBody =
    "int counter = 3;\n"
    "private int hidden = 7;\n"
    "public int bump() { counter = counter + 1; return counter; }\n"
    "public int peekHidden() { return hidden; }\n";

//szConsumerFormat carries %s placeholders for the library's module
//path (every occurrence is replaced).
static std::string bindLibName(const std::string &szFormat,
    const std::string &szLibName)
{
    std::string out;
    size_t pos = 0;
    while (true) {
        const size_t at = szFormat.find("%s", pos);
        if (at == std::string::npos) {
            out.append(szFormat, pos, std::string::npos);
            break;
        }
        out.append(szFormat, pos, at - pos);
        out += szLibName;
        pos = at + 2;
    }
    return out;
}

static CrossCompileResult compileCrossPair(
    const std::string &szConsumerFormat)
{
    static uint32_t crossCount = 0;
    const uint32_t k = ++crossCount;
    const auto dir = nlang::test::ScratchDir("nlang_module_var_tests");
    std::error_code fsError;
    std::filesystem::create_directories(dir, fsError);

    CrossCompileResult res;
    const std::string libStem = "xlib" + std::to_string(k);
    auto lib = buildOneSource(dir, libStem, kCrossLibBody);
    res.libOk = lib->ok && lib->logger->errors().empty();
    res.libLog = joinErrors(*lib);

    //Stack discipline (design §1.3): two live builders are fine, but
    //the OLDER one may not die LAST -- the consumer's guard is about
    //to take the current-tree slot, so the library's outcome is copied
    //out and its builder retired here (the consumer binds the import
    //from the sealed .ncu artifact, never from this live tree).
    lib.reset();

    const std::string consumerBody = bindLibName(szConsumerFormat,
        libStem);
    res.consumer = buildOneSource(dir, "xmain" + std::to_string(k),
        consumerBody.c_str());
    return res;
}

void qualifiedReadCrossUnit()
{
    TEST(qualifiedReadCrossUnit);
    auto res = compileCrossPair(
        "import %s;\nint main() { return %s.counter; }\n");
    CHECK(res.libOk, "the library must compile: " + res.libLog);
    CHECK(compiledClean(*res.consumer),
        "the qualified module-variable read must bind across units: "
        + joinErrors(*res.consumer));
    PASS();
}

void bareReadCrossUnit()
{
    TEST(bareReadCrossUnit);
    auto res = compileCrossPair(
        "import %s;\nint main() { return counter; }\n");
    CHECK(res.libOk, "the library must compile: " + res.libLog);
    CHECK(compiledClean(*res.consumer),
        "the imported unit's module variable must be visible under its "
        "bare name: " + joinErrors(*res.consumer));
    PASS();
}

void qualifiedWriteCrossUnit()
{
    TEST(qualifiedWriteCrossUnit);
    auto res = compileCrossPair(
        "import %s;\n"
        "int main() { %s.counter = 10; return %s.bump(); }\n");
    CHECK(res.libOk, "the library must compile: " + res.libLog);
    CHECK(compiledClean(*res.consumer),
        "the qualified module-variable store must bind across units: "
        + joinErrors(*res.consumer));
    PASS();
}

void privateQualifiedRejected()
{
    TEST(privateQualifiedRejected);
    auto res = compileCrossPair(
        "import %s;\nint main() { return %s.hidden; }\n");
    CHECK(res.libOk, "the library must compile: " + res.libLog);
    CHECK(!res.consumer->ok, "a private module variable must not bind "
        "across units");
    //The probe-pinned wording (Step 2 item 4): the value arm declines an
    //unadmitted candidate and the qualified chain reports it through
    //the established not-a-member-of-package family.
    CHECK(hasLineWith(*res.consumer, "is not a member of package"),
        "not-a-member-of-package diagnostic expected, log: "
        + joinErrors(*res.consumer));
    PASS();
}

void typeCoexistAccepted()
{
    TEST(typeCoexistAccepted);
    auto out = compileSource(
        "class Marker {\n"
        "    public int tag() {\n"
        "        return 7;\n"
        "    }\n"
        "}\n"
        "int Marker = 5;\n"
        "int peek(Marker m) {\n"
        "    return m.tag();\n"
        "}\n"
        "int main() {\n"
        "    Marker m = Marker();\n"
        "    if (peek(m) == 7)\n"
        "        return Marker;\n"
        "    return 0;\n"
        "}\n");
    CHECK(compiledClean(*out), "a class and a module variable may "
        "share one identifier (type position takes the class, value "
        "position the variable): " + joinErrors(*out));
    CHECK(holderField(*out, "Marker") != nullptr,
        "the variable side must live in the holder");
    CHECK(findMember(out->builder->TreeRootView().Members(),
        NK_ClassDecl, "Marker") != nullptr,
        "the class side must stay a root member");
    PASS();
}

//Task 5 fix round (I-1): same-build project pair. Two sibling units
//staged in one scratch dir and handed to one project-mode BuildParams
//enter one merged root with one holder each — the shape the checker's
//cross-holder pair arm fires on (compileCrossPair above builds sealed
//sequential builds, where the producer only exists as an external
//stub and shares no pool). Relative paths drive the module identity,
//so "left/unit" and "right/unit" land in different directories and
//therefore different pools.
static std::unique_ptr<CompileOutcome> compileProjectPair(
    const char* szLeftRel, const char* szLeftBody,
    const char* szRightRel, const char* szRightBody)
{
    static uint32_t pairCount = 0;
    const auto dir = nlang::test::ScratchDir("nlang_module_var_tests");
    std::error_code fsError;
    std::filesystem::create_directories(dir, fsError);
    const uint32_t id = ++pairCount;
    const std::string sLeftRel =
        szLeftRel + std::to_string(id);
    const std::string sRightRel =
        szRightRel + std::to_string(id);
    const auto left = dir / sLeftRel += ".n";
    const auto right = dir / sRightRel += ".n";
    std::filesystem::create_directories(left.parent_path(), fsError);
    std::filesystem::create_directories(right.parent_path(), fsError);
    {
        std::ofstream stream(left, std::ios::binary);
        stream << szLeftBody;
    }
    {
        std::ofstream stream(right, std::ios::binary);
        stream << szRightBody;
    }
    auto out = std::make_unique<CompileOutcome>();
    out->params = std::make_unique<BuildParams>();
    out->params->m_SourceFiles.push_back(left.string());
    out->params->m_SourceFiles.push_back(right.string());
    out->params->m_sProjectDir = dir.string();
    out->params->m_bProjectMode = true;
    out->params->m_sOutputModule =
        "module_var_pair" + std::to_string(id);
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

void crossUnitVarConflictRejected()
{
    TEST(crossUnitVarConflictRejected);
    auto out = compileProjectPair(
        "counter", "int counter = 1;\n",
        "stats", "int counter = 2;\n"
        "int main() {\n"
        "    return counter;\n"
        "}\n");
    CHECK(!out->ok, "two same-pool units may not each declare a module "
        "variable named counter: " + joinErrors(*out));
    CHECK(hasLineWith(*out,
        "conflicts with an existing definition"),
        "generic redefinition diagnostic expected, log: "
        + joinErrors(*out));
    PASS();
}

void crossPoolVarPairAccepted()
{
    TEST(crossPoolVarPairAccepted);
    auto out = compileProjectPair(
        "left/unit", "int counter = 1;\n"
        "int main() {\n"
        "    return counter;\n"
        "}\n",
        "right/unit", "int counter = 2;\n");
    CHECK(compiledClean(*out), "directories never share a bare pool, so "
        "same-named module variables in different directories coexist: "
        + joinErrors(*out));
    PASS();
}

int main()
{
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();   //cast table (0.7.5: no longer inside Runtime::StaticInit)
    holderSynthesized();
    declOnlyNoEntry();
    staticSpellingAccepted();
    constModuleVar();
    staticConstModuleVar();
    funcConflictRejected();
    dupVarRejected();
    privateSameUnitVisible();
    handleCallAccepted();
    typeCoexistAccepted();
    qualifiedReadCrossUnit();
    bareReadCrossUnit();
    qualifiedWriteCrossUnit();
    privateQualifiedRejected();
    crossUnitVarConflictRejected();
    crossPoolVarPairAccepted();
    std::cerr << "\nmodule_var: " << g_pass << " passed, "
        << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
