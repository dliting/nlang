// --- AST container model tests (Phase 13 Step 0.5) ---
// Pins the dual-storage invariant for the three former out-of-list
// exception slots: every contained member is a real child (ctor AddChild,
// Parent() set, ReplaceChildNode splices the list) and the typed accessor
// stays in sync. Fixtures use SnIdentifierExpr only: it touches no
// runtime singletons (SnLiteralExpr would pull RnInt32::Instance()).
#include "nlang/compiler/SnExpressions.h"
#include "nlang/compiler/SnStatements.h"
#include "nlang/compiler/ScriptLocation.h"

#include <cstdio>
#include <string>
#include <vector>

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

static nlang::ScriptLocation Loc()
{
    return nlang::ScriptLocation();
}

static nlang::SnIdentifierExpr *MakeIdent(const char *zName)
{
    return new nlang::SnIdentifierExpr(new std::string(zName), Loc());
}

//SnNewArrayExpr: element type AND size are regular children.
static void TestNewArrayContainment()
{
    auto *pElemType = MakeIdent("int");
    auto *pSize = MakeIdent("n");
    nlang::SnNewArrayExpr expr(pElemType, pSize, Loc());

    CHECK(expr.ElementType() == pElemType);
    CHECK(expr.Size() == pSize);
    CHECK(expr.Children().find(pElemType) != expr.Children().end());
    CHECK(expr.Children().find(pSize) != expr.Children().end());
    CHECK(pElemType->Parent() == &expr);
    CHECK(pSize->Parent() == &expr);

    //Splice routing: replacing a slot must keep accessor and list in sync.
    auto *pNewType = MakeIdent("float");
    CHECK(expr.ReplaceChildNode(pElemType, pNewType));
    CHECK(expr.ElementType() == pNewType);
    CHECK(pNewType->Parent() == &expr);
}

//SnSubscriptExpr: array base AND index are regular children.
static void TestSubscriptContainment()
{
    auto *pArray = MakeIdent("a");
    auto *pIndex = MakeIdent("i");
    nlang::SnSubscriptExpr expr(pArray, pIndex, Loc());

    CHECK(expr.Array() == pArray);
    CHECK(expr.Index() == pIndex);
    CHECK(expr.Children().find(pArray) != expr.Children().end());
    CHECK(expr.Children().find(pIndex) != expr.Children().end());
    CHECK(pArray->Parent() == &expr);
    CHECK(pIndex->Parent() == &expr);

    auto *pNewIndex = MakeIdent("j");
    CHECK(expr.ReplaceChildNode(pIndex, pNewIndex));
    CHECK(expr.Index() == pNewIndex);
    CHECK(pNewIndex->Parent() == &expr);
}

//SnLocalDeclStmt: init expressions are regular children until the
//resolver's decomposition detaches them.
static void TestLocalDeclContainment()
{
    auto *pType = MakeIdent("int");
    auto *pInit = MakeIdent("v");
    auto *pDecls = new std::vector<nlang::SnLocalDeclStmt::LocalDecl>();
    pDecls->push_back({std::string("x"), pInit});
    nlang::SnLocalDeclStmt stmt(pType, pDecls, Loc());

    CHECK(stmt.Type() == pType);
    CHECK(stmt.Decls()[0].pInitExpr == pInit);
    CHECK(stmt.Children().find(pType) != stmt.Children().end());
    CHECK(stmt.Children().find(pInit) != stmt.Children().end());
    CHECK(pInit->Parent() == &stmt);

    auto *pNewInit = MakeIdent("w");
    CHECK(stmt.ReplaceChildNode(pInit, pNewInit));
    CHECK(stmt.Decls()[0].pInitExpr == pNewInit);
    CHECK(pNewInit->Parent() == &stmt);
}

//SyntaxNode::DetachChild: DOM removeChild-style ownership handoff.
static void TestDetachChild()
{
    auto *pArray = MakeIdent("a");
    auto *pIndex = MakeIdent("i");
    nlang::SnSubscriptExpr expr(pArray, pIndex, Loc());

    //Detach: same pointer back, parent cleared, out of the children list.
    //The typed-pointer return pins the template overload (a plain
    //SyntaxNode* return would not convert down to SnExpression*).
    nlang::SnExpression *pDetached = expr.DetachChild(pIndex);
    CHECK(pDetached == pIndex);
    CHECK(pIndex->Parent() == nullptr);
    CHECK(expr.Children().find(pIndex) == expr.Children().end());
    //The typed slot is NOT cleared — alias semantics; the old owner's
    //accessor stays valid so existing readers keep working until the
    //caller re-parents the node.
    CHECK(expr.Index() == pIndex);

    //Null input stays a tolerated no-op (absent optional child).
    CHECK(expr.DetachChild(nullptr) == nullptr);
    CHECK(expr.Children().find(pArray) != expr.Children().end());

    //A foreign node (wrong owner) is a precondition violation that
    //asserts in Debug builds (same discipline as ReplaceChildNode) —
    //not a runtime-rejectable miss, so it has no testable Release
    //behavior. A silent null there would hand the caller a node
    //another tree still owns (v0.12.6: wrong-owner detach corrupted
    //both trees before the contract hardened).

    //The detached node is caller-owned now: re-parent or delete it.
    delete pIndex;
}

