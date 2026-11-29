/*---
    ExprResolverInvoke.cpp — 调用解析（参数前置、成功尾、失败诊断）
    从 ExprResolver.cpp 抽取（2026-09-26 可维护性重构，零行为变化）。
    2026-10-12 source-size 拆分：候选收集与重载匹配迁入
    ExprResolverInvokeMatch.cpp；2026-11-29 source-size 拆分：调用形态
    拒绝三闸迁入 ExprResolverInvokeReceiver.cpp。
---*/
#include "ExprResolver.h"
#include "RefBindJudgment.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//Phase 13: delegate call — the callee name resolves to a func-typed
//value (local / param / class field) rather than a function. Name
//lookup order puts the func value first (Python-style shadowing of a
//same-named function); every path inside consumes the invoke.
bool ExprResolveAccessor::TryBindDelegateCall(SnInvokeExpr &snInvoke)
{
	if (auto *pDelegateField = FindDelegateTarget(snInvoke))
	{
		//v0.13.14 (T6): the spelled type-argument head names the
		//GENERIC function — a func value cannot take type arguments.
		//Value-first shadowing put the local here; the head is the
		//user's disambiguation intent, so the delegate binding declines
		//into the named error and the call stays unresolved.
		if (snInvoke.ExplicitTypeArgHead())
		{
			m_Env.Log(CLL_Error, snInvoke.Location(),
				"The func value \"%s\" cannot take type arguments: "
				"the name resolves to a func value, not a generic "
				"function.",
				snInvoke.CalleeName().c_str());
			return true;
		}
		BindDelegateInvoke(snInvoke, pDelegateField);
		return true;
	}
	return false;
}

//v0.13.14 (T6, D7): the deferred-actual roster — the shared predicate
//of CollectDeferredArgs (below) and the call-site inference's stage-1
//skip (TypeArgInference.cpp), so the two rosters cannot drift. The
//untyped probes only read kind/resolved/target state; the non-const
//signatures serve the callers that then set the target.
bool IsDeferredInvokeActual(const SnExpression &expr)
{
	auto &probe = const_cast<SnExpression &>(expr);
	return UntypedInitListOf(probe) || UntypedLambdaOf(probe);
}

//0.9.0: the deferred arguments of this call — untyped shapes whose
//target type can only be the chosen overload's formal: the bare brace
//argument, and (0.13.10) the lambda (the IsDeferredInvokeActual
//roster). Empty for every other argument shape. 0.9.13 B2: a named
//argument `name = {...}` keeps its SnNamedArgExpr wrapper in the
//deferred list (the skip-list matches Params() entries by identity);
//the gate tests the inner expression.
std::vector<SnExpression*> CollectDeferredArgs(
	SnInvokeExpr &invoke)
{
	std::vector<SnExpression*> deferredArgs;
	for (auto &param : invoke.Params())
	{
		SnExpression *pTest = &param;
		if (param.Kind() == NK_NamedArgExpr)
			pTest = static_cast<SnNamedArgExpr&>(param).Inner();
		if (IsDeferredInvokeActual(*pTest))
			deferredArgs.push_back(&param);
	}
	return deferredArgs;
}

//Failure-tail sweep of the deferred arguments: resolve them
//directly so the generic missing-target diagnostic still fires (the
//call's own diagnostics above stay).
static void AcceptDeferredArgs(ISyntaxNodeVisitor &visitor,
	const std::vector<SnExpression*> &deferredArgs)
{
	for (auto *pArg : deferredArgs)
		if (!pArg->IsResolved())
			pArg->Accept(visitor);
}

//0.9.13 B2: the named-argument wrapper that holds pInner (`name = {...}`
//binds through its SnNamedArgExpr wrapper — the wrapper, not the inner,
//is accepted so its Access() propagates the inner's resolution to the
//invoke's child list; mirrors TryFixupNamedArgBinding). Null for a
//positional argument.
static SnExpression *NamedArgWrapperOf(SnInvokeExpr &invoke,
	const SnExpression *pInner)
{
	for (auto &child : invoke.Children())
	{
		if (child.Kind() != NK_NamedArgExpr)
			continue;
		auto &named = static_cast<SnNamedArgExpr&>(child);
		if (named.Inner() == pInner)
			return static_cast<SnExpression*>(&named);
	}
	return nullptr;
}

