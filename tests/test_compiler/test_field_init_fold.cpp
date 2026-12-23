/*---
test_field_init_fold.cpp - foldable member refs in field initializers
(v0.13.13b D-3).

An instance field initializer may name a compile-time constant of the
enclosing class or of any other class/interface the initializer text
could resolve through the ordinary access rules: a bare or qualified
static const of a foldable declared type, or an enum member. The fold
pass rewrites such a reference into the constant's own literal shape
before constructor injection reads the initializer, so the default
value rides the existing injection and struct-default machinery
unchanged.

Accept arms: each rewrites to the target constant's literal (value
pinned on the merged tree). The negated-literal arm pins that a unary
negation is absorbed into the rebuilt literal (the same fold the
constructor-injection clone performs).

Reject arms keep today's constant-expression diagnostic: static
non-const, instance-field and this-refs, calls, compound expressions,
literal arithmetic, and the lazy chained static const (its value is
runtime storage, so no fold exists). The cross-class private arm
reports the access-family line instead ("Cannot resolve the field:" —
a found-but-denied member is a resolution miss in this compiler), and
must not also carry the constant-expression line.

Guard arm: an interface constant initialized from a fold-path static
const compiles today through the runtime channel (the interface pass
early-returns on non-foldable-in-place initializers); the fold must
not rewrite it — its initializer stays a member reference.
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

//Collects error diagnostics in memory (same shape as test_null_actual).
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
    const auto dir = nlang::test::ScratchDir("nlang_field_init_fold_tests");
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
        "field_init_fold_" + std::to_string(runCount);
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

//The merged-tree initializer expression of one class field (nullptr if
//the class or field never reached the merged root).
static const SnExpression* classFieldInit(const CompileOutcome& out,
    const std::string &className, const std::string &fieldName)
{
    const SnNamespace &root = out.builder->TreeRootView();
    const SnField* pClass =
        findMember(root.Members(), NK_ClassDecl, className);
    if (!pClass)
        return nullptr;
    const auto &decl = static_cast<const SnClassDecl&>(*pClass);
    const SnField* pField =
        findMember(decl.Members(), NK_ClassField, fieldName);
    if (!pField)
        return nullptr;
    return static_cast<const SnClassField*>(pField)->Initializer();
}

//Same for a struct field.
static const SnExpression* structFieldInit(const CompileOutcome& out,
    const std::string &structName, const std::string &fieldName)
{
    const SnNamespace &root = out.builder->TreeRootView();
    const SnField* pStruct =
        findMember(root.Members(), NK_StructDecl, structName);
    if (!pStruct)
        return nullptr;
    const auto &decl = static_cast<const SnStructDecl&>(*pStruct);
    const SnField* pField =
        findMember(decl.Members(), NK_StructField, fieldName);
    if (!pField)
        return nullptr;
    return static_cast<const SnStructField*>(pField)->Initializer();
}

//An accept arm: clean compile, and the named field's initializer is a
//folded Int32 literal with the expected value.
static void checkFoldedIntField(const CompileOutcome& out,
    const char* szField, int64_t expectedValue, const char* szLabel)
{
    CHECK(compiledClean(out),
        std::string(szLabel) + ": clean compile expected: "
        + joinErrors(out));
    const SnExpression* pInit = classFieldInit(out, "Widget", szField);
    CHECK(pInit != nullptr,
        std::string(szLabel) + ": Widget." + szField
        + " must reach the merged tree");
    CHECK(pInit->Kind() == NK_LiteralExpr,
        std::string(szLabel) + ": initializer must be rewritten to a "
        "literal, found kind " + std::to_string(pInit->Kind()));
    Variant &value =
        const_cast<SnLiteralExpr*>(static_cast<const SnLiteralExpr*>(pInit))
            ->Value();
    CHECK(value.Data().m_Int == expectedValue,
        std::string(szLabel) + ": folded value must be "
        + std::to_string(expectedValue));
}

void accept_bare_static_const()
{
    TEST(accept_bare_static_const);
    auto out = compileSource(
        "class Widget {\n"
        "    public static const int SIZE = 16;\n"
        "    public int x = SIZE;\n"
        "\n"
        "    public Widget() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    Widget w = Widget();\n"
        "    return w.x;\n"
        "}\n");
    checkFoldedIntField(*out, "x", 16, "bare static const");
    PASS();
}

void accept_same_class_qualified()
{
    TEST(accept_same_class_qualified);
    auto out = compileSource(
        "class Widget {\n"
        "    public static const int SIZE = 16;\n"
        "    public int x = Widget.SIZE;\n"
        "\n"
        "    public Widget() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    Widget w = Widget();\n"
        "    return w.x;\n"
        "}\n");
    checkFoldedIntField(*out, "x", 16, "same-class qualified");
    PASS();
}

void accept_cross_class_qualified()
{
    TEST(accept_cross_class_qualified);
    auto out = compileSource(
        "class Consts {\n"
        "    public static const int BASE = 16;\n"
        "}\n"
        "class Widget {\n"
        "    public int x = Consts.BASE;\n"
        "\n"
        "    public Widget() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    Widget w = Widget();\n"
        "    return w.x;\n"
        "}\n");
    checkFoldedIntField(*out, "x", 16, "cross-class qualified");
    PASS();
}

void accept_struct_qualified()
{
    TEST(accept_struct_qualified);
    //A struct body carries no static members (the grammar rejects them),
    //so the struct arm takes its constant from a class static.
    auto out = compileSource(
        "class Limit {\n"
        "    public static const int W = 10;\n"
        "}\n"
        "struct Box {\n"
        "    int v = Limit.W;\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(compiledClean(*out),
        "struct qualified: clean compile expected: " + joinErrors(*out));
    const SnExpression* pInit = structFieldInit(*out, "Box", "v");
    CHECK(pInit != nullptr, "Box.v must reach the merged tree");
    CHECK(pInit->Kind() == NK_LiteralExpr,
        "struct initializer must be rewritten to a literal, found kind "
        + std::to_string(pInit->Kind()));
    Variant &value =
        const_cast<SnLiteralExpr*>(static_cast<const SnLiteralExpr*>(pInit))
            ->Value();
    CHECK(value.Data().m_Int == 10, "folded value must be 10");
    PASS();
}

void accept_enum_member()
{
    TEST(accept_enum_member);
    auto out = compileSource(
        "enum Direction {\n"
        "    UP = 3\n"
        "}\n"
        "class Widget {\n"
        "    public int d = Direction.UP;\n"
        "\n"
        "    public Widget() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    Widget w = Widget();\n"
        "    return w.d;\n"
        "}\n");
    checkFoldedIntField(*out, "d", 3, "enum member");
    PASS();
}

void accept_negated_literal_fold()
{
    TEST(accept_negated_literal_fold);
    auto out = compileSource(
        "class Widget {\n"
        "    public static const int DEFAULT = -7;\n"
        "    public int x = DEFAULT;\n"
        "\n"
        "    public Widget() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    Widget w = Widget();\n"
        "    return w.x;\n"
        "}\n");
    checkFoldedIntField(*out, "x", -7, "negated literal");
    PASS();
}

void reject_lazy_static_const()
{
    TEST(reject_lazy_static_const);
    auto out = compileSource(
        "class Node {\n"
        "    public int v;\n"
        "\n"
        "    public Node() {\n"
        "        this.v = 1;\n"
        "    }\n"
        "}\n"
        "class Holder {\n"
        "    public static const Node anchor = Node();\n"
        "    public int x = Holder.anchor;\n"
        "\n"
        "    public Holder() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(!out->ok, "class-typed lazy static const must reject");
    CHECK(hasLineWith(*out,
        "the initializer of field \"x\" must be a constant expression."),
        "constant-expression line expected: " + joinErrors(*out));
    PASS();
}

void reject_static_nonconst()
{
    TEST(reject_static_nonconst);
    auto out = compileSource(
        "class K {\n"
        "    public static int shared = 5;\n"
        "}\n"
        "class W {\n"
        "    public int x = K.shared;\n"
        "\n"
        "    public W() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(!out->ok, "static non-const must reject");
    CHECK(hasLineWith(*out,
        "the initializer of field \"x\" must be a constant expression."),
        "constant-expression line expected: " + joinErrors(*out));
    PASS();
}

void reject_instance_ref()
{
    TEST(reject_instance_ref);
    auto out = compileSource(
        "class W {\n"
        "    public int a = 1;\n"
        "    public int x = a;\n"
        "\n"
        "    public W() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(!out->ok, "instance-field ref must reject");
    CHECK(hasLineWith(*out,
        "the initializer of field \"x\" must be a constant expression."),
        "constant-expression line expected: " + joinErrors(*out));
    PASS();
}

void reject_this_ref()
{
    TEST(reject_this_ref);
    auto out = compileSource(
        "class W {\n"
        "    public int a = 1;\n"
        "    public int x = this.a;\n"
        "\n"
        "    public W() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(!out->ok, "this-ref must reject");
    CHECK(hasLineWith(*out,
        "the initializer of field \"x\" must be a constant expression."),
        "constant-expression line expected: " + joinErrors(*out));
    PASS();
}

void reject_static_call()
{
    TEST(reject_static_call);
    auto out = compileSource(
        "class Seed {\n"
        "    public static int make() {\n"
        "        return 7;\n"
        "    }\n"
        "}\n"
        "class W {\n"
        "    public int b = Seed.make();\n"
        "\n"
        "    public W() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(!out->ok, "call in initializer must reject");
    CHECK(hasLineWith(*out,
        "the initializer of field \"b\" must be a constant expression."),
        "constant-expression line expected: " + joinErrors(*out));
    PASS();
}

void reject_member_compound()
{
    TEST(reject_member_compound);
    auto out = compileSource(
        "class Knob {\n"
        "    public static const int BASE = 8;\n"
        "}\n"
        "class W {\n"
        "    public int x = Knob.BASE + 1;\n"
        "\n"
        "    public W() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(!out->ok, "compound expression must reject");
    CHECK(hasLineWith(*out,
        "the initializer of field \"x\" must be a constant expression."),
        "constant-expression line expected: " + joinErrors(*out));
    PASS();
}

void accept_literal_arith()
{
    TEST(accept_literal_arith);
    //v0.15.2: the integer constant evaluator folds literal arithmetic,
    //so `3 + 4` is a compile-time default of 7 (the same surface enum
    //values and array sizes use).
    auto out = compileSource(
        "class W {\n"
        "    public int x = 3 + 4;\n"
        "\n"
        "    public W() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(out->ok, "literal arithmetic must fold: " + joinErrors(*out));
    PASS();
}

void reject_chain_lazy()
{
    TEST(reject_chain_lazy);
    auto out = compileSource(
        "class C {\n"
        "    public static const int A = 5;\n"
        "    public static const int B = A;\n"
        "}\n"
        "class W {\n"
        "    public int x = C.B;\n"
        "\n"
        "    public W() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(!out->ok, "lazy chained static const must reject");
    CHECK(hasLineWith(*out,
        "the initializer of field \"x\" must be a constant expression."),
        "constant-expression line expected: " + joinErrors(*out));
    PASS();
}

void reject_other_class_private()
{
    TEST(reject_other_class_private);
    auto out = compileSource(
        "class P {\n"
        "    private static const int S = 5;\n"
        "}\n"
        "class W {\n"
        "    public int x = P.S;\n"
        "\n"
        "    public W() {\n"
        "    }\n"
        "}\n"
        "int main() {\n"
        "    W w = W();\n"
        "    return w.x;\n"
        "}\n");
    CHECK(!out->ok, "private cross-class target must reject");
    CHECK(hasLineWith(*out, "Cannot resolve the field: S."),
        "access-family line expected: " + joinErrors(*out));
    CHECK(!hasLineWith(*out, "must be a constant expression"),
        "the access rejection must not also carry the constant-"
        "expression line: " + joinErrors(*out));
    PASS();
}

void iface_const_member_ref_stays_runtime()
{
    TEST(iface_const_member_ref_stays_runtime);
    auto out = compileSource(
        "class K {\n"
        "    public static const int BASE = 10;\n"
        "}\n"
        "interface I {\n"
        "    static const int V = K.BASE;\n"
        "}\n"
        "int main() {\n"
        "    return 0;\n"
        "}\n");
    CHECK(compiledClean(*out),
        "interface constant must keep compiling through the runtime "
        "channel: " + joinErrors(*out));
    const SnNamespace &root = out->builder->TreeRootView();
    const SnField* pIface = findMember(root.Members(), NK_InterfaceDecl, "I");
    CHECK(pIface != nullptr, "I must reach the merged tree");
    const auto &decl = static_cast<const SnInterfaceDecl&>(*pIface);
    const SnField* pV = findMember(decl.Members(), NK_ClassField, "V");
    CHECK(pV != nullptr, "I.V must reach the merged tree");
    const SnExpression* pInit =
        static_cast<const SnClassField*>(pV)->Initializer();
    CHECK(pInit != nullptr, "I.V must keep its initializer");
    CHECK(pInit->Kind() == NK_MemberExpr,
        "the fold must not rewrite an interface constant; initializer "
        "kind is " + std::to_string(pInit->Kind()));
    PASS();
}

int main()
{
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();   //cast table (0.7.5: no longer inside Runtime::StaticInit)
    accept_bare_static_const();
    accept_same_class_qualified();
    accept_cross_class_qualified();
    accept_struct_qualified();
    accept_enum_member();
    accept_negated_literal_fold();
    reject_lazy_static_const();
    reject_static_nonconst();
    reject_instance_ref();
    reject_this_ref();
    reject_static_call();
    reject_member_compound();
    accept_literal_arith();
    reject_chain_lazy();
    reject_other_class_private();
    iface_const_member_ref_stays_runtime();
    std::cerr << "\nfield_init_fold: " << g_pass << " passed, "
        << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
