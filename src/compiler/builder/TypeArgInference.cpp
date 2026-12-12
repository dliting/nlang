/*--- TypeArgInference.cpp — 调用点类型实参推断的统一走查（契约见
    TypeArgInference.h）。形参侧走类型语法树（占位符叶子在任意深度都
    绑定），实参侧走已解析类型字段的节点结构（数组记号、嵌套实例化），
    两侧按位置配对。Task 5补齐：返回位臂（期望类型经赋值目标发布，
    返回类型树对期望类型再合一）、形参间占位符冲突捕获、返回位独占
    未绑定标记。
---*/
#include <nlang/compiler/TypeArgInference.h>
#include "SnMisc.h"
#include "SnData.h"
#include "SnArrayTypeToken.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <nlang/compiler/SnExpressions.h>
#include "ExprResolver.h"
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace nlang
{

namespace
{

//v0.13.20 Task 4: the spelling's applicability context — which
//bindings-table ordinals the call SPELLED (the pre-filled seeds) and
//the resolver's ordinary-conversion predicate a disagreeing actual
//must pass to keep a spelled seed. Null bits = no spelling (the
//exact-match rule governs every disagreement, byte-identical to the
//pre-Task-4 behavior); the bits and the predicate always travel
//together, one per spelled seed ordinal.
struct SpelledSeedContext
{
    const std::vector<char>* pBits = nullptr;
    const SpelledSeedFits* pFits = nullptr;
};

//v0.13.14 (T6, D7) stage 1: the positional actual list — every
//non-deferred actual must be a resolved value with a type (anything
//else, a named argument's inner or an unresolved literal, aborts to the
//no-detail Mismatched and leaves the call to the ordinary binding
//path), while a deferred actual (a bare brace list, a lambda — the
//IsDeferredInvokeActual roster) has no type until the chosen formal
//publishes one, so its slot keeps the nullptr placeholder and
//positional alignment holds for every other actual; stage 2 substitutes
//the bound argument into its formal afterwards. Disengaged = the abort.
//v0.13.20 Task 4: the elements keep the caller's non-const type — the
//spelled-seed applicability check hands the actual expression to the
//resolver's distance core, whose literal-reading side resolves lazily.
std::optional<std::vector<SnExpression*>> BuildPositionalActuals(
    const std::vector<SnExpression*>& actuals)
{
    std::vector<SnExpression*> positional;
    positional.reserve(actuals.size());
    for (SnExpression* pActual : actuals)
    {
        if (!pActual)
            return std::nullopt;   //Mismatched, no detail
        if (IsDeferredInvokeActual(*pActual))
        {
            positional.push_back(nullptr);
            continue;
        }
        if (!pActual->IsResolved() || !pActual->EvalDataType())
            return std::nullopt;   //Mismatched, no detail
        positional.push_back(pActual);
    }
    return positional;
}

//Leaf formal (name or pre-bound builtin identifier): a placeholder
//binds the whole actual; a concrete leaf requires identity (interned
//singletons make same-type comparisons hold; no widening in inference
//— a mismatch rejects the candidate, and the ordinary binding path
//reports the precise per-argument note). Two formals binding the same
//placeholder to different actuals is the named-conflict shape — the
//first such disagreement is captured for the diagnostic when the
//caller passed a conflict sink. v0.13.20 Task 3: pTableOwner is the
//declaration whose name vector sized the bindings table; a placeholder
//owned by ANOTHER declaration is foreign to this table (its ordinal
//indexes that owner's vector) and must be IDENTICAL to the actual
//instead of binding — the inference-side twin of BindSubstitutedLeaf's
//owner-identity window, closing the mixed-signature trap
//(R m<R>(T t, R r) on a surface where T is still a placeholder: the
//T leaf would otherwise write T's CLASS-table ordinal into an
//R-method-own slot — false conflict or silent mis-bind). On the
//instance-clone surface owner-class leaves are baked concrete, so the
//check never fires there; it guards the surfaces that still mention
//foreign placeholders (the template-row static channel).
//v0.13.20 Task 4: pCallerExpr is the actual EXPRESSION at this direct
//formal position (null in every nested type recursion — a type
//argument position compares types, and a constant conversion can only
//ever apply to a value argument). A SPELLED seed (rSeedCtx bits)
//holding a type the actual disagrees with accepts the seed when the
//ordinary call-surface conversion admits the actual expression — the
//constant-fit literal binds the seed's type exactly like the plain
//non-generic surface does; a non-fitting actual keeps the conflict.
//An INFERENCE-seeded ordinal (bound by an earlier formal, no spelling)
//never consults the predicate: two formals still must agree exactly.
bool UnifyFormalLeaf(const GenericInstanceRegistry& generics,
    const SyntaxNode* pTableOwner, const SnFieldExpr& formal,
    const SnField& actual, SnExpression* pCallerExpr,
    const SpelledSeedContext& rSeedCtx,
    std::vector<const SnField*>& bindings, TypeArgConflict* pOutConflict)
{
    const SnField* pLeaf = formal.Field();
    if (!pLeaf)
        return false;
    if (!generics.IsPlaceholder(pLeaf))
        return pLeaf == &actual;
    if (pTableOwner
        && generics.OwningTemplateOfPlaceholder(pLeaf) != pTableOwner)
        return pLeaf == &actual;
    const size_t ordinal = generics.PlaceholderIndex(pLeaf);
    if (ordinal >= bindings.size())
        return false;
    if (bindings[ordinal] && bindings[ordinal] != &actual)
    {
        if (rSeedCtx.pBits && rSeedCtx.pFits && pCallerExpr
            && ordinal < rSeedCtx.pBits->size() && (*rSeedCtx.pBits)[ordinal]
            && (*rSeedCtx.pFits)(*pCallerExpr, *bindings[ordinal]))
            return true;
        if (pOutConflict && !pOutConflict->pFirst)
        {
            pOutConflict->ordinal = ordinal;
            pOutConflict->pFirst = bindings[ordinal];
            pOutConflict->pSecond = &actual;
        }
        return false;
    }
    bindings[ordinal] = &actual;
    return true;
}

bool UnifyFormalExpr(const GenericInstanceRegistry& generics,
    const SyntaxNode* pTableOwner, const SnFieldExpr& formal,
    const SnField& actual, SnExpression* pCallerExpr,
    const SpelledSeedContext& rSeedCtx,
    std::vector<const SnField*>& bindings, TypeArgConflict* pOutConflict);

//Nested instantiation formal (List<T>) against an actual instantiation
//of the same template (the erasure identity is the unqualified name); recurses
//per argument.
bool UnifyFormalInstantiation(const GenericInstanceRegistry& generics,
    const SyntaxNode* pTableOwner, const SnGenericTypeExpr& genFormal,
    const SnClassDecl& instActual, const SpelledSeedContext& rSeedCtx,
    std::vector<const SnField*>& bindings,
    TypeArgConflict* pOutConflict)
{
    //The formal's own resolved field is the instantiation node the
    //signature pass created over its argument spellings — same bare
    //name or the shapes cannot pair.
    const SnField* pFormalInst = genFormal.Field();
    if (!pFormalInst || pFormalInst->Kind() != NK_ClassDecl
        || static_cast<const SnClassDecl*>(pFormalInst)->BaseName()
            != instActual.BaseName())
        return false;
    auto formalArgs = genFormal.TypeArgs();
    const auto& actualArgs = instActual.GenericTypeArgs();
    if (formalArgs.size() != actualArgs.size())
        return false;
    for (size_t i = 0; i < formalArgs.size(); ++i)
        if (!UnifyFormalExpr(generics, pTableOwner, *formalArgs[i],
                *actualArgs[i], nullptr, rSeedCtx, bindings, pOutConflict))
            return false;
    return true;
}

//One formal tree node against one actual resolved type field. Bindings
//is indexed by placeholder ordinal (grown to the template arity by the
//caller); a second binding of the same ordinal must repeat the field.
//pTableOwner (Task 3) threads the bindings table's owning declaration
//to the leaf check above. pCallerExpr (Task 4) is the actual
//expression at the direct formal position only — every recursion into
//a nested type position passes null (a type argument never
//constant-converts; only a value argument does).
bool UnifyFormalExpr(const GenericInstanceRegistry& generics,
    const SyntaxNode* pTableOwner, const SnFieldExpr& formal,
    const SnField& actual, SnExpression* pCallerExpr,
    const SpelledSeedContext& rSeedCtx,
    std::vector<const SnField*>& bindings, TypeArgConflict* pOutConflict)
{
    const auto kind = formal.Kind();
    if (kind == NK_NameExpr || kind == NK_IdentifierExpr)
        return UnifyFormalLeaf(generics, pTableOwner, formal, actual,
            pCallerExpr, rSeedCtx, bindings, pOutConflict);
    //Array formal (T[], int[,]): the actual must be an array token of
    //the same rank; recurse into the element.
    if (kind == NK_ArrayTypeExpr)
    {
        auto& arrFormal = static_cast<const SnArrayTypeExpr&>(formal);
        if (actual.Kind() != NK_ArrayTypeToken)
            return false;
        auto& token = static_cast<const SnArrayTypeToken&>(actual);
        if (token.Rank() != arrFormal.Rank())
            return false;
        return UnifyFormalExpr(generics, pTableOwner,
            *arrFormal.ElementType(), *token.ElemTypeOf(), nullptr,
            rSeedCtx, bindings, pOutConflict);
    }
    if (kind == NK_GenericTypeExpr && actual.Kind() == NK_ClassDecl
        && static_cast<const SnClassDecl&>(actual).IsGenericInstantiation())
        return UnifyFormalInstantiation(generics, pTableOwner,
            static_cast<const SnGenericTypeExpr&>(formal),
            static_cast<const SnClassDecl&>(actual), rSeedCtx, bindings,
            pOutConflict);
    return false;
}

//The placeholder ordinals a resolved type-expression tree mentions —
//the leaf test recursed through array and instantiation shapes. Drives
//the return-position-only unbound hint.
void CollectMentionedOrdinals(const GenericInstanceRegistry& generics,
    const SnFieldExpr& typeExpr, std::vector<size_t>& outOrdinals)
{
    const auto kind = typeExpr.Kind();
    if (kind == NK_NameExpr || kind == NK_IdentifierExpr)
    {
        const SnField* pLeaf = typeExpr.Field();
        if (pLeaf && generics.IsPlaceholder(pLeaf))
            outOrdinals.push_back(generics.PlaceholderIndex(pLeaf));
        return;
    }
    if (kind == NK_ArrayTypeExpr)
        return CollectMentionedOrdinals(generics,
            *static_cast<const SnArrayTypeExpr&>(typeExpr).ElementType(),
            outOrdinals);
    if (kind == NK_GenericTypeExpr)
        for (const SnFieldExpr* pArg
            : static_cast<const SnGenericTypeExpr&>(typeExpr).TypeArgs())
            CollectMentionedOrdinals(generics, *pArg, outOrdinals);
}

//The formal-binding loop: each positional actual unifies its formal's
//type tree. False = mismatch; rConflict carries both sides when the
//unify captured them. v0.13.14 (T6, D7) stage 1: a skipped actual
//(nullptr slot — a deferred argument) consumes its formal slot without
//unifying; the formal's type tree is collected in rSkippedFormals so
//the unbound diagnosis can tell the deferred-binding shape from the
//return-only one.
bool BindFormalsFromActuals(const GenericInstanceRegistry& generics,
    const SyntaxNode* pTableOwner, const SnFunction& tmplMember,
    const std::vector<SnExpression*>& positional,
    const SpelledSeedContext& rSeedCtx,
    std::vector<const SnField*>& bindings, TypeArgConflict& rConflict,
    std::vector<const SnFieldExpr*>& rSkippedFormals)
{
    auto iParamIt = tmplMember.Params().begin();
    for (SnExpression* pActual : positional)
    {
        //Defaults cover the tail; no actual past the formals, no
        //binding from it.
        if (iParamIt == tmplMember.Params().end())
            break;
        const SnFieldExpr* pFormal = iParamIt->Type();
        if (!pActual)
        {
            if (pFormal)
                rSkippedFormals.push_back(pFormal);
            ++iParamIt;
            continue;
        }
        if (pFormal && !UnifyFormalExpr(generics, pTableOwner, *pFormal,
                *pActual->EvalDataType(), pActual, rSeedCtx, bindings,
                &rConflict))
            return false;
        ++iParamIt;
    }
    return true;
}

//Return-position arm: placeholders the formals left unbound unify
//the return-type tree against the expected type (the assign-published
//target). The scratch copy keeps a failed return unify from corrupting
//formal bindings — the ordinary assignment type check reports a
//genuine target mismatch afterwards. No caller expression rides this
//arm (the expected type is a type field; a spelled seed that disagrees
//with it simply fails to bind here and the ordinary assignment check
//reports the mismatch).
void UnifyReturnPosition(const GenericInstanceRegistry& generics,
    const SyntaxNode* pTableOwner, const SnFunction& tmplMember,
    const SnField* pExpectedType, const SpelledSeedContext& rSeedCtx,
    std::vector<const SnField*>& bindings)
{
    if (!pExpectedType)
        return;
    if (auto* pReturnType = tmplMember.ReturnType())
    {
        auto returnBindings = bindings;
        if (UnifyFormalExpr(generics, pTableOwner, *pReturnType,
                *pExpectedType, nullptr, rSeedCtx, returnBindings, nullptr))
            bindings = std::move(returnBindings);
    }
}

//Marks the first unbound placeholder in the outcome. v0.13.14 (T6,
//D7): a skipped (deferred) formal mentioning the ordinal is the
//deferred-binding shape — the formal does mention the parameter, so
//the return-only hint would misdirect; bMentionedInDeferredFormal
//routes the diagnosis to the function-naming wording instead. Only a
//placeholder no formal mentions can be return-only (any formal or
//expected-type source would have bound it).
void MarkFirstUnbound(const GenericInstanceRegistry& generics,
    const SnFunction& tmplMember,
    const std::vector<const SnField*>& bindings,
    const std::vector<const SnFieldExpr*>& skippedFormals,
    TypeArgInferenceOutcome& outcome)
{
    for (size_t ordinal = 0; ordinal < bindings.size(); ++ordinal)
    {
        if (bindings[ordinal])
            continue;
        outcome.result = TypeArgInferenceResult::Unbound;
        std::vector<size_t> mentioned;
        for (auto* pSkipped : skippedFormals)
            CollectMentionedOrdinals(generics, *pSkipped, mentioned);
        if (std::count(mentioned.begin(), mentioned.end(), ordinal))
        {
            outcome.bMentionedInDeferredFormal = true;
            break;   //the diagnostic names the first unbound parameter
        }
        if (auto* pReturnType = tmplMember.ReturnType())
        {
            std::vector<size_t> returnMentioned;
            CollectMentionedOrdinals(generics, *pReturnType,
                returnMentioned);
            for (size_t m : returnMentioned)
                if (m == ordinal)
                {
                    outcome.bReturnOnlyUnbound = true;
                    break;
                }
        }
        break;   //the diagnostic names the first unbound parameter
    }
}

} //namespace

//The template's type-parameter count: a free function names its own
//parameters on the declaration (0.13.1a Task 4); a template-row member
//inherits the owning class's (Task 2's shape). Zero = nothing to infer.
//v0.13.14 (T6): lifted out of the anonymous namespace — the candidate
//sweep's explicit-spelling arity check consumes it too.
size_t TemplateTypeParamArity(const SnFunction& tmplMember)
{
    if (tmplMember.IsGenericDeclaration())
        return tmplMember.TypeParamNames().size();
    const SyntaxNode* pOwner = tmplMember.Parent();
    return pOwner && pOwner->Kind() == NK_ClassDecl
        ? static_cast<const SnClassDecl*>(pOwner)
            ->TypeParamNames().size()
        : 0;
}

//v0.13.20 Task 3: the two-surface identity of a generic call (contract
//on the header declaration). The clone-to-row pair is the fill-time
//record (AdoptMemberClone: clone -> the TEMPLATE member it copied), so
//a generic method's instance clone answers its declaring row here
//while a non-generic member's clone answers a non-generic row and
//falls out of the generic shapes entirely — the swap-free discipline:
//the candidate the sweep holds stays the node the user addressed.
SnFunction* TemplateRowOfCallCandidate(
    const GenericInstanceRegistry& generics, SnFunction& candidate)
{
    if (candidate.IsGenericDeclaration())
        return &candidate;
    SyntaxNode* pOwner = generics.RecordOwnerOfMember(&candidate);
    return pOwner && pOwner->Kind() == NK_Function
        && static_cast<SnFunction*>(pOwner)->IsGenericDeclaration()
        ? static_cast<SnFunction*>(pOwner)
        : nullptr;
}

//The type parameter's declared name at an ordinal ("T" when the
//declaration spelled none). v0.13.20 Task 4 size split: lifted out of
//ExprResolverInvokeDiag.cpp to this shared row-metadata home (the
//TemplateTypeParamArity / TemplateRowOfCallCandidate family) — the
//invoke's conflict arm and the unbound wordings (now in
//ExprResolverGenericMiss.cpp) both name the parameter through it.
std::string ParamDisplayName(const SnFunction& failed, size_t ordinal)
{
    const auto& paramNames = failed.TypeParamNames();
    return ordinal < paramNames.size() ? paramNames[ordinal] : "T";
}

//The bindings-table prep (v0.13.20 Task 3, absorbing v0.13.14 T6's
//explicit seed): the table sizes from the ARITY source's own names
//(the template ROW for a generic method — the unification clone's
//own-arity read would fall to the owner class's count; a free
//function or a template-row static member is its own source),
//pre-fills the call's SPELLED arguments (UnifyFormalLeaf's
//exact-match check validates the actuals against the seed during
//unification; a seeded ordinal can never come out unbound), and is
//OWNED by the declaration whose name vector sized it — a placeholder
//interned by another declaration is identity-checked, never
//ordinal-bound (UnifyFormalLeaf's foreign-leaf arm). False = arity
//0, nothing to infer. v0.13.20 Task 4: the parallel rSpelledSeed
//bits mark which ordinals the spelling pre-filled — only those
//consult the applicability predicate on a disagreeing actual.
static bool PrepareBindingsTable(const SnFunction& arityFn,
    const std::vector<SnField*>* pExplicitTypeArgs,
    std::vector<const SnField*>& rBindings,
    std::vector<char>& rSpelledSeed,
    const SyntaxNode*& rpTableOwner)
{
    const size_t arity = TemplateTypeParamArity(arityFn);
    if (arity == 0)
        return false;
    rBindings.assign(arity, nullptr);
    rSpelledSeed.assign(arity, 0);
    if (pExplicitTypeArgs)
        for (size_t o = 0; o < arity && o < pExplicitTypeArgs->size(); ++o)
        {
            rBindings[o] = (*pExplicitTypeArgs)[o];
            rSpelledSeed[o] = 1;
        }
    rpTableOwner = arityFn.IsGenericDeclaration()
        ? &arityFn : arityFn.Parent();
    return true;
}

//v0.13.20 Task 4: the spelling's applicability context rides the
//walk only when the call spelled seeds and the resolver handed
//the predicate — otherwise the exact-match rule governs every
//disagreement byte-identically to the pre-Task-4 behavior.
static SpelledSeedContext MakeSpelledSeedContext(
    const std::vector<char>& spelledSeed, const SpelledSeedFits* pFits)
{
    SpelledSeedContext seedCtx;
    if (!spelledSeed.empty() && pFits)
    {
        seedCtx.pBits = &spelledSeed;
        seedCtx.pFits = pFits;
    }
    return seedCtx;
}

//Bound: hand the registry-facing fields to the caller (the unify
//internals stay const; this is the single widening point).
static void WidenBindings(const std::vector<const SnField*>& bindings,
    TypeArgInferenceOutcome& outcome)
{
    outcome.bindings.reserve(bindings.size());
    for (const SnField* pBound : bindings)
        outcome.bindings.push_back(const_cast<SnField*>(pBound));
}

TypeArgInferenceOutcome InferTypeArgsForCall(
    const GenericInstanceRegistry& generics, const SnFunction& tmplMember,
    const std::vector<SnExpression*>& actuals,
    const SnField* pExpectedType,
    const std::vector<SnField*>* pExplicitTypeArgs,
    const SnFunction* pAritySource,
    const SpelledSeedFits* pSpelledSeedFits)
{
    TypeArgInferenceOutcome outcome;
    //Deferred actuals keep positional slots (BuildPositionalActuals);
    //everything else must be a resolved value with a type.
    auto positionalActuals = BuildPositionalActuals(actuals);
    if (!positionalActuals)
        return outcome;           //Mismatched, no detail
    const std::vector<SnExpression*>& positional = *positionalActuals;

    //v0.13.20 Task 3: the table sizes from the ARITY source — the
    //template ROW for a generic method, never the unification clone.
    const SnFunction& arityFn = pAritySource ? *pAritySource : tmplMember;
    std::vector<const SnField*> bindings;
    std::vector<char> spelledSeed;
    const SyntaxNode* pTableOwner = nullptr;
    if (!PrepareBindingsTable(arityFn, pExplicitTypeArgs, bindings,
            spelledSeed, pTableOwner))
        return outcome;       //Mismatched, no detail

    SpelledSeedContext seedCtx =
        MakeSpelledSeedContext(spelledSeed, pSpelledSeedFits);
    TypeArgConflict conflict;
    std::vector<const SnFieldExpr*> skippedFormals;
    if (!BindFormalsFromActuals(generics, pTableOwner, tmplMember,
            positional, seedCtx, bindings, conflict, skippedFormals))
    {
        outcome.conflict = conflict;
        return outcome;       //Mismatched; conflict detail when captured
    }
    UnifyReturnPosition(generics, pTableOwner, tmplMember, pExpectedType,
        seedCtx, bindings);
    MarkFirstUnbound(generics, tmplMember, bindings, skippedFormals,
        outcome);
    if (outcome.result == TypeArgInferenceResult::Unbound)
        return outcome;
    WidenBindings(bindings, outcome);
    outcome.result = TypeArgInferenceResult::Bound;
    return outcome;
}

} //namespace nlang
