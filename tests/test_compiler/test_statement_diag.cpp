/*---
    test_statement_diag.cpp — statement-level diagnostic behaviour tests.
    Pins "a local-declaration initializer error is reported exactly
    once": a local-decl decomposes into an AssignStmt inserted into the
    paragraph child list mid-walk and resolved immediately
    (StatementResolverDecls.cpp); the paragraph walk then revisits that
    statement — every exit of Access(SnAssignStmt) marks NF_Resolved,
    and an unflagged error exit would let the revisit resolve it again
    and double-report the diagnostic. Each case asserts the diagnostic's
    occurrence count (not just its presence): the e2e suites only assert
    substring presence and cannot catch double-report regressions.
---*/
#include "test_support/test_scratch.h"
#include <QtTest/QtTest>
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/Logger.h>
#include <nlang/compiler/CastInfo.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace nlang;

namespace {

//Collects error diagnostics in memory (same shape as test_array_property).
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
//inputs (ownership note per test_array_property), so the outcome struct
//owns all three for as long as the caller touches the tree.
struct CompileOutcome
{
    std::unique_ptr<BuildParams> params;
    std::unique_ptr<MemLogger> logger;
    std::unique_ptr<ModuleBuilder> builder;
    bool ok = false;
};

//Compile one source to a fresh temp module (the module name is
//uniquified per call: ModuleManager is process-global and refuses a
//second Create of the same name).
CompileOutcome compileOne(const char* szBody)
{
    static uint32_t runCount = 0;
    const auto dir = nlang::test::ScratchDir("nlang_statement_diag_tests");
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
        "statement_diag_" + std::to_string(++runCount);
    out.params->m_sOutputDir = dir.string();
    out.params->m_sTempDir = dir.string();
    out.logger = std::make_unique<MemLogger>();
    out.builder = std::make_unique<ModuleBuilder>(*out.params, *out.logger);
    try { out.ok = out.builder->BuildArtifacts(); }
    catch (const std::exception&) { out.ok = false; }
    return out;
}

//Errors whose text contains szNeedle — the count IS the assertion.
int countErrorsContaining(const CompileOutcome& out, const char* szNeedle)
{
    int hits = 0;
    for (const auto& text : out.logger->errorsText())
        if (text.find(szNeedle) != std::string::npos)
            ++hits;
    return hits;
}

} //namespace

