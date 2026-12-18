/*---
    TypeParamConstraintChecks.cpp — the creation-throat constraint gates
    of v0.13.19 (spec D-2/D-3): the named refusal shared by the creation
    throats (RejectViolatedClassTypeArgs / RejectViolatedInterfaceTypeArgs)
    and the free-function inference completion
    (RejectViolatedFuncTypeArgs) and the open-position walk behind the
    same three gates (CheckOpenPositionTypeArgs, Task 5 — the transitive
    judgment that names a referencing declaration's missing
    restatement at its own declaration point). The judgment primitives
    behind the argument-point walk — family membership, the
    identity-tier kind classification, nominal satisfaction, the
    placeholder target lookup and the position walk itself — live in
    TypeParamConstraintJudgments.cpp (2026-12-09 source-size split),
    and the declaration-side target binding family behind
    ResolveTypeParamConstraintTargets lives in
    TypeParamConstraintTargets.cpp (v0.13.21 source-size split) — both
    zero behavior change.
---*/
#include "TypeParamConstraintChecks.h"
#include "BuildEnvironment.h"
#include "ExprResolver.h"
#include "SnMisc.h"
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <nlang/core/TypeArgSpelling.h>
#include <nlang/core/GenericInstDescriptor.h>
#include <nlang/runtime/StackDump.h>
#include <vector>

