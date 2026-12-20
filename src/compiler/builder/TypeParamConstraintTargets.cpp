/*---
    TypeParamConstraintTargets.cpp — declaration-side binding of
    constraint targets (spec D-2): resolving each constraint target
    expression, binding the named class/interface declaration into
    pTargetDecl, and rejecting the faces a constraint position may
    not name. Split from TypeParamConstraintChecks.cpp
    (size-guard-driven split, one family per TU convention; the
    creation choke point and the open-position walk stay in the
    original TU).
---*/
#include "TypeParamConstraintChecks.h"
#include "BuildEnvironment.h"
#include "ExprResolver.h"
#include "SnMisc.h"
#include <nlang/compiler/GenericInstanceRegistry.h>

namespace nlang
{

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

//Bind one nominal target's resolved field face (the per-entry half of
//BindConstraintTargetExprs): a class target goes through the face-row
//walk, an interface target binds as-is, the other faces refuse.
void BindResolvedConstraintTarget(BuildEnvironment &env,
	SnTypeConstraint &constraint, SnField *pField)
{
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
		break;
	}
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
	std::vector<SnTypeConstraintList> &constraints)
{
	ExprResolver resolver(env);
	for (auto &list : constraints)
	for (auto &constraint : list)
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
		BindResolvedConstraintTarget(env, constraint, pField);
	}
}

} //namespace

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
