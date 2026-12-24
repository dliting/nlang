/*---
test_array_property.cpp - array-valued type property unit tests.

In-process ModuleBuilder coverage of the array redesign B property:
IsArrayValued() is stamped at resolver binding tails from the declared
or bound type, so each expression SHAPE below (identifier, member
field, creation subscript, array-returning call, container element
read, container subscript, plain array subscript) carries the property that
the old shape-inference predicate computed post hoc.
---*/
#include "test_support/test_scratch.h"
#include <QtTest/QtTest>
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/Logger.h>
#include <nlang/compiler/CastInfo.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SyntaxNode.h>
#include <nlang/core/CompiledModule.h>
//Internal header: ModuleLoader is opaque in the public API (same pattern
//as test_module_import; the src/vm include dir is on this target).
#include <nlang/core/ModuleLoader.h>
#include "NcuLoader.h"
#include "NcuLinker.h"
#include "VmExecutor.h"
#ifndef Q_MOC_RUN
#include <filesystem>
#endif
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

using namespace nlang;

namespace {

//Collects error diagnostics in memory (same shape as test_module_import).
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

//ModuleBuilder/BuildEnvironment hold REFERENCES to their constructor
//inputs (same ownership note as test_module_import), so the outcome
//struct owns all three for as long as the caller touches the tree.
struct CompileOutcome
{
    std::unique_ptr<BuildParams> params;
    std::unique_ptr<MemLogger> logger;
    std::unique_ptr<ModuleBuilder> builder;
    bool ok = false;
};

//Compile one source; ok=false means infrastructure or resolution
//failure (callers QVERIFY the outcome before touching the tree).
//ModuleManager is process-global and refuses a second Create of the
//same module name (see test_module_import), so the output module name
//is uniquified per call.
CompileOutcome compileOne(const char* szBody)
{
    static uint32_t runCount = 0;
    const auto dir = nlang::test::ScratchDir("nlang_array_property_tests");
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
        "array_property_" + std::to_string(++runCount);
    out.params->m_sOutputDir = dir.string();
    out.params->m_sTempDir = dir.string();
    out.params->m_sStdLibDir = STDLIB_DIR;
    out.logger = std::make_unique<MemLogger>();
    out.builder = std::make_unique<ModuleBuilder>(*out.params, *out.logger);
    //BuildArtifacts (production path): writes the entry-unit .ncu the
    //execute paths below load — BuildUnitImages writes nothing, so a
    //load-after-build would silently pick up a stale temp-dir module.
    try { out.ok = out.builder->BuildArtifacts(); }
    catch (const std::exception&) { out.ok = false; }
    return out;
}

//Collect resolved expressions of a node kind, optionally filtered by
//ToString() (szName == nullptr matches every node of the kind). Whole-
//tree walk via Children()'s const iterators (containment invariant:
//every child is reachable through Children()); pre-order, so document
//order of the source is preserved in the result.
std::vector<SnExpression*> collectByKind(const SnNamespace& root,
    NodeKind kind, const char* szName)
{
    std::vector<SnExpression*> found;
    std::function<void(const SyntaxNode&)> walk =
        [&](const SyntaxNode& node) {
            if (node.Kind() == kind
                && (szName == nullptr
                    || node.ToString() == szName))
                found.push_back(const_cast<SnExpression*>(
                    static_cast<const SnExpression*>(&node)));
            const auto& children = node.Children();
            for (auto it = children.cbegin(); it != children.cend(); ++it)
            {
                //Children() yields const Node&; every node below the
                //tree root is a SyntaxNode in practice (same assumption
                //as ModuleBuilder's tree sweep).
                walk(static_cast<const SyntaxNode&>(*it));
            }
        };
    walk(root);
    return found;
}

} //namespace

class TestArrayProperty : public QObject
{
    Q_OBJECT
private slots:
    //Runtime tables (IdString etc.) must exist before any Build().
    void initTestCase() {
        Runtime::StaticInit();
        TypeCastInfo::StaticInit();   //cast table (0.7.5: no longer inside Runtime::StaticInit)
    }

    void identifierAndMemberShapes();
    void valueShapes();
    void structFieldKindStoredAsArray();
    void writeStructArrayFieldSerializes();
    void genericCastAfterHostCompile();
    void genericSerializeAfterHostCompile();
};

void TestArrayProperty::identifierAndMemberShapes()
{
    auto out = compileOne(
        "struct S { int[] f; }\n"
        "int main() {\n"
        "    int[] a = int[2];\n"
        "    S s;\n"
        "    int[] t = s.f;\n"
        "    int n = a.length();\n"
        "    return n;\n"
        "}\n");
    QVERIFY(out.ok);
    const auto& root = out.builder->TreeRootView();
    //lvalue shapes: array-valued
    auto ids = collectByKind(root, NK_IdentifierExpr, "a");
    QVERIFY(!ids.empty());
    QVERIFY(ids[0]->IsArrayValued());
    //non-array identifier: property false
    auto ns = collectByKind(root, NK_IdentifierExpr, "n");
    QVERIFY(!ns.empty());
    QVERIFY(!ns[0]->IsArrayValued());
    //member field lvalue: array-valued (s.f)
    auto members = collectByKind(root, NK_MemberExpr, "s.f");
    QVERIFY(!members.empty());
    QVERIFY(members[0]->IsArrayValued());
}

