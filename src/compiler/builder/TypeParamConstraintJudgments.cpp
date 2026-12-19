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

namespace
{

//The shared registry walk of the placeholder side-lookups: the owner
//template's constraint list at the placeholder's own parameter
//position. Null answers every shape the side-lookups refuse — not an
//interned placeholder, no owner, an owner kind that interns none (only
//the three generic-declaration kinds do), or a position past the
//constraint list. Names and constraints are index-aligned on every
//owner kind, and the binding pass resolves every nominal target before
//any walk reads it (source declarations at their declaration pass, an
//imported stub lazily at the referencing throat) — so a bound target
//read here is final.
const std::vector<SnTypeConstraintList> *PlaceholderConstraintsOf(
	BuildEnvironment &env, const SnField &placeholder, size_t &position)
{
	GenericInstanceRegistry& generics = env.Registry().DeclaredGenerics();
	if (!generics.IsPlaceholder(&placeholder))
		return nullptr;
	SyntaxNode* pTmpl = generics.OwningTemplateOfPlaceholder(&placeholder);
	if (!pTmpl)
		return nullptr;
	const std::vector<SnTypeConstraintList>* pConstraints = nullptr;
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
	case NK_StructDecl:
		//v0.13.21 Task 5: generic structs intern placeholders too —
		//their constraint lists ride the same index-aligned layout
		//(SnStructDecl::TypeParamConstraints), so the family face
		//judges a struct body's T operands exactly like a class body's.
		pConstraints = &static_cast<SnStructDecl&>(*pTmpl)
			.TypeParamConstraints();
		break;
	case NK_InterfaceDecl:
		pConstraints = &static_cast<SnInterfaceDecl&>(*pTmpl)
			.TypeParamConstraints();
		break;
	default:
		//Only the generic-declaration kinds intern placeholders.
		return nullptr;
	}
	position = generics.PlaceholderIndex(&placeholder);
	if (position >= pConstraints->size())
		return nullptr;
	return pConstraints;
}

} //namespace

SnField* NominalTargetOfPlaceholder(BuildEnvironment& env,
	const SnField& placeholder)
{
	//Null answers every remaining shape: an unconstrained position, no
	//nominal entry in the conjunction, or a target that never bound (its
	//one binding attempt already logged the refusal or not-found).
	size_t position = 0;
	const auto *pConstraints = PlaceholderConstraintsOf(env, placeholder,
		position);
	if (!pConstraints)
		return nullptr;
	for (const auto &constraint : (*pConstraints)[position])
	{
		if (constraint.kind != TypeParamConstraintKind::Nominal)
			continue;
		return constraint.pTargetDecl;
	}
	return nullptr;
}

//v0.13.21 (spec D-5): every nominal target of the placeholder's
//conjunction, in declaration order, same-target repeats folded (the
//grammar-time family fold cannot see qualified or instantiated
//spellings of one declaration). The member-unlock face set: the
//resolution channels search the faces in order and the first face
//answering the member owns it; the backend's layout face picks the
//first class-kind face (interface faces carry no instance fields).
void CollectNominalTargetsOfPlaceholder(BuildEnvironment &env,
	const SnField &placeholder, std::vector<SnField*> &targets)
{
	size_t position = 0;
	const auto *pConstraints = PlaceholderConstraintsOf(env, placeholder,
		position);
	if (!pConstraints)
		return;
	for (const auto &constraint : (*pConstraints)[position])
	{
		if (constraint.kind != TypeParamConstraintKind::Nominal
			|| !constraint.pTargetDecl)
			continue;
		bool repeated = false;
		for (const auto *pSeen : targets)
			repeated = repeated || pSeen == constraint.pTargetDecl;
		if (!repeated)
			targets.push_back(constraint.pTargetDecl);
	}
}