//0.13.10: the exported pair of the deferred-argument discipline for the
//paths that pre-resolve arguments in the caller scope (member-receiver
//and module-qualified calls): the skip-list for their eager pass, and
//the sweep their failure tails owe once the consumed member stops the
//walker. Both are idempotent — an argument the success channel already
//typed drops out of a later recompute.
void SweepDeferredInvokeArgs(ISyntaxNodeVisitor &visitor,
	SnInvokeExpr &invoke)
{
	auto deferredArgs = CollectDeferredArgs(invoke);
	AcceptDeferredArgs(visitor, deferredArgs);
}

//0.9.0: argument prologue of Access(SnInvokeExpr&) — collect the deferred
//bare brace arguments, resolve every other argument, and validate the
//call syntax. On either failure the sweep runs (the brace args still get
//their missing-target diagnostic) and the call stays unresolved.
bool ExprResolveAccessor::ResolveInvokeArguments(SnInvokeExpr &snInvoke,
	std::vector<SnExpression*> &deferredArgs)
{
	//0.9.0 (D11): a bare `{...}` argument has no type until an overload
	//is chosen — the chosen formal's type becomes its target. Keep
	//ResolveExpressionList off them and resolve them in
	//ResolveInvokeWithFunc; every exit that leaves the call unresolved
	//sweeps them through a direct Accept first.
	deferredArgs = CollectDeferredArgs(snInvoke);

	if (!ResolveExpressionList(snInvoke.Params(), &deferredArgs))
	{
		AcceptDeferredArgs(*m_pVisitor, deferredArgs);
		return false;
	}

	//Phase 9c: caller-side syntax validation — independent of candidates.
	//Reports specific errors for structural issues that no overload can
	//satisfy (e.g. positional arg after named, duplicate named names).
	if (!ValidateInvokeSyntax(snInvoke))
	{
		AcceptDeferredArgs(*m_pVisitor, deferredArgs);
		return false;
	}
	return true;
}

//Chosen-callee admission gates of Access(SnInvokeExpr&) — the Phase 12
//bare-method reject and friends. False = rejected with its diagnostic;
//the deferred-argument sweep has run and the call stays unresolved.
//v0.13.9 phase 4: the out-argument veto on virtual methods is gone —
//out actuals fail at their own retirement diagnostic first.
bool ExprResolveAccessor::AdmitChosenCallee(SnInvokeExpr &snInvoke,
	SnFunction *pCallee, const std::vector<FormalBinding> &bindings,
	const std::vector<SnExpression*> &deferredArgs)
{
	if (RejectBareMethodCall(snInvoke, pCallee))
	{
		AcceptDeferredArgs(*m_pVisitor, deferredArgs);
		return false;
	}
	if (RejectTypeNameInstanceCall(snInvoke, pCallee))
	{
		AcceptDeferredArgs(*m_pVisitor, deferredArgs);
		return false;
	}
	return true;
}