void TestArrayProperty::valueShapes()
{
    auto out = compileOne(
        "int[] mk() { return int[3]; }\n"
        "int main() {\n"
        "    int[] a = int[3];\n"
        "    int x = a[0] + mk()[0];\n"
        "    List<int[]> li = {};\n"
        "    li.add(int[1]);\n"
        "    int[] e = li.get(0);\n"
        "    int[] e2 = li[0];\n"
        "    return e.length() + e2.length() + x;\n"
        "}\n");
    QVERIFY(out.ok);
    const auto& root = out.builder->TreeRootView();
    //0.9.0: creation is spelled `int[n]` / `Foo[n]`, so the node is a
    //subscript with NewArrayElem() set (the index child doubles as the
    //size) — ToString() stays the constant "subscript". The source has
    //six subscripts in pre-order: three creations (mk's body, main's
    //decl, li.add's argument) then three reads (a[0], mk()[0], the
    //container sugar li[0]).
    auto subs = collectByKind(root, NK_SubscriptExpr, nullptr);
    QVERIFY(subs.size() == 6);
    int nCreation = 0;
    for (auto* pSub : subs)
    {
        auto* pCreation = static_cast<SnSubscriptExpr*>(pSub);
        if (!pCreation->NewArrayElem())
            continue;
        ++nCreation;
        //creation expressions are always array-valued
        QVERIFY(pCreation->IsArrayValued());
    }
    QVERIFY(nCreation == 3);
    //plain-array subscript yields the element type: false (the two
    //creations ahead of these in pre-order were checked above)
    QVERIFY(!static_cast<SnSubscriptExpr*>(subs[2])->IsArrayValued());
    QVERIFY(!static_cast<SnSubscriptExpr*>(subs[3])->IsArrayValued());
    //container sugar li[0] is array-valued
    QVERIFY(static_cast<SnSubscriptExpr*>(subs[5])->IsArrayValued());
    //array-returning call mk() is array-valued (the source's only bare
    //array-valued invoke; li.add rides the member shape, not this arm).
    auto mks = collectByKind(root, NK_InvokeExpr, "mk()");
    QVERIFY(!mks.empty());
    QVERIFY(mks[0]->IsArrayValued());
    //container element read l.get(0) on List<int[]>: array-valued
    auto gets = collectByKind(root, NK_MemberExpr, "li.get(0)");
    QVERIFY(!gets.empty());
    QVERIFY(gets[0]->IsArrayValued());
}

//Array redesign B Task 5: the compiled struct table must file an
//`int[]` field as RTK_Array. Registration derived the kind from
//EvalDataType(), which for array types returns the ELEMENT type, so
//the .ncu recorded RTK_Int32 — the silent-corruption family
//(writeStruct serialized the handle as 4 opaque bytes).
void TestArrayProperty::structFieldKindStoredAsArray()
{
    auto out = compileOne(
        "struct S { int[] f; int g; }\n"
        "int main() { S s; return s.g; }\n");
    QVERIFY(out.ok);
    //fieldTypeKinds is a .ncu-borne fact: read the built module back
    //through ModuleLoader (static, throws on failure — same pattern as
    //test_module_import's execute path).
    const auto ncu = std::filesystem::path(out.params->m_sOutputDir)
        / (out.params->m_sOutputModule + ".ncu");
    CompiledModule mod;
    bool loaded = false;
    try {
        mod = ModuleLoader::Load(ncu.string());
        loaded = true;
    } catch (const std::exception&) {}
    QVERIFY(loaded);
    int structIdx = -1;
    //Phase 5: the table key is package-qualified — main.n in the project
    //root is package "main", so the struct is keyed "main.S".
    for (size_t i = 0; i < mod.structs.size(); ++i)
        if (mod.structs[i].name == "main.S") { structIdx = (int)i; break; }
    QVERIFY(structIdx >= 0);
    const auto& cs = mod.structs[structIdx];
    QCOMPARE(int(cs.fieldTypeKinds[0]), int(RTK_Array));   //int[] f
    QCOMPARE(int(cs.fieldTypeKinds[1]), int(RTK_Int32));   //int g
}

