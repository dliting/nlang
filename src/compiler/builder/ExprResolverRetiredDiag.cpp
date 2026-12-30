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

//v0.16.30 review fix: the class rows are the standard library's own
//containers — the gate asks whether THIS compilation authors a type
//of the receiver's name. A project module declaring `class Dict`
//owns the miss (the receiver's vocabulary is the user's); none does,
//and the receiver must be the library's container. The receiver
//field itself is deliberately not interrogated: a generic container
//receiver resolves to a synthetic instantiation with no owner tag,
//so the name-level question is the one the registry can answer for
//every shape. retire_user_class_dict pins the skip,
//dict_count_retired_hint the fire.
bool ProjectModuleDeclaresType(const std::string &className,
	ModuleRegistry &registry)
{
	const uint32_t count = registry.ModuleCount();
	for (uint32_t i = 0; i < count; ++i)
	{
		if (registry.IsLibraryModule(i) || registry.IsExternal(i)
			|| registry.IsPreludeModule(i))
			continue;
		if (registry.FindModuleType(registry.ModulePathOf(i),
				className) != nullptr)
			return true;
	}
	return false;
}

//v0.16.30 review fix: the invoke's callee is a member expression whose
//receiver expression resolved at all (instance value, type-qualified
//name, this, a field chain). Such a miss belongs to the receiver's own
//vocabulary — the retirement tables never speak over it.
bool CalleeIsResolvedMember(SnInvokeExpr &invoke)
{
	SyntaxNode *pParent = invoke.Parent();
	if (pParent == nullptr || pParent->Kind() != NK_MemberExpr)
		return false;
	auto &snMember = static_cast<SnMemberExpr &>(*pParent);
	SnExpression *pOuter = snMember.Outer();
	return pOuter != nullptr && pOuter->IsResolved();
}

//v0.16.30 review fix: does ANY module registered in this compilation
//declare a function named calleeName? A hit means the bare miss is a
//visibility story (a private or qualified-only same-name function the
//call could not reach) — the retirement claim "the name is gone" would
//be false, so the arm stays silent and the generic text holds.
bool AnyModuleDeclaresFunction(const std::string &calleeName,
	ModuleRegistry &registry)
{
	const uint32_t count = registry.ModuleCount();
	for (uint32_t i = 0; i < count; ++i)
	{
		const std::string &path = registry.ModulePathOf(i);
		if (!registry.ModuleFunctions(path, calleeName).empty())
			return true;
	}
	return false;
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
//v0.16.30 review fix: a table hit may only fire where the miss is
//genuinely the retired name's own — the package arm requires the
//row's module path on a qualified call, skips a resolved member
//receiver entirely, and on a bare call stays silent once any module
//in the compilation declares a live same-name function; the class arm
//requires the receiver class to come from outside this build's own
//sources. retire_member_miss_print and friends pin every gate edge.
bool ExprResolveAccessor::MaybeLogRetiredNameMiss(SnInvokeExpr &invoke,
	const std::string &modulePath)
{
	if (const RetiredPackageFunction *pRetired =
			FindRetiredPackageFunction(invoke.CalleeName()))
	{
		bool bSpeaksForThisMiss = false;
		if (!modulePath.empty())
		{
			//The qualified shape names its module: the row fires only
			//under its own path (io.print and thread.failure stay;
			//util.print and lib.print keep the generic text).
			bSpeaksForThisMiss = modulePath == pRetired->modulePath;
		}
		else if (!CalleeIsResolvedMember(invoke))
		{
			//Bare spelling: fire only while no module in the
			//compilation holds a live same-name function (the shadow
			//gate — retire_shadow_module pins it).
			bSpeaksForThisMiss = !AnyModuleDeclaresFunction(
				invoke.CalleeName(), m_Env.Registry());
		}
		//else: a resolved member receiver (instance, type-qualified,
		//this, field chain) — the miss is the receiver's vocabulary.
		if (bSpeaksForThisMiss)
		{
			m_Env.Log(CLL_Error, invoke.Location(),
				"%s is retired; write %s.",
				pRetired->retiredForm, pRetired->replacement);
			return true;
		}
	}
	//The class-member arm: an instance receiver already resolved to a
	//class declaration names the (class, member) row (Dict.count() and
	//friends) — but only when this compilation did not author a type
	//of that name itself (retire_user_class_dict pins the owner gate;
	//the stdlib containers arrive as library units or package images).
	const std::string receiverClass = ReceiverClassNameOf(invoke);
	if (!receiverClass.empty() && !ProjectModuleDeclaresType(
			receiverClass, m_Env.Registry()))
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
