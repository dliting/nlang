/*---
    test_exception_grammar.cpp — v0.13.23 exception-surface grammar tests.
    Pins the parse-only shapes of the two new constructs: the `defer`
    statement (SnDeferStmt wrapping a call) and the extended catch clause
    (`catch (A | B e) when (filter) body` — alternative type list plus
    optional filter). Reverse cases pin the named diagnostics: a bare
    value or member after `defer` reports "only a call can be deferred.",
    a hard-reserved word used as an identifier reports the generic
    syntax error at the keyword's own column.
    Parse only — the resolver/validation arms and codegen land in
    Tasks 3-4; script-mode units keep the statements directly on the
    ScriptParagraph (nlang.y CompileUnit action), so the AST walk stays
    shallow.
---*/
#include "nlang/compiler/SnExpressions.h"
#include "nlang/compiler/SnStatements.h"
#include "nlang/compiler/ScriptParser.h"
#include "nlang/compiler/ScriptLocation.h"
#include "nlang/compiler/BuildEnvironment.h"
#include "nlang/compiler/Logger.h"
#include "nlang/compiler/TranslationUnit.h"
#include "nlang/compiler/SyntaxTree.h"
#include "nlang/runtime/Runtime.h"
#include "nlang/compiler/CastInfo.h"
#include "nlang/runtime/RnData.h"
#include "nlang/runtime/Module.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

//One full-unit script-mode parse; errors() carries the collected
//diagnostics, paragraph() the parsed statement list on success (owned
//by the unit, alive for as long as the outcome lives).
struct ScriptParse
{
    std::unique_ptr<nlang::BuildParams> params;
    std::unique_ptr<nlang::ListCompileLogger> logger;
    std::unique_ptr<nlang::BuildEnvironment> env;
    std::unique_ptr<nlang::Module> upModule;
    std::unique_ptr<nlang::TranslationUnit> upUnit;
    bool ok = false;
    std::vector<std::string> errors;
    nlang::SnParagraph *paragraph = nullptr;
};

static ScriptParse ParseScript(const char *zSource)
{
    static int s_nSeq = 0;
    ScriptParse sp;
    //ModuleManager is process-global and refuses a re-create of a live
    //name; the sequence keeps one process's many parses apart.
    const std::string name =
        "__exception_grammar_test_" + std::to_string(++s_nSeq);
    sp.params.reset(new nlang::BuildParams());
    sp.logger.reset(new nlang::ListCompileLogger());
    //BuildEnvironment holds references to its constructor inputs, so
    //params/logger are created first and destroyed last.
    sp.env.reset(new nlang::BuildEnvironment(*sp.params, *sp.logger));
    std::unique_ptr<nlang::Module> upModule(
        nlang::ModuleManager::CreateUnregistered(name));
    if (!upModule)
    {
        sp.errors.push_back("CreateUnregistered failed");
        return sp;
    }
    nlang::Module *pScratchModule = upModule.get();
    sp.env->OwnModule(std::move(upModule));
    sp.env->CurrModule(*pScratchModule);
    sp.upUnit.reset(new nlang::TranslationUnit(name + ".n"));
    nlang::ScriptParser parser(*sp.env);
    sp.ok = parser.ParseUnit(*sp.upUnit, false, zSource) && !sp.env->HasError();
    for (auto it = sp.logger->cbegin(); it != sp.logger->cend(); ++it)
        sp.errors.push_back((*it)->FullMessage());
    sp.paragraph = sp.upUnit->ScriptParagraph();
    return sp;
}

static bool AnyErrorMentions(const ScriptParse &sp, const char *zNeedle)
{
    for (const auto &msg : sp.errors)
    {
        if (msg.find(zNeedle) != std::string::npos)
            return true;
    }
    return false;
}

//The single top-level statement of a cleanly parsed script. The
//statement list is an iterator view (MutableChildNodeList), so the
//count and the sole element come from one walk.
static nlang::SnStatement *OnlyStmt(ScriptParse &sp)
{
    if (!sp.ok || !sp.paragraph)
        return nullptr;
    nlang::SnStatement *pOnly = nullptr;
    int n = 0;
    for (auto &stmt : sp.paragraph->Statements())
    {
        pOnly = &stmt;
        ++n;
    }
    return n == 1 ? pOnly : nullptr;
}

