/*---
    ExprResolverQualifiedMember.cpp - the member arm of the qualified
    type-value route (split out of ExprResolverQualified.cpp when that
    file hit the 500-line source-size guard, v0.15.2). The behavior is
    the moved code verbatim plus the H3 receiver gate.
---*/
#include "ExprResolver.h"
#include "SnMisc.h"
#include "SnTypes.h"
#include "SnExtraTypes.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "ModuleRegistry.h"
#include <string>

namespace nlang
{

//The member arm of TryResolveQualifiedTypeValue (split at the 50-line
//cap): gate + bind, or decline. The decline is NOT terminal — the
//generic path re-walks the chain and can still resolve it through the
//module-variable arms (`tm.Holder.A` with a module variable A compiles
//today), so the type-member note never fires here: its sites are
//terminal only (v0.13.25 B3 review High: an emission at this decline
//broke previously-compiling code — the note's error level fails the
//build).
bool ExprResolveAccessor::BindQualifiedTypeMember(SnMemberExpr &snMember,
	SnField *pType, const std::string &memberName)
{
	SnField *pMember = pType->FindField(memberName);
	if (pMember == nullptr
		|| !AccessAdmitted(m_Env.Registry(), *pMember, *m_pAccessor))
		return false;

	//v0.15.0.f2 H3: the qualified type-name receiver is the mirror of
	//the bare type-name arms — a type has no instance context, so an
	//instance field through `lib.Point.x` / `lib.Box.v` is rejected
	//with the same receiver-object guidance the unqualified spelling
	//gets. Struct fields are always instance fields.
	const bool bInstanceField =
		(pMember->Kind() == NK_ClassField
			&& !pMember->ContainFlags(NF_Static))
		|| pMember->Kind() == NK_StructField;
	if (bInstanceField)
	{
		m_Env.Log(CLL_Error, snMember.Location(),
			"the instance field \"%s\" must be accessed through a "
			"receiver object.", pMember->Name().c_str());
		return true;
	}

	//Bind tip + member exactly like FinishResolvedMember does.
	ResolveFieldExprAs(static_cast<SnFieldExpr &>(*snMember.Inner()),
		pMember);
	ResolveFieldExprAs(snMember, pMember);
	FinishConsumedMember(snMember);
	return true;
}


} //namespace nlang
