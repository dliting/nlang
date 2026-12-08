/*---
    ExprResolverTypeArgs.cpp — 泛型类型实参的形状门（ArrayTypeDepth、
    RejectInvalidTypeArg）。从 ExprResolverTypes.cpp 拆出（2026-10-27
    尺寸守卫触发的拆分，零行为变化）。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnExpressions.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include <nlang/runtime/BuiltinGenericNames.h>

namespace nlang
{

//Depth of the array-type chain (int[] = 1, int[][] = 2, …). Depth >= 2
//is a jagged declaration form: an array-of-array has no heap layout
//(multi-dimensional brackets [,] annotate one flat record, they do not
//nest; pre-token, the element masquerade additionally degraded such
//declarations twice silently), so it is rejected at the declaration
//site (array redesign B, spec §5.5).
//v0.12.7: the generic spelling counts as a level too (Array<E> = 1 +
//depth(E), spec D12) — Array<Array<int>> is the jagged shape in generic
//clothes, while List<Array<int>> stays depth 1 per argument (the base is
//List, not Array). The base check is syntax-level; the prelude face gate
//keeps the name "Array" unshadowable.
int ArrayTypeDepth(const SnFieldExpr* pType)
{
	int depth = 0;
	const SnFieldExpr* pCur = pType;
	while (pCur)
	{
		if (pCur->Kind() == NK_ArrayTypeExpr)
		{
			++depth;
			pCur = static_cast<const SnArrayTypeExpr*>(
				pCur)->ElementType();
			continue;
		}
		if (pCur->Kind() == NK_GenericTypeExpr)
		{
			auto* pGen = static_cast<const SnGenericTypeExpr*>(pCur);
			//The grammar wraps the base in an SnNameExpr; its ToString()
			//is the unqualified name.
			if (pGen->TypeArgs().size() != 1
				|| pGen->Base()->ToString() != kBuiltinArrayTypeName)
				return depth;
			++depth;
			pCur = pGen->TypeArgs()[0];
			continue;
		}
		return depth;
	}
	return depth;
}

//Per-argument reject gate of the generic type-argument loop:
//void and out are func-only features (void only in the first / return
//slot, out only on parameter slots), and a jagged argument has no VM
//layout (the same gate as declaration sites, spec §5.5). True =
//rejected with the named diagnostic.
bool RejectInvalidTypeArg(BuildEnvironment &env, SnFieldExpr *pTA,
	const std::string &baseName, bool bFirstArg)
{
	//Phase 13: void is a func-only type-argument feature.
	//void may only occupy func's first (return) type slot.
	//v0.13.9 phase 4: the out type mark is retired everywhere — the
	//func<...> parameter-slot allowance died with the out mechanism;
	//the reference mark ("int&") spells what it used to.
	bool isVoidArg = pTA->Field()->Kind() == NK_Void;
	bool isOutArg = pTA->ContainFlags(NF_Out);
	if (isVoidArg && !(baseName == kBuiltinFuncTypeName && bFirstArg))
	{
		env.Log(CLL_Error, pTA->Location(),
			"void is only allowed as the return slot of func<...>.");
		return true;
	}
	if (isOutArg)
	{
		env.Log(CLL_Error, pTA->Location(),
			"the out type marker is retired; use the reference mark "
			"instead.");
		return true;
	}
	//Array redesign B: a jagged type argument has no VM layout — the
	//same gate as declaration sites (spec §5.5), enforced here because
	//generic type-arg position is a distinct declaration form.
	if (ArrayTypeDepth(pTA) >= 2)
	{
		env.Log(CLL_Error, pTA->Location(),
			"jagged arrays (T[][]) are not supported.");
		return true;
	}
	return false;
}

//v0.13.16 Task 5 (D-1): true when a resolved type argument carries a
//reference parameter anywhere in its func signatures — directly, through
//an array wrapper (`func<int, int&>[]`), or nested inside another
//signature's slots. Non-func instantiations need no descent: their own
//argument collection already passed this gate.
static bool TypeArgCarriesRefParam(const SnField *pArg)
{
	if (!pArg)
		return false;
	if (pArg->Kind() == NK_ArrayTypeToken)
		return TypeArgCarriesRefParam(
			static_cast<const SnArrayTypeToken*>(pArg)->ElemTypeOf());
	if (pArg->Kind() != NK_ClassDecl)
		return false;
	auto *pFunc = static_cast<const SnClassDecl*>(pArg);
	if (!pFunc->IsFuncType())
		return false;
	for (uint8_t mark : pFunc->GenericRefFlags())
		if (mark)
			return true;
	for (const SnField *pNested : pFunc->GenericTypeArgs())
		if (TypeArgCarriesRefParam(pNested))
			return true;
	return false;
}

//v0.13.16 Task 5 (D-1): the type-argument position does not accept the
//reference mark — TypeArgDesc carries no ref bit, so admitting a func
//signature with a reference parameter would equate it with its by-value
//twin in every spelling comparison. One gate at the single collection
//throat every generic use funnels through (declared templates, built-in
//synthetics, invoke heads, imported-instantiation stubs). func's OWN
//slots keep the mark — it keys the instantiation (GenericRefFlags) and
//the by-value/by-ref binding discipline reads it — so only a non-func
//generic use refusing the marked signature is the reject here. True =
//rejected with the named diagnostic.
bool RejectRefParamTypeArg(BuildEnvironment &env, SnFieldExpr *pTA,
	const std::string &baseName)
{
	if (baseName == kBuiltinFuncTypeName)
		return false;
	if (!TypeArgCarriesRefParam(pTA->Field()))
		return false;
	env.Log(CLL_Error, pTA->Location(),
		"a type argument of \"%s\" cannot contain a reference parameter.",
		baseName.c_str());
	return true;
}

} //namespace nlang