//defer f(); — SnDeferStmt wrapping the named-call expression, and the
//call is its one and only child (dual-storage invariant).
static void TestDeferNamedCall()
{
    ScriptParse sp = ParseScript("defer f();");
    CHECK(sp.ok);
    nlang::SnStatement *pStmt = OnlyStmt(sp);
    CHECK(pStmt != nullptr);
    if (!pStmt)
        return;
    CHECK(pStmt->Kind() == nlang::NK_DeferStmt);
    if (pStmt->Kind() != nlang::NK_DeferStmt)
        return;
    auto *pDefer = static_cast<nlang::SnDeferStmt *>(pStmt);
    CHECK(pDefer->Call() != nullptr);
    if (!pDefer->Call())
        return;
    CHECK(pDefer->Call()->Kind() == nlang::NK_InvokeExpr);
    CHECK(pDefer->Children().find(pDefer->Call())
        != pDefer->Children().end());
    CHECK(pDefer->Call()->Parent() == pDefer);
}

//defer obj.m(1); — the member-call shape arrives as a MemberExpr node
//wrapping the inner `m(1)` InvokeExpr (the member-with-args arm, not
//the postfix Expression '(' arm).
static void TestDeferMemberCall()
{
    ScriptParse sp = ParseScript("defer obj.m(1);");
    CHECK(sp.ok);
    nlang::SnStatement *pStmt = OnlyStmt(sp);
    CHECK(pStmt != nullptr);
    if (!pStmt || pStmt->Kind() != nlang::NK_DeferStmt)
    {
        if (pStmt)
            std::printf("  (kind %d, ok %d)\n", (int)pStmt->Kind(), (int)sp.ok);
        return;
    }
    auto *pDefer = static_cast<nlang::SnDeferStmt *>(pStmt);
    CHECK(pDefer->Call() != nullptr);
    CHECK(pDefer->Call() && pDefer->Call()->Kind() == nlang::NK_MemberExpr);
}

//defer (() -> { a(); b(); })(); — a call on a lambda value defers too:
//the value-expression call suffix is an NK_InvokeExpr.
static void TestDeferLambdaCall()
{
    ScriptParse sp = ParseScript("defer (() -> { a(); b(); })();");
    CHECK(sp.ok);
    nlang::SnStatement *pStmt = OnlyStmt(sp);
    CHECK(pStmt != nullptr);
    if (!pStmt || pStmt->Kind() != nlang::NK_DeferStmt)
        return;
    auto *pDefer = static_cast<nlang::SnDeferStmt *>(pStmt);
    CHECK(pDefer->Call() != nullptr);
    CHECK(pDefer->Call() && pDefer->Call()->Kind() == nlang::NK_InvokeExpr);
}

//Rejections: `defer x = 1;` is a syntax error (assignment is not an
//expression); `defer 3;` and `defer obj.field;` parse to the defer arm
//but fail its call gate with the named diagnosis.
static void TestDeferRejections()
{
    ScriptParse spAssign = ParseScript("defer x = 1;");
    CHECK(!spAssign.ok);
    CHECK(AnyErrorMentions(spAssign, "Invalid statement."));

    ScriptParse spValue = ParseScript("defer 3;");
    CHECK(!spValue.ok);
    CHECK(AnyErrorMentions(spValue, "only a call can be deferred."));

    ScriptParse spMember = ParseScript("defer obj.field;");
    CHECK(!spMember.ok);
    CHECK(AnyErrorMentions(spMember, "only a call can be deferred."));
}

//defer identity<int>(7); — the generic-receiver spelling (spec D-2):
//the Expression channel parses it as the constructor-shape SnNewExpr
//with the QualifiedGenericReceiver span-text stamp, and the gate takes
//it as a deferrable call.
static void TestDeferGenericReceiver()
{
    ScriptParse sp = ParseScript("defer identity<int>(7);");
    CHECK(sp.ok);
    nlang::SnStatement *pStmt = OnlyStmt(sp);
    CHECK(pStmt != nullptr);
    if (!pStmt || pStmt->Kind() != nlang::NK_DeferStmt)
        return;
    auto *pDefer = static_cast<nlang::SnDeferStmt *>(pStmt);
    CHECK(pDefer->Call() != nullptr);
    if (pDefer->Call())
        CHECK(pDefer->Call()->Kind() == nlang::NK_NewExpr);
}

//`int when = 1;` — the hard reserved word in a declarator position:
//the syntax error fires at the keyword's own column (the report
//identifies the reserved word by location).
static void TestReservedWordOccupancy()
{
    ScriptParse sp = ParseScript("int when = 1;");
    CHECK(!sp.ok);
    CHECK(AnyErrorMentions(sp, "line 1, char 5): Error: syntax error"));
    CHECK(AnyErrorMentions(sp, "Invalid statement."));
}

