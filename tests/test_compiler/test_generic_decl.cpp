/*---
test_generic_decl.cpp - generic class declaration tests.

In-process ModuleBuilder coverage of the `class Name<T, ...>` declaration
form under the v0.12.3 dictionary model: mixed members (bodies, fields,
native) in one template, instantiation signature substitution, and the
declaration-level contract (bare type-parameter initializers/defaults,
type-parameter arrays, member-name collisions).
---*/
#include "test_support/test_scratch.h"
#include <QtTest/QtTest>
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/Logger.h>
#include <nlang/compiler/CastInfo.h>
#include "builder/ModuleRegistry.h"
#include <nlang/compiler/SyntheticBuiltinRegistry.h>
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/ScriptLocation.h>
#include <memory>
#ifndef Q_MOC_RUN
#include <filesystem>
#endif
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

using namespace nlang;

namespace {

//Collects error diagnostics in memory; errors() drives the assertions.
class MemLogger : public CompileLogger
{
public:
    const std::vector<std::string>& errorsText() const
    {
        return m_errors;
    }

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

std::string writeTempSource(const QString& name, const char* body)
{
    const std::filesystem::path dir =
        nlang::test::ScratchDir("nlang_generic_decl_tests");
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / name.toStdString();
    std::ofstream(file, std::ios::binary) << body;
    return file.string();
}

//Compile one source file; returns (build ok, error texts).
std::pair<bool, std::vector<std::string>> compileSource(
    const std::string& tag, const std::string& path)
{
    const auto dir = nlang::test::ScratchDir("nlang_generic_decl_tests");
    BuildParams params;
    params.m_SourceFiles.push_back(path);
    params.m_sOutputModule = tag;
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    bool ok = false;
    //Exception boundary (same contract as ncc main): codegen internal
    //errors throw; without the catch the abort would kill the test run.
    try { ok = builder.BuildArtifacts(); }
    catch (const std::exception&) { ok = false; }
    return {ok, logger.errorsText()};
}

bool anyErrorMentions(const std::vector<std::string>& errors,
    const char* szNeedle)
{
    for (const auto& error : errors)
    {
        if (error.find(szNeedle) != std::string::npos)
            return true;
    }
    return false;
}

int countErrorsMentioning(const std::vector<std::string>& errors,
    const char* szNeedle)
{
    int hits = 0;
    for (const auto& error : errors)
    {
        if (error.find(szNeedle) != std::string::npos)
            ++hits;
    }
    return hits;
}

} //namespace

class TestGenericDecl : public QObject
{
    Q_OBJECT
private slots:
    //Runtime tables (IdString etc.) must exist before any Build().
    void initTestCase() {
        Runtime::StaticInit();
        TypeCastInfo::StaticInit();
    }

    //A generic declaration with all-native members parses (grammar-level
    //acceptance — resolving T inside member signatures is Task 2 of the
    //plan, so build-clean is not asserted here).
    void declGenericAcceptsNativeMembers()
    {
        const auto path = writeTempSource("generic_ok.n",
            "class Box<T> {\n"
            "    public native T get();\n"
            "    public native void set(T v);\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_decl_ok", path);
        QVERIFY2(!anyErrorMentions(outcome.second, "syntax error"),
            "class Box<T> must parse");
    }

    //v0.12.3 dictionary model: members mix freely — a method body, a
    //T field and a native member coexist in one template (one row,
    //body compiled once against placeholder types).
    void declGenericAcceptsMixedMembers()
    {
        const auto path = writeTempSource("generic_mixed.n",
            "class Box<T> {\n"
            "    public T item;\n"
            "    public Box() { }\n"
            "    public T get() { return item; }\n"
            "    public native int marker();\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_mixed", path);
        QVERIFY2(outcome.first,
            "mixed-member template must build clean");
        QVERIFY2(!anyErrorMentions(outcome.second, "native"),
            "mixed-member template must not demand all-native members");
    }

    //v0.12.3 rule alignment: a method body compiles inside a declared
    //generic (the body is compiled once against placeholder types; the
    //"all members native" restriction is retired with the dictionary
    //model).
    void declGenericAcceptsMethodBodies()
    {
        const auto path = writeTempSource("generic_body.n",
            "class Box<T> {\n"
            "    public int get() {\n"
            "        return 0;\n"
            "    }\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_decl_body", path);
        QVERIFY2(outcome.first,
            "a method body in a generic declaration must build clean");
        QVERIFY2(!anyErrorMentions(outcome.second, "native"),
            "a method body in a generic declaration must not demand native");
    }

