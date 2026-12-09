/*---
    TypeParamConstraintChecks.cpp — the creation-throat constraint gates
    of v0.13.19 (spec D-2/D-3): the named refusal shared by the creation
    throats (RejectViolatedClassTypeArgs / RejectViolatedInterfaceTypeArgs)
    and the free-function inference completion
    (RejectViolatedFuncTypeArgs), and the declaration-side target
    resolution that binds each nominal constraint to its class or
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

bool RejectViolatedClassTypeArgs(BuildEnvironment &env,
	SnClassDecl &tmpl, const std::vector<SnField*> &typeArgs)
{
	ConstraintViolation violation;
	if (!FindConstraintViolation(env, tmpl.TypeParamNames(),
			tmpl.TypeParamConstraints(), typeArgs, violation))
		return false;
	RefuseInstanceTypeArgs(env, &tmpl, tmpl.Location(), violation,
		tmpl.Name(), typeArgs);
	return true;
}

bool RejectViolatedInterfaceTypeArgs(BuildEnvironment &env,
	SnInterfaceDecl &tmpl, const std::vector<SnField*> &typeArgs)
{
	ConstraintViolation violation;
	if (!FindConstraintViolation(env, tmpl.TypeParamNames(),
			tmpl.TypeParamConstraints(), typeArgs, violation))
		return false;
	RefuseInstanceTypeArgs(env, &tmpl, tmpl.Location(), violation,
		tmpl.Name(), typeArgs);
	return true;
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
	if (!FindConstraintViolation(env, func.TypeParamNames(),
			func.TypeParamConstraints(), typeArgs, violation))
		return false;
	LogConstraintViolation(env, pLoc, violation, func.Name());
	return true;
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

} //namespace nlang