void ExprResolveAccessor::Access(SnInvokeExpr &snInvoke)
{
	NLANG_ASSERT(!snInvoke.IsResolved());

	std::vector<SnExpression*> deferredArgs;
	if (!ResolveInvokeArguments(snInvoke, deferredArgs))
		return;

	if (TryBindDelegateCall(snInvoke))
	{
		//A delegate call gates arguments against func signature slots, not
		//named formals — a deferred brace argument has no target to infer
		//from. The delegate gate already reported it; the sweep adds the
		//missing-target diagnostic and the call stays unresolved.
		AcceptDeferredArgs(*m_pVisitor, deferredArgs);
		return;
	}

	SnFunction *pCallee;
	std::vector<FormalBinding> bindings;
	std::vector<SnFunction*> candidates;
	bool bNameMatchedImported = false;
	bool bVisibilityHintLogged = false;
	bool bAmbiguousCall = false;
	auto res = FindFuncByInvoke(pCallee, snInvoke, bindings,
		bNameMatchedImported, bVisibilityHintLogged, &candidates,
		&bAmbiguousCall);

	if (!AdmitChosenCallee(snInvoke, pCallee, bindings, deferredArgs))
		return;

	if (res == FFR_FuncNameNotFound && RejectCrossNamespaceCall(snInvoke))
	{
		AcceptDeferredArgs(*m_pVisitor, deferredArgs);
		return;
	}

	if (res == FFR_ExactMatch || res == FFR_ApproximateMatch)
	{
		//M3b: the success tail is shared with the module-qualified call
		//path. A false return means an argument failed to bind (diagnostic
		//already logged) — leave the invoke unresolved.
		(void)ResolveInvokeWithFunc(snInvoke, *pCallee, res, bindings);
		return;
	}

	ResolveFailedInvoke(snInvoke, res, pCallee, bNameMatchedImported,
		bVisibilityHintLogged, candidates, deferredArgs,
		bAmbiguousCall);
}

//The failure tail of Access(SnInvokeExpr). 0.9.0: an unresolved call
//whose name addresses a class is a constructor call — functions keep
//priority (the overload lookup already failed), and a foreign same-name
//function keeps the visibility hint as the complete diagnosis.
//Module import visibility (F20/M4): the "not visible here" hint is the
//complete diagnosis — appending the generic failure text would only
//blur it.
void ExprResolveAccessor::ResolveFailedInvoke(SnInvokeExpr &snInvoke,
	FindFuncResult res, SnFunction *pCallee, bool bNameMatchedImported,
	bool bVisibilityHintLogged, const std::vector<SnFunction*> &candidates,
	const std::vector<SnExpression*> &deferredArgs,
	bool bAmbiguousCall)
{
	if (bVisibilityHintLogged)
		return;
	//0.9.0: the ctor fallback binds arguments by count only — a deferred
	//brace argument has no formal to infer its target from, so the ctor
	//route must not consume the call (a resolved call with an unresolved
	//argument would reach the backend). The generic failure text plus the
	//sweep's missing-target diagnostic is the complete report.
	//v0.12.7 M1: the one arm that KNOWS its formal is Array(dims) — the
	//dims formal is int[], so the deferred literal there is inferable;
	//a successful inference re-opens the gate below. rbSwept marks that
	//the helper's Accepts already diagnosed the failures — the tail sweep
	//must not repeat them.
	bool bArgsAdmissible = deferredArgs.empty();
	bool bArgsSwept = false;
	if (!bArgsAdmissible && res == FFR_FuncNameNotFound)
	{
		bArgsAdmissible = TryInferArrayDimsDeferredArgs(snInvoke,
			deferredArgs, bArgsSwept);
	}
	if (res == FFR_FuncNameNotFound && bArgsAdmissible
		&& TryResolveCtorInvoke(snInvoke))
		return;
	LogInvokeFailure(snInvoke, res, pCallee, bNameMatchedImported,
		candidates, bAmbiguousCall);
	if (!bArgsSwept)
		AcceptDeferredArgs(*m_pVisitor, deferredArgs);
}

//Phase 9c: validate caller-side argument syntax (candidate-independent).
//Reports specific errors for:
//  - positional arg following a named arg
//  - duplicate name in named args (e.g. foo(a=1, a=2))
//Returns true if well-formed; false after logging.
bool ExprResolveAccessor::ValidateInvokeSyntax(const SnInvokeExpr &invoke)
{
	bool bSeenNamed = false;
	std::set<std::string> seenNames;
	for (auto &actual : invoke.Params())
	{
		if (actual.Kind() != NK_NamedArgExpr)
		{
			if (bSeenNamed)
			{
				m_Env.Log(CLL_Error, actual.Location(),
					"positional argument cannot follow a named argument in "
					"call to \"%s\".",
					invoke.CalleeName().c_str());
				return false;
			}
			continue;
		}
		auto &named = static_cast<const SnNamedArgExpr&>(actual);
		bSeenNamed = true;
		auto [it, inserted] = seenNames.emplace(named.Name());
		if (!inserted)
		{
			m_Env.Log(CLL_Error, named.Location(),
				"duplicate named argument \"%s\" in call to \"%s\".",
				named.Name().c_str(), invoke.CalleeName().c_str());
			return false;
		}
	}
	return true;
}

