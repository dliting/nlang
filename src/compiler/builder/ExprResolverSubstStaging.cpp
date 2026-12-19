/*---
    ExprResolverSubstStaging.cpp — 泛型胜出调用的实参staging
    （FixupSubstitutedParamTypes：占位符形参按替换类型——拼写或推断出
    的具体类型——staging实参，见 ExprResolver.h 上的声明契约）。
    从 ExprResolverCast.cpp 抽出（2026-12-12 source-size guard 触发的
    拆分，零行为变化）。
---*/
#include "ExprResolver.h"
#include "ExprResolverCastFit.hpp"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//v0.13.20 Task 4: the generic winner's argument staging (the header
//comment's contract). The leaf substitution reads the clone's formal
//tree — the clone reuses the row-interned placeholder objects (the
//Task 2 pass-through), so OwningTemplateOfPlaceholder answers the row
//and the ordinal indexes the same table the inference sized. The
//locate-and-replace mirrors the ordinary fixup in ExprResolverCast.cpp
//(named arguments sit in their SnNamedArgExpr wrapper — the shared helper).
void ExprResolveAccessor::FixupSubstitutedParamTypes(SnInvokeExpr &invoke,
	std::vector<FormalBinding> &bindings, const SnFunction &row)
{
	auto &generics = m_Env.Registry().DeclaredGenerics();
	auto &children = invoke.Children();
	for (auto &b : bindings)
	{
		//v0.13.20 Task 4 fix round (review F5): func-ref actuals never
		//reach here — an unbound function reference aborts
		//BuildPositionalActuals before the generic arm can win (contrast
		//the ordinary fixup's func-ref skip).
		if (b.kind == FormalBinding::B_Default)
			continue;
		NLANG_ASSERT(b.pCallerExpr && b.pFormal);
		auto *pFormalType = b.pFormal->Type();
		auto *pSrc = b.pCallerExpr->EvalDataType();
		if (!pFormalType || !pSrc)
			continue;
		const auto leafKind = pFormalType->Kind();
		if (leafKind != NK_NameExpr && leafKind != NK_IdentifierExpr)
			continue;
		auto *pLeaf = pFormalType->Field();
		if (!pLeaf || !generics.IsPlaceholder(pLeaf)
			|| generics.OwningTemplateOfPlaceholder(pLeaf) != &row)
			continue;
		const size_t ordinal = generics.PlaceholderIndex(pLeaf);
		if (ordinal >= invoke.InferredTypeArgs().size())
			continue;
		auto *pSubstituted = invoke.InferredTypeArgs()[ordinal];
		if (!pSubstituted || pSubstituted == pSrc)
			continue;
		TypeCastInfo castInfo(pSrc, pSubstituted);
		if (castInfo.Kind() == TCK_Same)
			continue;
		//Locate the caller expr's NodeIterator inside invoke.Children();
		//a named binding's wrapper holds it (the shared helper).
		auto iFound = children.find(b.pCallerExpr);
		if (iFound == children.end())
		{
			if (!TryFixupNamedArgBinding(invoke, b, castInfo))
				continue;
		}
		else
		{
			FixupExprType(iFound, castInfo);
			b.pCallerExpr = static_cast<SnExpression*>(&*iFound);
		}
	}
}

} //namespace nlang
