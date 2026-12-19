/*---
    ExprResolverFuncRefGeneric.cpp — 泛型静态引用的unify与clone绑定（0.13.10抽取）。
    v0.13.19 source-size 拆分：unify引擎三函数（UnifyFuncRefSlot/
    UnifyGenericFuncRefAgainst/UnifyClassStaticRefAgainst）迁入
    ExprResolverFuncRefUnify.cpp。
---*/
#include "ExprResolver.h"
#include <nlang/core/TypeArgSpelling.h>
#include "TypeParamConstraintChecks.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "ModuleRegistry.h"
#include <vector>

namespace nlang
{

//Phase 13 Step 2: a by-name binding (OP_MakeVFunc) resolves its target at
//runtime, so a NATIVE override anywhere in the method's dispatch domain
//would route the delegate into CallNative, which reads arguments straight
//from callParamBase with no callee frame for the receiver shift. The
//resolved method itself carries NF_Native only when the STATIC receiver
//type declares it — for a virtual base declaration the scan must walk the
//deriving classes, and for an interface declaration the implementers (the
//implements clause is not modeled by SuperClass()).
//Is `pClass` inside the dispatch domain of `pOwner`? Class owner:
//derive from it directly. Interface owner: the class or any ancestor
//names it in its implements clause (the implements relation is not
//modeled by SuperClass()).
static bool DispatchesUnder(SnClassDecl *pClass, SyntaxNode *pOwner)
{
	for (SnClassDecl *cur = pClass; cur; cur = cur->SuperClass())
	{
		if (cur == pOwner)
			return true;
		if (pOwner->Kind() != NK_InterfaceDecl)
			continue;
		for (auto *pIface : cur->ImplementsList())
		{
			if (pIface == pOwner)
				return true;
		}
	}
	return false;
}

static bool HasNativeMethodOverride(
	const GenericInstanceRegistry &generics, SnFunction &method)
{
	auto *pOwner = method.Parent();
	if (!pOwner || (pOwner->Kind() != NK_ClassDecl
		&& pOwner->Kind() != NK_InterfaceDecl))
		return false;
	SyntaxNode *pRoot = pOwner;
	while (pRoot->Parent())
		pRoot = pRoot->Parent();
	std::vector<SnClassDecl*> classes;
	CollectClassDecls(*pRoot, classes);
	for (auto *pClass : classes)
	{
		if (pClass == pOwner)
			continue;
		if (!DispatchesUnder(pClass, pOwner))
			continue;
		for (auto &member : pClass->Members())
		{
			//0.9.10 D2.4: only an instance member with the same parameter
			//list can occupy the dispatch slot — a same-name static or
			//differently-shaped overload must not veto the binding.
			if (member.Kind() == NK_Function
				&& member.Name() == method.Name()
				&& !member.ContainFlags(NF_Static)
				&& member.ContainFlags(NF_Native)
				&& static_cast<SnFunction&>(member).ConflictedWith(
					method, generics))
				return true;
		}
	}
	return false;
}

//Form gates of BindMemberFuncRefToExpected: the expected type must be a
//func instantiation, and an enum receiver is rejected outright — enum
//values are ints, and slot[1] of a handle (a heap index) cannot carry
//the receiver. True = rejected with the named diagnostic.
static bool RejectMemberFuncRefForm(BuildEnvironment &env,
	SnMemberExpr &snMember, SnIdentifierExpr &inner, SnField *pExpected,
	SnFunction *pMethod)
{
	if (!IsFuncTypeDecl(pExpected))
	{
		env.Log(CLL_Error, snMember.Location(),
			IsReceiverlessFuncRefTarget(*pMethod)
				? "function reference \"%s\" requires an expected function "
				  "type."
				: "bound method reference \"%s\" requires an expected "
				  "function type.",
			inner.Name().c_str());
		return true;
	}
	auto *pOwner = pMethod->Parent();
	if (pOwner && pOwner->Kind() == NK_EnumDecl)
	{
		env.Log(CLL_Error, snMember.Location(),
			"cannot reference the enum method \"%s\": enum receivers are "
			"int values, not heap objects.", inner.Name().c_str());
		return true;
	}
	return false;
}

//By-name dispatch cannot bake late-bound marks: the & marks are
//compiled from the func type, but the handle resolves its target at
//runtime — an override's layout may disagree (the virtual-direct-call
//rationale). The RETURN slot can carry a & mark (func<int&>), so the
//ref scan starts at 0. v0.13.9 phase 4: the out half is gone with the
//out mechanism. True = rejected.
static bool RejectByNameLateBoundMarks(BuildEnvironment &env,
	const ISourceLocation *pLoc, SnField *pExpected)
{
	auto *pFunc = static_cast<SnClassDecl *>(pExpected);
	const auto &refFlags = GetGenericRefFlags(pFunc);
	for (size_t k = 0; k < refFlags.size(); ++k)
	{
		if (refFlags[k] != 0)
		{
			env.Log(CLL_Error, pLoc,
				"reference parameters and reference returns are not "
				"supported on virtual method references: dispatch "
				"resolves the target at runtime.");
			return true;
		}
	}
	return false;
}

//Signature gates of BindMemberFuncRefToExpected: native methods (and,
//for by-name bindings, any native override in the dispatch domain) have
//no callee frame for the receiver, by-name dispatch cannot bake an out
//mask, and default parameters are filled only on the direct-call path.
//Receiverless targets skip the receiver-frame and mark arms — a native
//free function or static method is referenceable exactly like an
//unqualified-name one. True = rejected with the named diagnostic.
static bool RejectMemberFuncRefSignature(BuildEnvironment &env,
	SnMemberExpr &snMember, SnIdentifierExpr &inner, SnFunction *pMethod,
	SnField *pExpected)
{
	//Handle form mirrors the direct-call codegen decision exactly:
	//virtual methods and interface declarations dispatch by name at
	//runtime (StatementResolver's implicit virtual propagation means an
	//override of a parent virtual method carries NF_Virtual too).
	//Receiverless targets have no receiver and always take the static
	//handle — dispatch never resolves by name.
	auto *pOwner = pMethod->Parent();
	bool bDispatchesByName = !IsReceiverlessFuncRefTarget(*pMethod)
		&& (pMethod->ContainFlags(NF_Virtual)
			|| (pOwner && pOwner->Kind() == NK_InterfaceDecl));
	if (!IsReceiverlessFuncRefTarget(*pMethod))
	{
		if (pMethod->ContainFlags(NF_Native)
			|| (bDispatchesByName
				&& HasNativeMethodOverride(
					env.Registry().DeclaredGenerics(), *pMethod)))
		{
			env.Log(CLL_Error, snMember.Location(),
				"cannot reference the native method \"%s\": native calls "
				"have no callee frame for the receiver.",
				inner.Name().c_str());
			return true;
		}
		if (bDispatchesByName
			&& RejectByNameLateBoundMarks(env, snMember.Location(),
				pExpected))
			return true;
	}
	//Default parameters are filled only on the direct-call path (mirrors
	//the free-function reject of the unqualified-name channel).
	for (auto &param : pMethod->Params())
	{
		if (param.Value())
		{
			env.Log(CLL_Error, snMember.Location(),
				IsReceiverlessFuncRefTarget(*pMethod)
					? "functions with default parameters cannot be "
					  "referenced: \"%s\"."
					: "methods with default parameters cannot be "
					  "referenced: \"%s\".",
				inner.Name().c_str());
			return true;
		}
	}
	return false;
}

//The CS0411 shape's diagnostic: name the first unbound class
//parameter; point at the explicit spelling.
static void LogCannotInferTypeArg(BuildEnvironment &env,
	SnMemberExpr &snMember, const SnFunction &tmplMethod,
	const SnClassDecl &tmpl, const std::vector<SnField*> &classArgs)
{
	size_t ord = 0;
	while (ord < classArgs.size() && classArgs[ord])
		++ord;
	const auto &names = tmpl.TypeParamNames();
	const char *pName = ord < names.size() ? names[ord].c_str() : "T";
	env.Log(CLL_Error, snMember.Location(),
		"cannot infer type argument for %s: the signature of "
		"\"%s\" does not mention it; name the instantiation "
		"explicitly (e.g. %s<%s>.%s).",
		pName, tmplMethod.Name().c_str(), tmpl.Name().c_str(),
		pName, tmplMethod.Name().c_str());
}

//Locate the instantiation's clone recorded against the template method.
static SnFunction *FindInstantiationClone(
	GenericInstanceRegistry &generics, SnClassDecl *pInst,
	const SnFunction &tmplMethod)
{
	if (!pInst)
		return nullptr;
	for (auto &member : pInst->Members())
	{
		if (member.Kind() == NK_Function
			&& member.Name() == tmplMethod.Name()
			&& generics.RecordOwnerOfMember(&member) == &tmplMethod)
			return static_cast<SnFunction*>(&member);
	}
	return nullptr;
}

//0.13.10 Task 5: the inferred static-reference arm (declaration in
//ExprResolver.h). Unify + create + clone rebind, with the friend
//channel writing the pair.
bool ExprResolveAccessor::BindInferredGenericStaticClone(
	BuildEnvironment &env, SnMemberExpr &snMember, SnFunction &tmplMethod,
	SnClassDecl &tmpl, SnClassDecl *pFuncDecl)
{
	auto &inner = static_cast<SnIdentifierExpr&>(*snMember.Inner());
	auto &generics = env.Registry().DeclaredGenerics();
	std::vector<SnField*> classArgs;
	bool bUnderdetermined = false;
	if (!UnifyClassStaticRefAgainst(tmplMethod, tmpl, pFuncDecl,
			generics, classArgs, bUnderdetermined))
	{
		if (bUnderdetermined)
			LogCannotInferTypeArg(env, snMember, tmplMethod, tmpl,
				classArgs);
		else
			env.Log(CLL_Error, snMember.Location(),
				"function \"%s\" does not match the signature of \"%s\".",
				inner.Name().c_str(), pFuncDecl->Name().c_str());
		return false;
	}
	auto *pInst = GetDeclaredGenericClassDecl(tmpl, classArgs,
		snMember.Location());
	auto *pClone = FindInstantiationClone(generics, pInst, tmplMethod);
	if (!pClone)
		return false;
	//Friend-channel rebind: the inner name and the member both read the
	//clone — the explicit-spelling shape. The binding end stamps the
	//func type; the clone's substituted signature satisfies the strict
	//predicates without a stamp.
	inner.m_pField = pClone;
	snMember.m_pField = pClone;
	return true;
}

//A receiverless generic-class static routed through the accessor's
//clone arm: unify the CLASS's parameters, rebind to the clone member.
static bool BindGenericStaticClone(
	ExprResolveAccessor *pAccessor, BuildEnvironment &env,
	SnMemberExpr &snMember, SnFunction &pMethod, SnClassDecl &tmplOwner,
	SnClassDecl *pFuncDecl)
{
	NLANG_ASSERT(pAccessor);
	return pAccessor
		&& pAccessor->BindInferredGenericStaticClone(env, snMember,
			pMethod, tmplOwner, pFuncDecl);
}

//The mismatch wording: module forms say "function"; methods say "method".
static void LogMemberSignatureMismatch(BuildEnvironment &env,
	SnMemberExpr &snMember, SnIdentifierExpr &inner, SnFunction &pMethod,
	SnClassDecl *pFuncDecl)
{
	env.Log(CLL_Error, snMember.Location(),
		IsReceiverlessFuncRefTarget(pMethod)
			? "function \"%s\" does not match the signature of \"%s\"."
			: "method \"%s\" does not match the signature of \"%s\".",
		inner.Name().c_str(), pFuncDecl->Name().c_str());
}

//0.13.10 Task 5: a module-qualified generic free function (lib.pick)
//unifies through the same channel as the unqualified form; the stamp
//drives the emission's descriptor row.
//v0.13.19 (review Important 1): the same family gate as the bare
//form's — one gate covers both stamp points of the func-value channel.
static bool UnifyFreeGenericStaticRef(BuildEnvironment &env,
	SnMemberExpr &snMember, SnFunction &pMethod, SnClassDecl *pFuncDecl)
{
	auto &inner = static_cast<SnIdentifierExpr&>(*snMember.Inner());
	auto &generics = env.Registry().DeclaredGenerics();
	std::vector<SnField*> inferredArgs;
	if (!UnifyGenericFuncRefAgainst(pMethod, pFuncDecl, generics,
			inferredArgs))
	{
		env.Log(CLL_Error, snMember.Location(),
			"function \"%s\" does not match the signature of \"%s\".",
			inner.Name().c_str(), pFuncDecl->Name().c_str());
		return false;
	}
	if (RejectViolatedFuncTypeArgs(env, snMember.Location(), pMethod,
			inferredArgs))
		return false;
	snMember.SetInferredTypeArgs(std::move(inferredArgs));
	return true;
}

//0.13.10 Task 5: a generic-class inferred static (Tag.tag) routes
//through the clone arm on BOTH match outcomes. Non-null = the
//receiverless static sits in a generic class template.
static SnClassDecl *GenericClassTemplateOwner(SnFunction *pMethod)
{
	auto *pOwner = pMethod->Parent();
	return (pOwner && pOwner->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl*>(pOwner)->IsGenericDeclaration()
		&& IsReceiverlessFuncRefTarget(*pMethod))
		? static_cast<SnClassDecl*>(pOwner) : nullptr;
}

//v0.13.20 Task 3 review (Important 2), split from
//BindMemberFuncRefToExpected by the 50-line function cap: the mismatch
//resolution chain — the three arms behind a non-matching expected
//signature (the generic-declaration free/decline routing, the
//generic-class clone, the ordinary mismatch log).
static bool ResolveMemberFuncRefMismatch(BuildEnvironment &env,
	ExprResolveAccessor *pAccessor, SnMemberExpr &snMember,
	SnIdentifierExpr &inner, SnFunction &method,
	SnClassDecl *pTmplOwner, SnClassDecl *pFuncDecl)
{
	if (method.IsGenericDeclaration())
	{
		//v0.13.20 Task 3 review Important 2: a generic METHOD
		//static on a GENERIC class template never takes the free
		//arm — the owner class's parameters are undetermined on
		//the receiverless channel, and a signature that mentions
		//them would ordinal-bind the class leaves into the
		//method-own table (the mixed-signature trap's func-ref
		//channel: Debug assert, Release out-of-bounds). A
		//class-untouched signature is no better — the body may
		//still need the class composition. Decline with the
		//mismatch wording; the explicit-spelling task owns the
		//static form. (Generic statics on NON-generic classes
		//keep the free arm: nothing is undetermined there.)
		if (pTmplOwner)
		{
			LogMemberSignatureMismatch(env, snMember, inner, method,
				pFuncDecl);
			return false;
		}
		return UnifyFreeGenericStaticRef(env, snMember, method,
			pFuncDecl);
	}
	if (pTmplOwner)
		return BindGenericStaticClone(pAccessor, env, snMember, method,
			*pTmplOwner, pFuncDecl);
	LogMemberSignatureMismatch(env, snMember, inner, method, pFuncDecl);
	return false;
}

//v0.13.20 Task 5 (M2): a method that declares its own type parameters
//cannot bind to a function value — the handle's descriptor cell carries
//only the paired OWNER row (the receiver head), and the method-own row
//has no handle channel (the dual-slot dispatch lands in call operands,
//not in the paired cell). Refuse at the stamp point with the named
//diagnostic (the OpMakeFunc paired-row guard's precedent: one step
//earlier than a run-time host error) instead of stamping a handle that
//would call through an unfilled cell. Placed after the mismatch chain
//on purpose: a generic-class static with undetermined owner args
//declines earlier with the mismatch wording
//(err_gen_method_row_static_funcval's contract — the class leaves must
//never ordinal-bind into the method-own table). Generic FREE functions
//keep binding through the unify arms: their own table IS the handle's
//cell (v0.13.10 Task 5). Keyed on the template row — the bound node may
//be the instance clone or the declaration (clones carry no own names;
//the row answers them). True = rejected with the named diagnostic.
static bool RejectMethodOwnRowFuncValue(BuildEnvironment &env,
	SnMemberExpr &snMember, SnIdentifierExpr &inner, SnFunction &method)
{
	SnFunction* pRow = TemplateRowOfCallCandidate(
		env.Registry().DeclaredGenerics(), method);
	if (!pRow)
		pRow = &method;
	if (pRow->TypeParamNames().empty() || !IsTypeMember(*pRow))
		return false;
	env.Log(CLL_Error, snMember.Location(),
		"method \"%s\" declares its own type parameters and cannot "
		"bind to a function value: the handle carries no channel "
		"for the method's type arguments. Call it directly, or "
		"wrap it in a lambda.",
		inner.Name().c_str());
	return true;
}

bool BindMemberFuncRefToExpected(BuildEnvironment &env,
	SnMemberExpr &snMember, SnField *pExpected,
	ExprResolveAccessor *pAccessor)
{
	auto &inner = static_cast<SnIdentifierExpr&>(*snMember.Inner());
	auto *pMethod = static_cast<SnFunction*>(inner.Field());
	NLANG_ASSERT(pMethod && pMethod->Kind() == NK_Function);
	if (RejectMemberFuncRefForm(env, snMember, inner, pExpected, pMethod))
		return false;
	if (RejectMemberFuncRefSignature(env, snMember, inner, pMethod,
			pExpected))
		return false;
	auto *pFuncDecl = static_cast<SnClassDecl*>(pExpected);
	//0.13.10 Task 5: the 0.13.1a generic-record reject retired — generic
	//targets bind through the expected type's instantiation; a matched
	//generic-class static is still underdetermined (tag() against
	//func<string>). Every arm falls through to the common stamp.
	auto *pTmplOwner = GenericClassTemplateOwner(pMethod);
	if (!FuncRefMatchesDecl(*pMethod, pFuncDecl))
	{
		if (!ResolveMemberFuncRefMismatch(env, pAccessor, snMember,
				inner, *pMethod, pTmplOwner, pFuncDecl))
			return false;
	}
	else if (pTmplOwner && !BindGenericStaticClone(pAccessor, env,
			snMember, *pMethod, *pTmplOwner, pFuncDecl))
		return false;
	//v0.13.20 Task 5 (M2): the method-own-row func-value reject — placed
	//after the mismatch chain on purpose (see RejectMethodOwnRowFuncValue
	//for the rationale and the diagnostic).
	if (RejectMethodOwnRowFuncValue(env, snMember, inner, *pMethod))
		return false;
	//Bound state is structural (same as the unqualified-name form): the
	//member carries the func declaration while Field() stays the
	//SnFunction; the inner identifier carries the func type too.
	snMember.EvalDataType(pFuncDecl);
	inner.EvalDataType(pFuncDecl);
	return true;
}

} //namespace nlang
