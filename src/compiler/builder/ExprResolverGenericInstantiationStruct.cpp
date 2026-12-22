/*---
    ExprResolverGenericInstantiationStruct.cpp — the instantiation
    machinery for user-defined generic structs (v0.13.21): shell
    synthesis at the instantiation point, member-clone population,
    and the choke point GetDeclaredGenericStructDecl. Split from
    ExprResolverGenericInstantiation.cpp (source-size-guard-driven
    split, one family per TU convention, zero behavior change; the
    class face stays in the original TU).
---*/
#include "ExprResolver.h"
#include "GenericInstantiationDepthClaim.hpp"
#include "GenericMemberClone.hpp"
#include "TypeParamConstraintChecks.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnData.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <vector>

namespace nlang
{

//==================== struct mint machinery (v0.13.21) ====================
//
//`struct Name<T, ...>` instantiations synthesize a STRUCT shell at the
//instantiation point: layout is per-instantiation (the Task 2 engine
//runs on the shell's substituted field rows), so a shell is a
//first-class compile-time surface, not the erasure-only class face.
//The clone fill rides the same CloneGenericMember machinery; the ctor
//record stays with the template row (dictionary model) and the ctor
//frame resolves its descriptor from the receiver heap object's stamp
//(the OP_AllocStruct descIdx operand). Clone-to-owner pairs record at
//fill time (the ctor call's slot throat recurses to the template
//member); clone-to-instantiation pairs do not (no static-call channel).

//The struct member-fill loop: fields clone with substituted types (the
//shell's rows are what RegisterStructDecl walks for layout), ctor
//signatures clone like the class face. The clone-to-record-owner pair
//records here exactly like the class fill: the ctor call's slot throat
//(FunctionSlotFor) resolves every record read back to the template row
//(the dictionary model — the shell owns no compiled records), and a
//fill-time recording keeps the mapping immune to later member-list
//mutation on either side. No clone-to-instantiation pairs: structs have
//no static-call channel (the ctor frame's descriptor comes from the
//receiver heap stamp). A member shape the instantiation cannot carry
//logs its diagnostic and stops the fill — earlier copies stay owned
//(the build already carries the error).
bool ExprResolveAccessor::FillStructInstanceMembers(SnStructDecl& tmpl,
	const std::vector<SnField*>& typeArgs, SnStructDecl& inst)
{
	for (auto& member : tmpl.Members())
	{
		auto* pCopy = CloneGenericMember(member, typeArgs,
			[this, &tmpl, &typeArgs](SnFieldExpr& srcType)
			{ return SubstituteTypeExpr(srcType, typeArgs, tmpl); },
			[this](SnExpression* pSrcDefault)
			{ return CloneConstantDefaultExpr(pSrcDefault); });
		if (!pCopy)
		{
			m_Env.Log(CLL_Error, member.Location(),
				"The struct \"%s\" is a generic declaration: the member "
				"\"%s\" has a shape instantiations cannot carry.",
				tmpl.Name().c_str(), member.Name().c_str());
			return false;
		}
		inst.AdoptInstantiationMember(pCopy);
		m_Env.Registry().DeclaredGenerics()
			.AdoptMemberClone(pCopy, &member);
	}
	return true;
}

//The struct shell's first phase: a detached struct shell carrying the
//erasure identity — same unqualified name as the template (the shared
//row-name discipline; the shell's ROW name is the canonical spelling,
//minted at registration). Memberless; FillStructInstanceWindow
//completes it after the cache publishes it.
static SnStructDecl *CreateStructShell(const SnStructDecl &tmpl,
	const std::vector<SnField*> &typeArgs)
{
	AssertNoRefTypeArgs(typeArgs);
	auto* pInstance = new SnStructDecl(new std::string(tmpl.Name()),
		UniquePtrList<SnField>(), *tmpl.Location());
	pInstance->SetGenericInstantiation();
	pInstance->SetBaseName(tmpl.Name());
	pInstance->SetGenericTypeArgs(typeArgs);
	return pInstance;
}

//The struct template's completion preamble: signature resolution only
//(ResolveDataTypes is idempotent and flag-guarded). A struct has no
//superclass or implements edges to complete — the creation can fire
//ahead of the template's own declaration pass (a field of
//declared-generic struct type), and cloning unresolved type
//expressions would bake a broken shell into the two-phase cache.
void ExprResolveAccessor::CompleteStructTemplateForInstantiation(
	SnStructDecl& tmpl)
{
	ExprResolver templateCompleter(m_Env);
	templateCompleter.ResolveDataTypes(tmpl, tmpl);
}

//The struct creation's fill window: complete the template, then clone
//the member signatures in (the class window's contract verbatim —
//readers inside the window bind the node as a type and read no
//members).
void ExprResolveAccessor::FillStructInstanceWindow(SnStructDecl& tmpl,
	const std::vector<SnField*>& typeArgs, SnStructDecl& inst)
{
	CompleteStructTemplateForInstantiation(tmpl);
	FillStructInstanceMembers(tmpl, typeArgs, inst);
}

//The struct mint throat (GetDeclaredGenericClassDecl's twin): cache,
//depth guard + claim, constraint-target bind, the closed-argument
//constraint gate, the open-position refusal, then the two-phase
//publish + fill. pUseLoc anchors the top-level open refusal at the
//spelling site; the field-level form anchors at the field the
//m_pFieldDeclContext hint carries.
SnStructDecl* ExprResolveAccessor::GetDeclaredGenericStructDecl(
	SnStructDecl& tmpl, const std::vector<SnField*>& typeArgs,
	const ISourceLocation* pUseLoc)
{
	auto& generics = m_Env.Registry().DeclaredGenerics();
	std::vector<const SnField*> keyArgs(typeArgs.begin(), typeArgs.end());
	if (auto* pCached = generics.FindStructInstance(&tmpl, keyArgs))
		return pCached;

	//Depth guard (rationale on InstantiationDepthLimitReached); the
	//claim spans everything below it, the nested-creation recursion
	//point included.
	if (InstantiationDepthLimitReached(tmpl))
		return nullptr;
	InstantiationDepthClaim depthClaim(generics);

	//The eager constraint-target bind (the class throat's discipline —
	//the creation can fire ahead of the template's own declaration
	//pass).
	ResolveTypeParamConstraintTargets(m_Env, tmpl);

	//The closed-argument constraint gate (family and nominal), then the
	//open-position refusal — a struct row cannot close over a
	//placeholder, so the D-2 refusal replaces the class throat's
	//transitive open walk.
	if (RejectViolatedStructTypeArgs(m_Env, tmpl, typeArgs, pUseLoc))
		return nullptr;
	if (RejectStructOpenPositionArgs(m_Env, tmpl, typeArgs,
			m_pFieldDeclContext, pUseLoc))
		return nullptr;

	//Two-phase construction: publish the shell BEFORE the recursive
	//window (the contract comment above).
	auto* pInstance = CreateStructShell(tmpl, typeArgs);
	generics.AdoptStructInstance(pInstance, &tmpl, keyArgs);
	FillStructInstanceWindow(tmpl, typeArgs, *pInstance);
	return pInstance;
}

} //namespace nlang