//With the field kind fixed, SerializeStructFields reaches its dormant
//RTK_Array arm: writeStruct must throw the NAMED error instead of
//silently serializing the array handle as 4 opaque bytes. The e2e
//manifest can only pin the exit code (its substring column matches
//stdout), so the message text is pinned here.
//v0.12.7 Task 13: array fields serialize (the old rejection arm is
//gone); the value round trip itself is pinned by the
//array_serialize_roundtrip e2e fixture.
void TestArrayProperty::writeStructArrayFieldSerializes()
{
    auto out = compileOne(
        "import io;\n"
        "struct S { int[] f; }\n"
        "int main() {\n"
        "    S s;\n"
        "    ByteStream bs = ByteStream();\n"
        "    bs.writeStruct(s);\n"
        "    return 0;\n"
        "}\n");
    QVERIFY(out.ok);
    const auto ncu = std::filesystem::path(out.params->m_sOutputDir)
        / (out.params->m_sOutputModule + ".ncu");
    std::string errorText;
    try {
        //The program imports io (the stream classes are io-declared
        //builtins), so the entry .ncu is not self-contained: load the
        //closure with the test stdlib on the search path, link, then
        //execute — the channel nvm itself runs.
        NcuLoader::Options loaderOpts;
        loaderOpts.searchDirs = {out.params->m_sOutputDir, STDLIB_DIR};
        NcuLoader::Result loaded =
            NcuLoader::LoadClosure(ncu.string(), loaderOpts);
        CompiledModule mod = NcuLinker::Link(std::move(loaded.units),
            loaded.entryKey);
        VmExecutor executor;
        executor.Execute(mod);
    } catch (const std::exception& e) {
        errorText = e.what();
    }
    QVERIFY(errorText.empty());
}

//0.13.1c closeout: the descriptor intern pool is a process global the
//hosted paths share — a host that compiles and then executes in ONE
//process (ncc compile+run, this test process) must not let the
//compile-phase interning leak into the run. The generic as-cast walks
//the super chain through the descriptor's argument rowRef; a stale
//compile-phase rowRef indexes the wrong row of the LINKED module and
//rejects a correct cast (e2e twin: generic_as_type_param).
void TestArrayProperty::genericCastAfterHostCompile()
{
    auto out = compileOne(
        "class Animal {\n"
        "    public virtual int legs() { return 4; }\n"
        "}\n"
        "class Dog : Animal {\n"
        "    public override int legs() { return 2; }\n"
        "}\n"
        "class Caster<T> {\n"
        "    public T f;\n"
        "    public Caster(T v) { f = v; }\n"
        "    public void keep(Object o) { f = o as T; }\n"
        "    public bool isF(T other) { return f == other; }\n"
        "}\n"
        "int main() {\n"
        "    Caster<Animal> c = Caster(Animal());\n"
        "    Dog d = Dog();\n"
        "    c.keep(d);\n"
        "    if (!c.isF(d)) { return 1; }\n"
        "    return 0;\n"
        "}\n");
    QVERIFY(out.ok);
    const auto ncu = std::filesystem::path(out.params->m_sOutputDir)
        / (out.params->m_sOutputModule + ".ncu");
    std::string errorText;
    int exitCode = -1;
    try {
        NcuLoader::Options loaderOpts;
        loaderOpts.searchDirs = {out.params->m_sOutputDir, STDLIB_DIR};
        NcuLoader::Result loaded =
            NcuLoader::LoadClosure(ncu.string(), loaderOpts);
        CompiledModule mod = NcuLinker::Link(std::move(loaded.units),
            loaded.entryKey);
        VmExecutor executor;
        exitCode = executor.Execute(mod);
    } catch (const std::exception& e) {
        errorText = e.what();
    }
    QVERIFY(errorText.empty());
    QCOMPARE(exitCode, 0);
}

//The serialize twin: instantiation descriptors ride the object graph
//(e2e twin: generic_serialize_roundtrip). Under a stale compile-phase
//pool entry the serialize dispatch reads a wrong-row rowRef — the
//observed shape was a host crash, not a clean error.
void TestArrayProperty::genericSerializeAfterHostCompile()
{
    auto out = compileOne(
        "import io;\n"
        "class Cell<T> {\n"
        "    public T a;\n"
        "    public Cell(T a) { this.a = a; }\n"
        "    public string tag() { return \"v=\" + a; }\n"
        "}\n"
        "int main() {\n"
        "    int acc = 0;\n"
        "    ByteStream bs = ByteStream();\n"
        "    Cell<int> ci = Cell(3);\n"
        "    bs.writeObject(ci);\n"
        "    bs.reset();\n"
        "    Object o1 = bs.readObject(\"Cell\");\n"
        "    Cell<int> back1 = o1 as Cell<int>;\n"
        "    if (back1.tag() == \"v=3\") { acc = acc + 1; }\n"
        "    if (acc != 1) { return 1; }\n"
        "    return 0;\n"
        "}\n");
    QVERIFY(out.ok);
    const auto ncu = std::filesystem::path(out.params->m_sOutputDir)
        / (out.params->m_sOutputModule + ".ncu");
    std::string errorText;
    int exitCode = -1;
    try {
        NcuLoader::Options loaderOpts;
        loaderOpts.searchDirs = {out.params->m_sOutputDir, STDLIB_DIR};
        NcuLoader::Result loaded =
            NcuLoader::LoadClosure(ncu.string(), loaderOpts);
        CompiledModule mod = NcuLinker::Link(std::move(loaded.units),
            loaded.entryKey);
        VmExecutor executor;
        exitCode = executor.Execute(mod);
    } catch (const std::exception& e) {
        errorText = e.what();
    }
    QVERIFY(errorText.empty());
    QCOMPARE(exitCode, 0);
}

QTEST_GUILESS_MAIN(TestArrayProperty)
#include "test_array_property.moc"