//v0.13.19 Task 6 (spec D-3): the placeholder's declared FAMILY
//constraint — the resolver-side admission face of the kind-dispatched
//T opcodes. The shared registry walk PlaceholderConstraintsOf takes;
//only the constraint category differs from the nominal side-lookups.
//The parameter spelling the refusal messages quote rides the
//placeholder node itself (PlaceholderFor interns it as the node name),
//so this walk carries the family byte alone.
bool FamilyConstraintOfPlaceholder(BuildEnvironment &env,
	const SnField &placeholder, TypeParamConstraintFamily &family)
{
	size_t position = 0;
	const auto *pConstraints = PlaceholderConstraintsOf(env, placeholder,
		position);
	if (!pConstraints)
		return false;
	//The conjunction (D-5) may pair a family entry with nominal
	//targets; the admission face reads the first family entry.
	for (const auto &constraint : (*pConstraints)[position])
	{
		if (constraint.kind != TypeParamConstraintKind::Family)
			continue;
		family = constraint.family;
		return true;
	}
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
//constraints[i]), and an imported or synthesized declaration, whose
//stub rebuild restores BOTH lists from the wire — the constraint
//block rides all three template row kinds (NCU 2.33), index-aligned
//with the names; an empty vector means genuinely unconstrained and
//walks nothing (the loop bound already keeps it safe). A PARTIAL fill
//is a divergent shape, so the assert trips it before any misaligned
//index is read.
//Judge one argument against one parameter's conjunction (D-5): every
//entry checks independently and each unsatisfied entry appends its
//refusal. A nominal target already judged for this argument skips its
//repeats — the same-target spellings the grammar-time family fold
//cannot see (qualified/instantiated spellings of one declaration).
void JudgeConjunction(BuildEnvironment &env, size_t ordinal,
	const std::string &paramName, SnField &arg,
	const SnTypeConstraintList &list,
	const std::vector<SnField*> &typeArgs,
	std::vector<ConstraintViolation> &violations)
{
	std::vector<const SnField*> judgedTargets;
	for (const auto &constraint : list)
	{
		if (constraint.kind == TypeParamConstraintKind::Family)
		{
			if (KindInFamily(DeclaredTypeKindOf(arg), constraint.family))
				continue;
			ConstraintViolation refusal;
			RecordRefusal(env, ordinal, paramName, arg,
				FamilySpellingOf(constraint.family), refusal);
			violations.push_back(std::move(refusal));
			continue;
		}
		if (constraint.kind != TypeParamConstraintKind::Nominal)
			continue;
		//An unbound target: the declaration pass already logged the
		//refusal; the walk does not double-report it.
		if (!constraint.pTargetDecl)
			continue;
		bool repeated = false;
		for (const auto *pJudged : judgedTargets)
			repeated = repeated || pJudged == constraint.pTargetDecl;
		if (repeated)
			continue;
		judgedTargets.push_back(constraint.pTargetDecl);
		ExprResolver resolver(env);
		if (ArgSatisfiesNominalConstraint(resolver.Accessor(), arg,
				constraint, typeArgs))
			continue;
		//The refusal quotes the substituted target's canonical spelling
		//(F-bounded spellings read as what must be satisfied).
		SnField *pSubstituted = resolver.Accessor().SubstitutedEdgeTypeArg(
			constraint.pTargetDecl, typeArgs);
		ConstraintViolation refusal;
		RecordRefusal(env, ordinal, paramName, arg,
			CanonicalArgSpelling(BuildTypeArgOf(env.Registry(), *pSubstituted)),
			refusal);
		violations.push_back(std::move(refusal));
	}
}

bool FindConstraintViolation(BuildEnvironment &env,
	const std::vector<std::string> &paramNames,
	const std::vector<SnTypeConstraintList> &constraints,
	const std::vector<SnField*> &typeArgs,
	std::vector<ConstraintViolation> &violations)
{
	NLANG_ASSERT(paramNames.size() == constraints.size()
		|| constraints.empty());
	for (size_t i = 0; i < typeArgs.size() && i < constraints.size()
		&& i < paramNames.size(); ++i)
	{
		auto *pArg = typeArgs[i];
		if (!pArg)
			continue;
		//An OPEN position — the owning template's own parameter
		//flowing through — is the open-position checks' argument
		//(Task 5), never this walk's; both arms skip it.
		if (DeclaredTypeKindOf(*pArg) == RTK_TypeParam)
			continue;
		JudgeConjunction(env, i, paramNames[i], *pArg, constraints[i],
			typeArgs, violations);
	}
	return !violations.empty();
}

} //namespace nlang
