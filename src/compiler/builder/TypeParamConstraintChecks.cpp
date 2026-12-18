/*---
    TypeParamConstraintChecks.cpp — the creation-throat constraint gates
    of v0.13.19 (spec D-2/D-3): the named refusal shared by the creation
    throats (RejectViolatedClassTypeArgs / RejectViolatedInterfaceTypeArgs)
    and the free-function inference completion
    (RejectViolatedFuncTypeArgs), the open-position walk behind the same
    three gates (CheckOpenPositionTypeArgs, Task 5 — the transitive
    judgment that names a referencing declaration's missing
    restatement at its own declaration point), and the declaration-side
    target resolution that binds each nominal constraint to its class or
    interface declaration. The judgment primitives behind the
    argument-point walk — family membership, the identity-tier kind
    classification, nominal satisfaction, the placeholder target lookup
    and the position walk itself — live in
    TypeParamConstraintJudgments.cpp (2026-12-09 source-size split, zero
    behavior change).
---*/
#include "TypeParamConstraintChecks.h"
#include "BuildEnvironment.h"
#include "ExprResolver.h"
#include "SnMisc.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <nlang/core/TypeArgSpelling.h>
#include <nlang/runtime/StackDump.h>
#include <vector>

namespace nlang
{

void LogConstraintViolation(BuildEnvironment &env,
	const ISourceLocation *pLoc, const ConstraintViolation &violation,
	const std::string &ownerName)
{
	env.Log(CLL_Error, pLoc,
		"the type argument \"%s\" does not satisfy the constraint "
		"\"%s\" of the type parameter \"%s\" of \"%s\".",
		violation.argSpelling.c_str(),
		violation.constraintSpelling.c_str(),
		violation.paramName.c_str(), ownerName.c_str());
}

namespace
{

//The creation gates' shared refusal tail: memo the (template,
//arguments) key and log once — nothing caches on refusal (the
//two-phase publish never runs), so a later reference to the same
//pair must not repeat the identical diagnostic (the depth guard's
//one-defect-one-diagnostic discipline).
void RefuseInstanceTypeArgs(BuildEnvironment &env,
	const SyntaxNode *pTemplate, const ISourceLocation *pLoc,
	const ConstraintViolation &violation, const std::string &ownerName,
	const std::vector<SnField*> &typeArgs)
{
	auto &generics = env.Registry().DeclaredGenerics();
	std::vector<const SnField*> keyArgs(typeArgs.begin(), typeArgs.end());
	if (generics.MarkConstraintRefusalReported(pTemplate, keyArgs))
		LogConstraintViolation(env, pLoc, violation, ownerName);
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
	const std::vector<SnTypeConstraint> *pConstraints = nullptr;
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
	size_t requirementPosition, size_t ownerParamIndex,
	SyntaxNode &owner, const DeclaredConstraintFace &ownerFace,
	const std::vector<SnField*> &typeArgs)
{
	auto &generics = env.Registry().DeclaredGenerics();
	std::vector<const SnField*> keyArgs(typeArgs.begin(), typeArgs.end());
	if (!generics.MarkConstraintRefusalReported(&referenced, keyArgs))
		return;
	const SnTypeConstraint &requirement =
		(*refFace.pConstraints)[requirementPosition];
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
		const SnTypeConstraint &requirement = (*refFace.pConstraints)[i];
		if (requirement.kind == TypeParamConstraintKind::None)
			continue;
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
		if (PromiseSatisfiesRequirement(resolver.Accessor(),
				(*ownerFace.pConstraints)[ownerParamIndex], requirement,
				typeArgs) != OpenPositionVerdict::Violates)
			continue;
		LogOpenPositionViolation(env, referenced, refFace, i,
			ownerParamIndex, *pOwner, ownerFace, typeArgs);
		return true;
	}
	return false;
}

bool RejectViolatedClassTypeArgs(BuildEnvironment &env,
	SnClassDecl &tmpl, const std::vector<SnField*> &typeArgs)
{
	ConstraintViolation violation;
	if (FindConstraintViolation(env, tmpl.TypeParamNames(),
			tmpl.TypeParamConstraints(), typeArgs, violation))
	{
		RefuseInstanceTypeArgs(env, &tmpl, tmpl.Location(), violation,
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
	SnInterfaceDecl &tmpl, const std::vector<SnField*> &typeArgs)
{
	ConstraintViolation violation;
	if (FindConstraintViolation(env, tmpl.TypeParamNames(),
			tmpl.TypeParamConstraints(), typeArgs, violation))
	{
		RefuseInstanceTypeArgs(env, &tmpl, tmpl.Location(), violation,
			tmpl.Name(), typeArgs);
		return true;
	}
	//v0.13.19 Task 5: the interface throat's open arm, the class
	//gate's contract verbatim (the implements-edge channel funnels a
	//referencing class's own parameter through here).
	CheckOpenPositionTypeArgs(env, tmpl, typeArgs);
	return false;
}

namespace
{

//The wrong-face refusal for a constraint target that names something
//the constraint position cannot use (spec D-2): a struct, an enum or
//another type parameter's name. The resolver's own channels already
//refused the unresolvable names (not-found family) and the bare
//generic declaration names (provide-type-args family), so this is the
//one new diagnostic the target face needs for the kinds that resolve.
void LogNotAClassOrInterface(BuildEnvironment &env,
	const SnFieldExpr &target)
{
	env.Log(CLL_Error, target.Location(),
		"\"%s\" is not a class or an interface; a constraint names a "
		"class, an interface, or a family keyword.",
		target.ToString().c_str());
}

//Bind one CLASS-typed constraint target, or refuse the faces a
//constraint cannot name: a builtin face class — bare or instantiated
//(an instantiated face resolves to its instantiation node, which the
//bare-name gate exempts by design; judge the template row) — because
//a face joins no user class chain, so its only satisfier would be
//itself, the single-point primitive constraint the spec rules out;
//and another type parameter's placeholder, which names an open
//position, not a face with members (spec D-2: the
//placeholder-on-placeholder composition explosion stays closed in
//v1). True = the target bound.
bool BindClassConstraintTarget(BuildEnvironment &env, SnClassDecl &cls,
	SnTypeConstraint &constraint)
{
	auto *pFaceRow = &cls;
	if (cls.IsGenericInstantiation())
		pFaceRow = env.Registry().DeclaredGenerics().InstanceOf(&cls);
	if (pFaceRow && IsPreludeFaceClass(env.Registry(), *pFaceRow))
	{
		env.Log(CLL_Error, constraint.pTarget->Location(),
			"\"%s\" is a builtin face class; it cannot name a constraint.",
			constraint.pTarget->ToString().c_str());
		return false;
	}
	if (cls.IsTypeParamPlaceholder())
	{
		LogNotAClassOrInterface(env, *constraint.pTarget);
		return false;
	}
	constraint.pTargetDecl = &cls;
	return true;
}

//Bind one declaration's nominal constraint targets against its own
//scope (the declaration-side half of the constraint face, spec D-2):
//resolve each target expression, bind the class or interface
//declaration it names into pTargetDecl, and refuse the faces a
//constraint cannot name. Object binds like any other class (D-1's
//ruling: the one builtin exception — the class hierarchy's root, so
//the judgment "the argument must be a class" stays informative).
//Idempotent: an already-bound target never re-resolves, so the
//declaration pass and the creation-time completion can both run it.
void BindConstraintTargetExprs(BuildEnvironment &env, SnField &owner,
	std::vector<SnTypeConstraint> &constraints)
{
	ExprResolver resolver(env);
	for (auto &constraint : constraints)
	{
		if (constraint.kind != TypeParamConstraintKind::Nominal
			|| constraint.pTargetDecl || !constraint.pTarget
			|| constraint.bBindAttempted)
			continue;
		//The attempt happens exactly once per target: the marker the
		//struct field documents — a refusal or a not-found stays final
		//(no later channel makes the name resolvable), so the throats'
		//eager re-binds never repeat the identical diagnostic.
		constraint.bBindAttempted = true;
		resolver.Resolve(*constraint.pTarget, owner, owner, ERF_None);
		if (!constraint.pTarget->IsResolved())
			//The resolver's own diagnostic reported this name
			//(not-found, or the provide-type-args family on a bare
			//generic declaration name); the position stays unbound and
			//the argument-point walk skips it.
			continue;
		auto *pField = constraint.pTarget->Field();
		if (!pField)
			continue;
		switch (pField->Kind())
		{
		case NK_ClassDecl:
			BindClassConstraintTarget(env,
				static_cast<SnClassDecl &>(*pField), constraint);
			break;
		case NK_InterfaceDecl:
			//An interface target binds as-is — bare or instantiated
			//(the F-bounded spelling resolves through the same
			//instantiation channels the implements names use).
			constraint.pTargetDecl = pField;
			break;
		case NK_StructDecl:
		case NK_EnumDecl:
			LogNotAClassOrInterface(env, *constraint.pTarget);
			break;
		default:
			//The grammar's constraint position carries name arms only
			//(the array and func spellings die in the parser); anything
			//else that lands here binds nothing and the argument-point
			//walk skips the position.
			continue;
		}
	}
}

} //namespace

bool RejectViolatedFuncTypeArgs(BuildEnvironment &env,
	const ISourceLocation *pLoc, SnFunction &func,
	const std::vector<SnField*> &typeArgs)
{
	//A reference from an earlier declaration runs ahead of the
	//function's own declaration pass (the v0.13.15 eager base-binding
	//discipline): bind the nominal targets before the walk reads them.
	ResolveTypeParamConstraintTargets(env, func);
	ConstraintViolation violation;
	if (FindConstraintViolation(env, func.TypeParamNames(),
			func.TypeParamConstraints(), typeArgs, violation))
	{
		LogConstraintViolation(env, pLoc, violation, func.Name());
		return true;
	}
	//v0.13.19 Task 5 (spec D-2's open arm): an inferred argument that
	//is another generic declaration's own type parameter walks the
	//transitive judgment — the defect (a missing restatement) is that
	//declaration's, diagnosed at ITS declaration point; the refusal
	//keeps the sibling gates' contract: the call stays unresolved.
	return CheckOpenPositionTypeArgs(env, func, typeArgs);
}

void ResolveTypeParamConstraintTargets(BuildEnvironment &env,
	SnClassDecl &owner)
{
	BindConstraintTargetExprs(env, owner, owner.TypeParamConstraints());
}

void ResolveTypeParamConstraintTargets(BuildEnvironment &env,
	SnInterfaceDecl &owner)
{
	BindConstraintTargetExprs(env, owner, owner.TypeParamConstraints());
}

void ResolveTypeParamConstraintTargets(BuildEnvironment &env,
	SnFunction &owner)
{
	BindConstraintTargetExprs(env, owner, owner.TypeParamConstraints());
}

//v0.13.21: the struct twin — the same binding pass over the struct
//declaration's own constraint list (BindConstraintTargetExprs takes the
//declaration as an SnField, which SnStructDecl is).
void ResolveTypeParamConstraintTargets(BuildEnvironment &env,
	SnStructDecl &owner)
{
	BindConstraintTargetExprs(env, owner, owner.TypeParamConstraints());
}

} //namespace nlang