//The candidate collection and overload matching of the invoke paths
//(SearchFuncScope / SearchEnumScope / SearchSuperclassChain /
//CollectInvokeCandidates / FindFuncByInvoke / MatchInvokeAgainst) live
//in ExprResolverInvokeMatch.cpp (2026-10-12 source-size split).

//M3b: the SUCCESS tail of Access(SnInvokeExpr), shared with the
//module-qualified call path so both bind a callee exactly alike.
//Phase 13: the func-ref argument binder of ResolveInvokeWithFunc
//(source-size split). Argument-position function references bind
//against the formal func types of the chosen overload
//(ComputeBindingDistance already required an exact signature match for
//candidacy). Step 2 adds the receiver-bound member form (c.foo).
bool ExprResolveAccessor::BindArgFuncRefs(
	std::vector<FormalBinding> &bindings)
{
	for (auto &b : bindings)
	{
		if (b.kind == FormalBinding::B_Default || !b.pCallerExpr)
			continue;
		if (IsUnboundFuncRef(*b.pCallerExpr))
		{
			if (!BindFuncRefToExpected(m_Env,
				*static_cast<SnIdentifierExpr*>(b.pCallerExpr),
				b.pFormal->EvalDataType()))
				return false;
		}
		else if (IsUnboundMemberFuncRef(*b.pCallerExpr)
			&& !BindMemberFuncRefToExpected(m_Env,
				*static_cast<SnMemberExpr*>(b.pCallerExpr),
				b.pFormal->EvalDataType(), this))
			return false;
	}
	return true;
}

//M3b: the SUCCESS tail of Access(SnInvokeExpr), shared with the
//module-qualified call path so both bind a callee exactly alike.
bool ExprResolveAccessor::ResolveInvokeWithFunc(SnInvokeExpr &invoke,
	SnFunction &func, FindFuncResult match,
	std::vector<FormalBinding> &bindings)
{
	if ((match == FFR_ExactMatch || match == FFR_ApproximateMatch)
		&& !BindArgFuncRefs(bindings))
		return false;

	//0.9.0: deferred bare brace arguments bind now — the chosen formal's
	//declared type is the init list's target. A false return (diagnostic
	//logged) leaves the invoke unresolved, mirroring the func-ref path.
	//v0.13.14 (T6, D7): the callee rides along — a generic declaration's
	//deferred arguments take the SUBSTITUTED formal (stage 2), not the
	//placeholder-bearing raw one.
	if (!ResolveDeferredArgs(invoke, bindings, &func))
		return false;

	//v0.13.9 phase 3 Task 5: the &-argument judgment (RefBindJudgment.cpp)
	//— the SAME judgment as a &-binding initializer, on raw argument
	//types (before the approximate cast fixup), with promotion marking.
	if (!::nlang::RejectRefBindCallArgs(m_Env, bindings))
		return false;

	if (match == FFR_ApproximateMatch)
		FixupParamTypesWithBindings(invoke, bindings);
	invoke.SetBindings(std::move(bindings));
	//A void return resolves to a null EvalDataType here — the established
	//void-invoke convention.
	ResolveFieldExprAs(invoke, &func);
	//0.13.1a Task 4 (D4): the template row's placeholder return types as
	//the inferred arguments at this call site — the value slot carries
	//the concrete type the caller sees (`identity(3)` is an Int32 here).
	if (func.IsGenericDeclaration() && !invoke.InferredTypeArgs().empty())
		SubstituteInvokeReturnType(invoke, func);
	BindArrayTypeToken(invoke);
	return true;
}

