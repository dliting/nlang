/*---
    TypeParamConstraintChecks.cpp — the constraint judgments of
    v0.13.19 (spec D-2/D-3) behind the argument-point checks: kind-byte
    family membership (KindInFamily), the declared-side kind
    classification (DeclaredTypeKindOf — the IDENTITY tier, where an
    enum is RTK_Enum, unlike the storage tier that erases it to
    RTK_Int32), the combined position walk (family kinds and nominal
    targets in one pass) + named refusal shared by the creation throats
    (RejectViolatedClassTypeArgs / RejectViolatedInterfaceTypeArgs)
    and the free-function inference completion
    (RejectViolatedFuncTypeArgs), the nominal
    satisfaction primitive (ArgSatisfiesNominalConstraint), and the
    declaration-side target resolution that binds each nominal
    constraint to its class or interface declaration.
---*/
#include "TypeParamConstraintChecks.h"
#include "BuildEnvironment.h"
#include "ExprResolver.h"
#include "SnMisc.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <nlang/core/TypeArgSpelling.h>
#include <nlang/core/TypeDesc.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/StackDump.h>
#include <set>
#include <vector>

namespace nlang
{

bool KindInFamily(uint8_t rtk, TypeParamConstraintFamily family)
{
	switch (family)
	{
	case TypeParamConstraintFamily::Number:
		for (uint8_t kind : kNumberFamilyKinds)
			if (kind == rtk)
				return true;
		return false;
	case TypeParamConstraintFamily::Ordered:
		for (uint8_t kind : kOrderedFamilyKinds)
			if (kind == rtk)
				return true;
		return false;
	}
	return false;
}

namespace
{

//The identity-tier kind byte of a declared type (spec D-3: the family
//judgment reads the DECLARED kind, never the storage kind). The
//keyword-named leaves spell through the shared vocabulary table; the
//declared kinds mirror BuildTypeArgOf's arm set, with the one
//deliberate divergence: an enum classifies RTK_Enum here (identity
//tier) instead of the descriptor arm's RTK_Int32 — on the storage
//byte an enum argument would slip into the number family.
uint8_t DeclaredTypeKindOf(const SnField &declType)
{
	if (const TypeLeafKeyword *pLeaf = FindTypeLeafKeyword(declType.Kind()))
		return pLeaf->rtk;
	switch (declType.Kind())
	{
	case NK_EnumDecl:
		return RTK_Enum;
	case NK_ClassDecl:
	{
		auto &cls = static_cast<const SnClassDecl &>(declType);
		//A type-parameter placeholder is an OPEN position; the family
		//walk skips it before this arm ever fires, but the byte names
		//what the node is either way.
		if (cls.IsTypeParamPlaceholder())
			return RTK_TypeParam;
		if (cls.IsFuncType())
			return RTK_Func;
		return RTK_Class;
	}
	case NK_InterfaceDecl:
		return RTK_Interface;
	case NK_StructDecl:
		return RTK_Struct;
	case NK_ArrayTypeToken:
		return RTK_Array;
	default:
		//No kind the resolver can place in a type-argument position
		//lands here (BuildTypeArgOf's arm set is exhaustive); an
		//unknown byte is outside every family, so a future kind opts
		//into a family explicitly, never by silence.
		return 0xFF;
	}
}

//The constraint's diagnostic spelling for a family constraint: the
//family's own keyword.
const char *FamilySpellingOf(TypeParamConstraintFamily family)
{
	switch (family)
	{
	case TypeParamConstraintFamily::Number:
		return "number";
	case TypeParamConstraintFamily::Ordered:
		return "ordered";
	}
	//Unreachable by the enum's two values; a corrupt byte must fail
	//loudly here, not mislabel a diagnostic as a real family.
	NLANG_ASSERT(false && "corrupt constraint family byte");
	return "";
}

} //namespace

namespace
{

//The interface-target walk of a class argument (spec D-2's judgment
//face): its own implements edges and every ancestor's —
//ClassInterfaceDistance's walk, identity compared; the seen set
//guards the chain walk against inheritance cycles.
bool ClassArgImplementsInterface(SnClassDecl &clsArg,
	const SnInterfaceDecl &target)
{
	std::set<const SnClassDecl*> seen;
	for (auto *pChain = &clsArg; pChain && !seen.count(pChain);
		pChain = pChain->SuperClass())
	{
		seen.insert(pChain);
		for (auto *pEdge : pChain->ImplementsList())
			if (pEdge == &target)
				return true;
	}
	return false;
}

//The base-target walk of a class argument: its superclass chain with
//itself included (the constraint `T: A` holds for A and every
//descendant).
bool ClassArgDescendsFromBase(SnClassDecl &clsArg, SnClassDecl &target)
{
	std::set<const SnClassDecl*> seen;
	for (auto *pChain = &clsArg; pChain && !seen.count(pChain);
		pChain = pChain->SuperClass())
	{
		seen.insert(pChain);
		if (pChain == &target)
			return true;
	}
	return false;
}

} //namespace

bool ArgSatisfiesNominalConstraint(ExprResolveAccessor &accessor,
	SnField &arg, const SnTypeConstraint &constraint,
	const std::vector<SnField*> &ownerTypeArgs)
{
	SnField *pTarget = constraint.pTargetDecl;
	if (!pTarget)
		//Never resolved — the declaration pass already logged the refusal.
		return false;
	//Canonicalize an instantiated target against the owner's own
	//arguments before the comparison — the header comment's
	//identity-as-canonical-spelling contract (the same edge
	//substitution the implements edges ride).
	SnField *pJudged = accessor.SubstitutedEdgeTypeArg(pTarget,
		ownerTypeArgs);

	//Interface target: an interface argument satisfies by identity
	//alone; a class argument walks its implements edges (the helper
	//above). Every other argument kind carries no face a nominal
	//constraint can unlock.
	if (pJudged->Kind() == NK_InterfaceDecl)
	{
		auto &target = static_cast<SnInterfaceDecl &>(*pJudged);
		if (arg.Kind() == NK_InterfaceDecl)
			return &static_cast<SnInterfaceDecl &>(arg) == &target;
		if (arg.Kind() != NK_ClassDecl)
			return false;
		auto &clsArg = static_cast<SnClassDecl &>(arg);
		//A func-type node carries no member face a constraint unlocks.
		if (clsArg.IsFuncType() || clsArg.IsTypeParamPlaceholder())
			return false;
		return ClassArgImplementsInterface(clsArg, target);
	}

	//Class (base) target: a class argument walks its superclass chain
	//(the helper above); an interface argument never satisfies a
	//base-class target (spec D-2's judgment face).
	if (pJudged->Kind() == NK_ClassDecl)
	{
		if (arg.Kind() != NK_ClassDecl)
			return false;
		auto &clsArg = static_cast<SnClassDecl &>(arg);
		if (clsArg.IsFuncType() || clsArg.IsTypeParamPlaceholder())
			return false;
		return ClassArgDescendsFromBase(clsArg,
			static_cast<SnClassDecl &>(*pJudged));
	}
	//A target bound outside the class/interface faces cannot happen
	//through the resolver; false is the conservative judgment.
	return false;
}

namespace
{

//Record one refusing position — the shared tail of both arms: the
//ordinal, the parameter, the argument's canonical spelling, and the
//constraint's spelling as the refusal names it (each arm supplies its
//own: the family keyword, or the canonicalized target the substitution
//made of the constraint).
void RecordRefusal(BuildEnvironment &env, size_t ordinal,
	const std::string &paramName, SnField &arg,
	const std::string &constraintSpelling, ConstraintViolation &violation)
{
	violation.ordinal = ordinal;
	violation.paramName = paramName;
	violation.constraintSpelling = constraintSpelling;
	violation.argSpelling =
		CanonicalArgSpelling(BuildTypeArgOf(env.Registry(), arg));
}

} //namespace

//Two legal shapes reach this walk: a source declaration, whose grammar
//fill keeps names and constraints index-aligned (names[i] <->
//constraints[i]), and an imported or synthesized declaration, which
//rebuilds the names only — the wire's constraint block is a later
//task of this version (an empty vector walks nothing; the loop bound
//already keeps it safe). A PARTIAL fill is a divergent shape, so the
//assert trips it before any misaligned index is read.
bool FindConstraintViolation(BuildEnvironment &env,
	const std::vector<std::string> &paramNames,
	const std::vector<SnTypeConstraint> &constraints,
	const std::vector<SnField*> &typeArgs, ConstraintViolation &violation)
{
	NLANG_ASSERT(paramNames.size() == constraints.size()
		|| constraints.empty());
	for (size_t i = 0; i < typeArgs.size() && i < constraints.size()
		&& i < paramNames.size(); ++i)
	{
		const SnTypeConstraint &constraint = constraints[i];
		auto *pArg = typeArgs[i];
		if (!pArg)
			continue;
		//An OPEN position — the owning template's own parameter
		//flowing through — is the open-position checks' argument
		//(Task 5), never this walk's; both arms skip it.
		if (DeclaredTypeKindOf(*pArg) == RTK_TypeParam)
			continue;
		if (constraint.kind == TypeParamConstraintKind::Family)
		{
			if (KindInFamily(DeclaredTypeKindOf(*pArg), constraint.family))
				continue;
			RecordRefusal(env, i, paramNames[i], *pArg,
				FamilySpellingOf(constraint.family), violation);
			return true;
		}
		if (constraint.kind != TypeParamConstraintKind::Nominal)
			continue;
		//An unbound target: the declaration pass already logged the
		//refusal (unresolvable, wrong-face, or a wire constraint not
		//yet rebuilt); the walk does not double-report it.
		if (!constraint.pTargetDecl)
			continue;
		ExprResolver resolver(env);
		if (ArgSatisfiesNominalConstraint(resolver.Accessor(), *pArg,
				constraint, typeArgs))
			continue;
		//The refusal quotes the substituted target's canonical spelling
		//(F-bounded spellings read as what the instantiation must
		//satisfy, not the raw parameter spelling).
		SnField *pJudged = resolver.Accessor().SubstitutedEdgeTypeArg(
			constraint.pTargetDecl, typeArgs);
		RecordRefusal(env, i, paramNames[i], *pArg,
			CanonicalArgSpelling(BuildTypeArgOf(env.Registry(), *pJudged)),
			violation);
		return true;
	}
	return false;
}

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
