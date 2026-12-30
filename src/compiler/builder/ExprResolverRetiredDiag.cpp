/*-----------------------------------------------------------------------------
    nlang/compiler/builder/ExprResolverRetiredDiag.cpp
    v0.16.30: the compile-time named-retirement arms of the not-found
    branch. Extracted from ExprResolverInvokeDiag.cpp at birth (the
    source-size guard ceilings): LogInvokeFailure keeps one call here,
    the tables stay in RetiredNames.cpp, the receiver derivation rides
    along. A hit replaces the generic not-found text and returns —
    MaybeLogPackageHint and MaybeLogTypeMemberHint never run for it.
-----------------------------------------------------------------------------*/

#include "ExprResolver.h"
#include "RetiredNames.h"

namespace nlang
{
namespace
{

//v0.16.30: the retired-class-member arm's receiver derivation — the
//invoke's callee must be a member expression whose receiver expression
//resolved to a class declaration (the instance shape d.count()).
//Every other shape (bare calls, type-qualified static receivers,
//unresolved receivers) derives nothing and the arm skips.
std::string ReceiverClassNameOf(SnInvokeExpr &invoke)
{
	SyntaxNode *pParent = invoke.Parent();
	if (pParent == nullptr || pParent->Kind() != NK_MemberExpr)
		return std::string();
	auto &snMember = static_cast<SnMemberExpr &>(*pParent);
	SnExpression *pOuter = snMember.Outer();
	if (pOuter == nullptr || !pOuter->IsResolved())
		return std::string();
	SnField *pType = pOuter->EvalDataType();
	if (pType == nullptr || pType->Kind() != NK_ClassDecl)
		return std::string();
	return pType->Name();
}

} //namespace

//v0.16.30: compile-time named retirement. A deleted stdlib name's miss
//reports the retirement and its replacement instead of the generic
//text — the name is gone, so MaybeLogPackageHint has no package to
//point at and the note is the guidance's only source; unlike that
//hint, no import state gates it. Only the invoke shape reaches this
//arm (a chain's middle segment never does — io_func_chain_retired pins
//that boundary), and a resolved user-declared namesake never gets here
//at all (name resolution succeeded).
bool ExprResolveAccessor::MaybeLogRetiredNameMiss(SnInvokeExpr &invoke)
{
	if (const RetiredPackageFunction *pRetired =
			FindRetiredPackageFunction(invoke.CalleeName()))
	{
		m_Env.Log(CLL_Error, invoke.Location(),
			"%s is retired; write %s.",
			pRetired->retiredForm, pRetired->replacement);
		return true;
	}
	//The class-member arm: an instance receiver already resolved to a
	//class declaration names the (class, member) row (Dict.count() and
	//friends). The table opens empty in v0.16.30 Task 1; the derivation
	//returns "" for every other shape and the arm skips.
	const std::string receiverClass = ReceiverClassNameOf(invoke);
	if (!receiverClass.empty())
	{
		if (const RetiredClassMember *pMember = FindRetiredClassMember(
				receiverClass, invoke.CalleeName()))
		{
			m_Env.Log(CLL_Error, invoke.Location(),
				"%s.%s() is retired; write %s instead.",
				pMember->className, pMember->name, pMember->replacement);
			return true;
		}
	}
	return false;
}

} //namespace nlang
