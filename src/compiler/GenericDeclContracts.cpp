/*---
    GenericDeclContracts.cpp — declaration-level contract checks for
    generic class declarations (CheckGenericDeclContract). Split from
    ModuleBuilderMethodContracts.cpp (2026-10-27 size-guard split);
    rewritten for the v0.12.3 dictionary model: members mix freely
    (method bodies, fields, native members in one template row).
---*/
#include "ModuleBuilderChecks.h"
#include "BuildEnvironment.h"
#include "builder/ModuleRegistry.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include "SyntaxTree.h"

namespace nlang
{

namespace
{
//The per-member pieces of the generic declaration contract that only
//need the declared type slots: the bare-type-parameter initializer
//rejection. Shared between the class field arm (CheckGenericDeclContract)
//and any other data-field spelling with the same two faces.
void CheckDataFieldBareTypeParamInitializer(BuildEnvironment &env,
	const SnFieldExpr *pType, const SnExpression *pInitializer,
	const std::string &fieldName, const std::string &declKind,
	const std::string &declName, const ISourceLocation *pLoc)
{
	const std::string *pParamName = BareTypeParamName(pType, env);
	if (pInitializer && pParamName)
		env.Log(CLL_Error, pLoc,
			"The field \"%s\" of generic %s \"%s\" cannot "
			"have an initializer: the type parameter \"%s\" "
			"has no concrete kind, so the initializer cannot "
			"be checked against the instantiation (constructors "
			"may initialize it).",
			fieldName.c_str(), declKind.c_str(), declName.c_str(),
			pParamName->c_str());
}

} //namespace

//Null unless the declared type is a bare type-parameter reference (T,
//not T[] or List<T>); returns the parameter name. Type-position
//resolution binds such a reference to the template's interned
//placeholder class, whose name IS the parameter name — concrete types
//bind to their own declarations and composite T forms never bind to
//the placeholder itself, so binding identity is the exact predicate
//(robust against the identifier-to-name-expression rewrite resolution
//performs on the way). Shared with the interface member contract
//(StatementResolverInterface).
const std::string *BareTypeParamName(const SnFieldExpr *pType,
	BuildEnvironment &env)
{
	if (!pType)
		return nullptr;
	const SnField *pBound = pType->Field();
	if (!pBound && pType->Kind() == NK_NameExpr)
		if (const SnFieldExpr *pInner =
			static_cast<const SnNameExpr *>(pType)->Expr())
			pBound = pInner->Field();
	if (!pBound
		|| !env.Registry().DeclaredGenerics().IsPlaceholder(pBound))
		return nullptr;
	return &pBound->Name();
}

namespace
{
//NK_ClassField arm of CheckGenericDeclContract — the shared
//bare-type-parameter initializer rule (v0.13.20 Task 10, spec D-7: the
//zero default now exists — default(T) spells it, and the un-initialized
//field already reads it — so the reason is the unchecked-initializer
//rule, no longer "no initial value exists"), spelled with the
//declaration kind.
void CheckClassFieldInitializer(const SnClassDecl &cls,
	const SnClassField &field, BuildEnvironment &env)
{
	CheckDataFieldBareTypeParamInitializer(env, field.Type(),
		field.Initializer(), field.Name(), "class", cls.Name(),
		field.Location());
}
} //namespace

//v0.12.3 dictionary model: a T[] TYPE position is a legal handle
//position (the token interns over the placeholder, one slot whatever
//the instantiation binds), but array CREATION over T has no element
//kind until the instantiation — `T a[3]` is the sized-declarator form
//of new T[3], the same rejection family as new T[n] in bodies (spec
//D2). The sized-declarator intern (StatementResolveAccessor's
//local-declaration path) and, since 0.13.1c, the creation twin
//(TrySizedArrayCreation, the `T[n]` subscript form) are the callers.
bool RejectTypeParamArrayElement(SnField *pElemField,
	BuildEnvironment &env, const ISourceLocation *pLoc)
{
	if (!pElemField
			|| !env.Registry().DeclaredGenerics().IsPlaceholder(pElemField))
		return false;
	env.Log(CLL_Error, pLoc,
		"Cannot create an array of the type parameter \"%s\": the "
		"element kind is not known until the instantiation.",
		pElemField->Name().c_str());
	return true;
}

//0.13.1b: declaration-time cap, shared by the class path (from
//CheckGenericDeclContract), the free-function path (from the
//statement resolver's function contract), and — v0.13.20 — the
//member-method path (CheckMethodTypeParamContracts). Ordinals are
//0-based and travel one byte per descriptor table, whose top bit
//(bit 7) is the slot selector — the owning declaration's table vs the
//method's own — and whose top value (0xFF) stays the no-ordinal marker
//(SnTypeNameExpr::kNoTypeParamOrdinal). Each table therefore spans
//ordinals 0-126; reject a larger list at the declaration instead.
void CheckGenericTypeParamCount(const std::vector<std::string> &names,
	const std::string &declName, const ISourceLocation *pLoc,
	BuildEnvironment &env)
{
	if (names.size() <= kMaxGenericTypeParams)
		return;
	env.Log(CLL_Error, pLoc,
		"The declaration \"%s\" declares %zu type parameters; at most "
		"%zu are supported (each table's ordinals span 0-126: the "
		"byte's top bit is the descriptor-slot selector and its top "
		"value stays the no-ordinal marker).",
		declName.c_str(), names.size(), kMaxGenericTypeParams);
}

//v0.13.21: one placeholder per name (PlaceholderFor keys on the
//{template, name} pair), so a duplicated parameter name would bind the
//second occurrence's references to the first ordinal — a silent
//misbind, reported at the declaration instead. First duplicate only:
//one diagnostic per declaration keeps the error list readable.
void CheckGenericTypeParamNamesDistinct(
	const std::vector<std::string> &names, const std::string &declName,
	const ISourceLocation *pLoc, BuildEnvironment &env)
{
	for (size_t i = 0; i < names.size(); ++i)
		for (size_t j = i + 1; j < names.size(); ++j)
			if (names[i] == names[j])
			{
				env.Log(CLL_Error, pLoc,
					"The declaration \"%s\" declares the type "
					"parameter \"%s\" more than once; each type "
					"parameter needs a distinct name.",
					declName.c_str(), names[i].c_str());
				return;
			}
}

//A member named like one of the declaration's type parameters would
//shadow the parameter inside the declaration's scope, where the
//parameter name IS a type (spec §8: collision is a declaration-level
//error, checked for every member kind). v0.13.21: shared by the class
//and struct declaring passes; declKind spells the declaration kind in
//the diagnostic.
void CheckMemberNotTypeParamName(const std::vector<std::string> &names,
	const char *declKind, const std::string &declName,
	const std::string &memberName, const ISourceLocation *pLoc,
	BuildEnvironment &env)
{
	for (const auto &paramName : names)
		if (memberName == paramName)
		{
			env.Log(CLL_Error, pLoc,
				"The %s \"%s\" is a generic declaration: the member "
				"\"%s\" collides with the type parameter \"%s\" (the "
				"parameter name is a type in this declaration's scope).",
				declKind, declName.c_str(), memberName.c_str(),
				paramName.c_str());
			return;
		}
}

//v0.12.3 dictionary model: a generic declaration is one template row —
//members with bodies compile once against placeholder types, native
//members keep their lazy host binding, and the two mix freely. The
//remaining declaration-level rules: a member neither native nor with
//a body has no implementation; a bare type-parameter type has no
//concrete kind, so its field initializers and parameter defaults have
//no meaningful value.
void CheckGenericDeclContract(SnClassDecl &cls, BuildEnvironment &env)
{
	if (!cls.IsGenericDeclaration())
		return;
	CheckGenericTypeParamCount(cls.TypeParamNames(), cls.Name(),
		cls.Location(), env);
	CheckGenericTypeParamNamesDistinct(cls.TypeParamNames(), cls.Name(),
		cls.Location(), env);
	for (auto &member : cls.Members())
	{
		CheckMemberNotTypeParamName(cls.TypeParamNames(), "class",
			cls.Name(), member.Name(), member.Location(), env);
		if (member.Kind() == NK_ClassField)
		{
			//A class field IS an SnClassField (not an SnDataField —
			//siblings, never cross cast); the initializer is the
			//class-field spelling of the generic-contract "value".
			CheckClassFieldInitializer(cls,
				static_cast<SnClassField &>(member), env);
			continue;
		}
		if (member.Kind() != NK_Function)
			continue;
		auto &func = static_cast<SnFunction &>(member);
		//HasImplementation without the IsImported arm: at source-check
		//time the declaration is never an import stub, so the predicate
		//reduces to native-or-body — the same shape the ctor candidate
		//collector keys off. 0.13.1c: an abstract member is a third
		//implementation shape — the obligation transfers to every
		//instantiation, whose own gate reports it.
		if (!func.HasImplementation()
			&& !func.ContainFlags(NF_Abstract))
			env.Log(CLL_Error, member.Location(),
				"The method \"%s\" of generic class \"%s\" must be "
				"native, abstract, or have a method body.",
				member.Name().c_str(), cls.Name().c_str());
		for (auto &param : func.Params())
		{
			const std::string *pParamName =
				BareTypeParamName(param.Type(), env);
			if (param.Value() && pParamName)
				env.Log(CLL_Error, param.Location(),
					"default value for parameter \"%s\": the type "
					"parameter \"%s\" has no concrete kind, so no "
					"default value exists.",
					param.Name().c_str(), pParamName->c_str());
		}
	}
}

namespace
{

//Family (a): a method type parameter named like one of the owning
//class's type parameters — the method's parameter would shadow the
//class's parameter inside the method scope.
void CheckMethodParamShadowsClassParam(const SnClassDecl &cls,
	const SnFunction &func, const std::string &tpName,
	BuildEnvironment &env)
{
	for (const auto &classParam : cls.TypeParamNames())
		if (tpName == classParam)
		{
			env.Log(CLL_Error, func.Location(),
				"The method \"%s\" of class \"%s\" is a generic "
				"declaration: its type parameter \"%s\" collides "
				"with the type parameter \"%s\" of the owning "
				"class (the method's parameter would shadow the "
				"class's parameter in the method scope).",
				func.Name().c_str(), cls.Name().c_str(),
				tpName.c_str(), classParam.c_str());
			return;
		}
}

//Family (b): a name cannot be a type and a value in one signature.
void CheckMethodParamShadowsOwnFormal(const SnFunction &func,
	const std::string &tpName, BuildEnvironment &env)
{
	for (auto &param : func.Params())
		if (tpName == param.Name())
		{
			env.Log(CLL_Error, param.Location(),
				"The method \"%s\" is a generic declaration: the "
				"type parameter \"%s\" collides with its own "
				"parameter name \"%s\" (a name cannot be a type "
				"and a value in the same signature).",
				func.Name().c_str(), tpName.c_str(),
				param.Name().c_str());
			return;
		}
}

//Family (c): the type parameter shadows another member's name in the
//method scope.
void CheckMethodParamShadowsMember(const SnClassDecl &cls,
	const SnFunction &func, const std::string &tpName,
	BuildEnvironment &env)
{
	for (auto &other : cls.Members())
		if (tpName == other.Name())
		{
			env.Log(CLL_Error, func.Location(),
				"The method \"%s\" of class \"%s\" is a generic "
				"declaration: the type parameter \"%s\" collides "
				"with the member \"%s\" (the type parameter "
				"shadows the member name in the method scope).",
				func.Name().c_str(), cls.Name().c_str(),
				tpName.c_str(), other.Name().c_str());
			return;
		}
}

} //namespace

//v0.13.20: method-level type parameters — the declaration contract for
//a member's OWN type-parameter list. Runs for every method of every
//class (a non-generic class declares generic methods just as well, so
//unlike CheckGenericDeclContract there is no class-level early-out;
//the per-method empty-list skip is the gate). Local names may still
//shadow inside a body (bodies are the method's own scope), mirroring
//the class-level stance; the three collision families live in the
//helpers above.
void CheckMethodTypeParamContracts(SnClassDecl &cls,
	BuildEnvironment &env)
{
	for (auto &member : cls.Members())
	{
		if (member.Kind() != NK_Function)
			continue;
		auto &func = static_cast<SnFunction &>(member);
		const auto &names = func.TypeParamNames();
		if (names.empty())
			continue;
		CheckGenericTypeParamCount(names, func.Name(),
			member.Location(), env);
		CheckGenericTypeParamNamesDistinct(names, func.Name(),
			member.Location(), env);
		for (const auto &tpName : names)
		{
			CheckMethodParamShadowsClassParam(cls, func, tpName, env);
			CheckMethodParamShadowsOwnFormal(func, tpName, env);
			CheckMethodParamShadowsMember(cls, func, tpName, env);
		}
	}
}

} //namespace nlang
