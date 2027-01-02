/*---
    ExprResolverFancyRead.cpp — v0.14.21 fancy-read subscript sugar.
    `a[indices]` over a numeric-element array base resolves AS a
    tensor call: the subscript node keeps its position in the tree and
    resolution binds onto it the selected tensor.index.gather1d overload
    plus a detached emission-plan invoke whose params are the node's
    own items (base then index), the read twin of the v0.14.2
    `a[indices] = values` write sugar. Codegen emits the plan through
    the standard invoke path (EmitExprSubscript), so the emitted
    bytecode is indistinguishable from a hand-written
    tensor.index.gather1d(a, indices).

    The lowering lives in its own TU (split from
    ExprResolverSubscript.cpp at the 500-line source-size guard, the
    same shape as the v0.13.7 ExprResolverArrayOps.cpp split of the
    binary lowering). Match/resolve failures unwind through
    UnwindFancyReadPlan so the subscript re-owns its items exactly in
    the original child order.
---*/
#include "ExprResolver.h"
#include "FancyIndexLadder.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <string>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//Shared epilogue for consumed-with-diagnostic shapes (the binary
//lowering's ConsumeInvalidTensorShape relocated): the node leaves
//resolution as a diagnosed terminal non-value, so no arm of the
//surrounding expression chain re-diagnoses it.
void ExprResolveAccessor::ConsumeInvalidFancyRead(SnSubscriptExpr &sn)
{
	sn.EvalDataType(SnBuiltinDataType::InstanceOf(NK_Int32));
	sn.AddFlags(NF_Resolved | NF_Invalid);
}

//Match/resolve failure unwind (the binary lowering's
//UnwindTensorCallPlan relocated): the plan adopted the subscript's own
//items (ownership moved at plan construction), so deleting the plan
//alone would delete the nodes the slots still point at. Detach the
//params from the plan (erase releases without destroying), then let
//the subscript re-attach its items in the original child order.
static void UnwindFancyReadPlan(SnSubscriptExpr &sn, SnInvokeExpr &plan)
{
	auto &params = plan.Params();
	//The params are exactly the subscript's items (asserted: a replaced
	//param here would mean the slots already dangle and no unwind can
	//repair them).
	NLANG_ASSERT(plan.Children().size() == sn.Indices().size() + 1);
	for (auto &param : params)
	{
		bool owned = &param == sn.Array();
		for (auto *pIndex : sn.Indices())
			owned = owned || &param == pIndex;
		NLANG_ASSERT(owned);
	}
	while (!plan.Children().empty())
		params.erase(params.begin());
	sn.ReattachItems();
}

