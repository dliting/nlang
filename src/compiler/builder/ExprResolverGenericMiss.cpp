/*---
    ExprResolverGenericMiss.cpp — the declared-template arm's miss
    diagnostics and the 0.13.1c comparison rescue. Extracted from
    ExprResolverGenericUse.cpp (the file-size guard split; zero
    behavior change).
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
		m_Env.Log(CLL_Error, genType.Location(),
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
	m_Env.Log(CLL_Error, genType.Location(),
		"Cannot resolve the type: \"%s\".", baseName.c_str());
	MaybeLogPackageHint(baseName);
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
			m_Env.Log(CLL_Error, genType.Location(),
				"The generic function \"%s\" is not a type: call it as "
				"%s<...>(...).",
				baseName.c_str(), baseName.c_str());
		else
			m_Env.Log(CLL_Error, genType.Location(),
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
	m_Env.Log(CLL_Error, genType.Location(),
		"The name \"%s\" resolves to a value, not a generic type: "
		"this shape reads as a generic instantiation; if you meant "
		"comparisons as arguments, parenthesize them, for example: "
		"f((a < b), (c > d)).",
		baseName.c_str());
	return false;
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
