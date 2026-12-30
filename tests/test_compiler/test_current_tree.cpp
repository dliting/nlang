//Mechanics tests for the v0.16.29 current-tree slot and its RAII guard
//(design docs/dev/ast_desingleton_v01629_design.md §1.3). No builder,
//no stdlib: these pin the slot contract itself.
//  - both faces: guard nesting saves and restores; a same-tree double
//    guard is legal; reverse-order destruction never trips the Debug
//    destructor assert.
//  - NDEBUG only: the empty-slot fallback is one stable empty tree
//    (FindNode miss -> null, Root() -> null); out-of-order guard
//    destruction leaves the documented corrupt slot shapes (design
//    §五 residual 2). The Debug face of THAT input aborts inside the
//    guard's assert — no death-test facility exists in this tree, so
//    Debug pins silence on legal orders only.
#include "nlang/compiler/SyntaxTree.h"
#include "nlang/runtime/Runtime.h"
#include "nlang/runtime/RnTypes.h"
#include <cstdio>

static int g_failures = 0;

#define CHECK(cond, msg)                                                       \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            std::fprintf(stderr, "FAIL %s:%d: %s\n",                            \
                __FILE__, __LINE__, msg);                                     \
            ++g_failures;                                                      \
        }                                                                      \
    } while (0)

static void nestedGuardsSaveAndRestore()
{
    nlang::SyntaxTree treeA;
    nlang::SyntaxTree treeB;
    nlang::CurrentTreeGuard outer(treeA);
    CHECK(&nlang::SyntaxTree::Current() == &treeA,
        "the outer guard must install its tree");
    {
        nlang::CurrentTreeGuard inner(treeB);
        CHECK(&nlang::SyntaxTree::Current() == &treeB,
            "the inner guard must replace the outer tree");
    }
    CHECK(&nlang::SyntaxTree::Current() == &treeA,
        "the inner guard's death must restore the outer tree");
    {
        nlang::CurrentTreeGuard same(treeA);
        CHECK(&nlang::SyntaxTree::Current() == &treeA,
            "a same-tree double guard must hold the slot");
    }
    CHECK(&nlang::SyntaxTree::Current() == &treeA,
        "a same-tree guard's death must not disturb the outer guard");
}

#ifdef NDEBUG
static void releaseEmptySlotFallsBackToOneEmptyTree()
{
    nlang::SyntaxTree& first = nlang::SyntaxTree::Current();
    nlang::SyntaxTree& second = nlang::SyntaxTree::Current();
    CHECK(&first == &second,
        "the empty-slot fallback must be one stable process-level object");
    CHECK(first.Root() == nullptr, "the fallback tree has no root");
    CHECK(first.FindNode(*nlang::RnInt32::Instance()) == nullptr,
        "a FindNode miss on the fallback must answer null");
}

static void releaseOutOfOrderRestorationIsPinned()
{
    //Design §五 residual 2's Release face: an out-of-order guard death
    //restores OVER the younger guard — the slot stops holding the
    //younger tree while it is still alive, and the younger guard's
    //death then restores the OLDER tree. Both trees outlive the
    //guards here, so observing the slot is defined; the production
    //shape (dangling) is what the Debug assert exists for.
    nlang::SyntaxTree treeA;
    nlang::SyntaxTree treeB;
    nlang::CurrentTreeGuard* pOuter = new nlang::CurrentTreeGuard(treeA);
    {
        nlang::CurrentTreeGuard inner(treeB);
        CHECK(&nlang::SyntaxTree::Current() == &treeB,
            "the younger guard holds the slot before any corruption");
        delete pOuter;
        CHECK(nlang::SyntaxTree::Current().Root() == nullptr,
            "the older guard's out-of-order death must drop the slot "
            "off the younger tree (the empty fallback answers)");
    }
    CHECK(&nlang::SyntaxTree::Current() == &treeA,
        "the younger guard's death must restore the older tree — the "
        "documented dangling shape, observable here because treeA "
        "still lives");
}
#endif

int main()
{
    nlang::Runtime::StaticInit();
    nestedGuardsSaveAndRestore();
#ifdef NDEBUG
    releaseEmptySlotFallsBackToOneEmptyTree();
    releaseOutOfOrderRestorationIsPinned();
#endif
    if (g_failures == 0)
        std::printf("current_tree: all passed\n");
    else
        std::printf("current_tree: %d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