namespace nlang
{

//v0.13.21 Task 7: the constraint declaration's file:line for the
//use-site refusal's parenthetical (the <file>:<line> spelling, not
//ToString()'s "file(line, char col)" console shape). ScriptLocation is
//the interface's sole implementation; a file-less location degrades
//to the interface's own ToString().
std::string ConstraintDeclPosition(const ISourceLocation *pLoc)
{
	if (auto *pScriptLoc = dynamic_cast<const ScriptLocation *>(pLoc))
	{
		std::string file = pScriptLoc->m_sFileName;
		if (file.empty() && pScriptLoc->m_pTransUnit)
			file = pScriptLoc->m_pTransUnit->FilePath();
		if (!file.empty())
			return file + ':' + std::to_string(pScriptLoc->m_nStartLine);
	}
	return pLoc ? pLoc->ToString() : std::string();
}

void LogConstraintViolation(BuildEnvironment &env,
	const ISourceLocation *pLoc, const ISourceLocation *pDeclLoc,
	const ConstraintViolation &violation,
	const std::string &ownerName)
{
	//No use site (an internal canonicalization reached the gate): the
	//declaration stays the anchor — a cross-reference to the anchor
	//itself would read as noise.
	const ISourceLocation *pAnchor = pLoc ? pLoc : pDeclLoc;
	const bool nameDecl = pLoc && pLoc != pDeclLoc;
	std::string declTail;
	if (nameDecl)
		declTail = " (the constraint is declared at "
			+ ConstraintDeclPosition(pDeclLoc) + ")";
	env.Log(CLL_Error, pAnchor,
		"the type argument \"%s\" does not satisfy the constraint "
		"\"%s\" of the type parameter \"%s\" of \"%s\"%s.",
		violation.argSpelling.c_str(),
		violation.constraintSpelling.c_str(),
		violation.paramName.c_str(), ownerName.c_str(),
		declTail.c_str());
}

namespace
{

//The creation gates' shared refusal tail: memo the (template,
//arguments) key and log once — nothing caches on refusal (the
//two-phase publish never runs), so a later reference to the same
//pair must not repeat the identical diagnostic (the depth guard's
//one-defect-one-diagnostic discipline). The conjunction (D-5) logs
//every violation the walk collected, one line per unsatisfied
//constraint, under the same single memo.
void RefuseInstanceTypeArgs(BuildEnvironment &env,
	const SyntaxNode *pTemplate, const ISourceLocation *pUseLoc,
	const std::vector<ConstraintViolation> &violations,
	const std::string &ownerName,
	const std::vector<SnField*> &typeArgs)
{
	auto &generics = env.Registry().DeclaredGenerics();
	std::vector<const SnField*> keyArgs(typeArgs.begin(), typeArgs.end());
	if (generics.MarkConstraintRefusalReported(pTemplate, keyArgs))
		for (const auto &violation : violations)
			LogConstraintViolation(env, pUseLoc, pTemplate->Location(),
				violation, ownerName);
}

} //namespace

namespace
{

//v0.13.19 Task 5: the constraint face of one generic declaration — its
//name, its parameter names and its constraint list, read through the
//kind switch every owner consumer uses (NominalTargetOfPlaceholder's
//shape). The vector views are the declaration's own storage; a nominal
//target bind writes ELEMENTS in place, so a view held across
//BindOwnerConstraintTargets below sees the bind.
struct DeclaredConstraintFace
{
	const std::string *pName = nullptr;
	const std::vector<std::string> *pParamNames = nullptr;
	const std::vector<SnTypeConstraintList> *pConstraints = nullptr;
};

//False = a node that is not one of the three generic-declaration kinds
//(no open-position owner or referenced template ever is).
bool ReadDeclaredConstraintFace(SyntaxNode &node,
	DeclaredConstraintFace &face)
{
	switch (node.Kind())
	{
	case NK_Function:
	{
		auto &fn = static_cast<SnFunction&>(node);
		face.pName = &fn.Name();
		face.pParamNames = &fn.TypeParamNames();
		face.pConstraints = &fn.TypeParamConstraints();
		return true;
	}
	case NK_ClassDecl:
	{
		auto &cls = static_cast<SnClassDecl&>(node);
		face.pName = &cls.Name();
		face.pParamNames = &cls.TypeParamNames();
		face.pConstraints = &cls.TypeParamConstraints();
		return true;
	}
	case NK_InterfaceDecl:
	{
		auto &iface = static_cast<SnInterfaceDecl&>(node);
		face.pName = &iface.Name();
		face.pParamNames = &iface.TypeParamNames();
		face.pConstraints = &iface.TypeParamConstraints();
		return true;
	}
	//v0.13.21: the struct declaration face — a struct's own parameter
	//can flow as an open argument into a class/interface/function gate
	//(the struct mint refuses open positions, but a referenced CLASS
	//admits them), so the transitive walk reads the struct face too.
	case NK_StructDecl:
	{
		auto &st = static_cast<SnStructDecl&>(node);
		face.pName = &st.Name();
		face.pParamNames = &st.TypeParamNames();
		face.pConstraints = &st.TypeParamConstraints();
		return true;
	}
	default:
		return false;
	}
}

//The eager owner-target bind (the RejectViolatedFuncTypeArgs
//discipline): the reference can resolve ahead of the owner's own
//declaration pass — a class owner's base clause fires the creation
//throats BEFORE its constraint targets bind — so the walk binds the
//referencing declaration's nominal targets before it reads them.
//Idempotent and exactly-once (bBindAttempted); the F-bounded
//self-reference is mid-bind already and stays a no-op here, which is
//the skip the unbound discipline then gives it.
void BindOwnerConstraintTargets(BuildEnvironment &env, SyntaxNode &owner)
{
	switch (owner.Kind())
	{
	case NK_Function:
		ResolveTypeParamConstraintTargets(env,
			static_cast<SnFunction&>(owner));
		break;
	case NK_ClassDecl:
		ResolveTypeParamConstraintTargets(env,
			static_cast<SnClassDecl&>(owner));
		break;
	case NK_InterfaceDecl:
		ResolveTypeParamConstraintTargets(env,
			static_cast<SnInterfaceDecl&>(owner));
		break;
	case NK_StructDecl:
		ResolveTypeParamConstraintTargets(env,
			static_cast<SnStructDecl&>(owner));
		break;
	default:
		break;
	}
}

//v0.13.19 Task 5 (spec D-2's transitive judgment): does the
//referencing declaration's own constraint on one parameter (its
//promise) satisfy what the referenced template requires there? The
//promise faces: none satisfies nothing (the restatement the C# shape
//demands is missing); a family promise satisfies a family requirement
//iff its family sits inside the required one (FamilySatisfiesFamily),
//never a nominal requirement; a nominal promise satisfies a nominal
//requirement through the same walk a closed argument faces — the
//promise's bound target judged against the requirement's target,
//canonicalized against the OPEN argument list (F-bounded spellings
//compare like for like) — never a family requirement. An unbindable
//promise or requirement skips: the unbound discipline of the closed
//walk — the owning declaration's refusal already spoke.
enum class OpenPositionVerdict { Satisfies, Violates, Skip };

OpenPositionVerdict PromiseSatisfiesRequirement(
	ExprResolveAccessor &accessor, const SnTypeConstraint &promise,
	const SnTypeConstraint &requirement,
	const std::vector<SnField*> &typeArgs)
{
	if (requirement.kind == TypeParamConstraintKind::Nominal
		&& !requirement.pTargetDecl)
		return OpenPositionVerdict::Skip;
	if (promise.kind == TypeParamConstraintKind::None)
		return OpenPositionVerdict::Violates;
	if (promise.kind == TypeParamConstraintKind::Family)
	{
		if (requirement.kind != TypeParamConstraintKind::Family)
			return OpenPositionVerdict::Violates;
		return FamilySatisfiesFamily(promise.family, requirement.family)
			? OpenPositionVerdict::Satisfies
			: OpenPositionVerdict::Violates;
	}
	if (requirement.kind != TypeParamConstraintKind::Nominal)
		return OpenPositionVerdict::Violates;
	if (!promise.pTargetDecl)
		return OpenPositionVerdict::Skip;
	return ArgSatisfiesNominalConstraint(accessor, *promise.pTargetDecl,
		requirement, typeArgs)
		? OpenPositionVerdict::Satisfies
		: OpenPositionVerdict::Violates;
}

//The declaration-point refusal tail (spec D-2's shape, Task 5's
//location): memo the (referenced template, argument identity) key —
//the defect is declaration-level, so every repeat trip stays silent —
//then name the REFERENCING declaration's parameter, the violated
//constraint, and the parameter and template it belongs to, at the
//referencing declaration's own location. The two indices never
//conflate (the fix-round pin): the named parameter is the owner's own
//at the placeholder's index in its owning template (ownerParamIndex),
//while the violated constraint and the parameter it belongs to sit at
//the referenced template's argument position (requirementPosition —
//only the referenced face reads that one). The constraint's spelling
//is the family keyword or the requirement's canonicalized target (the
//closed walk's F-bounded discipline: quote what must be satisfied).
void LogOpenPositionViolation(BuildEnvironment &env,
	SyntaxNode &referenced, const DeclaredConstraintFace &refFace,
	const SnTypeConstraint &requirement, size_t requirementPosition,
	size_t ownerParamIndex,
	SyntaxNode &owner, const DeclaredConstraintFace &ownerFace,
	const std::vector<SnField*> &typeArgs)
{
	auto &generics = env.Registry().DeclaredGenerics();
	std::vector<const SnField*> keyArgs(typeArgs.begin(), typeArgs.end());
	if (!generics.MarkConstraintRefusalReported(&referenced, keyArgs))
		return;
	std::string constraintSpelling;
	if (requirement.kind == TypeParamConstraintKind::Family)
		constraintSpelling = FamilySpellingOf(requirement.family);
	else
	{
		ExprResolver resolver(env);
		SnField *pJudged = resolver.Accessor().SubstitutedEdgeTypeArg(
			requirement.pTargetDecl, typeArgs);
		constraintSpelling = CanonicalArgSpelling(
			BuildTypeArgOf(env.Registry(), *pJudged));
	}
	env.Log(CLL_Error, owner.Location(),
		"the type parameter \"%s\" of \"%s\" does not satisfy the "
		"constraint \"%s\" of the type parameter \"%s\" of \"%s\".",
		(*ownerFace.pParamNames)[ownerParamIndex].c_str(),
		ownerFace.pName->c_str(), constraintSpelling.c_str(),
		(*refFace.pParamNames)[requirementPosition].c_str(),
		refFace.pName->c_str());
}

} //namespace

//D-5's transitive reading: every requirement entry of the conjunction
//must be covered by SOME entry of the promise's own conjunction;
//returns the first uncovered requirement (null = covered; Skip keeps
//covering — an unbindable promise or requirement's owning declaration
//has already refused).
const SnTypeConstraint *FirstUncoveredRequirement(
	ExprResolveAccessor &accessor,
	const SnTypeConstraintList &requirements,
	const SnTypeConstraintList &promises,
	const std::vector<SnField*> &typeArgs)
{
	for (const auto &requirement : requirements)
	{
		if (requirement.kind == TypeParamConstraintKind::None)
			continue;
		bool covered = false;
		for (const auto &promise : promises)
		{
			if (PromiseSatisfiesRequirement(accessor, promise,
					requirement, typeArgs)
				!= OpenPositionVerdict::Violates)
			{
				covered = true;
				break;
			}
		}
		if (!covered)
			return &requirement;
	}
	return nullptr;
}

bool CheckOpenPositionTypeArgs(BuildEnvironment &env,
	SyntaxNode &referenced, const std::vector<SnField*> &typeArgs)
{
	DeclaredConstraintFace refFace;
	//A declaration with no declared constraints walks nothing — an
	//unconstrained template, source or imported: the stub rebuilds the
	//constraint block from the wire on all three row kinds, so empty
	//here means genuinely unconstrained, not an import gap.
	if (!ReadDeclaredConstraintFace(referenced, refFace)
		|| refFace.pConstraints->empty())
		return false;
	NLANG_ASSERT(refFace.pParamNames->size()
		== refFace.pConstraints->size());
	auto &generics = env.Registry().DeclaredGenerics();
	ExprResolver resolver(env);
	for (size_t i = 0; i < typeArgs.size()
		&& i < refFace.pConstraints->size()
		&& i < refFace.pParamNames->size(); ++i)
	{
		auto *pArg = typeArgs[i];
		if (!pArg || !generics.IsPlaceholder(pArg))
			continue;
		const SnTypeConstraintList &requirements =
			(*refFace.pConstraints)[i];
		DeclaredConstraintFace ownerFace;
		auto *pOwner = generics.OwningTemplateOfPlaceholder(pArg);
		if (!pOwner || !ReadDeclaredConstraintFace(*pOwner, ownerFace)
			|| ownerFace.pConstraints->empty())
			//An owner without a readable constraint block promises
			//nothing judgeable — never refuse on the wire's shape.
			continue;
		const size_t ownerParamIndex = generics.PlaceholderIndex(pArg);
		NLANG_ASSERT(ownerFace.pParamNames->size()
			== ownerFace.pConstraints->size());
		if (ownerParamIndex >= ownerFace.pConstraints->size())
			continue;
		BindOwnerConstraintTargets(env, *pOwner);
		const SnTypeConstraintList &promises =
			(*ownerFace.pConstraints)[ownerParamIndex];
		const SnTypeConstraint *pViolated = FirstUncoveredRequirement(
			resolver.Accessor(), requirements, promises, typeArgs);
		if (!pViolated)
			continue;
		LogOpenPositionViolation(env, referenced, refFace, *pViolated,
			i, ownerParamIndex, *pOwner, ownerFace, typeArgs);
		return true;
	}
	return false;
}

bool RejectViolatedClassTypeArgs(BuildEnvironment &env,
	SnClassDecl &tmpl, const std::vector<SnField*> &typeArgs,
	const ISourceLocation *pUseLoc)
{
	std::vector<ConstraintViolation> violations;
	if (FindConstraintViolation(env, tmpl.TypeParamNames(),
			tmpl.TypeParamConstraints(), typeArgs, violations))
	{
		RefuseInstanceTypeArgs(env, &tmpl, pUseLoc, violations,
			tmpl.Name(), typeArgs);
		return true;
	}
	//v0.13.19 Task 5 (spec D-2's open arm): the transitive walk over
	//the OPEN positions. It never gates the creation — the open
	//argument keeps flowing through exactly as before (the restated
	//declarations of the ok shape must instantiate); the named error
	//at the referencing declaration IS the refusal.
	CheckOpenPositionTypeArgs(env, tmpl, typeArgs);
	return false;
}

bool RejectViolatedInterfaceTypeArgs(BuildEnvironment &env,
	SnInterfaceDecl &tmpl, const std::vector<SnField*> &typeArgs,
	const ISourceLocation *pUseLoc)
{
	std::vector<ConstraintViolation> violations;
	if (FindConstraintViolation(env, tmpl.TypeParamNames(),
			tmpl.TypeParamConstraints(), typeArgs, violations))
	{
		RefuseInstanceTypeArgs(env, &tmpl, pUseLoc, violations,
			tmpl.Name(), typeArgs);
		return true;
	}
	//v0.13.19 Task 5: the interface throat's open arm, the class
	//gate's contract verbatim (the implements-edge channel funnels a
	//referencing class's own parameter through here).
	CheckOpenPositionTypeArgs(env, tmpl, typeArgs);
	return false;
}

//The struct mint's open-position refusal (spec D-2): the row spelling
//is the canonical no-space form ("Box<K>") with the placeholder
//arguments spelling as their parameter names (the placeholder node's
//own name — diagnostic-only, matching the spelling layer's
//placeholder contract).
bool RejectStructOpenPositionArgs(BuildEnvironment &env,
	SnStructDecl &tmpl, const std::vector<SnField*> &typeArgs,
	const SnField *pFieldContext, const ISourceLocation *pUseLoc)
{
	auto &generics = env.Registry().DeclaredGenerics();
	const SnField *pFirstOpenArg = nullptr;
	for (auto *pArg : typeArgs)
	{
		if (pArg && generics.IsPlaceholder(pArg))
		{
			pFirstOpenArg = pArg;
			break;
		}
	}
	if (!pFirstOpenArg)
		return false;
	std::vector<const SnField*> keyArgs(typeArgs.begin(), typeArgs.end());
	if (!generics.MarkConstraintRefusalReported(&tmpl, keyArgs))
		return true; //already reported — the refusal still holds, silently
	std::vector<TypeArgDesc> spellingArgs;
	spellingArgs.reserve(typeArgs.size());
	for (auto *pArg : typeArgs)
		spellingArgs.push_back(BuildTypeArgOf(env.Registry(), *pArg));
	const std::string rowSpelling = CanonicalSpelling(tmpl.Name(),
		spellingArgs);
	if (pFieldContext)
		env.Log(CLL_Error, pFieldContext->Location(),
			"cannot lay out the struct instantiation \"%s\": the "
			"argument of field \"%s\" is an open type parameter; "
			"instantiate through a closed instantiation instead.",
			rowSpelling.c_str(), pFieldContext->Name().c_str());
	else
		env.Log(CLL_Error, pUseLoc,
			"cannot synthesize the struct row \"%s\": the type "
			"argument \"%s\" is an open type parameter; spell a "
			"closed instantiation instead.",
			rowSpelling.c_str(), pFirstOpenArg->Name().c_str());
	return true;
}

bool RejectViolatedFuncTypeArgs(BuildEnvironment &env,
	const ISourceLocation *pLoc, SnFunction &func,
	const std::vector<SnField*> &typeArgs)
{
	//A reference from an earlier declaration runs ahead of the
	//function's own declaration pass (the v0.13.15 eager base-binding
	//discipline): bind the nominal targets before the walk reads them.
	ResolveTypeParamConstraintTargets(env, func);
	std::vector<ConstraintViolation> violations;
	if (FindConstraintViolation(env, func.TypeParamNames(),
			func.TypeParamConstraints(), typeArgs, violations))
	{
		for (const auto &violation : violations)
			LogConstraintViolation(env, pLoc, func.Location(), violation,
				func.Name());
		return true;
	}
	//v0.13.19 Task 5 (spec D-2's open arm): an inferred argument that
	//is another generic declaration's own type parameter walks the
	//transitive judgment — the defect (a missing restatement) is that
	//declaration's, diagnosed at ITS declaration point; the refusal
	//keeps the sibling gates' contract: the call stays unresolved.
	return CheckOpenPositionTypeArgs(env, func, typeArgs);
}

//v0.13.21 (spec D-2): the struct mint's closed-argument constraint
//gate — the class gate's walk verbatim, WITHOUT the open-position
//walk: a struct instantiation materializes layout, so an open
//position cannot flow through; GetDeclaredGenericStructDecl refuses
//it at the very next step (RejectStructOpenPositionArgs).
bool RejectViolatedStructTypeArgs(BuildEnvironment &env,
	SnStructDecl &tmpl, const std::vector<SnField*> &typeArgs,
	const ISourceLocation *pUseLoc)
{
	std::vector<ConstraintViolation> violations;
	if (FindConstraintViolation(env, tmpl.TypeParamNames(),
			tmpl.TypeParamConstraints(), typeArgs, violations))
	{
		RefuseInstanceTypeArgs(env, &tmpl, pUseLoc, violations,
			tmpl.Name(), typeArgs);
		return true;
	}
	return false;
}

} //namespace nlang