    //A declared generic instantiates: the member signatures substitute
    //the type arguments (Box<int>.get() reads as int), and the class
    //builds clean end to end.
    void declGenericInstantiatesMembers()
    {
        const auto path = writeTempSource("generic_inst.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native T get();\n"
            "    public native void set(T v);\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    int x = b.get();\n"
            "    b.set(x);\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("generic_inst", path);
        QVERIFY2(outcome.first,
            "declared generic instantiation must build clean");
        QVERIFY2(outcome.second.empty(),
            "no diagnostics expected for the instantiated generic");
    }

    //v0.13.13a: cross-instance private access inside a generic template.
    //A qualified member access on a receiver whose type names the
    //accessor's own template resolves against an instantiation record
    //(type-substituted signature clones), while the accessor's scope
    //chain reaches the template row; visibility identity must fold the
    //instantiation back to its template origin — the dictionary model
    //keeps the compiled record there. Both the instance-method and the
    //static-method receiver spellings exercise the same identity test.
    void genericCrossInstancePrivateAccessBuilds()
    {
        const auto path = writeTempSource("generic_priv_cross.n",
            "class Holder<T> {\n"
            "    private int n;\n"
            "    public Holder() { n = 7; }\n"
            "    public int mix(Holder<T> o) { return n + o.n; }\n"
            "    public static Holder<T> mirror(Holder<T> o) {\n"
            "        Holder<T> m = Holder<T>();\n"
            "        m.n = o.n;\n"
            "        return m;\n"
            "    }\n"
            "}\n"
            "int main() {\n"
            "    Holder<int> a = Holder<int>();\n"
            "    Holder<int> b = Holder<int>();\n"
            "    return a.mix(b) + Holder<int>.mirror(a).mix(b);\n"
            "}\n");
        const auto outcome = compileSource("generic_priv_cross", path);
        QVERIFY2(!anyErrorMentions(outcome.second, "Cannot resolve the field: n"),
            "a private sibling of an own-template instantiation must resolve");
        QVERIFY2(outcome.first,
            "cross-instance private access in a generic must build clean");
    }

    //Two or more type parameters: the declaration list and the use-site
    //argument list both carry commas (regression for the 0.11.0
    //single-parameter-only TypeParams shape).
    void declGenericMultiParamDeclares()
    {
        const auto path = writeTempSource("generic_multi.n",
            "class Pair<K, V> {\n"
            "    public native Pair();\n"
            "    public native K first();\n"
            "    public native void second(V v);\n"
            "}\n"
            "int main() {\n"
            "    Pair<int, string> p = Pair();\n"
            "    p.second(\"x\");\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("generic_multi", path);
        QVERIFY2(outcome.first,
            "multi-parameter generic declaration must build clean");
        QVERIFY2(outcome.second.empty(),
            "no diagnostics expected for the multi-parameter generic");
    }

    //The type-argument count is checked against the declaration's
    //parameter list.
    void declGenericRejectsWrongArity()
    {
        const auto path = writeTempSource("generic_arity.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native T get();\n"
            "}\n"
            "int main() {\n"
            "    Box<int, string> b = Box();\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("generic_arity", path);
        QVERIFY2(!outcome.first,
            "wrong type-argument count must fail the build");
        QVERIFY2(anyErrorMentions(outcome.second, "type argument"),
            "diagnostic must name the type-argument count mismatch");
    }

    //A generic declaration used bare (no type arguments) is not a type:
    //the diagnostic names the instantiation form.
    void declGenericRejectsBareType()
    {
        const auto path = writeTempSource("generic_bare.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native T get();\n"
            "}\n"
            "int main() {\n"
            "    Box b = Box();\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("generic_bare", path);
        QVERIFY2(!outcome.first,
            "a bare generic declaration must not be usable as a type");
        QVERIFY2(anyErrorMentions(outcome.second, "type argument"),
            "diagnostic must point at the missing type arguments");
    }

    //A class FIELD of declared-generic type creates the instantiation in
    //the declaration pass — before the template's own signatures resolve.
    //The creation must resolve the clone's signature surface: an unresolved
    //return type read as void here, and the cache served the broken
    //instance to every later use of the same instantiation.
    void declGenericFieldCreateResolvesMembers()
    {
        const auto path = writeTempSource("generic_field_create.n",
            "import thread;\n"
            "class C {\n"
            "    public Promise<int> p;\n"
            "}\n"
            "int main() {\n"
            "    Promise<int> p = Promise();\n"
            "    Future<int> f = p.future();\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("generic_field_create", path);
        QString diag;
        for (const auto& e : outcome.second) diag += QString::fromStdString(e) + " | ";
        QVERIFY2(outcome.first,
            qPrintable("a declared-generic field must create a complete "
                       "instance — errors: " + diag));
        QVERIFY2(!anyErrorMentions(outcome.second, "void function"),
            "future() must keep its declared return type");
    }
    //A member named like a type parameter is rejected: within the
    //declaration's scope the parameter name is a type, so a member with
    //that name would shadow it (spec §8: type-parameter/member name
    //collision is a declaration-level error).
    void declGenericRejectsTypeParamMemberNameCollision()
    {
        const auto path = writeTempSource("generic_name_clash.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native int T();\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_name_clash", path);
        QVERIFY2(!outcome.first,
            "a member named like a type parameter must be rejected");
        QVERIFY2(anyErrorMentions(outcome.second, "T"),
            "diagnostic must name the colliding member");
    }

    //The declaration-time type-parameter cap covers every declaring
    //arm: the interface pass used to skip the check (only classes and
    //free functions enforced), so a 256-name interface passed with
    //the ordinal's uint8_t cast silently wrapping onto lower
    //parameters. The class leg is the control arm — its pass already
    //enforces, and the leg pins the shared diagnostic there too.
    void declGenericRejectsTypeParamCountOverCap()
    {
        std::string names = "T0";
        for (int i = 1; i < 256; ++i)
            names += ", T" + std::to_string(i);
        const auto ifacePath = writeTempSource("iface_param_cap.n",
            ("interface Big<" + names + "> {\n"
             "    public int first();\n"
             "}\n"
             "int main() { return 0; }\n").c_str());
        const auto iface = compileSource("iface_param_cap", ifacePath);
        QVERIFY2(!iface.first,
            "a 256-parameter interface must be rejected at the "
            "declaration");
        QVERIFY2(anyErrorMentions(iface.second,
            "at most 127 are supported"),
            "the interface cap must name the supported maximum");
        const auto classPath = writeTempSource("class_param_cap.n",
            ("class BigC<" + names + "> {\n"
             "}\n"
             "int main() { return 0; }\n").c_str());
        const auto cls = compileSource("class_param_cap", classPath);
        QVERIFY2(!cls.first,
            "a 256-parameter class must be rejected (control arm)");
        QVERIFY2(anyErrorMentions(cls.second,
            "at most 127 are supported"),
            "the class cap must name the supported maximum");
    }

    //--- v0.13.21 Task 3: generic struct declarations ---

    //A generic struct declaration (`struct Pair<K, V>`) compiles clean
    //as a template row: fields typed by the parameters are placeholder
    //positions (no construction path yet — that is the instantiation
    //task). The struct member grammar has no access-prefix arm, so the
    //fields use the bare spelling (the default is public by the struct
    //contract).
    void declStructGenericDeclares()
    {
        const auto path = writeTempSource("struct_generic_decl.n",
            "struct Pair<K, V> {\n"
            "    K first;\n"
            "    V second;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("struct_generic_decl", path);
        QString diag;
        for (const auto& e : outcome.second) diag += QString::fromStdString(e) + " | ";
        QVERIFY2(outcome.first,
            qPrintable("a generic struct declaration must build clean "
                       "— errors: " + diag));
        QVERIFY2(outcome.second.empty(),
            "no diagnostics expected for the generic struct declaration");
    }

    //Duplicate parameter names in one struct declaration are a
    //declaration-level error: both names would share one placeholder
    //ordinal and the second position silently misbinds to the first.
    void declStructRejectsDuplicateTypeParams()
    {
        const auto path = writeTempSource("struct_param_dup.n",
            "struct P<K, K> {\n"
            "    int x;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("struct_param_dup", path);
        QVERIFY2(!outcome.first,
            "duplicate type-parameter names must fail the build");
        QVERIFY2(anyErrorMentions(outcome.second, "more than once"),
            "diagnostic must name the duplicated parameter");
    }

    //Class control arm of the same duplicate rule (the shared
    //declaration-contract check serves every declaring arm).
    void declClassRejectsDuplicateTypeParams()
    {
        const auto path = writeTempSource("class_param_dup.n",
            "class C<K, K> { }\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("class_param_dup", path);
        QVERIFY2(!outcome.first,
            "duplicate type-parameter names must fail the build "
            "(class control arm)");
        QVERIFY2(anyErrorMentions(outcome.second, "more than once"),
            "the class control arm must carry the same diagnostic");
    }

    //The declaration-time type-parameter cap serves the struct arm as
    //well (same shared check as the class/interface/free-function/
    //method passes).
    void declStructRejectsTypeParamCountOverCap()
    {
        std::string names = "T0";
        for (int i = 1; i < 256; ++i)
            names += ", T" + std::to_string(i);
        const auto path = writeTempSource("struct_param_cap.n",
            ("struct BigS<" + names + "> {\n"
             "    int x;\n"
             "}\n"
             "int main() { return 0; }\n").c_str());
        const auto outcome = compileSource("struct_param_cap", path);
        QVERIFY2(!outcome.first,
            "a 256-parameter struct must be rejected at the declaration");
        QVERIFY2(anyErrorMentions(outcome.second,
            "at most 127 are supported"),
            "the struct cap must name the supported maximum");
    }

    //A type keyword in the struct constraint position is rejected by the
    //shared constraint grammar (the same interception the class arm
    //gives).
    void declStructRejectsTypeKeywordConstraint()
    {
        const auto path = writeTempSource("struct_kw_constraint.n",
            "struct S<T: int> {\n"
            "    int x;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("struct_kw_constraint", path);
        QVERIFY2(!outcome.first,
            "a type keyword cannot name a constraint on a struct "
            "parameter");
        QVERIFY2(anyErrorMentions(outcome.second,
            "cannot name a constraint"),
            "diagnostic must be the constraint-keyword rejection");
    }

    //An empty generic body parses (the marker-class shape, consistent
    //with empty non-generic class bodies).
    void declGenericAcceptsEmptyBody()
    {
        const auto path = writeTempSource("generic_empty.n",
            "class Empty<T> { }\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_empty", path);
        QVERIFY2(!anyErrorMentions(outcome.second, "syntax error"),
            "an empty generic body must parse");
    }

    //A generic declaration composes with inheritance and interface
    //implementation (the ClassDecl productions keep their optional
    //clauses under a type-parameter list).
    void declGenericAcceptsInheritanceCombos()
    {
        const auto path = writeTempSource("generic_inherit.n",
            "class Base {\n"
            "    public int b;\n"
            "}\n"
            "interface IF {\n"
            "    public int ifc();\n"
            "}\n"
            "class WithBase<T> : Base {\n"
            "    public native int size();\n"
            "}\n"
            "class WithImpl<T> implements IF {\n"
            "    public override native int ifc();\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_inherit", path);
        QVERIFY2(!anyErrorMentions(outcome.second, "syntax error"),
            "inheritance/implementation must compose with a type-parameter list");
        QVERIFY2(outcome.first,
            "generic inheritance/implementation combos must build clean");
    }

    //v0.12.3 rule alignment: a concrete-typed field initializer works
    //on generics exactly as on ordinary classes.
    void declGenericAcceptsConcreteFieldInitializer()
    {
        const auto path = writeTempSource("generic_field_init.n",
            "class Box<T> {\n"
            "    public int count = 5;\n"
            "    public T item;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_field_init", path);
        QVERIFY2(outcome.first,
            "a concrete-typed field initializer must build clean");
        QVERIFY2(!anyErrorMentions(outcome.second, "initializer"),
            "a concrete-typed field initializer must be allowed");
    }

    //A T-typed field initializer is rejected: T has no concrete kind,
    //so no meaningful initial value exists (constructors may
    //initialize; the null right-hand side also pins the null-vs-T
    //rule).
    void declGenericRejectsTypeParamFieldInitializer()
    {
        const auto path = writeTempSource("generic_t_init.n",
            "class Box<T> {\n"
            "    public T item = null;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_t_init", path);
        QVERIFY2(!outcome.first,
            "a T-typed field initializer must be rejected");
        QVERIFY2(anyErrorMentions(outcome.second, "type parameter"),
            "diagnostic must name the type parameter rule");
    }

    //v0.12.3 rule alignment: a concrete-typed parameter default value
    //works on generics exactly as on ordinary classes.
    void declGenericAcceptsConcreteParamDefault()
    {
        const auto path = writeTempSource("generic_default.n",
            "class Box<T> {\n"
            "    public native int f(int n = 3);\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_default", path);
        QVERIFY2(outcome.first,
            "a concrete-typed parameter default must build clean");
        QVERIFY2(!anyErrorMentions(outcome.second, "default value"),
            "a concrete-typed parameter default must be allowed");
    }

    //A T-typed parameter default is rejected: with no constraint on T
    //there is no meaningful default value (same rule as T-typed field
    //initializers).
    void declGenericRejectsTypeParamDefault()
    {
        const auto path = writeTempSource("generic_t_default.n",
            "class Box<T> {\n"
            "    public native void f(T v = null);\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_t_default", path);
        QVERIFY2(!outcome.first,
            "a T-typed parameter default must be rejected");
        QVERIFY2(anyErrorMentions(outcome.second, "type parameter"),
            "diagnostic must name the type parameter rule");
    }

    //v0.12.3 dictionary model: T[] in a type position is a legal HANDLE
    //slot — the token interns over the placeholder and the row registers
    //the element as the type-parameter label. Only array CREATION over
    //T stays rejected (the sized-declarator rule below).
    void declGenericAcceptsTypeParamArrayField()
    {
        const auto path = writeTempSource("generic_t_array.n",
            "class Box<T> {\n"
            "    public T[] items;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_t_array", path);
        QVERIFY2(outcome.first && outcome.second.empty(),
            "a T[] field is a legal handle slot");
    }

    //v0.12.3 registration flip: a bodied member's compiled record lives
    //on the template row and the call site reaches it through the
    //record-owner throat — the call resolves and emits normally now.
    void declGenericAcceptsBodyMemberCall()
    {
        const auto path = writeTempSource("generic_body_call.n",
            "class Box<T> {\n"
            "    public int get() { return 1; }\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    int x = b.get();\n"
            "    return x;\n"
            "}\n");
        const auto outcome = compileSource("generic_body_call", path);
        QVERIFY2(outcome.first && outcome.second.empty(),
            "a bodied-member call on an instantiation must build clean");
    }

    //Concrete parameter defaults survive instantiation: the member
    //clone deep-copies its default (literal and constant-operator
    //forms), so a call omitting the argument matches the clone's arity
    //and emits the default — no "not compatible" arity lie.
    void declGenericInstantiatesConcreteParamDefault()
    {
        const auto path = writeTempSource("generic_clone_default.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native int f(int n = 3);\n"
            "    public native int g(int n = 1 + 2);\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    int r = b.f() + b.g();\n"
            "    return r;\n"
            "}\n");
        const auto outcome = compileSource("generic_clone_default", path);
        QString diag;
        for (const auto& e : outcome.second)
            diag += QString::fromStdString(e) + " | ";
        QVERIFY2(outcome.first,
            qPrintable("calls omitting defaulted args must match the "
                       "clone — errors: " + diag));
    }

    //A sized array of a type parameter in a method body — the
    //C-style trailing declarator `T a[3];` — interns its token over
    //the placeholder on the declaration channel (not through the
    //type-expression guard). The rule diagnostic must fire there too,
    //not the backend internal error of the unguarded intern.
    void declGenericRejectsSizedTypeParamArray()
    {
        const auto path = writeTempSource("generic_t_sized.n",
            "class Box<T> {\n"
            "    public int get() {\n"
            "        T a[3];\n"
            "        return 1;\n"
            "    }\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_t_sized", path);
        QVERIFY2(!outcome.first,
            "a sized T array declarator must be rejected");
        QVERIFY2(anyErrorMentions(outcome.second, "type parameter"),
            "diagnostic must name the type-parameter array rule, not an "
            "internal error");
    }

    //v0.12.3 registration flip, value channel: a bound method reference
    //(func<...> f = b.get) binds the bodied member's record through the
    //same template-row throat the invoke path uses.
    void declGenericAcceptsMethodValueBinding()
    {
        const auto path = writeTempSource("generic_method_ref.n",
            "class Box<T> {\n"
            "    public int get() { return 1; }\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    func<int> f = b.get;\n"
            "    return f();\n"
            "}\n");
        const auto outcome = compileSource("generic_method_ref", path);
        QVERIFY2(outcome.first && outcome.second.empty(),
            "a method reference to a bodied member must build clean");
    }

    //Constant REFERENCE defaults survive instantiation: an enum-member
    //default is legal on ordinary classes, so the member clone must
    //carry it as a bound copy — an omitted-argument call matches the
    //clone's arity instead of failing with the arity lie.
    void declGenericInstantiatesEnumMemberDefault()
    {
        const auto path = writeTempSource("generic_enum_default.n",
            "enum Color { Red, Green }\n"
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native int f(Color c = Color.Red);\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    return b.f();\n"
            "}\n");
        const auto outcome = compileSource("generic_enum_default", path);
        QString diag;
        for (const auto& e : outcome.second)
            diag += QString::fromStdString(e) + " | ";
        QVERIFY2(outcome.first,
            qPrintable("an enum-member default must survive "
                       "instantiation — errors: " + diag));
    }

    //A string default is the ownership-critical clone arm (the payload
    //re-allocates); pinned so the arm cannot silently regress to the
    //arity lie. Coverage pin for already-correct behavior.
    void declGenericInstantiatesStringParamDefault()
    {
        const auto path = writeTempSource("generic_str_default.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native int f(string s = \"none\");\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    return b.f();\n"
            "}\n");
        const auto outcome = compileSource("generic_str_default", path);
        QString diag;
        for (const auto& e : outcome.second)
            diag += QString::fromStdString(e) + " | ";
        QVERIFY2(outcome.first,
            qPrintable("a string default must survive instantiation — "
                       "errors: " + diag));
    }

    //The cloned operator default must keep its resolved type channel:
    //EmitDefaultBinding keys the scalar cast off the default
    //expression's EvalDataType, so a clone of `double d = 1 + 2` that
    //loses it emits int bits into the wider formal slot (bytecode-
    //proven regression). Asserts at the creation seam through the
    //build's declared-generic registry.
    void declGenericCloneDefaultKeepsOperatorType()
    {
        const auto path = writeTempSource("generic_op_default.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native int f(double d = 1 + 2);\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    return b.f();\n"
            "}\n");
        const auto dir = nlang::test::ScratchDir("nlang_generic_decl_tests");
        BuildParams params;
        params.m_SourceFiles.push_back(path);
        params.m_sOutputModule = "generic_op_default";
        params.m_sOutputDir = dir.string();
        params.m_sTempDir = dir.string();
        params.m_sStdLibDir = STDLIB_DIR;
        MemLogger logger;
        ModuleBuilder builder(params, logger);
        bool built = false;
        try { built = builder.BuildArtifacts(); }
        catch (const std::exception&) { built = false; }
        QVERIFY2(built, "a mixed-width operator default must build clean");

        const GenericInstanceRegistry& generics =
            builder.Registry().DeclaredGenerics();
        SnExpression* pCloneDefault = nullptr;
        auto collect = [&generics, &pCloneDefault]() {
            generics.ForEachInstance(
                [&pCloneDefault](SnClassDecl& inst) {
                    if (pCloneDefault || inst.Name() != "Box")
                        return;
                    for (auto& member : inst.Members())
                        if (member.Kind() == NK_Function
                                && member.Name() == "f")
                            for (auto& param : static_cast<SnFunction&>(
                                    member).Params())
                                if (!pCloneDefault)
                                    pCloneDefault = param.Value();
                });
        };
        collect();
        QVERIFY2(pCloneDefault != nullptr,
            "the Box instantiation must carry the f clone");
        QVERIFY2(pCloneDefault->Kind() == NK_BinaryExpr,
            "the clone's default is the operator tree");
        QVERIFY2(pCloneDefault->EvalDataType() != nullptr,
            "the cloned operator default must keep its resolved type "
            "channel (the emit-time scalar cast keys off it)");
    }

    //A default referencing the method's own instance field through the
    //implicit-this form must survive instantiation as a TRANSFERRED
    //binding — the clone emits it exactly like the template row (the
    //receiver field read at the caller). An unbound copy reaches
    //codegen unresolved and dies with an internal error.
    void declGenericImplicitFieldDefaultBinds()
    {
        const auto path = writeTempSource("generic_impl_default.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public int count;\n"
            "    public native int f(int n = count);\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    return b.f();\n"
            "}\n");
        const auto outcome = compileSource("generic_impl_default", path);
        QVERIFY2(outcome.first,
            "an implicit-this field default must build on the clone "
            "with its binding transferred");
    }

    //A member-expr default (`n = p.x`) binds a formal receiver and a
    //cross-class field — both declaration nodes are stable across the
    //build, so the clone carries transferred bindings and compiles in
    //every arity form (the runtime value pin lives in
    //test_native_host's TestGenericMemberDefault).
    void declGenericFormalMemberDefaultBinds()
    {
        const auto path = writeTempSource("generic_member_default.n",
            "class Payload {\n"
            "    public int x;\n"
            "    public Payload() { x = 11; }\n"
            "}\n"
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native int f(Payload p, int n = p.x);\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    Payload p = Payload();\n"
            "    return b.f(p) + b.f(p, 5);\n"
            "}\n");
        const auto outcome = compileSource("generic_member_default", path);
        QVERIFY2(outcome.first,
            "a formal-receiver member default must build on the clone "
            "(reliance and all-args forms alike)");
    }

    //Invoke-shaped defaults (`n = C.g()`) are outside the clone's
    //constant-default surface — the degraded no-default form reports
    //the arity mismatch at the reliance site (the same surface as any
    //unsupported default shape).
    void declGenericInvokeDefaultDegradesToArity()
    {
        const auto path = writeTempSource("generic_invoke_default.n",
            "class C {\n"
            "    public static int g() { return 3; }\n"
            "}\n"
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public native int f(int n = C.g());\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    return b.f();\n"
            "}\n");
        const auto outcome = compileSource("generic_invoke_default", path);
        QVERIFY2(!outcome.first,
            "an invoke-shaped default must degrade on the clone");
        QVERIFY2(anyErrorMentions(outcome.second,
                "not compatible with the declaration"),
            "the degrade must surface as the arity diagnostic, not an "
            "internal error");
    }

    //An explicit this-receiver default (`n = this.count`) must survive
    //instantiation like the implicit-this form: the clone rebuilds the
    //this expression WITH its type channel (the member ladder's
    //typed-receiver dispatch reads it — see the structural pin below)
    //and transfers the field binding, so every arity form compiles.
    void declGenericThisFieldDefaultBinds()
    {
        const auto path = writeTempSource("generic_this_default.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public int count;\n"
            "    public native int f(int n = this.count);\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    return b.f();\n"
            "}\n");
        const auto outcome = compileSource("generic_this_default", path);
        QVERIFY2(outcome.first,
            "an explicit this-receiver default must build on the clone");
    }

    //The same this-receiver inside an operator default (`a + this.count`)
    //exercises the operator arm's operand recursion — an unhandled
    //this-expr operand degrades the WHOLE tree to no default.
    void declGenericBinaryThisFieldDefaultBinds()
    {
        const auto path = writeTempSource("generic_this_binary_default.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public int count;\n"
            "    public native int f(int a, int n = a + this.count);\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    return b.f(1);\n"
            "}\n");
        const auto outcome = compileSource("generic_this_binary_default",
            path);
        QVERIFY2(outcome.first,
            "an operator default with a this-receiver operand must build "
            "on the clone");
    }

    //The this-receiver clone must keep the TYPE CHANNEL, not just the
    //name shape: resolution stamps EvalDataType(classDecl) on a this
    //expression and the member ladder's typed-receiver dispatch reads
    //member.Outer()->EvalDataType() — a null channel makes every arm
    //decline and the field read silently emits nothing (the staged
    //default is then an unwritten frame cell; runtime values cannot
    //discriminate this window because instance fields stay zero until
    //Task 5). Asserts at the creation seam like the operator-type pin.
    void declGenericCloneDefaultKeepsThisType()
    {
        const auto path = writeTempSource("generic_this_type.n",
            "class Box<T> {\n"
            "    public native Box();\n"
            "    public int count;\n"
            "    public native int f(int n = this.count);\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b = Box();\n"
            "    return b.f();\n"
            "}\n");
        const auto dir = nlang::test::ScratchDir("nlang_generic_decl_tests");
        BuildParams params;
        params.m_SourceFiles.push_back(path);
        params.m_sOutputModule = "generic_this_type";
        params.m_sOutputDir = dir.string();
        params.m_sTempDir = dir.string();
        params.m_sStdLibDir = STDLIB_DIR;
        MemLogger logger;
        ModuleBuilder builder(params, logger);
        bool built = false;
        try { built = builder.BuildArtifacts(); }
        catch (const std::exception&) { built = false; }
        QVERIFY2(built, "a this-receiver default must build clean");

        const GenericInstanceRegistry& generics =
            builder.Registry().DeclaredGenerics();
        SnExpression* pCloneDefault = nullptr;
        auto collect = [&generics, &pCloneDefault]() {
            generics.ForEachInstance(
                [&pCloneDefault](SnClassDecl& inst) {
                    if (pCloneDefault || inst.Name() != "Box")
                        return;
                    for (auto& member : inst.Members())
                        if (member.Kind() == NK_Function
                                && member.Name() == "f")
                            for (auto& param : static_cast<SnFunction&>(
                                    member).Params())
                                if (!pCloneDefault)
                                    pCloneDefault = param.Value();
                });
        };
        collect();
        QVERIFY2(pCloneDefault != nullptr,
            "the Box instantiation must carry the f clone");
        QVERIFY2(pCloneDefault->Kind() == NK_MemberExpr,
            "the clone's default is the this-receiver member tree");
        auto* pOuter = static_cast<SnMemberExpr&>(
            *pCloneDefault).Outer();
        QVERIFY2(pOuter && pOuter->Kind() == NK_ThisExpr,
            "the member tree's outer is the cloned this expression");
        QVERIFY2(pOuter->EvalDataType() != nullptr,
            "the cloned this expression must keep its resolved type "
            "channel (a null channel makes the member ladder decline "
            "and the field read emits nothing)");
    }

    //The instantiation depth cap, boundary pair. A template family
    //where each member's field names the next template chains one
    //nested creation per link (G1<int> clones a G2<int> member type, whose
    //create clones G3<int>...) — the concurrent instantiation depth equals the
    //chain length, so a 16-link family builds inside the cap and a
    //17-link family is rejected with the depth diagnostic. The
    //self-referential shape (A<A<T>> inside A<T>) is additionally the
    //e2e pin (generic_depth_limit) for the exit-code/text contract.
    void instantiationDepthSixteenPasses()
    {
        std::string src;
        for (int i = 1; i < 16; ++i)
            src += "class G" + std::to_string(i) + "<T> { public G"
                + std::to_string(i + 1) + "<T> link; }\n";
        src += "class G16<T> { public int leaf; }\n"
            "int main() {\n"
            "    G1<int> g = G1();\n"
            "    return 0;\n"
            "}\n";
        const auto path = writeTempSource("generic_depth16.n", src.c_str());
        const auto outcome = compileSource("generic_depth16", path);
        QVERIFY2(outcome.first,
            "a 16-link instantiation chain must build inside the depth "
            "cap");
    }

    void instantiationDepthSeventeenRejected()
    {
        std::string src;
        for (int i = 1; i < 17; ++i)
            src += "class G" + std::to_string(i) + "<T> { public G"
                + std::to_string(i + 1) + "<T> link; }\n";
        src += "class G17<T> { public int leaf; }\n"
            "int main() {\n"
            "    G1<int> g = G1();\n"
            "    return 0;\n"
            "}\n";
        const auto path = writeTempSource("generic_depth17.n", src.c_str());
        const auto outcome = compileSource("generic_depth17", path);
        QVERIFY2(!outcome.first,
            "a 17-link instantiation chain must be rejected");
        QVERIFY2(anyErrorMentions(outcome.second, "instantiation depth"),
            "the rejection must name the instantiation depth");
    }

    //The depth rejection must diagnose once, not cascade: every
    //in-flight frame retries the chain through two resolution arms
    //(template completion and member-clone substitution), and without
    //per-template dedup each unwinding retry re-creates the chain from
    //scratch — measured as 131071 depth guard trips for this six-line
    //program. The diagnostic latches per template: the first guard
    //trip reports and every later trip of the same family stays
    //silent, so exactly one depth diagnostic is emitted however many
    //arms retry.
    void instantiationDepthRejectionDiagnosedOnce()
    {
        const auto path = writeTempSource("generic_depth_once.n",
            "class A<T> {\n"
            "    public A<A<T>> next;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_depth_once", path);
        QVERIFY2(!outcome.first,
            "the self-referential shape must be rejected");
        QCOMPARE(countErrorsMentioning(outcome.second,
            "instantiation depth"), 1);
    }

    //A fixed-key self-reference — the canonical linked-list shape —
    //must COMPILE: the member `Node<T> next` re-enters the creation for
    //the very key being created, and two-phase construction serves the
    //in-flight shell from the cache so the reference binds to the
    //instance itself (the same incomplete-during-construction contract
    //Clang holds). Publishing only after the recursive window rejected
    //this shape as a depth overflow — the defect the two-phase creation
    //removes.
    void instantiationSelfReferenceCompiles()
    {
        const auto path = writeTempSource("generic_selfref_unit.n",
            "class Node<T> {\n"
            "    public T value;\n"
            "    public Node<T> next;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_selfref_unit", path);
        QVERIFY2(outcome.first,
            "the fixed-key self-reference must build inside the depth "
            "cap");
        QVERIFY2(!anyErrorMentions(outcome.second, "instantiation depth"),
            "a terminating self-reference must never trip the depth "
            "guard");
    }

    //The self-reference's CONCRETE instantiation: the declaration-only
    //pin above never reaches the registration/emit path, and this shape
    //was depth-rejected before the two-phase fix (RED-equivalent
    //observed on the real ncc in the round-1 review).
    void instantiationSelfReferenceInstantiatesConcretely()
    {
        const auto path = writeTempSource("generic_selfref_inst.n",
            "class Node<T> {\n"
            "    public T value;\n"
            "    public Node<T> next;\n"
            "}\n"
            "int main() {\n"
            "    Node<int> n;\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("generic_selfref_inst", path);
        QVERIFY2(outcome.first,
            "a concrete self-referential instantiation must build and "
            "register in one unit image");
    }

    //A mutual pair (P<T> holds Q<T>, Q<T> holds P<T>): two fixed keys
    //each referencing the other's in-flight shell. Both chains
    //terminate through the cache, and neither template's completion
    //may observe the other's shell in a memberless state beyond the
    //fill window.
    void instantiationMutualPairCompiles()
    {
        const auto path = writeTempSource("generic_mutual_unit.n",
            "class P<T> {\n"
            "    public Q<T> peer;\n"
            "}\n"
            "class Q<T> {\n"
            "    public P<T> peer;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("generic_mutual_unit", path);
        QVERIFY2(outcome.first,
            "the mutual pair must build inside the depth cap");
        QVERIFY2(!anyErrorMentions(outcome.second, "instantiation depth"),
            "a terminating mutual pair must never trip the depth guard");
    }

    //The mutual pair CONCRETELY instantiated: the nested instantiation
    //(Q<int> created inside P<int>'s member substitution) must inherit
    //the enclosing creation's unit owner. The substituted type-expression
    //copy is detached from the tree, so its owner-of-context lookup
    //degrades to NO_OWNER — without the inheritance the same template
    //family's instances split across unit buckets, and the backend's
    //per-unit registration walks throw "own class missing from the
    //unit table" (the prelude image registers one instance's row
    //while its field type's row lives only in the user image).
    void instantiationMutualPairInstantiatesConcretely()
    {
        const auto path = writeTempSource("generic_mutual_inst.n",
            "class P<T> {\n"
            "    public Q<T> peer;\n"
            "}\n"
            "class Q<T> {\n"
            "    public P<T> back;\n"
            "}\n"
            "int main() {\n"
            "    P<int> p;\n"
            "    Q<int> q;\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("generic_mutual_inst", path);
        QVERIFY2(outcome.first,
            "a concrete mutual-pair instantiation must build and "
            "register in one unit image");
    }

    //Two in-process builds with different synthetic-generic shapes. The
    //synthetic caches (List/Dict instantiations, ByteStream singleton,
    //static-face qualifier) were process-global maps keyed by raw tree
    //pointers — the same corruption class the declared-generic registry
    //fix scoped per build: once the allocator reuses a freed address
    //from the first build, a stale entry can serve the second. The
    //shape difference is the detector — a stale int-shaped List/Dict
    //serving B's string uses is a compile error, so each cycle asserts
    //every shape still builds clean after the others.
    void syntheticsSecondBuildIsolated()
    {
        const auto pathA = writeTempSource("syn_two_a.n",
            "import io;\n"
            "int main() {\n"
            "    List<int> l = [10, 20, 30];\n"
            "    int x = l.get(1);\n"
            "    Dict<string, int> d = {};\n"
            "    d.set(\"one\", 1);\n"
            "    ByteStream bs = ByteStream();\n"
            "    bs.writeInt(x);\n"
            "    return 0;\n"
            "}\n");
        const auto pathB = writeTempSource("syn_two_b.n",
            "import io;\n"
            "int main() {\n"
            "    List<string> l = [\"a\", \"b\"];\n"
            "    string s = l.get(0);\n"
            "    Dict<int, string> d = {};\n"
            "    d.set(1, \"one\");\n"
            "    ByteStream bs = ByteStream();\n"
            "    bs.writeString(s);\n"
            "    return 0;\n"
            "}\n");
        const auto pathC = writeTempSource("syn_two_c.n",
            "import thread;\n"
            "int main() {\n"
            "    Promise<int> pa = Promise();\n"
            "    Future<int> a = pa.future();\n"
            "    Future<int>[] arr = [a];\n"
            "    Future.selectAny(arr);\n"
            "    return 0;\n"
            "}\n");
        for (int cycle = 0; cycle != 3; ++cycle)
        {
            const auto a = compileSource("syn_two_a", pathA);
            QVERIFY2(a.first && a.second.empty(),
                "int-shaped synthetics must build clean");
            const auto b = compileSource("syn_two_b", pathB);
            QVERIFY2(b.first && b.second.empty(),
                "string-shaped synthetics must build clean after the "
                "int-shaped build (a stale int instance would reject "
                "string s = l.get(0))");
            const auto c = compileSource("syn_two_c", pathC);
            QVERIFY2(c.first && c.second.empty(),
                "Promise/Future/selectAny synthetics must build clean "
                "after the container builds");
        }
    }

    //The per-build boundary (final-review finding): RegisterUnits calls
    //ModuleRegistry::Reset() to drop the previous run's module tables
    //("owner tags point into its destroyed AST") — the per-build
    //registries must drop with them. A surviving registry keeps entries
    //keyed by pointers into that same destroyed tree, which is the
    //same-address corruption class both registries exist to remove.
    //Pinned at the registry seam (the double-BuildArtifacts flow is not
    //a supported path — TU re-registration rejects the duplicate
    //package before Reset's downstream): adopt into a standalone
    //ModuleRegistry, Reset, and both registries must come back empty
    //(the adopted nodes are freed with their registry).
    void registryResetDropsPerBuildRegistries()
    {
        ModuleRegistry reg;
        auto makeDecl = [] {
            return new SnClassDecl(new std::string("Created"),
                nullptr, nullptr, ScriptLocation());
        };
        SyntheticBuiltinRegistry::GenericInstKey key;
        key.baseName = "List";
        SnClassDecl* pGeneric = makeDecl();
        SnClassDecl* pSingleton = makeDecl();
        reg.SyntheticBuiltins().AdoptGeneric(key, pGeneric);
        reg.SyntheticBuiltins().AdoptBuiltinClass("ByteStream", pSingleton);
        //Templates are raw references (the registry owns instances and
        //placeholders only), so this one stays test-owned.
        std::unique_ptr<SnClassDecl> upTemplate(makeDecl());
        SnClassDecl* pInstance = makeDecl();
        reg.DeclaredGenerics().AdoptInstance(pInstance, upTemplate.get(),
            {});
        QCOMPARE(reg.SyntheticBuiltins().CreatedCount(), size_t(2));
        QVERIFY(reg.DeclaredGenerics().InstanceOf(pInstance)
            == upTemplate.get());

        reg.Reset();

        QCOMPARE(reg.SyntheticBuiltins().CreatedCount(), size_t(0));
        //pInstance was freed with the reset registry; only its pointer
        //VALUE is compared here (map lookup, no dereference).
        QVERIFY(reg.DeclaredGenerics().InstanceOf(pInstance) == nullptr);
    }

    //v0.12.3 Task 5 signature substitution: a nested argument's clone
    //signature resolves the outer T to the INNER instantiation node (a
    //template reference, not an unqualified name) — the chained get().get() at
    //the use site type-checks through that substitution. The inner box
    //enters through a typed local: a bare Box(3) inside the argument
    //list has no declared target to route the construction.
    void instantiationSubstitutesNestedArgSignatures()
    {
        const auto path = writeTempSource("sig_nested.n",
            "class Box<T> {\n"
            "    public T item;\n"
            "    public Box(T v) { item = v; }\n"
            "    public T get() { return item; }\n"
            "}\n"
            "int main() {\n"
            "    Box<int> core = Box(3);\n"
            "    Box<Box<int>> b = Box(core);\n"
            "    if (b.get().get() != 3) { return 1; }\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("sig_nested", path);
        QVERIFY2(outcome.first && outcome.second.empty(),
            "nested-argument substitution must build clean");
    }

    //v0.12.3 Task 5 signature substitution: an array argument keeps its
    //array-ness through the clone (the substituted field is an array
    //handle, not the element kind).
    void instantiationSubstitutesArrayArgSignatures()
    {
        const auto path = writeTempSource("sig_array.n",
            "class Vec<T> {\n"
            "    public T cells;\n"
            "    public Vec(T src) { cells = src; }\n"
            "    public T source() { return cells; }\n"
            "}\n"
            "class Holder {\n"
            "    public Vec<int[]> data;\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto outcome = compileSource("sig_array", path);
        QVERIFY2(outcome.first && outcome.second.empty(),
            "array-argument substitution must build clean");
    }

    //0.13.1a Task 4 D4: a generic free function invoked in expression
    //position. The substituted return-type copy (an SnNameExpr for the
    //T return) is leaf-resolved by the substitution machinery itself;
    //re-entering the generic accessor on the base-typed copy used to
    //static-dispatch to the defaulted Access and assert in Debug.
    void freeGenericInvokeExpressionPosition()
    {
        const auto path = writeTempSource("free_generic_invoke.n",
            "T identity<T>(T v)\n"
            "{\n"
            "    return v;\n"
            "}\n"
            "int main()\n"
            "{\n"
            "    if (identity(3) != 3) { return 1; }\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("free_generic_invoke", path);
        QVERIFY2(outcome.first && outcome.second.empty(),
            "expression-position generic free-function invoke must build clean");
    }

    //v0.13.9 phase 3 Task 8: the func instantiation key carries the &
    //marks — func<int, int&> and func<int, int> coexist as distinct
    //synthetics in one build (the key collision RED), and a plain
    //function no longer binds to a &-marked key.
    void funcKeysDifferByRefMark()
    {
        const auto path = writeTempSource("func_ref_key.n",
            "int twice(int& v) { v = v * 2; return v; }\n"
            "int plain(int v) { return v + 1; }\n"
            "int main()\n"
            "{\n"
            "    func<int, int&> h = twice;\n"
            "    func<int, int> g = plain;\n"
            "    return 0;\n"
            "}\n");
        const auto outcome = compileSource("func_ref_key", path);
        QVERIFY2(outcome.first && outcome.second.empty(),
            "func<int,int&> and func<int,int> must coexist as distinct keys");

        const auto pathReject = writeTempSource("func_ref_key_reject.n",
            "int plain(int v) { return v + 1; }\n"
            "int main()\n"
            "{\n"
            "    func<int, int&> h = plain;\n"
            "    return 0;\n"
            "}\n");
        const auto reject = compileSource("func_ref_key_reject", pathReject);
        QVERIFY2(!reject.first && anyErrorMentions(reject.second,
                "does not match the signature"),
            "a plain function must not bind to func<int, int&>");
    }

    //0.13.15 T2: class-level base/implements names resolve through both
    //passes (the pre-pass needs the chain live for virtual propagation;
    //the document-order pass retries forward references), so every
    //persistent failure re-ran its diagnosis on the second pass and the
    //user saw each error twice. One report per name node per build,
    //whatever the failure shape — arity at the base or implements
    //position, the bare-generic guard, a non-class base. One failing
    //shape per test function: a failed QVERIFY2 aborts the whole
    //function, so sub-cases after the first failure would never run.
    void classBaseArityDiagFiresOnce()
    {
        const auto arityBase = writeTempSource("base_arity_once.n",
            "class Box<T>\n"
            "{\n"
            "    public T value;\n"
            "}\n"
            "class Sub : Box<int, string>\n"
            "{\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto arityBaseOut = compileSource("base_arity_once", arityBase);
        QVERIFY2(!arityBaseOut.first,
            "the arity-mismatched base must fail the build");
        QVERIFY2(countErrorsMentioning(arityBaseOut.second,
                "expects 1 type argument") == 1,
            "the base arity error must report exactly once");
    }

    void classImplementsArityDiagFiresOnce()
    {
        const auto arityImplements = writeTempSource("impl_arity_once.n",
            "interface IPair<T, U>\n"
            "{\n"
            "}\n"
            "class C : IPair<int>\n"
            "{\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto arityImplOut = compileSource("impl_arity_once",
            arityImplements);
        QVERIFY2(!arityImplOut.first,
            "the arity-mismatched implements must fail the build");
        QVERIFY2(countErrorsMentioning(arityImplOut.second,
                "expects 2 type argument") == 1,
            "the implements arity error must report exactly once");
    }

    void classBareGenericImplementsDiagFiresOnce()
    {
        const auto bare = writeTempSource("impl_bare_once.n",
            "interface Wrapper<T>\n"
            "{\n"
            "}\n"
            "class C implements Wrapper\n"
            "{\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto bareOut = compileSource("impl_bare_once", bare);
        QVERIFY2(!bareOut.first,
            "the bare generic implements must fail the build");
        QVERIFY2(countErrorsMentioning(bareOut.second,
                "is a generic declaration") == 1,
            "the bare-generic guard must report exactly once");
    }

    void classStructBaseDiagFiresOnce()
    {
        const auto notClass = writeTempSource("struct_base_once.n",
            "struct S\n"
            "{\n"
            "    public int x;\n"
            "}\n"
            "class C : S\n"
            "{\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto notClassOut = compileSource("struct_base_once", notClass);
        QVERIFY2(!notClassOut.first,
            "a struct base must fail the build");
        QVERIFY2(countErrorsMentioning(notClassOut.second,
                "is not a class type") == 1,
            "the not-a-class base error must report exactly once");
    }

    void classImplementsNonInterfaceDiagFiresOnce()
    {
        const auto notFace = writeTempSource("impl_noniface_once.n",
            "class Imp\n"
            "{\n"
            "}\n"
            "class C implements Imp\n"
            "{\n"
            "}\n"
            "int main() { return 0; }\n");
        const auto notFaceOut = compileSource("impl_noniface_once", notFace);
        QVERIFY2(!notFaceOut.first,
            "a class implements-name must fail the build");
        QVERIFY2(countErrorsMentioning(notFaceOut.second,
                "is not an interface type") == 1,
            "the not-an-interface implements error must report exactly once");
    }

    //Base-class type arguments (class D<T> : Box<T>, class D : Box<int>)
    //landed with 0.13.15: the grammar arms (Task 1) bind through the
    //shared generic-use path, and the closed-form behavior pins live in
    //the generic_base_* e2e family plus the runtime-face tasks of the
    //same version.

    //v0.13.20 Task 2 (spec R6): the instantiation window substitutes
    //OWNER-CLASS leaves only. Box<int>'s echo clone must carry T bound
    //to the substituted argument (not a placeholder anymore) while the
    //method-own R stays its placeholder leaf, re-bound to the same
    //interned node — the owning-table identity the later slot-bit
    //encode reads (OwningTemplateOfPlaceholder).
    void declGenericMethodWindowPreservesOwnType()
    {
        const auto path = writeTempSource(
            "generic_method_window.n",
            "class Box<T> {\n"
            "    public int echo<R>(T t, R r) { return 1; }\n"
            "}\n"
            "int main() {\n"
            "    Box<int> b;\n"
            "    return 0;\n"
            "}\n");
        const auto dir =
            nlang::test::ScratchDir("nlang_generic_decl_tests");
        BuildParams params;
        params.m_SourceFiles.push_back(path);
        params.m_sOutputModule = "generic_method_window";
        params.m_sOutputDir = dir.string();
        params.m_sTempDir = dir.string();
        params.m_sStdLibDir = STDLIB_DIR;
        MemLogger logger;
        ModuleBuilder builder(params, logger);
        bool built = false;
        try { built = builder.BuildArtifacts(); }
        catch (const std::exception&) { built = false; }
        QVERIFY2(built,
            "a generic method on a generic class must build clean "
            "(the method's own parameter binds in its signature and the "
            "owner's T resolves through the method's table)");

        const GenericInstanceRegistry& generics =
            builder.Registry().DeclaredGenerics();
        SnFieldExpr* pTLeaf = nullptr;
        SnFieldExpr* pRLeaf = nullptr;
        generics.ForEachInstance(
            [&](SnClassDecl& inst) {
                if (pRLeaf || inst.Name() != "Box")
                    return;
                for (auto& member : inst.Members())
                    if (member.Kind() == NK_Function
                            && member.Name() == "echo")
                    {
                        auto& fn = static_cast<SnFunction&>(member);
                        for (auto& param : fn.Params())
                        {
                            if (param.Name() == "t" && !pTLeaf)
                                pTLeaf = param.Type();
                            else if (param.Name() == "r")
                                pRLeaf = param.Type();
                        }
                    }
            });
        QVERIFY2(pTLeaf != nullptr && pRLeaf != nullptr,
            "the Box instantiation must carry the echo clone");
        QVERIFY2(pTLeaf->IsResolved()
                && !generics.IsPlaceholder(pTLeaf->Field()),
            "the clone's T leaf must be substituted to the int argument");
        QVERIFY2(pRLeaf->IsResolved()
                && generics.IsPlaceholder(pRLeaf->Field())
                && generics.OwningTemplateOfPlaceholder(pRLeaf->Field())
                    ->Kind() == NK_Function,
            "the clone's R leaf must stay the method-own placeholder "
            "(the window must not substitute a method's own type "
            "parameter)");
    }
};

QTEST_GUILESS_MAIN(TestGenericDecl)
#include "test_generic_decl.moc"
