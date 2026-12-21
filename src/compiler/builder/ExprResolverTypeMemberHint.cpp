/*-----------------------------------------------------------------------------
    nlang/compiler/builder/ExprResolverTypeMemberHint.cpp
    v0.13.25 B3 (spec §2.2): the type-qualified member-miss note — the
    owner-type dimension of the reverse lookup (SubModulesDeclaringType-
    Member). New B3 code; the D-9 submodule hint machinery stays in
    ExprResolverStdLib.cpp, and the family's shared text skeleton lives
    there (NoteText.h seam).
-----------------------------------------------------------------------------*/

#include "ExprResolver.h"
#include "ModuleRegistry.h"
#include "NoteText.h"
#include <string>
#include <vector>

namespace nlang
{
namespace
{

//v0.13.25 B3: the owner-type dimension's face over the shared D-9 text
//skeleton (MemberNoteText) — the middle clause names the owning type,
//the reference spelling carries the type segment.
std::string TypeMemberNoteText(const std::string &packagePath,
	const std::string &typeName, const std::string &memberName,
	const std::vector<std::string> &candidates, bool needsImport)
{
	return MemberNoteText(memberName,
		"is a member of type '" + typeName + "' in", packagePath,
		"." + typeName + "." + memberName, candidates, needsImport);
}

//v0.13.25 B3: the receiver derivation the identifier/invoke wrappers
//share — the member expression's receiver must bind a TYPE declaration
//(or an enum member, re-anchored to its owning enum, mirroring the
//receiver switch's `Color.Blue.rank()` rule). Identifier and member
//expressions are the whitelisted carriers; every other receiver shape
//(a variable, a call result, an array element — the instance shapes)
//returns null: their miss is an instance-shape miss, and a
//type-qualified spelling would misadvise. A generic instantiation
//receiver (`Pair<int,string>.f()`, NK_GenericTypeExpr) is a deliberate
//no-op too: its synthetic decl is ownerless, so the core's NO_OWNER
//gate would refuse the probe anyway.
SnField *TypeMemberReceiverOf(SnMemberExpr &snMember)
{
	SnExpression *pOuter = snMember.Outer();
	if (pOuter == nullptr)
		return nullptr;
	const NodeKind outerKind = pOuter->Kind();
	if (outerKind != NK_IdentifierExpr && outerKind != NK_MemberExpr)
		return nullptr;
	SnField *pOuterField = static_cast<SnFieldExpr &>(*pOuter).Field();
	if (pOuterField == nullptr)
		return nullptr;
	if (pOuterField->Kind() == NK_EnumMember)
		return static_cast<SnField *>(pOuterField->Parent());
	return pOuterField;
}

} //namespace

//v0.13.25 B3 (spec §2.2): the emission core. The probe is the
//owner-type dimension of the reverse lookup — which sub-modules
//declare the (type, member) pair this chain missed — gated by the
//two-layer access rule inside the seam, so a private owner or a private
//member never becomes advice. The accessor module comes from the key
//site's ownership context (never the switched receiver context — the
//producer's own module would admit protected candidates wrongly). The
//log rides the class-level key family keyed on the member expression:
//the resolver re-walks expressions, and the key keeps the repeat of a
//re-walk from printing the note twice. A struct receiver takes the
//distinguishing wording with no lookup: a struct declares no static
//member kind, so no candidate can exist, and naming an instance field
//would advise a spelling the qualified form cannot use.
bool ExprResolveAccessor::MaybeLogTypeMemberHint(SyntaxNode &keySite,
	SnField *pReceiverType, const std::string &memberName)
{
	if (pReceiverType == nullptr || memberName.empty())
		return false;
	const NodeKind kind = pReceiverType->Kind();
	if (kind == NK_StructDecl)
	{
		m_Env.LogClassLevelDiag(&keySite, CLL_Error, keySite.Location(),
			"(note: '%s' is a struct; a struct declares no static members "
			"to name;)", pReceiverType->Name().c_str());
		return true;
	}
	if (kind != NK_ClassDecl && kind != NK_EnumDecl
		&& kind != NK_InterfaceDecl)
		return false;
	//Builtin and synthetic decls own no module — the probe is a package
	//walk, so an ownerless receiver has nothing to consult.
	const uint32_t owner = m_Env.Registry().OwnerOf(*pReceiverType);
	if (owner == ModuleRegistry::NO_OWNER)
		return false;
	const std::string ownerPath = m_Env.Registry().ModulePathOf(owner);
	const size_t dot = ownerPath.find('.');
	const std::string packagePath = dot == std::string::npos ? ownerPath
		: ownerPath.substr(0, dot);
	const uint32_t curModule = m_Env.Registry().OwnerOfContext(keySite);
	std::vector<std::string> unadmitted;
	std::vector<std::string> admitted;
	for (const std::string &candidate : m_Env.SubModulesDeclaringTypeMember(
			packagePath, pReceiverType->Name(), memberName, curModule))
	{
		if (curModule != ModuleRegistry::NO_OWNER
			&& m_Env.Registry().ImportGateAllows(curModule, candidate))
			admitted.push_back(candidate);
		else
			unadmitted.push_back(candidate);
	}
	if (unadmitted.empty() && admitted.empty())
		return false;
	//The D-9 preference: the candidates that still need an import are
	//the member's actual home for this file.
	const std::vector<std::string> &advised =
		!unadmitted.empty() ? unadmitted : admitted;
	const std::string text = TypeMemberNoteText(packagePath,
		pReceiverType->Name(), memberName, advised, !unadmitted.empty());
	m_Env.LogClassLevelDiag(&keySite, CLL_Error, keySite.Location(),
		"%s", text.c_str());
	return true;
}

//The identifier-fallback emission point: a member identifier that
//missed inside a type's scope — the terminal tail of the bare-name
//fallback, reached only after the module-variable arms and every other
//bare arm already missed. A bare miss (no member-expression parent)
//has no receiver to name and stays as it was.
bool ExprResolveAccessor::MaybeLogTypeMemberHint(SnIdentifierExpr &idExpr)
{
	SyntaxNode *pParent = idExpr.Parent();
	if (pParent == nullptr || pParent->Kind() != NK_MemberExpr)
		return false;
	auto &snMember = static_cast<SnMemberExpr &>(*pParent);
	SnField *pReceiver = TypeMemberReceiverOf(snMember);
	if (pReceiver == nullptr)
		return false;
	return MaybeLogTypeMemberHint(snMember, pReceiver, idExpr.Name());
}

//The invoke emission point: a callee that missed on a type receiver —
//the class-static-method call shape and the deep-chain enum shape (an
//enum member re-anchored to its owning enum). Fires inside
//LogInvokeFailure's FFR_FuncNameNotFound arm, which is terminal. Bare
//calls and instance receivers no-op in the wrapper's derivation.
bool ExprResolveAccessor::MaybeLogTypeMemberHint(SnInvokeExpr &invoke)
{
	SyntaxNode *pParent = invoke.Parent();
	if (pParent == nullptr || pParent->Kind() != NK_MemberExpr)
		return false;
	auto &snMember = static_cast<SnMemberExpr &>(*pParent);
	SnField *pReceiver = TypeMemberReceiverOf(snMember);
	if (pReceiver == nullptr)
		return false;
	return MaybeLogTypeMemberHint(snMember, pReceiver, invoke.CalleeName());
}

} //namespace nlang