//catch (A | B e) when (e.message() == "x") { h(); } — the alternative
//type list keeps both type nodes in declaration order, the filter rides
//the clause, and the body stays a regular child.
static void TestCatchAlternativesWithFilter()
{
    ScriptParse sp = ParseScript(
        "try { g(); } catch (A | B e) when (e.message() == \"x\") { h(); }");
    CHECK(sp.ok);
    nlang::SnStatement *pStmt = OnlyStmt(sp);
    CHECK(pStmt != nullptr);
    if (!pStmt || pStmt->Kind() != nlang::NK_TryStmt)
        return;
    auto *pTry = static_cast<nlang::SnTryStmt *>(pStmt);
    CHECK(pTry->Catches().size() == 1);
    if (pTry->Catches().size() != 1)
        return;
    nlang::SnCatchClause *pClause = pTry->Catches()[0];
    CHECK(pClause->AlternativeTypeNodes().size() == 2);
    CHECK(pClause->FilterExpr() != nullptr);
    CHECK(pClause->Body() != nullptr);
    if (pClause->FilterExpr())
        CHECK(pClause->FilterExpr()->Kind() == nlang::NK_BinaryExpr);
    //The single-type spelling keeps the same path: one element, no filter.
    ScriptParse spPlain = ParseScript("try { g(); } catch (A e) { }");
    CHECK(spPlain.ok);
    nlang::SnStatement *pPlain = OnlyStmt(spPlain);
    CHECK(pPlain != nullptr);
    if (!pPlain || pPlain->Kind() != nlang::NK_TryStmt)
        return;
    auto *pPlainTry = static_cast<nlang::SnTryStmt *>(pPlain);
    CHECK(pPlainTry->Catches().size() == 1);
    if (pPlainTry->Catches().size() != 1)
        return;
    nlang::SnCatchClause *pPlainClause = pPlainTry->Catches()[0];
    CHECK(pPlainClause->AlternativeTypeNodes().size() == 1);
    CHECK(pPlainClause->FilterExpr() == nullptr);
}

//`catch (A| e)` — an alternative list cannot end in '|': the trailing
//'|' starves the Type position and the clause rejects as a syntax error.
static void TestCatchRejections()
{
    //The dangling `|` (no following type) is a grammar-level rejection:
    //pin the named parser diagnostic, not just the failure bit (a
    //semantic error could fail `!sp.ok` for an unrelated reason).
    ScriptParse sp = ParseScript("try { g(); } catch (A| e) { }");
    CHECK(!sp.ok);
    CHECK(AnyErrorMentions(sp, "syntax error"));
}

int main()
{
    //In-process hosts must open the runtime singletons first: the AST
    //priming below reaches Runtime::GlobalNamespace (same preamble as
    //test_lambda_parse).
    nlang::Runtime::StaticInit();
    nlang::TypeCastInfo::StaticInit();
    //The parser resolves literal/type names against the current tree
    //the priming below installs; a bare process asserts on the first
    //SnLiteralExpr without this priming. Stack objects in the
    //test_parser_corpus shape.
    nlang::ListCompileLogger primingLogger;
    nlang::BuildParams primingParams;
    nlang::BuildEnvironment primingEnv(primingParams, primingLogger);
    //v0.16.29 stack form (design §1.3): a local tree under a
    //CurrentTreeGuard replaces the process singleton — literal
    //construction resolves against the guarded tree, and the guard
    //dies before the tree and env unwind (row G's order is now
    //structural).
    nlang::SyntaxTree primingTree;
    nlang::CurrentTreeGuard primingGuard(primingTree);
    primingTree.BuildFromRuntime(primingEnv);
    std::fprintf(stderr, "priming ok\n");
    TestDeferNamedCall();
    std::fprintf(stderr, "defer call ok\n");
    TestDeferMemberCall();
    std::fprintf(stderr, "defer member ok\n");
    TestDeferLambdaCall();
    std::fprintf(stderr, "defer lambda ok\n");
    TestDeferRejections();
    std::fprintf(stderr, "defer rejections ok\n");
    TestDeferGenericReceiver();
    std::fprintf(stderr, "defer generic receiver ok\n");
    TestReservedWordOccupancy();
    std::fprintf(stderr, "reserved occupancy ok\n");
    TestCatchAlternativesWithFilter();
    std::fprintf(stderr, "catch alternatives ok\n");
    TestCatchRejections();
    std::fprintf(stderr, "catch rejections ok\n");
    if (g_failures == 0)
        std::printf("exception_grammar: all passed\n");
    else
        std::printf("exception_grammar: %d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