//0.9.0: the deferred arguments of the chosen overload — the formal's
//declared type is the target (the same declaration field shape the
//assignment site passes as InferredTarget; 0.13.10: a lambda argument
//takes it as its expected function type). False when any of them
//failed to resolve; its diagnostic is already logged.
//0.9.13 B2: named arguments resolve through their SnNamedArgExpr wrapper.
//0.13.10 Task 7: a deferred argument is CALLER code — it hangs off the
//invoke in the caller's tree, never in the callee's scope. The member-
//receiver path reaches this channel with the receiver-class context and
//the parent-only flag still active (its callee lookup needed them);
//anchor the resolution at the invoke itself and clear the flag, so the
//argument's walk follows the caller's scope chain. The bare path
//arrives with the caller context already set — the anchor is the same
//chain, one hop shallower.
//v0.13.14 (T6, D7) stage 2: a generic callee (pCallee) whose type
//arguments this call already bound (stage 1 / the explicit spelling)
//publishes the formal's CONCRETE type to the deferred argument — the
//bound arguments substitute into the formal's type tree through the
//instance-substitution channel (the SubstituteInvokeReturnType
//discipline: a transient copy whose resolved field is registry-owned
//and outlives it). An unresolved substitution falls back to the raw
//formal (the declaration's own diagnostic already fired; re-resolving
//the name here would consult the wrong scope).
bool ExprResolveAccessor::ResolveDeferredArgs(
	SnInvokeExpr &invoke, std::vector<FormalBinding> &bindings,
	SnFunction *pCallee)
{
	SyntaxNode *pSavedContext = m_pContext;
	const bool bParentOnly = ContainFlags(ERF_SearchInParentOnly);
	m_pContext = &invoke;
	RemoveFlags(ERF_SearchInParentOnly);
	bool bOK = true;
	for (auto &b : bindings)
	{
		if (b.kind == FormalBinding::B_Default || !b.pCallerExpr)
			continue;
		SnField *pTarget = SubstitutedFormalTarget(b, invoke, pCallee);
		if (auto *pInitList = UntypedInitListOf(*b.pCallerExpr))
			pInitList->InferredTarget(pTarget);
		else if (auto *pLambda = UntypedLambdaOf(*b.pCallerExpr))
			pLambda->InferredTarget(pTarget);
		else
			continue;
		SnExpression *pArg = NamedArgWrapperOf(invoke, b.pCallerExpr);
		if (!pArg)
			pArg = b.pCallerExpr;
		pArg->Accept(*m_pVisitor);
		if (!pArg->IsResolved())
			bOK = false;
	}
	m_pContext = pSavedContext;
	if (bParentOnly)
		AddFlags(ERF_SearchInParentOnly);
	return bOK;
}

//v0.13.14 (T6, D7) stage 2: the deferred argument's target formal —
//a generic callee's formal with the call's bound type arguments
//substituted in (the SubstituteInvokeReturnType discipline: a transient
//copy whose resolved field is registry-owned and outlives it); an
//unresolved substitution falls back to the raw formal (the
//declaration's own diagnostic already fired; re-resolving the name here
//would consult the wrong scope).
SnField *ExprResolveAccessor::SubstitutedFormalTarget(
	const FormalBinding &b, SnInvokeExpr &invoke, SnFunction *pCallee)
{
	SnField *pTarget = b.pFormal;
	if (pCallee && pCallee->IsGenericDeclaration()
		&& !invoke.InferredTypeArgs().empty())
	{
		if (auto *pFormalType = b.pFormal->Type())
		{
			std::unique_ptr<SnFieldExpr> pSubstituted(
				SubstituteTypeExpr(*pFormalType,
					invoke.InferredTypeArgs()));
			if (pSubstituted && pSubstituted->IsResolved())
				pTarget = pSubstituted->Field();
		}
	}
	return pTarget;
}


//The failure diagnostics of the invoke paths live in
//ExprResolverInvokeDiag.cpp (LogInvokeFailure and its MaybeLog* sweeps).

} //namespace nlang