class TestStatementDiag : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() {
        Runtime::StaticInit();
        TypeCastInfo::StaticInit();   //cast table (0.7.5: no longer inside Runtime::StaticInit)
    }

    //An undefined callee in a local-decl initializer: pre-fix the
    //decomposed AssignStmt was revisited unflagged and "boom" was
    //reported twice.
    void TestLocalInitDiagnosticReportedOnce() {
        auto out = compileOne(
            "int main() {\n"
            "    int x = boom();\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!out.ok);
        QCOMPARE(countErrorsContaining(out, "\"boom\""), 1);
    }

    //func construction-by-name reject (the func batch's visible face of
    //the same double report): the reject fires in Access(SnNewExpr) on
    //the initializer's right side.
    void TestFuncCtorRejectReportedOnce() {
        auto out = compileOne(
            "int main() {\n"
            "    func<int, int> f = func<int, int>();\n"
            "    return f(1);\n"
            "}\n");
        QVERIFY(!out.ok);
        QCOMPARE(countErrorsContaining(
            out, "func types cannot be constructed by name"), 1);
    }

    //Init-list element mismatch: FinishInitListAssign flags the
    //statement resolved on error exits too.
    void TestInitListDiagnosticReportedOnce() {
        auto out = compileOne(
            "int main() {\n"
            "    int[] a = [1, \"x\"];\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!out.ok);
        QCOMPARE(countErrorsContaining(out, "Incompatible type"), 1);
    }

    //0.13.1a Task 3: the spelling probe must stay neutral on comparison
    //shapes — a mis-armed '<' would arrive as OT_TypeLt and die as a
    //syntax error. Each shape compiles clean only under the comparison
    //reading (invariant pins: green before and after the probe landed;
    //the spelling shapes' own failure was watched through the e2e).
    void TestReceiverSpellingParseShapes() {
        //Comparison chain: `<b>` ends before 'c', not '.' or '(' — the
        //comparison reading holds, so the chain parses and its semantic
        //(bool > int) is what gets rejected; a mis-armed probe would
        //surface a "syntax error" instead.
        auto chain = compileOne(
            "int main() {\n"
            "    int a = 1;\n"
            "    int b = 2;\n"
            "    int c = 3;\n"
            "    if (a < b > c) {\n"
            "        return 1;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!chain.ok);
        QCOMPARE(countErrorsContaining(chain, "syntax error"), 0);
        QCOMPARE(countErrorsContaining(chain, "cannot be ordered"), 1);

        //Comparison inside call args: `<b, c>` ends before 'd' — both
        //comparisons reach the bool formals.
        auto callArg = compileOne(
            "bool f(bool p, bool q) {\n"
            "    return p || q;\n"
            "}\n"
            "int main() {\n"
            "    int a = 1;\n"
            "    int b = 2;\n"
            "    int c = 3;\n"
            "    int d = 4;\n"
            "    if (f(a < b, c > d)) {\n"
            "        return 1;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(callArg.ok);
        QVERIFY(callArg.logger->errorsText().empty());

        //Comparison in assignment: `<b>` ends before ';'.
        auto assign = compileOne(
            "int main() {\n"
            "    int a = 1;\n"
            "    int b = 2;\n"
            "    bool x = false;\n"
            "    x = a < b;\n"
            "    if (x) {\n"
            "        return 1;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(assign.ok);
        QVERIFY(assign.logger->errorsText().empty());

        //The spelling shape inside call args — the probe arms ('('
        //terminator) and the constructor arm parses it; the formal takes
        //the matching instantiation so the call type-checks.
        auto spellingArg = compileOne(
            "class Hold<U> {\n"
            "    public U held;\n"
            "    public Hold(U v) { held = v; }\n"
            "}\n"
            "int g(Hold<int> v) {\n"
            "    return v.held;\n"
            "}\n"
            "int main() {\n"
            "    return g(Hold<int>(5));\n"
            "}\n");
        QVERIFY(spellingArg.ok);
        QVERIFY(spellingArg.logger->errorsText().empty());

        //The spelling shape on a static member call — full dispatch to
        //the synthetic instantiation's method table.
        auto spellingMember = compileOne(
            "class Pair<K, V> {\n"
            "    public static string sig() {\n"
            "        return typeName(K) + \",\" + typeName(V);\n"
            "    }\n"
            "}\n"
            "int main() {\n"
            "    if (Pair<int, string>.sig() != \"int,string\") {\n"
            "        return 3;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(spellingMember.ok);
        QVERIFY(spellingMember.logger->errorsText().empty());
    }

    //M-1: a generic head with a sized-allocation suffix —
    //"Box<int>[2]" is a sized allocation, not a comparison chain. The
    //pre-fix probe dis-arms '<' on '[' (not in the successor set), so
    //the shape parses as comparisons and dies at the array-comparison
    //gate ("array values support identity comparison only").
    void TestGenericReceiverSizedAllocationParses() {
        auto sized = compileOne(
            "class Box<T> {\n"
            "    public T v;\n"
            "    public Box(T x) { v = x; }\n"
            "}\n"
            "int main() {\n"
            "    Box<int>[] a = Box<int>[2];\n"
            "    a[0] = Box<int>(1);\n"
            "    a[0].v = 1;\n"
            "    return a[0].v;\n"
            "}\n");
        QVERIFY(sized.ok);

        //The rank-2 creation spelling rides the same arm — the comma
        //dimension list is the creation twin T[2, 3].
        auto multiRank = compileOne(
            "class Box<T> {\n"
            "    public T v;\n"
            "    public Box(T x) { v = x; }\n"
            "}\n"
            "int main() {\n"
            "    Box<int>[,] b = Box<int>[1, 1];\n"
            "    b[0, 0] = Box<int>(1);\n"
            "    b[0, 0].v = 1;\n"
            "    return b[0, 0].v;\n"
            "}\n");
        QVERIFY(multiRank.ok);

        //The allocation result also supports an immediate subscript.
        auto chained = compileOne(
            "class Box<T> { public T v; }\n"
            "int main() {\n"
            "    Box<int> first = Box<int>[2][0];\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(chained.ok);

        //Ambiguity pin: `a < b > [1]` takes the type-argument reading
        //(C# §6.2.5 keeps '[' a type-argument successor) — the receiver
        //arms admit '[', so the shape is a subscript on a non-generic
        //receiver and the RESOLVER rejects it; the comparison reading's
        //right side is an array literal the array-comparison gate
        //rejects anyway, so the type-argument reading is the only
        //meaningful reduction. Pin the reject is the semantic
        //not-a-generic diagnosis, not the comparison-gate wording and
        //not a syntax error.
        auto ambiguity = compileOne(
            "int main() {\n"
            "    int a = 1;\n"
            "    int b = 2;\n"
            "    int x = a < b > [1];\n"
            "    return x;\n"
            "}\n");
        QVERIFY(!ambiguity.ok);
        QCOMPARE(countErrorsContaining(ambiguity, "syntax error"), 0);
        QCOMPARE(countErrorsContaining(
                     ambiguity, "resolves to a value, not a generic type"), 1);
    }

    //v0.13.13a D-3: a call on a non-function value is a value call the
    //resolver rejects with the typed not-callable diagnosis — wording
    //pinned verbatim, statement position (the postfix-call statement
    //arm makes the spelling legal at parse level; the resolver owns the
    //rejection). Exactly one report per bad call: the double-report
    //discipline this file exists for.
    void TestValueCallNotCallable() {
        auto intCall = compileOne(
            "int main() {\n"
            "    1(2);\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!intCall.ok);
        QCOMPARE(countErrorsContaining(intCall,
            "expression of type \"Int32\" is not callable; a call "
            "requires a function-typed value."), 1);

        auto strCall = compileOne(
            "int main() {\n"
            "    \"s\"(1);\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!strCall.ok);
        QCOMPARE(countErrorsContaining(strCall,
            "expression of type \"String\" is not callable; a call "
            "requires a function-typed value."), 1);

        //Class-typed callee: the second postfix leg on a constructor
        //call rides the same resolver gate. The type-name slot renders
        //the declaration's ToString() form with its kind prefix,
        //"class Cfg" — the same quoting convention that prints "Int32"
        //above (a distinct EvalDataType input from the primitive
        //handles; wording pinned from the measured ncc diagnostic).
        auto classCall = compileOne(
            "class Cfg {\n"
            "    public int v;\n"
            "    public Cfg(int p) { v = p; }\n"
            "}\n"
            "int main() {\n"
            "    Cfg(1)(2);\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!classCall.ok);
        QCOMPARE(countErrorsContaining(classCall,
            "expression of type \"class Cfg\" is not callable; a call "
            "requires a function-typed value."), 1);

        //A void-valued callee (the established nullptr-EvalDataType
        //convention) reports the type name "void".
        auto voidCall = compileOne(
            "void h(int p) {\n"
            "}\n"
            "int main() {\n"
            "    func<void, int> vf = h;\n"
            "    vf(1)(2);\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!voidCall.ok);
        QCOMPARE(countErrorsContaining(voidCall,
            "expression of type \"void\" is not callable; a call "
            "requires a function-typed value."), 1);
    }

    //v0.13.23 Task 3: catch alternative list — a repeated arm is dead
    //weight (dispatch takes the first match), so the later copy is a
    //compile error naming it.
    void TestCatchDuplicateAlternativeNamed() {
        auto out = compileOne(
            "const class ExA : Exception {\n"
            "    public ExA(string m) { super(m); }\n"
            "}\n"
            "int main() {\n"
            "    try {\n"
            "        throw ExA(\"x\");\n"
            "    } catch (ExA | ExA e) {\n"
            "        return 0;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!out.ok);
        QCOMPARE(countErrorsContaining(
            out, "duplicate catch alternative \"ExA\""), 1);
    }

    //v0.13.23 Task 3: an arm already covered by an earlier alternative
    //can never be selected — the later arm is a compile error naming
    //it. The reverse order (specific first) is the legal shape and
    //must stay clean: dispatch still lets the base arm catch the rest.
    void TestCatchRedundantSubtypeAlternativeNamed() {
        auto redundant = compileOne(
            "const class ExB : Exception {\n"
            "    public ExB(string m) { super(m); }\n"
            "}\n"
            "const class ExD : ExB {\n"
            "    public ExD(string m) { super(m); }\n"
            "}\n"
            "int main() {\n"
            "    try {\n"
            "        throw ExD(\"x\");\n"
            "    } catch (ExB | ExD e) {\n"
            "        return 0;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!redundant.ok);
        QCOMPARE(countErrorsContaining(redundant,
            "catch alternative \"ExD\" is unreachable after \"ExB\""), 1);

        auto ordered = compileOne(
            "const class ExB : Exception {\n"
            "    public ExB(string m) { super(m); }\n"
            "}\n"
            "const class ExD : ExB {\n"
            "    public ExD(string m) { super(m); }\n"
            "}\n"
            "int main() {\n"
            "    try {\n"
            "        throw ExD(\"x\");\n"
            "    } catch (ExD | ExB e) {\n"
            "        return 0;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(ordered.ok);
        QCOMPARE(countErrorsContaining(ordered,
            "is unreachable after"), 0);
    }

    //v0.13.23 Task 3 D-5: with several alternatives the catch variable
    //binds the least common ancestor (capped at Exception): members of
    //the common face resolve, a member unique to one alternative does
    //not (explicit `e as Sub` is the escape hatch).
    void TestCatchAlternativesBindCommonAncestor() {
        auto uniqueMember = compileOne(
            "const class ExA : Exception {\n"
            "    public int onlyA;\n"
            "    public ExA(string m) { super(m); onlyA = 1; }\n"
            "}\n"
            "const class ExB2 : Exception {\n"
            "    public ExB2(string m) { super(m); }\n"
            "}\n"
            "int main() {\n"
            "    try {\n"
            "        throw ExA(\"x\");\n"
            "    } catch (ExA | ExB2 e) {\n"
            "        e.onlyA = 2;\n"
            "        return 0;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!uniqueMember.ok);
        QCOMPARE(countErrorsContaining(
            uniqueMember, "Cannot resolve the field: onlyA"), 1);

        auto commonFace = compileOne(
            "const class ExA : Exception {\n"
            "    public ExA(string m) { super(m); }\n"
            "}\n"
            "const class ExB2 : Exception {\n"
            "    public ExB2(string m) { super(m); }\n"
            "}\n"
            "int main() {\n"
            "    try {\n"
            "        throw ExA(\"x\");\n"
            "    } catch (ExA | ExB2 e) {\n"
            "        string m = e.message;\n"
            "        return m.length();\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(commonFace.ok);
        QVERIFY(commonFace.logger->errorsText().empty());
    }

    //v0.13.23 Task 3: the `when` filter is a condition — the same
    //strict-bool gate as if/while/do-while/assert (CheckBoolCondition
    //wording family; the "if" carrier wording was measured live).
    void TestWhenFilterConditionMustBeBool() {
        auto out = compileOne(
            "int main() {\n"
            "    try {\n"
            "        throw Exception(\"x\");\n"
            "    } catch (Exception e) when (1) {\n"
            "        return 0;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!out.ok);
        //The wording is the if/while condition family's verbatim shape
        //(CheckBoolCondition): the type name is EvalDataType::ToString,
        //which spells the int literal row as "Int32" (probed via ncc on
        //"if (1)").
        QCOMPARE(countErrorsContaining(
            out, "when filter condition must be bool, not \"Int32\"."), 1);
    }

    //v0.13.24 merge (C3): catch by CLOSED instantiation is admitted
    //(spec D-8 via the merged RejectGenericCatchType — only arms with
    //an OPEN type-parameter leaf still reject). The v0.13.23 per-arm
    //wording this test used to pin ("cannot be a generic instantiation"
    //x2) described the pre-P1-4 resolver; with P1-4 delivered and
    //merged, both arms of Box<int>|Box<long> pass the generic gate and
    //take the Exception-subclass diagnosis instead (the per-arm
    //wording is what still pins here).
    void TestCatchAlternativeGenericInstantiationRejectedPerArm() {
        auto out = compileOne(
            "class Box<T> {\n"
            "    public Box() {\n"
            "    }\n"
            "}\n"
            "int main() {\n"
            "    try {\n"
            "        throw Exception(\"x\");\n"
            "    } catch (Box<int> | Box<long> e) {\n"
            "        return 0;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!out.ok);
        QCOMPARE(countErrorsContaining(
            out, "cannot be a generic instantiation"), 0);
        QCOMPARE(countErrorsContaining(
            out, "must be Exception or a subclass"), 2);
        //The open-leaf shape still rejects, naming its arm (the
        //canonical corpus is err_catch_openleaf_still_rejected.n).
        auto open = compileOne(
            "const class Boxed<T> : Exception {\n"
            "    public Boxed() { super(\"b\"); }\n"
            "}\n"
            "class Holder<U> {\n"
            "    public Holder() { }\n"
            "    public int probe() {\n"
            "        try { throw Exception(\"x\"); }\n"
            "        catch (Boxed<U> e) { return 1; }\n"
            "        return 0;\n"
            "    }\n"
            "}\n"
            "int main() { return 0; }\n");
        QVERIFY(!open.ok);
        QCOMPARE(countErrorsContaining(
            open, "cannot contain a type parameter"), 1);
    }

    //v0.13.23 Task 3: the Exception-subclass gate is per-arm too — a
    //non-Exception alternative is rejected by name while the valid arm
    //stays accepted.
    void TestCatchNonExceptionAlternativeNamed() {
        auto out = compileOne(
            "class Plain {\n"
            "    public int v;\n"
            "    public Plain() { v = 0; }\n"
            "}\n"
            "int main() {\n"
            "    try {\n"
            "        throw Exception(\"x\");\n"
            "    } catch (Exception | Plain e) {\n"
            "        return 0;\n"
            "    }\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!out.ok);
        QCOMPARE(countErrorsContaining(out,
            "catch alternative \"Plain\" must be Exception or a "
            "subclass."), 1);
    }

    //v0.13.23 Task 3: a defer statement resolves its operand through
    //the ordinary call channel — an unknown callee arrives as the same
    //named diagnostic a plain call statement gets (pre-fix the defer
    //node was an unhandled no-op for the resolver and the operand was
    //never resolved).
    void TestDeferOperandResolvedAsCall() {
        auto out = compileOne(
            "int main() {\n"
            "    defer boom();\n"
            "    return 0;\n"
            "}\n");
        QVERIFY(!out.ok);
        //The resolver's named unknown-callee diagnostic — the same
        //wording a plain call statement produces — not just the callee
        //name (any error quoting "boom" would satisfy a looser pin).
        QCOMPARE(countErrorsContaining(out,
            "The function \"boom\" does not exist or is not "
            "accessible."), 1);
    }
};

QTEST_GUILESS_MAIN(TestStatementDiag)
#include "test_statement_diag.moc"
