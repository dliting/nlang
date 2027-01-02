/*---
    ExprResolverGenericMiss.cpp — the declared-template arm's miss
    diagnostics and the 0.13.1c comparison rescue. Extracted from
    ExprResolverGenericUse.cpp (the file-size guard split; zero
    behavior change).
    v0.13.20 Task 4 尺寸收口：调用的未绑定类型实参措辞（LogUnboundTypeArg /
    LogUnboundMethodTypeArg）自 ExprResolverInvokeDiag.cpp 迁入（零行为变化）。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "ScriptParser.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include <string>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//The declared-template arm's miss diagnostics. The spelling probe is a
//shape rule (the C# one), so three situations funnel here: a live type
//that is not generic; a value/function head whose call collided with
//the shape (`f(a < b, c > (d))` reads as `a<b, c>(d)`); and the plain
//unknown name. Always returns false.
bool ExprResolveAccessor::LogDeclaredGenericMiss(SnGenericTypeExpr &genType,
	const std::string &baseName, SnField *pNonGenericType)
{
	//A type that takes no type arguments says so directly.
	if (pNonGenericType)
	{
		m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
			"The type \"%s\" is not generic: it takes no type arguments.",
			baseName.c_str());
		return false;
	}
	//The head names a VALUE, so the shape collision is what happened;
	//the head's kind picks the fix (function vs other value).
	auto *pValueHead = m_pContext
		? FindFieldInAncestor(baseName, *m_pContext, *m_pAccessor,
			Flags())
		: nullptr;
	if (pValueHead)
		return LogValueHeadMiss(genType, baseName, pValueHead);
	//D10: "not a built-in generic type" misled once the miss was merely
	//an unimported package class — state the miss plainly, then let the
	//package note name the fix when one exists.
	m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
		"Cannot resolve the type: \"%s\".", baseName.c_str());
	MaybeLogPackageHint(baseName, &genType);
	return false;
}

//The value-head arm of LogDeclaredGenericMiss: a function head is
//either a non-generic function or a generic one the site could not
//rewrite (v0.13.14 T6: the call spelling CAN carry type arguments —
//the generic-receiver rewrite owns that shape); any other value head
//tries the 0.13.1c comparison rescue first and names the
//parenthesized fix on failure. Always returns false.
bool ExprResolveAccessor::LogValueHeadMiss(SnGenericTypeExpr &genType,
	const std::string &baseName, SnField *pValueHead)
{
	if (pValueHead->Kind() == NK_Function)
	{
		//v0.13.14 (T6 review F1): a legal mixed overload set (generic +
		//non-generic, same name) makes the arm choice order-dependent
		//on the single entry the value head found — decide by the same
		//entry-set scan the probe uses: when ANY admitted generic
		//function carries the name, the call spelling is the
		//actionable fix.
		//GCC rejects mismatched conditional operands here (MSVC is lax);
		//the probe yields a pointer, so test existence explicitly.
		const bool bGenericExists = m_pContext
			? FindAdmittedGenericFunctionInAncestor(baseName,
				*m_pContext, *m_pAccessor,
				m_Env.Registry().OwnerOfContext(*m_pContext))
				!= nullptr
			: static_cast<SnFunction &>(*pValueHead)
				.IsGenericDeclaration();
		if (bGenericExists)
			m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
				"The generic function \"%s\" is not a type: call it as "
				"%s<...>(...).",
				baseName.c_str(), baseName.c_str());
		else
			m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
				"The function \"%s\" is not generic: it takes no type "
				"arguments.",
				baseName.c_str());
		return false;
	}
	//0.13.1c identity rescue: the head is a value, so the type
	//reading is falsified — try the comparison re-read first; on
	//failure fall through to the named diagnostic unchanged.
	if (TryRescueComparisonReading(genType))
		return false;
	m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
		"The name \"%s\" resolves to a value, not a generic type: "
		"this shape reads as a generic instantiation; if you meant "
		"comparisons as arguments, parenthesize them, for example: "
		"f((a < b), (c > d)).",
		baseName.c_str());
	return false;
}

//v0.13.20 Task 3: the method arm of the unbound wording — the receiver
//call shape names the parameter, with the obj.m<int>(...) spelling
//hint; the free-function texts below stay byte-identical.
static void LogUnboundMethodTypeArg(BuildEnvironment &env,
	SnInvokeExpr &invoke, const std::string &name,
	const SnFunction &failed, const TypeArgInferenceOutcome &outcome)
{
	if (outcome.bMentionedInDeferredFormal)
		env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s in %s(...): a deferred "
			"argument binds it only through its formal; pass a "
			"non-deferred argument or spell the type arguments on the "
			"receiver (e.g. obj.%s<int>(...)).",
			name.c_str(), failed.Name().c_str(),
			failed.Name().c_str());
	else if (outcome.bReturnOnlyUnbound)
		env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s in %s(...): %s appears "
			"only in the return type; assign the result to a typed "
			"target or spell it on the receiver (e.g. obj.%s<int>(...)).",
			name.c_str(), failed.Name().c_str(), name.c_str(),
			failed.Name().c_str());
	else
		env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s in %s(...): no argument "
			"of this call determines it; spell the type arguments on "
			"the receiver (e.g. obj.%s<int>(...)).",
			name.c_str(), failed.Name().c_str(),
			failed.Name().c_str());
}

//v0.13.14 (T6, D7): the unbound-parameter arm of
//MaybeLogGenericInferFailure — locates the first unbound ordinal, then
//picks the wording by what bound: a deferred argument's formal mentions
//the parameter (C# CS0411 precedent), a return-only parameter points at
//an assignment target, the plain shape names the parameter alone.
//v0.13.20 Task 4 size split: moved from ExprResolverInvokeDiag.cpp; the
//method-owned verdict is the caller's (IsMethodOwnedCandidate stays
//with its other consumers there).
void ExprResolveAccessor::LogUnboundTypeArg(SnInvokeExpr &invoke,
	const TypeArgInferenceOutcome &outcome, const SnFunction &failed,
	bool bMethodOwned)
{
	size_t unboundOrdinal = outcome.bindings.size();
	for (size_t o = 0; o < outcome.bindings.size(); ++o)
		if (!outcome.bindings[o])
		{
			unboundOrdinal = o;
			break;
		}
	const std::string name = ParamDisplayName(failed, unboundOrdinal);
	//v0.13.20 Task 3: the method arm takes the receiver-form wording
	//(LogUnboundMethodTypeArg above).
	if (bMethodOwned)
	{
		LogUnboundMethodTypeArg(m_Env, invoke, name, failed, outcome);
		return;
	}
	if (outcome.bMentionedInDeferredFormal)
		m_Env.Log(CLL_Error, invoke.Location(),
			"cannot infer the type argument %s for the function "
			"\"%s\": a deferred argument binds it only through its "
			"formal; pass a non-deferred argument or spell the "
			"type arguments explicitly.",
			name.c_str(), failed.Name().c_str());
	else if (outcome.bReturnOnlyUnbound)
		m_Env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s: %s appears only in "
			"the return type; assign the result to a typed target.",
			name.c_str(), name.c_str());
	else
		m_Env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s from this call.",
			name.c_str());
}

//Shape discovery for the rescue: the misread call must sit directly in
//an argument list — the generic head's parent is the creating SnNewExpr
//and that node's parent is the call (or outer creation) whose argument
//list splices. Returns the misread node and sets \p ppList to the
//argument list, or returns null when the shape does not splice.
//ppList is the target list's identity token (RescueStash.pList): the
//owner shape decides the concrete view type (invoke params are the
//postfix-callee-filtered view since 0.13.13a D-3), and the token is
//only ever compared for address identity.
static SnNewExpr *FindRescuableMisread(SnGenericTypeExpr &genType,
	void *&ppList)
{
	auto *pParent = genType.Parent();
	if (!pParent || pParent->Kind() != NK_NewExpr)
		return nullptr;
	auto *pMisread = static_cast<SnNewExpr *>(pParent);
	if (pMisread->ClassName() != &genType)
		return nullptr;
	auto *pOwner = pMisread->Parent();
	if (!pOwner)
		return nullptr;
	if (pOwner->Kind() == NK_InvokeExpr)
		ppList = static_cast<void *>(
			&static_cast<SnInvokeExpr *>(pOwner)->Params());
	else if (pOwner->Kind() == NK_NewExpr)
		ppList = static_cast<void *>(
			&static_cast<SnNewExpr *>(pOwner)->Args());
	return ppList ? pMisread : nullptr;
}

//0.13.1c identity rescue: the head resolved to a value, so the type
//reading of `a<b, c>(d)` is falsified and the comparison reading is the
//only sound one (the name-partition invariant). Re-parse the span's
//verbatim source bytes in forced comparison reading. True = splice
//staged for the owning list's exit; false = fall back to the 0.13.1b
//diagnostic unchanged.
bool ExprResolveAccessor::TryRescueComparisonReading(
	SnGenericTypeExpr &genType)
{
	void *pList = nullptr;
	auto *pMisread = FindRescuableMisread(genType, pList);
	if (!pMisread)
		return false;

	//Span text: the verbatim source bytes captured at reduce time
	//(SnNewExpr::SpanText) — an AST re-render would compress whitespace
	//and break the fragment-to-file column correspondence, and multi-line
	//spans would lose their line structure. No captured bytes (a
	//different creating arm) means no rescue.
	const std::string &sSpan = pMisread->SpanText();
	if (sSpan.empty())
		return false;

	auto *pSpanStart = static_cast<const ScriptLocation *>(
		genType.Location());
	NLANG_ASSERT(pSpanStart);
	std::vector<SnExpression*> rescued;
	if (!ScriptParser::ParseFragment(sSpan, *pSpanStart, rescued))
	{
		//The span is not well-formed comparisons (an empty argument
		//list, a stray token shape). Discard whatever parsed and let
		//the caller log the 0.13.1b diagnostic unchanged.
		for (auto *pArg : rescued)
			DeleteNode(pArg);
		return false;
	}

	//Wait for the owning list's exit — splicing mid-pass would mutate
	//a list whose iterators are live (ResolveExpressionList range-for).
	RescueStash stash;
	stash.pList = pList;
	stash.pMisread = pMisread;
	stash.rescued = std::move(rescued);
	m_rescueStash.push_back(std::move(stash));
	return true;
}

} //namespace nlang
