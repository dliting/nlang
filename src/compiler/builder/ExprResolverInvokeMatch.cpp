/*---
    ExprResolverInvokeMatch.cpp — 调用重载匹配核心：FindFuncByInvoke 入口、
    MatchInvokeAgainst 候选扫掠与平局裁决（SweepInvokeCandidates / ScoreInvokeCandidate /
    BreakEqualDistanceTie）、显式类型实参头解析与构造调用匹配（MatchCtorAgainst）。
    从 ExprResolverInvoke.cpp 抽取（2026-10-12 source-size 拆分，零行为变化）；
    接收者分类家族移居 ExprResolverInvokeReceiver.cpp（2026-10-30）；
    候选收集与作用域搜索族移居 ExprResolverInvokeScopes.cpp（2026-12-09）。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include <nlang/compiler/TypeArgInference.h>
#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace nlang
{

//M3b: the TryBindArgs / type-distance core of FindFuncByInvoke — the
//single matching implementation shared by the bare path (candidates
//collected along the scope chain there) and the module-qualified path
//(candidates from the module table). Silent on not-found / incompatible
//— the caller reports those with its own context; the ambiguity error
//is logged HERE (candidate-set independent) and reported through
//rbAmbiguous so callers can tell it apart from a no-viable-bind
//Incompatible. pFunc is nulled on every failure path.
FindFuncResult ExprResolveAccessor::MatchInvokeAgainst(SnInvokeExpr &invoke,
	const std::vector<SnFunction*> &candidates, SnFunction *&pFunc,
	std::vector<FormalBinding> &outBindings, bool &rbAmbiguous)
{
	pFunc = nullptr;
	rbAmbiguous = false;
	//v0.13.14 (T6): the explicit-spelling state resets at entry —
	//m_pGenericInferFailFunc's sweep-reset discipline (a stale seed
	//would bind T from the wrong call).
	m_explicitTypeArgs.clear();
	m_bGenericTypeHeadFailed = false;
	if (candidates.empty())
		return FFR_FuncNameNotFound;
	if (!ResolveExplicitTypeArgHead(invoke))
		return FFR_Incompatible;

	std::vector<FormalBinding> bestBindings;
	std::vector<SnField*> bestTypeArgs;
	SnFunction *pBest = nullptr;
	SnFunction *pTied = nullptr;
	const int nBest = SweepInvokeCandidates(invoke, candidates,
		bestBindings, rbAmbiguous, pBest, pTied, bestTypeArgs);
	if (nBest < 0)
		return FFR_Incompatible;
	if (rbAmbiguous)
	{
		LogAmbiguousCall(invoke, pBest, pTied);
		return FFR_Incompatible;
	}
	pFunc = pBest;
	outBindings = std::move(bestBindings);
	//0.13.1a Task 4: the winning generic free function's inferred
	//arguments ride the invoke (return-type substitution consumes them
	//here, the backend's descriptor row spelling at emission).
	invoke.SetInferredTypeArgs(std::move(bestTypeArgs));
	return (nBest == 0) ? FFR_ExactMatch : FFR_ApproximateMatch;
}

//v0.13.14 (T6): the rewritten generic-receiver call's head resolves
//ONCE, at MatchInvokeAgainst's entry — the convergence point of all
//call paths (bare, module-qualified, tensor, thread), in the live
//invoke context so the argument spellings resolve in the caller's
//lexical scope. A failed head keeps the invoke failing with its own
//diagnostic ("Cannot resolve type argument" etc.) — the flag makes
//LogInvokeFailure stop there. True = resolved (or no head present).
bool ExprResolveAccessor::ResolveExplicitTypeArgHead(SnInvokeExpr &invoke)
{
	auto *pHead = invoke.ExplicitTypeArgHead();
	if (!pHead)
		return true;
	std::vector<uint8> refFlags;
	if (!TryResolveGenericTypeArgs(*pHead, invoke.CalleeName(),
			m_explicitTypeArgs, refFlags))
	{
		m_bGenericTypeHeadFailed = true;
		return false;
	}
	return true;
}

//0.9.11 T6: the resolved actual-pointer list of an invoke — built once
//for the whole candidate sweep.
static std::vector<SnExpression*> CollectInvokeActuals(SnInvokeExpr &invoke)
{
	std::vector<SnExpression*> actuals;
	for (auto &param : invoke.Params())
		actuals.push_back(&param);
	return actuals;
}

//FindFuncByInvoke's bare-path head: candidate collection plus the shared
//matching core. Contract (header decl): the out-params are always
//initialized — an uninitialized caller local holding stack garbage once
//crashed Access(SnInvokeExpr) via `if (pCallee)`.
FindFuncResult ExprResolveAccessor::FindFuncByInvoke(SnFunction *&pFuncFound,
	SnInvokeExpr &invoke, std::vector<FormalBinding> &outBindings,
	bool &rbNameMatchedImported, bool &rbVisibilityHintLogged,
	std::vector<SnFunction*> *pOutCandidates, bool *pbAmbiguousCall)
{
	pFuncFound = nullptr;
	rbNameMatchedImported = false;
	rbVisibilityHintLogged = false;
	if (pbAmbiguousCall)
		*pbAmbiguousCall = false;
	bool bImportedMatch = false;
	std::vector<SnFunction*> candidates;
	if (!CollectInvokeCandidates(invoke,
			!ContainFlags(ERF_SearchInParentOnly), candidates,
			bImportedMatch, rbVisibilityHintLogged))
		return FFR_FuncNameNotFound;
	if (pOutCandidates)
		*pOutCandidates = candidates;

	//One matching core for both call paths; the ambiguity log lives
	//there. The ambiguity flag rides out so the caller's generic failure
	//text stays silent after the named report (v0.12.7); on a
	//no-viable-bind Incompatible, rbNameMatchedImported surfaces whether
	//an imported stub was among the name matches (its parameter types
	//are synthesized — the verdict may just mean the real signature was
	//not visible).
	bool bAmbiguous = false;
	auto res = MatchInvokeAgainst(invoke, candidates, pFuncFound,
		outBindings, bAmbiguous);
	if (pbAmbiguousCall)
		*pbAmbiguousCall = bAmbiguous;
	if (res == FFR_Incompatible && !bAmbiguous)
	{
		pFuncFound = nullptr;
		rbNameMatchedImported = bImportedMatch;
	}
	return res;
}

//Current-TU test for the sweep's tie-break: an equal-distance tie
//resolves toward the current TU's own definitions; import-vs-import
//ties stay ambiguous.
static bool IsInCurrentTu(const ModuleRegistry &reg,
	uint32_t curModule, const SnFunction *pFunc)
{
	return reg.OwnerOf(*pFunc) == curModule;
}

//Equal-distance tie-break of the sweep: a current-TU same-shape
//declaration shadows the imported best silently (local-beats-glob);
//an import-vs-import tie stays the loud use-site ambiguity with the
//tied pair retained for the named diagnostic (v0.12.7 V4).
static void BreakEqualDistanceTie(const ModuleRegistry &reg,
	uint32_t curModule, SnFunction &candidate,
	std::vector<FormalBinding> &tryBind,
	std::vector<SnField*> &candTypeArgs, SnFunction *&rpBest,
	std::vector<FormalBinding> &outBestBindings,
	std::vector<SnField*> &outBestTypeArgs, bool &rbAmbiguous,
	SnFunction *&rpTied)
{
	const bool bCandInCurrentTu = IsInCurrentTu(reg, curModule, &candidate);
	if (bCandInCurrentTu == IsInCurrentTu(reg, curModule, rpBest))
	{
		rbAmbiguous = true;
		rpTied = &candidate;
	}
	else if (bCandInCurrentTu)
	{
		//The current-TU candidate shadows the imported tie.
		rpBest = &candidate;
		outBestBindings = std::move(tryBind);
		outBestTypeArgs = std::move(candTypeArgs);
		rbAmbiguous = false;
	}
}

//v0.13.20 Task 3 review Important 1: an UNSPELLED row STATIC — the
//candidate IS the row and a class member (Maker.echo(7) through the
//type-name head) — never resolves through the generic arm. On a
//GENERIC owner the class's parameters are undetermined on this
//channel, and the emit side's direct-static arm reads no
//InferredTypeArgs (no row minted): pre-fix the call compiled cleanly
//and a List<R> body died at runtime with no compile signal. The
//TemplateRowStaticCandidates guard made the same promise on the infer
//arm; this delivers it at the sweep's throat. A generic FREE
//function's parent is the root, not a class — the free channel is
//unaffected.
//v0.13.20 Task 4: the EXPLICIT spelling is the sanctioned re-opening
//of the channel — the spelled count gates through
//ScoreGenericCandidate's arity arm. v0.13.20 Task 5: the decline is
//STATIC-ONLY — an unspelled INSTANCE call of the same shape carries
//the method's own row through the member call's own-desc operand into
//the frame's second cell (the invoke mints it; gen_method_slot_ops
//and gen_method_slot_nongeneric_class pin non-generic owners, forward
//and recurse pin the open-arg forwarding), and an inferred instantiated
//static carries it the same way (gen_method_slot_static_dualspace),
//so a body that composes its own type parameter in a descriptor-arg
//position executes with both slots reading their own rows
//(gen_method_slot_dualspace) instead of hitting the VM's named
//"generic operation without an instance context" guard. Only the
//receiverless row static keeps a compile-time boundary.
//v0.13.20 Task 5 review: the decline needs a GENERIC owner — on a
//non-generic class the undetermined-channel rationale is void (no
//owner parameters exist), the method's own row alone carries the whole
//generic context, and the direct-static arm mints it through
//MethodOwnRowForInvoke, so the call resolves through the ordinary
//inference arm (gen_method_slot_static_own pins the channel;
//err_gen_method_row_static stays the generic-owner red leg).
//True = the candidate declines the sweep's generic arm; the caller
//passes the call's unspelled state (m_explicitTypeArgs).
static bool DeclinesUnspelledRowStatic(SnFunction &candidate,
	SnFunction *pRow, bool bUnspelled)
{
	if (pRow == &candidate && bUnspelled
		&& candidate.ContainFlags(NF_Static))
	{
		auto *pOwner = candidate.Parent();
		if (pOwner && pOwner->Kind() == NK_ClassDecl
			&& static_cast<SnClassDecl *>(pOwner)->IsGenericDeclaration())
			return true;
	}
	return false;
}

//One candidate's distance score for SweepInvokeCandidates; false = the
//candidate declines. 0.13.1a Task 4 (D4): a generic FREE function's
//type check is the call-site type-argument unification — the ordinary
//distance core scores placeholder formals incompatible — while an
//ordinary candidate scores by the binding-distance core. The call
//shape mirrors Task 2's static arm: named arguments decline (the
//ordinary path reports them). Task 5: the assign-published expected
//type feeds the return-position unification arm; a failed unification
//is retained for the named diagnosis when nothing else binds either.
//v0.13.20 Task 3: the generic identity is the candidate's TEMPLATE
//ROW (TemplateRowOfCallCandidate — itself for a generic free function,
//the row for a generic method's instance CLONE), never the clone
//(which carries no typeParamNames, so the spelled-count exclusion and
//the arity/inference identity would misread it); the unification
//surface stays the candidate — the substituted member the caller
//addressed, whose owner-class leaves are baked concrete. Null row =
//non-generic: the ordinary binding-distance core.
bool ExprResolveAccessor::ScoreInvokeCandidate(
	const GenericInstanceRegistry &generics, SnInvokeExpr &invoke,
	SnFunction &candidate, const std::vector<SnExpression*> &actuals,
	std::vector<FormalBinding> &outBindings,
	std::vector<SnField*> &outTypeArgs, int &rnDistance)
{
	outTypeArgs.clear();
	SnFunction *pRow = TemplateRowOfCallCandidate(generics, candidate);
	//v0.13.14 (T6 review F1): an explicit spelling also excludes
	//NON-generic candidates — arity 0 matches no spelled count (C#
	//overload-resolution candidate removal), so a legal mixed overload
	//set (generic + non-generic, same name) binds the generic instead
	//of tying the instantiated signature against the plain overload.
	if (!m_explicitTypeArgs.empty() && !pRow)
		return false;
	if (!TryBindArgs(actuals, candidate, outBindings))
		return false;
	if (pRow)
	{
		if (DeclinesUnspelledRowStatic(candidate, pRow,
				m_explicitTypeArgs.empty()))
			return false;
		if (!ScoreGenericCandidate(generics, invoke, candidate, *pRow,
				actuals, outTypeArgs))
			return false;
		rnDistance = 0;
		return true;
	}
	rnDistance = ComputeBindingDistance(outBindings);
	return rnDistance >= 0;
}

//The candidate sweep under MatchInvokeAgainst: bind every candidate,
//keep the strictest viable distance, and break equal-distance ties
//toward the current TU's OWN definitions (C# namespace-member / Rust
//local-beats-glob precedent: a local same-shape declaration wins
//silently; only import-vs-import ties stay the loud use-site
//ambiguity). The tied pair is retained for the named diagnostic
//(v0.12.7 V4). Returns the best distance; -1 when nothing binds.
int ExprResolveAccessor::SweepInvokeCandidates(SnInvokeExpr &invoke,
	const std::vector<SnFunction*> &candidates,
	std::vector<FormalBinding> &outBestBindings, bool &rbAmbiguous,
	SnFunction *&rpBest, SnFunction *&rpTied,
	std::vector<SnField*> &outBestTypeArgs)
{
	const std::vector<SnExpression*> actuals = CollectInvokeActuals(invoke);
	auto &reg = m_Env.Registry();
	const uint32_t curModule = reg.OwnerOfContext(*m_pContext);
	auto &generics = reg.DeclaredGenerics();
	//Each sweep owns its inference-failure record: a failure retained
	//by an earlier invoke must never surface on this one.
	m_pGenericInferFailFunc = nullptr;
	int nBestDistance = -1;
	rpBest = nullptr;
	rpTied = nullptr;
	outBestTypeArgs.clear();
	for (auto *pCandidate : candidates)
	{
		std::vector<FormalBinding> tryBind;
		std::vector<SnField*> candTypeArgs;
		int n;
		if (!ScoreInvokeCandidate(generics, invoke, *pCandidate,
				actuals, tryBind, candTypeArgs, n))
			continue;
		if (nBestDistance < 0 || n < nBestDistance)
		{
			nBestDistance = n;
			rpBest = pCandidate;
			outBestBindings = std::move(tryBind);
			outBestTypeArgs = std::move(candTypeArgs);
			rbAmbiguous = false;
		}
		else if (n == nBestDistance)
		{
			BreakEqualDistanceTie(reg, curModule, *pCandidate, tryBind,
				candTypeArgs, rpBest, outBestBindings, outBestTypeArgs,
				rbAmbiguous, rpTied);
		}
	}
	return nBestDistance;
}

//0.9.11 T6 (D10): the constructor-call twin of MatchInvokeAgainst — the
//same bind-then-closest-distance core over the candidate ctors of one
//class/struct. Fully silent: the caller owns the class/struct-flavored
//diagnostics, so no bindings are handed back (codegen rebuilds them from
//the selected ctor's Params()). 0.13.11: the winner's bindings are still
//kept locally, because they drive FixupParamTypesWithBindings — the
//call-site conversion the invoke path performs and this path had never
//done, so an implicitly widened argument was staged at its own width
//instead of the formal's. rbAmbiguous separates a tie at the smallest
//viable distance from a plain no-viable-bind; both answer null.
SnFunction *ExprResolveAccessor::MatchCtorAgainst(
	SyntaxNode &argsOwner,
	const std::vector<SnExpression*> &actuals,
	const std::vector<SnFunction*> &candidates, bool &rbAmbiguous)
{
	rbAmbiguous = false;
	if (candidates.empty())
		return nullptr;

	int nBestDistance = -1;
	SnFunction *pBest = nullptr;
	std::vector<FormalBinding> bestBindings;

	for (auto *pCandidate : candidates)
	{
		std::vector<FormalBinding> tryBind;
		if (!TryBindArgs(actuals, *pCandidate, tryBind))
			continue;
		int n = ComputeBindingDistance(tryBind);
		if (n < 0)
			continue;
		if (nBestDistance < 0 || n < nBestDistance)
		{
			nBestDistance = n;
			pBest = pCandidate;
			bestBindings = std::move(tryBind);
			rbAmbiguous = false;
		}
		else if (n == nBestDistance)
		{
			rbAmbiguous = true;
		}
	}
	if (nBestDistance < 0 || rbAmbiguous)
		return nullptr;
	FixupParamTypesWithBindings(argsOwner, bestBindings);
	return pBest;
}

} //namespace nlang