/*
v0.14.21: an array-valued subscript item over an array base is the
fancy read — `a[indices]` lowers to tensor.index.gather1d(a, indices), the
read twin of the v0.14.2 `a[indices] = values` write sugar (which
intercepts the assignment statement before this read ever runs). The
shape was named-rejected before the sugar (the scalar-axis fold would
treat the array handle as an int32 offset, a silent garbage read); the
rejection wording stays for the shapes the lowering cannot take —
multi-item subscripts and the missing `import tensor`. Rank is NOT a
resolution-time gate: a rank >= 2 base lowers the same way and raises
the family's rank Exception at run time. True = the node is consumed:
bound to the gather1d callee and plan, or a diagnostic fired and the
read stops. False = not a fancy read; the scalar-axis path keeps it.
*/
bool ExprResolveAccessor::TryFancyReadLowering(
	SnSubscriptExpr &sn, SnField *arrayType)
{
	//Access's entry gate rejects the type-less base (v0.16.21).
	if (arrayType->Kind() == NK_Namespace
		|| ArrayElementRowOf(arrayType) == nullptr)
		return false;
	SnExpression *pItem = nullptr;
	for (auto *pIndex : sn.Indices())
	{
		if (pIndex && ArrayElementRowOf(pIndex->EvalDataType()))
		{
			pItem = pIndex;
			break;
		}
	}
	if (!pItem)
		return false;
	if (RejectUnsupportedFancyRead(sn, *pItem, arrayType))
		return true;
	auto &reg = m_Env.Registry();
	if (!reg.ImportGateAllowsPackage(reg.OwnerOfContext(sn), "tensor"))
	{
		m_Env.Log(CLL_Error, pItem->Location(),
			"Package 'tensor' is not imported. Add 'import tensor;'"
			" at the top of this file (an array-valued subscript"
			" read lowers to tensor.index.gather1d).");
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	auto candidates = reg.ModuleFunctionsInPackage("tensor", "gather1d");
	return BuildFancyReadPlan(sn, *pItem, candidates);
}

//The diagnostic ladder for the shapes the lowering cannot take: every
//rung consumes the node and answers true = consumed. The rung wording
//is the family's shared implementation (FancyIndexLadder.h) — the
//store ladder logs the same rungs naming tensor.index.scatter.
bool ExprResolveAccessor::RejectUnsupportedFancyRead(
	SnSubscriptExpr &sn, SnExpression &item, SnField *arrayType)
{
	//Only the single-item spelling lowers: one index slot, one
	//gather1d call. A multi-item subscript carrying an array row is a
	//rank-mixed shape that keeps the pre-sugar pointer at tensor.kernel.gather.
	if (sn.Indices().size() != 1)
	{
		LogFancyMultiItemRejection(m_Env, item, "tensor.kernel.gather");
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	//The index cells are positions: int32, the gather family's index
	//row (both the host walk and the device flags read int32 payloads).
	auto *pItemRow = ArrayElementRowOf(item.EvalDataType());
	if (pItemRow->Kind() != NK_Int32)
	{
		LogFancyIndexCellsRejection(m_Env, item, pItemRow, "tensor.kernel.gather");
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	//The source element row must carry a gather1d overload — the four
	//numeric rows (the family's positional-selection set); everything
	//else keeps the honest "no positional selection" answer.
	auto *pBaseRow = ArrayElementRowOf(arrayType);
	if (!IsFancySelectionElementKind(pBaseRow))
	{
		LogFancyElementKindRejection(m_Env, item, pBaseRow);
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	return false;
}

//Import admission (R8) plus the detached plan build: the lowering
//target only exists once the tensor unit is loaded — ModuleFunctions
//answers empty without an `import tensor`. The shape itself IS
//supported then, so the pre-sugar "not supported" wording would send
//the user hunting for a language feature that exists; the diagnostic
//names the missing import instead (the established array-operator
//wording family, the only honest answer for an implicitly lowered
//surface). The plan is built over the subscript's own items (base
//then index, the gather1d(a, indices) parameter order); true =
//consumed.
bool ExprResolveAccessor::BuildFancyReadPlan(SnSubscriptExpr &sn,
	SnExpression &item, const std::vector<SnFunction*> &candidates)
{
	if (candidates.empty())
	{
		m_Env.Log(CLL_Error, item.Location(),
			"the tensor package exposes no \"gather1d\" primitive.");
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	//Ownership moves — RemoveChildFrom releases, the invoke ctor's
	//list takes it.
	UniquePtrList<SnExpression> params;
	params.Add(sn.Array());
	params.Add(&item);
	{
		auto &children = sn.Children();
		while (!children.empty())
			RemoveChildFrom(children.begin(), sn);
	}
	std::unique_ptr<SnInvokeExpr> pPlan(new SnInvokeExpr(
		new std::string("gather1d"), std::move(params), *sn.Location()));
	if (!ResolveExpressionList(pPlan->Params()))
	{
		UnwindFancyReadPlan(sn, *pPlan);
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	return BindFancyReadInvoke(sn, std::move(pPlan), candidates);
}

//Overload match and the callee/plan binding onto the subscript. The
//plan arrives owned; true = consumed (bound into the slot), or the
//channel's failure shape with a diagnostic (the local unique_ptr
//frees the plan after the items are unwound back).
bool ExprResolveAccessor::BindFancyReadInvoke(SnSubscriptExpr &sn,
	std::unique_ptr<SnInvokeExpr> upPlan,
	const std::vector<SnFunction*> &candidates)
{
	SnInvokeExpr &plan = *upPlan;
	SnFunction *pCallee = nullptr;
	std::vector<FormalBinding> bindings;
	bool bAmbiguous = false;
	auto match = MatchInvokeAgainst(plan, candidates, pCallee,
		bindings, bAmbiguous);
	if (match != FFR_ExactMatch && match != FFR_ApproximateMatch)
	{
		//Unreachable behind the element-kind gates above (every
		//admitted row pair has an overload); kept as the channel's
		//failure shape, mirroring the binary lowering.
		m_Env.Log(CLL_Error, sn.Location(),
			"no matching tensor primitive for this subscript"
			" element kind.");
		UnwindFancyReadPlan(sn, plan);
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	if (match == FFR_ApproximateMatch)
		FixupParamTypesWithBindings(plan, bindings);
	plan.SetBindings(std::move(bindings));

	sn.TensorCallee(pCallee);
	sn.TensorCallPlan(std::move(upPlan));
	//Result type = the callee's return row (the source's element array).
	sn.EvalDataType(pCallee->ReturnType()->EvalDataType());
	sn.AddFlags(NF_TensorOp | NF_Resolved);
	return true;
}

//Bind an implicit-lowering invoke against its package-wide candidate
//set. The invoke carries the operation's spelling, not a user-visible
//qualified name, so the ordinary name-resolution visibility gate must
//not run here: the package import gate already admitted the caller and
//ModuleFunctionsInPackage supplied every overload. Params resolve in
//the caller's scope as usual; the callee/result row/bindings land on
//the plan exactly like a hand-written call.
bool ExprResolveAccessor::ResolveLoweredInvoke(SnInvokeExpr &invoke,
	const std::vector<SnFunction*> &candidates)
{
	if (!ResolveExpressionList(invoke.Params()))
		return false;
	SnFunction *pCallee = nullptr;
	std::vector<FormalBinding> bindings;
	bool bAmbiguous = false;
	auto match = MatchInvokeAgainst(invoke, candidates, pCallee,
		bindings, bAmbiguous);
	if (match != FFR_ExactMatch && match != FFR_ApproximateMatch)
	{
		//The ordinary call's failure wording ("not compatible with the
		//declaration"), so the implicit surface reads like a hand-written
		//call when no overload fits.
		LogInvokeFailure(invoke, match, pCallee, true, candidates, false);
		return false;
	}
	//The shared success tail: func-ref argument rebinding, the
	//approximate match's wrappers, binding storage and the resolved
	//type (a void return leaves a null EvalDataType).
	return ResolveInvokeWithFunc(invoke, *pCallee, match, bindings);
}
} //namespace nlang
