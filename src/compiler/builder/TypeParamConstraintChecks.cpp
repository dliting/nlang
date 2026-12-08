/*---
    TypeParamConstraintChecks.cpp — the family judgment behind the
    argument-point checks of v0.13.19 (spec D-2/D-3): kind-byte family
    membership (KindInFamily), the declared-side kind classification
    (DeclaredTypeKindOf — the IDENTITY tier, where an enum is RTK_Enum,
    unlike the storage tier that erases it to RTK_Int32), the position
    walk + named refusal shared by the creation throats and the
    free-function inference completion, and the type-argument gate
    (RejectViolatedFuncTypeArgs) the invoke success tail and the
    func-value reference channel run.
---*/
#include "TypeParamConstraintChecks.h"
#include "BuildEnvironment.h"
#include "SnMisc.h"
#include <nlang/core/TypeArgSpelling.h>
#include <nlang/core/TypeDesc.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/StackDump.h>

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

//The constraint's diagnostic spelling: the family's own keyword.
const char *FamilySpellingOf(TypeParamConstraintFamily family)
{
	switch (family)
	{
	case TypeParamConstraintFamily::Number:
		return "number";
	case TypeParamConstraintFamily::Ordered:
		return "ordered";
	}
	return "number";
}

} //namespace

bool FindFamilyConstraintViolation(const ModuleRegistry &reg,
	const std::vector<std::string> &paramNames,
	const std::vector<SnTypeConstraint> &constraints,
	const std::vector<SnField*> &typeArgs,
	FamilyConstraintViolation &violation)
{
	//Two legal shapes reach this walk: a source declaration, whose
	//grammar fill keeps names and constraints index-aligned (names[i]
	//<-> constraints[i]), and an imported or synthesized declaration,
	//which rebuilds the names only — the wire's constraint block is a
	//later task of this version (an empty vector walks nothing; the
	//loop bound already keeps it safe). A PARTIAL fill is a divergent
	//shape, so the assert trips it before any misaligned index is
	//read.
	NLANG_ASSERT(paramNames.size() == constraints.size()
		|| constraints.empty());
	for (size_t i = 0; i < typeArgs.size() && i < constraints.size()
		&& i < paramNames.size(); ++i)
	{
		const SnTypeConstraint &constraint = constraints[i];
		//The nominal arm is the argument-point check of the next task;
		//unconstrained parameters never reach a family judgment.
		if (constraint.kind != TypeParamConstraintKind::Family)
			continue;
		auto *pArg = typeArgs[i];
		if (!pArg)
			continue;
		const uint8_t argKind = DeclaredTypeKindOf(*pArg);
		//An OPEN position — the caller's own type parameter flowing
		//through — is the open-position checks' argument, not this
		//walk's.
		if (argKind == RTK_TypeParam)
			continue;
		if (KindInFamily(argKind, constraint.family))
			continue;
		violation.ordinal = i;
		violation.family = constraint.family;
		violation.paramName = paramNames[i];
		violation.argSpelling =
			CanonicalArgSpelling(BuildTypeArgOf(reg, *pArg));
		return true;
	}
	return false;
}

void LogFamilyConstraintViolation(BuildEnvironment &env,
	const ISourceLocation *pLoc, const FamilyConstraintViolation &violation,
	const std::string &ownerName)
{
	env.Log(CLL_Error, pLoc,
		"the type argument \"%s\" does not satisfy the constraint "
		"\"%s\" of the type parameter \"%s\" of \"%s\".",
		violation.argSpelling.c_str(), FamilySpellingOf(violation.family),
		violation.paramName.c_str(), ownerName.c_str());
}

bool RejectViolatedFuncTypeArgs(BuildEnvironment &env,
	const ISourceLocation *pLoc, const SnFunction &func,
	const std::vector<SnField*> &typeArgs)
{
	FamilyConstraintViolation violation;
	if (!FindFamilyConstraintViolation(env.Registry(),
		func.TypeParamNames(), func.TypeParamConstraints(), typeArgs,
		violation))
		return false;
	LogFamilyConstraintViolation(env, pLoc, violation, func.Name());
	return true;
}

} //namespace nlang
