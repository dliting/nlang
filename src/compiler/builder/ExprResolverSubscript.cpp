/*---
    ExprResolverSubscript.cpp — 下标表达式解析（arr[i] / s[i] / 容器
    语法糖 / `Type[n]` 定长创建孪生）
    从 ExprResolverValues.cpp 抽取（2026-10-19 0.9.11 T2，源文件 500 行守卫）。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include "ModuleBuilderChecks.h"
#include <nlang/runtime/Config.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//0.7.5 char bridge: s[i] resolves as a BYTE read (ubyte result) —
//byte semantics stay consistent with length/substring/indexOf; the
//code-point surfaces are string foreach and charAt. 0.7.3 B D3
//rejected the shape outright; the byte read replaces that reject.
//The index must be an integer kind (a char index would silently
//misread as a byte offset — code-point access is foreach/charAt);
//write access stays rejected in StatementResolverAssign (strings
//are immutable). True = consumed (resolved or diagnosed).
bool ExprResolveAccessor::ResolveStringSubscript(SnSubscriptExpr &sn,
	SnField *pBaseType)
{
	if (!pBaseType || pBaseType->Kind() != NK_String)
		return false;
	//v0.12.7 Task 11: slices view arrays; strings are immutable values.
	for (auto *pIndex : sn.Indices())
	{
		if (pIndex->Kind() == NK_SliceItemExpr)
		{
			m_Env.Log(CLL_Error, pIndex->Location(),
				"string indexing does not support slices.");
			return true;
		}
	}
	auto* pIdxType = sn.Index()->IsResolved()
		? sn.Index()->EvalDataType() : nullptr;
	if (pIdxType)
	{
		int pi = ScalarPrimIndexOf(pIdxType->Kind());
		const bool isInteger = pi >= 0
			&& (kScalarPrims[pi].category == PC_SInt
				|| kScalarPrims[pi].category == PC_UInt);
		if (!isInteger)
		{
			m_Env.Log(CLL_Error, sn.Index()->Location(),
				"the string index must be an integer.");
			return true;
		}
	}
	sn.EvalDataType(SnBuiltinDataType::InstanceOf(NK_UByte));
	sn.AddFlags(NF_Resolved);
	return true;
}

//List<T>/Dict<K,V> subscript (li[i] / d[k]): sugar over get().
//The base resolves to a synthetic generic-instantiation class; the
//element type is T (List) or V (Dict). Without this peel the
//subscript keeps the container type and every consumer (assignment,
//member chains, nested subscripts) mis-types it.
//
//0.7.3 B: an array-valued base carries the interned token in
//EvalDataType (NK_ArrayTypeToken, never a ClassDecl), so the Kind()
//check alone distinguishes `List<int>[] a` from `List<int> li` —
//the masquerade-era IsPlainLvalueShape guard here was removed with
//the side channel. Array bases keep the plain element-type
//propagation in the caller, peeling the token.
//True = consumed (resolved as the container's element type).
bool ExprResolveAccessor::TryResolveContainerSubscript(SnSubscriptExpr &sn,
	SnField *pBaseType)
{
	if (!pBaseType || pBaseType->Kind() != NK_ClassDecl)
		return false;
	auto* pClass = static_cast<SnClassDecl*>(pBaseType);
	if (!pClass->IsGenericInstantiation())
		return false;
	const auto& baseName = pClass->BaseName();
	const auto& typeArgs = pClass->GenericTypeArgs();
	SnField* elem = nullptr;
	if (baseName == kBuiltinListTypeName && !typeArgs.empty())
		elem = typeArgs[0];
	else if (baseName == kBuiltinDictTypeName && typeArgs.size() > 1)
	{
		elem = typeArgs[1];
		//0.7.5: the read sugar `d[k]` lowers to get(k), whose boxing
		//plan stages the key with K's tag — wrap the key against K like
		//the store sugar (ApplyContainerStoreCasts) and the method form
		//so the slot holds K's width before the box read. List indexes
		//stay unchecked (a plain int position, runtime-bounds-checked).
		if (sn.Index() && sn.Index()->IsResolved()
			&& sn.Index()->EvalDataType())
		{
			auto keyCast = GetCastInfo(
				sn.Index()->EvalDataType(), typeArgs[0]);
			auto iKey = sn.Children().find(sn.Index());
			if (iKey != sn.Children().end()
				&& FixupExprType(iKey, keyCast))
				sn.m_pIndices[0] = static_cast<SnExpression*>(&*iKey);
		}
	}
	if (!elem)
		return false;
	//v0.12.7 Task 11: slices view arrays; containers take plain keys.
	//(After the elem selection: Array<E> is also a generic
	//instantiation but reaches the array path, not this arm.)
	for (auto *pIndex : sn.Indices())
		if (pIndex->Kind() == NK_SliceItemExpr)
		{
			m_Env.Log(CLL_Error, pIndex->Location(),
				"container subscripts do not support slices.");
			return true;  //consumed: the diagnostic already fired
		}
	sn.EvalDataType(elem);
	sn.AddFlags(NF_Resolved);
	BindArrayTypeToken(sn);
	return true;
}

//0.9.0: consume the subscript as a sized array creation (`int[n]` /
//`Foo[n]`, the new-free twin of `new T[n]`) when the base resolved as a
//TYPE (primitive keyword, or a class/struct/enum/interface declaration —
//directly, or through an alias spliced in by ResolveArrayBase). A local
//shadowing the type name binds the VALUE first (FindField order),
//keeping the plain subscript reading. True = consumed. The index child
//doubles as the size expression; the element type is stored first, then
//BindArrayTypeToken creates the array token over it — the same tail as
//Access(SnNewArrayExpr&). An array alias base (`using Ints = int[];`
//then `Ints[2]`) is rejected as a creation head.
//Stage-2: resolve every creation dimension, then apply the dimension
//contract. The contract is "any expression resolving to an integer" —
//not a parse-shape whitelist: the old kind check called the
//resolve-stage predicate IsDataExpr on parse-stage nodes and asserted
//on every method-call dim (`float[x.length()]`). Named/out forms and
//unresolved dimensions consume the expression (false, diagnostics
//fired).
bool ExprResolveAccessor::ResolveCreationDims(SnSubscriptExpr &sn)
{
	//Rank cap mirrors the grammar's production-point cap: the index
	//list IS the dims list, so the cap is validated where dims are.
	if (sn.Indices().size() > kMaxArrayRank) {
		m_Env.Log(CLL_Error, sn.Location(),
			"array rank %d exceeds the maximum of %d.",
			static_cast<int>(sn.Indices().size()), kMaxArrayRank);
		return false;  //consumed: the cap diagnostic already fired
	}
	for (auto *pIndex : sn.Indices())
	{
		//v0.12.7 Task 11: a slice never forms a creation dimension —
		//reject before the integer contract reads it.
		if (pIndex->Kind() == NK_SliceItemExpr)
		{
			m_Env.Log(CLL_Error, pIndex->Location(),
				"array creation dimensions cannot be slices.");
			return false;
		}
		pIndex->Accept(*m_pVisitor);
		if (!pIndex->IsResolved())
			return false;  //consumed: the dimension diagnostic already fired
		if (!CheckCreationDim(*pIndex))
			return false;
	}
	return true;
}

//The sized-creation dimension contract: the dimension must resolve to
//an integer (an enum masquerades as Int32, mirroring the cast ladder).
//The emit path stores extents as int32 cells; a float dim would read
//garbage cells as extents, so it is a compile error. A negative
//runtime value stays the bounds family — the same rule `int[n]`
//creation has always had.
bool ExprResolveAccessor::CheckCreationDim(SnExpression &dim)
{
	auto *pType = dim.EvalDataType();
	NodeKind kind = pType ? pType->Kind() : NK_Namespace;
	if (kind == NK_EnumDecl)
		kind = NK_Int32;
	const int scalar = ScalarPrimIndexOf(kind);
	if (scalar >= 0 && kScalarPrims[scalar].category != PC_Float)
		return true;
	m_Env.Log(CLL_Error, dim.Location(),
		"array creation dimension must be an integer expression.");
	return false;
}

//The creation twin's head gate: only a TYPE EXPRESSION can head a
//creation — the bare identifier and the splice products of an alias
//base (name / array / generic — the complete CloneTypeNode product set;
//the generic form binds the created instantiation through
//Access(SnGenericTypeExpr&)). A value expression whose Field() happens
//to be type-ish (`ks.get(0)[1]` binds the element token) must keep the
//plain subscript reading. Returns the base field expression, or null
//when the subscript is not a creation twin.
static SnFieldExpr *CreationHeadFieldExpr(SnExpression &arrayExpr)
{
	if (!arrayExpr.IsResolved())
		return nullptr;
	switch (arrayExpr.Kind())
	{
	case NK_IdentifierExpr:
	case NK_NameExpr:
	case NK_ArrayTypeExpr:
	case NK_GenericTypeExpr:
		break;
	default:
		return nullptr;
	}
	auto *pBaseFieldExpr = static_cast<SnFieldExpr *>(&arrayExpr);
	auto *pElemField = pBaseFieldExpr->Field();
	if (!pElemField || !pElemField->IsTypeField())
		return nullptr;
	return pBaseFieldExpr;
}

bool ExprResolveAccessor::TrySizedArrayCreation(SnSubscriptExpr &sn)
{
	auto *pBaseFieldExpr = CreationHeadFieldExpr(*sn.Array());
	if (!pBaseFieldExpr)
		return false;
	auto *pElemField = pBaseFieldExpr->Field();
	if (pBaseFieldExpr->IsArrayType())
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"cannot create an array of an array type; declare the element "
			"type once with its rank.");
		return true;
	}
	//0.13.1c D2 alignment: the creation twin joins the declaration-form
	//gate — a type-parameter element kind is unknown until the
	//instantiation, so `T[n]` is rejected exactly like `T slot[n];`
	//(GenericDeclContracts RejectTypeParamArrayElement). An
	//instantiation head (`Box<T>[n]`) is a legal handle array and is not
	//a placeholder here.
	if (RejectTypeParamArrayElement(pElemField, m_Env, sn.Location()))
		return true;
	//Stage-2: the creation twin T[2, 3] carries N dimensions — the index
	//list IS the rank. Named/out forms and slices are rejected inside
	//ResolveCreationDims.
	if (!ResolveCreationDims(sn))
		return true;
	sn.NewArrayElem(pElemField);
	//Stage-2: the created token carries the rank — the index count. The
	//BindArrayTypeToken tail interns rank-1 only, so the creation path
	//interns directly with its own rank.
	const uint8_t rank = static_cast<uint8_t>(sn.Indices().size());
	sn.EvalDataType(m_Env.InternArrayTypeToken(pElemField, rank));
	sn.AddFlags(NF_Resolved);
	return true;
}

//v0.12.7 Task 11: the slice item h[:s[:st]] rides a subscript list.
//Every present part must resolve to an integer (enum masquerades as
//Int32, mirroring CheckCreationDim's ladder); the item itself binds
//Int32 so generic consumers see a resolved data expression.
//v0.14.17: the slice-assign assembly re-resolves the statement's
//already-resolved index nodes through a fresh SnSubscriptExpr, so an
//already-resolved item early-returns instead of tripping the old
//assertion (same skip discipline as Access(SnNameExpr&)). The node
//carries its full products (EvalDataType + NF_Resolved; the parts
//carry theirs), and every downstream consumer — SliceAxisCount, the
//view binder, the emitter — reads node kind and stored state only,
//so the early return drops nothing. Without it, EVERY slice
//assignment form crashed assertion-bearing builds: the 0.14.8
//corpora never registered in the e2e manifest, so no gate ever ran
//them and Release's NDEBUG hid the crash (the re-resolution there
//was idempotent by luck of every consumer reading stored state).
void ExprResolveAccessor::Access(SnSliceItemExpr &sn)
{
	if (sn.IsResolved())
		return;
	SnExpression *parts[] = { sn.Head(), sn.Stop(), sn.Step() };
	for (SnExpression *pPart : parts)
	{
		if (!pPart)
			continue;
		pPart->Accept(*m_pVisitor);
		if (!pPart->IsResolved())
			return;
		auto *pType = pPart->EvalDataType();
		NodeKind kind = pType ? pType->Kind() : NK_Namespace;
		if (kind == NK_EnumDecl)
			kind = NK_Int32;
		const int scalar = ScalarPrimIndexOf(kind);
		const bool isInteger = scalar >= 0
			&& kScalarPrims[scalar].category != PC_Float;
		if (!isInteger)
		{
			m_Env.Log(CLL_Error, pPart->Location(),
				"slice endpoints and the step must be integers.");
			return;
		}
	}
	sn.EvalDataType(SnBuiltinDataType::InstanceOf(NK_Int32));
	sn.AddFlags(NF_Resolved);
}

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
fancy read — `a[indices]` lowers to tensor.gather1d(a, indices), the
read twin of the v0.14.17 `a[indices] = values` write sugar (which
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
	if (!arrayType || arrayType->Kind() == NK_Namespace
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
	//Only the single-item spelling lowers: one index slot, one
	//gather1d call. A multi-item subscript carrying an array row is a
	//rank-mixed shape that keeps the pre-sugar pointer at tensor.gather.
	if (sn.Indices().size() != 1)
	{
		m_Env.Log(CLL_Error, pItem->Location(),
			"an array-valued subscript item is not supported;"
			" use tensor.gather for the fancy selection.");
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	//The index cells are positions: int32, the gather family's index
	//row (both the host walk and the device flags read int32 payloads).
	auto *pItemRow = ArrayElementRowOf(pItem->EvalDataType());
	if (pItemRow->Kind() != NK_Int32)
	{
		m_Env.Log(CLL_Error, pItem->Location(),
			"an array-valued subscript item must be int32 index"
			" cells, not \"%s\"; use tensor.gather for the fancy"
			" selection.", pItemRow->ToString().c_str());
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	//The source element row must carry a gather1d overload — the four
	//numeric rows (the family's positional-selection set); everything
	//else keeps the honest "no positional selection" answer.
	auto *pBaseRow = ArrayElementRowOf(arrayType);
	switch (pBaseRow->Kind())
	{
		case NK_Int32: case NK_Long: case NK_Float: case NK_Double:
			break;
		default:
			m_Env.Log(CLL_Error, pItem->Location(),
				"an array-valued subscript item needs a numeric"
				" element kind; \"%s\" does not support positional"
				" selection.", pBaseRow->ToString().c_str());
			ConsumeInvalidFancyRead(sn);
			return true;
	}
	//Import admission (R8): the lowering target only exists once the
	//tensor unit is loaded — ModuleFunctions answers empty without an
	//`import tensor`. The shape itself IS supported then, so the
	//pre-sugar "not supported" wording would send the user hunting for
	//a language feature that exists; the diagnostic names the missing
	//import instead (the established array-operator wording family,
	//the only honest answer for an implicitly lowered surface).
	auto candidates = m_Env.Registry().ModuleFunctions("tensor",
		"gather1d");
	if (candidates.empty())
	{
		m_Env.Log(CLL_Error, pItem->Location(),
			"Package 'tensor' is not imported. Add 'import tensor;'"
			" at the top of this file (an array-valued subscript"
			" read lowers to tensor.gather1d).");
		ConsumeInvalidFancyRead(sn);
		return true;
	}

	//Detached emission plan over the subscript's own items: base then
	//index, matching the gather1d(a, indices) parameter order
	//(ownership moves — RemoveChildFrom releases, the invoke ctor's
	//list takes it).
	UniquePtrList<SnExpression> params;
	params.Add(sn.Array());
	params.Add(pItem);
	{
		auto &children = sn.Children();
		while (!children.empty())
			RemoveChildFrom(children.begin(), sn);
	}
	auto pPlan = new SnInvokeExpr(new std::string("gather1d"),
		std::move(params), *sn.Location());
	if (!ResolveExpressionList(pPlan->Params()))
	{
		UnwindFancyReadPlan(sn, *pPlan);
		delete pPlan;
		ConsumeInvalidFancyRead(sn);
		return true;
	}

	SnFunction *pCallee = nullptr;
	std::vector<FormalBinding> bindings;
	bool bAmbiguous = false;
	auto match = MatchInvokeAgainst(*pPlan, candidates, pCallee,
		bindings, bAmbiguous);
	if (match != FFR_ExactMatch && match != FFR_ApproximateMatch)
	{
		//Unreachable behind the element-kind gates above (every
		//admitted row pair has an overload); kept as the channel's
		//failure shape, mirroring the binary lowering.
		m_Env.Log(CLL_Error, sn.Location(),
			"no matching tensor primitive for this subscript"
			" element kind.");
		UnwindFancyReadPlan(sn, *pPlan);
		delete pPlan;
		ConsumeInvalidFancyRead(sn);
		return true;
	}
	if (match == FFR_ApproximateMatch)
		FixupParamTypesWithBindings(*pPlan, bindings);
	pPlan->SetBindings(std::move(bindings));

	sn.TensorCallee(pCallee);
	sn.TensorCallPlan(std::unique_ptr<SnInvokeExpr>(pPlan));
	//Result type = the callee's return row (the source's element array).
	sn.EvalDataType(pCallee->ReturnType()->EvalDataType());
	sn.AddFlags(NF_TensorOp | NF_Resolved);
	return true;
}

void ExprResolveAccessor::Access(SnSubscriptExpr &sn)
{
	NLANG_ASSERT(!sn.IsResolved());

	//Resolve array expression (the 0.9.0 alias splice included).
	if (!ResolveArrayBase(sn))
		return;

	//0.9.0: `Type[size]` creation twin — see TrySizedArrayCreation.
	if (TrySizedArrayCreation(sn))
		return;

	//Resolve every index (rank-1 subscripts hold exactly one).
	for (auto *pIndex : sn.Indices())
	{
		pIndex->Accept(*m_pVisitor);
		if (!pIndex->IsResolved())
			return;
	}

	//Look up arr.length-style access is handled by MemberExpr.
	//For now, the result type of subscript is the element type.
	auto* arrayType = sn.Array()->EvalDataType();
	if (ResolveStringSubscript(sn, arrayType))
		return;
	if (TryResolveContainerSubscript(sn, arrayType))
		return;
	if (TryFancyReadLowering(sn, arrayType))
		return;
	if (!BindSubscriptElemType(sn, arrayType))
		return;
	//v0.12.7 Task 11: a slice axis re-types the result as a VIEW —
	//an array token of (element, slice-axis count); the scalar axes
	//fold into the view offset at run time.
	if (SliceAxisCount(sn) != 0 && !BindSliceViewType(sn))
		return;
	sn.AddFlags(NF_Resolved);
	BindArrayTypeToken(sn);
}

//v0.12.7 Task 11: the axes kept by a slice subscript — every index
//that is a slice item survives in the view; scalar axes fold away.
size_t ExprResolveAccessor::SliceAxisCount(const SnSubscriptExpr &sn) const
{
	size_t slices = 0;
	for (auto *pIndex : sn.Indices())
	{
		if (pIndex->Kind() == NK_SliceItemExpr)
			++slices;
	}
	return slices;
}

//v0.12.7 Task 11: re-type a slice subscript as a view. BindSubscriptElemType
//has already stored the ELEMENT in EvalDataType; create the view's own token
//over it (the token the emitter registers as the view's arrayTypes row).
bool ExprResolveAccessor::BindSliceViewType(SnSubscriptExpr &sn)
{
	//Axis-count cap mirroring the creation gate: the token spelling
	//gets it from the rank-arity check, but the Array<E> spelling has
	//no static annotation — and the staged presence mask allocates
	//4 bits per axis, so an over-cap list must stop at compile time.
	if (sn.Indices().size() > kMaxArrayRank)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"array rank %d exceeds the maximum of %d.",
			static_cast<int>(sn.Indices().size()),
			static_cast<int>(kMaxArrayRank));
		return false;
	}
	auto* pElem = sn.EvalDataType();
	if (!pElem)
		return false;  //the element binding failed upstream
	const size_t sliceCount = SliceAxisCount(sn);
	NLANG_ASSERT(sliceCount >= 1 && sliceCount <= kMaxArrayRank);
	sn.EvalDataType(m_Env.InternArrayTypeToken(pElem,
		static_cast<uint8_t>(sliceCount)));
	return true;
}

//Bind the subscript's element type from the base's array type. The
//interned token carries the static rank annotation, so the index count
//is checked against it here; the Array<E> spelling has no annotation —
//the record's rank governs at run time (the Dyn element pair carries
//the source-written index count and verifies it against the record).
bool ExprResolveAccessor::BindSubscriptElemType(SnSubscriptExpr &sn,
	SnField *pBaseType)
{
	if (pBaseType && pBaseType->Kind() == NK_ArrayTypeToken)
	{
		//Stage-2: the index count must equal the token rank — the named
		//arity diagnostic replaces the old single-index assumption.
		const auto rank = static_cast<SnArrayTypeToken*>(pBaseType)->Rank();
		if (sn.Indices().size() != rank)
		{
			m_Env.Log(CLL_Error, sn.Location(),
				"array subscript expects %u indices, got %u.",
				static_cast<unsigned>(rank),
				static_cast<unsigned>(sn.Indices().size()));
			return false;
		}
		//0.7.3 B token path: an
		//array-valued base carries the interned array token — the
		//subscript's own type is its ELEMENT.
		sn.EvalDataType(static_cast<SnArrayTypeToken*>(
			pBaseType)->ElemTypeOf());
	}
	else if (SnField* pGenElem = ArrayInstantiationElem(pBaseType))
	{
		//v0.12.7 generic spelling: the element is the type argument.
		sn.EvalDataType(pGenElem);
	}
	return true;
}

} //namespace nlang
