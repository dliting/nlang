/*---
    TypeParamConstraintJudgments.cpp — the constraint judgment primitives
    of v0.13.19 (spec D-2/D-3): kind-byte family membership (KindInFamily),
    the family-inclusion judgment one declared family constraint makes of
    another (FamilySatisfiesFamily — Task 5's transitive arm), the
    identity-tier kind classification (DeclaredTypeKindOf — where an
    enum is RTK_Enum, unlike the storage tier that erases it to RTK_Int32),
    the nominal satisfaction walks (ArgSatisfiesNominalConstraint and its
    implements/base-chain helpers), the placeholder's nominal-target lookup
    (NominalTargetOfPlaceholder — the shared side-lookup of the
    member-unlock face), and the combined position walk
    (FindConstraintViolation) behind the creation throats' gates. Split
    from TypeParamConstraintChecks.cpp (2026-12-09 source-size split, zero
    behavior change); the creation gates, the open-position walk and the
    declaration-side target binding stay there.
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

//v0.13.19 Task 5 (spec D-2's transitive judgment): does one declared
//FAMILY constraint satisfy another? The kind tables' inclusion is the
//whole answer — number ⊆ ordered (every numeric kind is ordered), and
//nothing else — so a "number" promise satisfies an "ordered"
//requirement, while an "ordered" promise never satisfies a "number"
//requirement (char and string are ordered but not numbers). The
//open-position walk judges a referencing declaration's own family
//constraint against the referenced template's requirement with this
//primitive; same-family promises satisfy trivially.
bool FamilySatisfiesFamily(TypeParamConstraintFamily ownerFamily,
	TypeParamConstraintFamily requiredFamily)
{
	if (ownerFamily == requiredFamily)
		return true;
	return ownerFamily == TypeParamConstraintFamily::Number
		&& requiredFamily == TypeParamConstraintFamily::Ordered;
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

} //namespace

//The constraint's diagnostic spelling for a family constraint: the
//family's own keyword. Exported (Task 5): the open-position refusal
//names the same keyword the closed walk's refusal names — the
//restatement diagnosis quotes the constraint the referencing
//declaration failed to restate.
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

SnField* NominalTargetOfPlaceholder(BuildEnvironment& env,
	const SnField& placeholder)
{
	GenericInstanceRegistry& generics = env.Registry().DeclaredGenerics();
	if (!generics.IsPlaceholder(&placeholder))
		return nullptr;
	SyntaxNode* pTmpl = generics.OwningTemplateOfPlaceholder(&placeholder);
	if (!pTmpl)
		return nullptr;
	const std::vector<SnTypeConstraint>* pConstraints = nullptr;
	switch (pTmpl->Kind())
	{
	case NK_Function:
		pConstraints = &static_cast<SnFunction&>(*pTmpl)
			.TypeParamConstraints();
		break;
	case NK_ClassDecl:
		pConstraints = &static_cast<SnClassDecl&>(*pTmpl)
			.TypeParamConstraints();
		break;
	case NK_InterfaceDecl:
		pConstraints = &static_cast<SnInterfaceDecl&>(*pTmpl)
			.TypeParamConstraints();
		break;
	default:
		//Only the three generic-declaration kinds intern placeholders.
		return nullptr;
	}
	//Names and constraints are index-aligned on every owner kind, and
	//the binding pass resolves every nominal target before any walk
	//reads it (source declarations at their declaration pass, an
	//imported stub lazily at the referencing throat) — so a bound
	//target read here is final. Null answers every other shape: not a
	//placeholder, an unconstrained position, a family constraint, or a
	//target that never bound (its one binding attempt already logged
	//the refusal or not-found).
	const size_t position = generics.PlaceholderIndex(&placeholder);
	if (position >= pConstraints->size())
		return nullptr;
	const SnTypeConstraint& constraint = (*pConstraints)[position];
	if (constraint.kind != TypeParamConstraintKind::Nominal)
		return nullptr;
	return constraint.pTargetDecl;
}

//v0.13.19 Task 6 (spec D-3): the placeholder's declared FAMILY
//constraint — the resolver-side admission face of the kind-dispatched
//T opcodes. The same registry walk NominalTargetOfPlaceholder takes
//(owner kind switch, index-aligned constraint list, the position from
//the reverse map); only the constraint category differs. The parameter
//spelling the refusal messages quote rides the placeholder node
//itself (PlaceholderFor interns it as the node name), so this walk
//carries the family byte alone.
bool FamilyConstraintOfPlaceholder(BuildEnvironment &env,
	const SnField &placeholder, TypeParamConstraintFamily &family)
{
	GenericInstanceRegistry& generics = env.Registry().DeclaredGenerics();
	if (!generics.IsPlaceholder(&placeholder))
		return false;
	SyntaxNode* pTmpl = generics.OwningTemplateOfPlaceholder(&placeholder);
	if (!pTmpl)
		return false;
	const std::vector<SnTypeConstraint>* pConstraints = nullptr;
	switch (pTmpl->Kind())
	{
	case NK_Function:
		pConstraints = &static_cast<SnFunction&>(*pTmpl)
			.TypeParamConstraints();
		break;
	case NK_ClassDecl:
		pConstraints = &static_cast<SnClassDecl&>(*pTmpl)
			.TypeParamConstraints();
		break;
	case NK_InterfaceDecl:
		pConstraints = &static_cast<SnInterfaceDecl&>(*pTmpl)
			.TypeParamConstraints();
		break;
	default:
		//Only the three generic-declaration kinds intern placeholders.
		return false;
	}
	const size_t position = generics.PlaceholderIndex(&placeholder);
	if (position >= pConstraints->size())
		return false;
	const SnTypeConstraint& constraint = (*pConstraints)[position];
	if (constraint.kind != TypeParamConstraintKind::Family)
		return false;
	family = constraint.family;
	return true;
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
//constraints[i]), and an imported or synthesized declaration, whose
//stub rebuild restores BOTH lists from the wire — the constraint
//block rides all three template row kinds (NCU 2.33), index-aligned
//with the names; an empty vector means genuinely unconstrained and
//walks nothing (the loop bound already keeps it safe). A PARTIAL fill
//is a divergent shape, so the assert trips it before any misaligned
//index is read.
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

} //namespace nlang
