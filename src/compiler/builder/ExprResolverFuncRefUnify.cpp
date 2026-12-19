/*--- ExprResolverFuncRefUnify.cpp — the signature-slot unification
    engine of the generic function-reference binding: one slot helper
    (UnifyFuncRefSlot) and the two exported walks (a generic free
    function's type parameters; a generic class's parameters from a
    receiverless static's signature). Split from
    ExprResolverFuncRefGeneric.cpp by the source-size guard (v0.13.19),
    zero behavior change; per-concern-TU precedent
    ExprResolverInvokeNamed.cpp.
---*/
#include "ExprResolver.h"
#include "SnMisc.h"
#include "ModuleRegistry.h"
#include <vector>

namespace nlang
{

//0.13.10 Task 5: signature-slot unification of one declared type node
//against the expected func instantiation's slot. A declared slot that
//IS a type-parameter placeholder binds its ordinal to the expected
//field (a conflicting rebinding fails); any other slot demands field-
//pointer identity — the FuncRefMatchesDecl discipline. Composite shapes
//(T[] elements, nested instantiations) keep the exact-match failure:
//the func-value channel stays conservative, the recursive substitution
//shapes stay with the invoke channel's InferTypeArgsForCall.
//bDeclaredRef/bExpectedRef carry the & marks (FuncRefMatchesDecl's
//return-slot-vs-refFlags rule, generalized).
//v0.13.20 Task 3 review Important 2: a placeholder interned by
//ANOTHER declaration (a generic class's own parameters inside a
//static method's signature) never ordinal-binds into this table — the
//func-ref twin of UnifyFormalLeaf's foreign-leaf check. Identity only:
//the slot must name the same field, else the unification declines
//(the class is undetermined on the receiverless channel anyway).
static bool UnifyFuncRefSlot(GenericInstanceRegistry &generics,
	SnField *pDeclared, bool bDeclaredRef, SnField *pExpected,
	bool bExpectedRef, std::vector<SnField*> &bindings,
	const SyntaxNode *pTableOwner)
{
	if (bDeclaredRef != bExpectedRef)
		return false;
	if (pDeclared && generics.IsPlaceholder(pDeclared))
	{
		if (pTableOwner
			&& generics.OwningTemplateOfPlaceholder(pDeclared)
				!= pTableOwner)
			return pDeclared == pExpected;
		const size_t ordinal = generics.PlaceholderIndex(pDeclared);
		NLANG_ASSERT(ordinal < bindings.size());
		//The assert compiles out in Release; the owner check above
		//closes every known foreign-ordinal channel, and this bound
		//keeps any future one a clean decline, not a heap write.
		if (ordinal >= bindings.size())
			return false;
		if (bindings[ordinal] && bindings[ordinal] != pExpected)
			return false;
		bindings[ordinal] = pExpected;
		return true;
	}
	return pDeclared == pExpected;
}

//0.13.10 Task 5: unify a GENERIC declaration's signature against the
//expected func instantiation — the value-binding twin of the invoke
//channel's inference. The return slot walks typeArgs[0], parameter i
//walks typeArgs[i + 1]; every type parameter must bind exactly once
//(unbound ordinals and arity mismatches fail). On failure the binder
//keeps its existing "does not match the signature" diagnostic — the
//spec adds no new generic wording here. True = outArgs filled, indexed
//by type-parameter ordinal. (Declared in ExprResolver.h:
//ExprResolverBinding.cpp's FuncRefBindingDistance shares it.)
bool UnifyGenericFuncRefAgainst(const SnFunction &func,
	SnClassDecl *pFuncDecl, GenericInstanceRegistry &generics,
	std::vector<SnField*> &outArgs)
{
	if (!func.IsGenericDeclaration())
		return false;
	const auto &typeArgs = GetGenericTypeArgs(pFuncDecl);
	const auto &refFlags = GetGenericRefFlags(pFuncDecl);
	outArgs.assign(func.TypeParamNames().size(), nullptr);
	auto *pRet = func.ReturnType();
	if (pRet)
	{
		if (!pRet->IsResolved()
			|| !UnifyFuncRefSlot(generics, pRet->Field(),
				pRet->ContainFlags(NF_Ref) != 0, typeArgs[0],
				refFlags[0] != 0, outArgs, &func))
			return false;
	}
	else if (typeArgs[0]->Kind() != NK_Void || refFlags[0] != 0)
	{
		return false;
	}
	const auto &params = func.Params();
	if (params.size() + 1 != typeArgs.size())
		return false;
	size_t i = 0;
	for (auto &param : params)
	{
		if (!UnifyFuncRefSlot(generics, param.EvalDataType(),
				param.ContainFlags(NF_Ref) != 0, typeArgs[i + 1],
				refFlags[i + 1] != 0, outArgs, &func))
			return false;
		++i;
	}
	for (SnField *pArg : outArgs)
	{
		if (!pArg)
			return false;
	}
	return true;
}

//0.13.10 Task 5: unify a generic CLASS's type parameters from the
//expected func instantiation's slots — the inferred static-reference
//arm (Tag.tag against func<string>). The class template's placeholders
//in the method's signature bind from the func slots (return slot, then
//each parameter); every class parameter must bind. True = outBindings
//filled, indexed by the CLASS's type-parameter ordinal. On failure with
//rbUnderdetermined set, the slots unified cleanly but the signature
//mentions none of the class's parameters — the expected type gives no
//binding (the CS0411 precedent; the explicit spelling names it).
//(Declared in ExprResolver.h: ExprResolverBinding.cpp's
//FuncRefBindingDistance shares it.)
bool UnifyClassStaticRefAgainst(const SnFunction &method,
	SnClassDecl &tmpl, SnClassDecl *pFuncDecl,
	GenericInstanceRegistry &generics, std::vector<SnField*> &outBindings,
	bool &rbUnderdetermined)
{
	rbUnderdetermined = false;
	const auto &typeArgs = GetGenericTypeArgs(pFuncDecl);
	const auto &refFlags = GetGenericRefFlags(pFuncDecl);
	outBindings.assign(tmpl.TypeParamNames().size(), nullptr);
	auto *pRet = method.ReturnType();
	if (pRet)
	{
		if (!pRet->IsResolved()
			|| !UnifyFuncRefSlot(generics, pRet->Field(),
				pRet->ContainFlags(NF_Ref) != 0, typeArgs[0],
				refFlags[0] != 0, outBindings, &tmpl))
			return false;
	}
	else if (typeArgs[0]->Kind() != NK_Void || refFlags[0] != 0)
	{
		return false;
	}
	const auto &params = method.Params();
	if (params.size() + 1 != typeArgs.size())
		return false;
	size_t i = 0;
	for (auto &param : params)
	{
		if (!UnifyFuncRefSlot(generics, param.EvalDataType(),
				param.ContainFlags(NF_Ref) != 0, typeArgs[i + 1],
				refFlags[i + 1] != 0, outBindings, &tmpl))
			return false;
		++i;
	}
	for (SnField *pArg : outBindings)
	{
		if (!pArg)
		{
			rbUnderdetermined = true;
			return false;
		}
	}
	return true;
}

} //namespace nlang