//v0.13.23 SnCatchClause: the alternative type list, the body, and the
//optional filter are all regular children, added in the ctor order
//type table -> body -> filter. Typed accessors stay in sync, and both
//a type slot and the filter slot splice through ReplaceChildNode.
static void TestCatchClauseContainment()
{
    auto *pTypeA = MakeIdent("A");
    auto *pTypeB = MakeIdent("B");
    //A rethrow keeps the body an ordinary SnStatement without pulling
    //any runtime singleton into the fixture.
    auto *pBody = new nlang::SnThrowStmt(nullptr, Loc());
    auto *pFilter = MakeIdent("x");
    std::vector<nlang::SnFieldExpr*> types;
    types.push_back(pTypeA);
    types.push_back(pTypeB);
    nlang::SnCatchClause clause(types, "e", pBody, pFilter, Loc());

    CHECK(clause.AlternativeTypeNodes().size() == 2);
    CHECK(clause.AlternativeTypeNodes()[0] == pTypeA);
    CHECK(clause.AlternativeTypeNodes()[1] == pTypeB);
    CHECK(clause.Body() == pBody);
    CHECK(clause.FilterExpr() == pFilter);

    //Child order pins the "type table -> body -> filter" registration.
    nlang::SyntaxNode *expected[] = {pTypeA, pTypeB, pBody, pFilter};
    std::vector<nlang::Node*> kids;
    for (auto &ch : clause.Children())
        kids.push_back(&ch);
    CHECK(kids.size() == 4);
    for (size_t i = 0; i < kids.size() && i < 4; ++i)
        CHECK(kids[i] == expected[i]);
    CHECK(pTypeA->Parent() == &clause);
    CHECK(pTypeB->Parent() == &clause);
    CHECK(pBody->Parent() == &clause);
    CHECK(pFilter->Parent() == &clause);

    //A type slot splices: accessor vector and child list stay in sync.
    auto *pTypeC = MakeIdent("C");
    CHECK(clause.ReplaceChildNode(pTypeA, pTypeC));
    CHECK(clause.AlternativeTypeNodes()[0] == pTypeC);
    CHECK(pTypeC->Parent() == &clause);
    CHECK(clause.Children().find(pTypeA) == clause.Children().end());
    CHECK(clause.Children().find(pTypeC) != clause.Children().end());

    //The filter slot splices the same way.
    auto *pFilter2 = MakeIdent("y");
    CHECK(clause.ReplaceChildNode(pFilter, pFilter2));
    CHECK(clause.FilterExpr() == pFilter2);
    CHECK(pFilter2->Parent() == &clause);

    //A plain clause (one type, no filter): the optional slots stay out
    //of the list and FilterExpr() reports nullptr.
    auto *pTypeD = MakeIdent("D");
    auto *pBody2 = new nlang::SnThrowStmt(nullptr, Loc());
    std::vector<nlang::SnFieldExpr*> oneType;
    oneType.push_back(pTypeD);
    nlang::SnCatchClause plain(oneType, "e", pBody2, nullptr, Loc());
    CHECK(plain.AlternativeTypeNodes().size() == 1);
    CHECK(plain.FilterExpr() == nullptr);
    std::vector<nlang::Node*> plainKids;
    for (auto &ch : plain.Children())
        plainKids.push_back(&ch);
    CHECK(plainKids.size() == 2);
    //Replaced-out nodes are deleted inside DoResetChild — the fixture
    //owns nothing left over.
}

//v0.13.23 SnDeferStmt: the wrapped call is a regular child.
static void TestDeferContainment()
{
    auto *pCall = MakeIdent("f");
    nlang::SnDeferStmt stmt(pCall, Loc());
    CHECK(stmt.Call() == pCall);
    CHECK(stmt.Children().find(pCall) != stmt.Children().end());
    CHECK(pCall->Parent() == &stmt);

    auto *pCall2 = MakeIdent("g");
    CHECK(stmt.ReplaceChildNode(pCall, pCall2));
    CHECK(stmt.Call() == pCall2);
    CHECK(pCall2->Parent() == &stmt);
    CHECK(stmt.Children().find(pCall) == stmt.Children().end());
    //pCall was deleted inside DoResetChild.
}

int main()
{
    TestNewArrayContainment();
    TestSubscriptContainment();
    TestLocalDeclContainment();
    TestDetachChild();
    TestCatchClauseContainment();
    TestDeferContainment();
    if (g_failures == 0)
        std::printf("ast_containment: all passed\n");
    else
        std::printf("ast_containment: %d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
