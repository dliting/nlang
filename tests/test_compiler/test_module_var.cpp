/*---
test_module_var.cpp - module variables, same-unit surface (v0.13.13b
D-1).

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
the same bare pool cannot coexist (the bare name is ambiguous), and two
same-name variables of one module collide inside the holder's own
field-duplicate pass — both through the generic redefinition wording.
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
    std::cerr << "\nmodule_var: " << g_pass << " passed, "
        << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
