/*---
    ExprResolverCast.cpp — 类型距离与隐式转换包装
    从 ExprResolver.cpp 抽取（2026-09-26 可维护性重构，零行为变化）。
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

//Phase 9c: apply implicit cast wrappers (SnCastExpr) to caller-side
//expressions in bindings where needed (TCK_Auto / TCK_Box). B_Default
//entries are skipped — their type was validated against the formal at
//declaration time (StatementResolver Step 2). 0.13.11: the argument owner
//is any node whose children are the actual arguments — an SnInvokeExpr on
//a function or bare-ctor call, an SnNewExpr (direct initialization
//included) and an SnSuperCallStmt. The constructor paths reach this
//through MatchCtorAgainst, which used to drop the winning bindings and
//thereby stage every implicitly widened argument at its own width.
void ExprResolveAccessor::FixupParamTypesWithBindings(SyntaxNode &argsOwner,
	std::vector<FormalBinding> &bindings)
{
	auto &children = argsOwner.Children();
	for (auto &b : bindings)
	{
		if (b.kind == FormalBinding::B_Default)
			continue;
		NLANG_ASSERT(b.pCallerExpr && b.pFormal);
		auto *pSrc = b.pCallerExpr->EvalDataType();
		auto *pTgt = b.pFormal->EvalDataType();
		if (!pSrc || !pTgt)
			continue;
		//v0.13.13a D-2: an unbound function reference against a
		//func-typed formal belongs to the func-ref binder (the ctor
		//tail's BindArgFuncRefs; the invoke path runs that binder
		//before this helper). The actual still carries the referenced
		//function's leaked RETURN type here, so an int-like return
		//would hit the int→handle null-literal gate before the binder
		//stamps the bound func type — the same skip predicate as
		//ComputeBindingDistance's func-ref branch. A non-func formal
		//keeps its existing cast diagnostic (Array(adder) etc.).
		if (IsFuncTypeDecl(pTgt)
			&& (IsUnboundFuncRef(*b.pCallerExpr)
				|| IsUnboundMemberFuncRef(*b.pCallerExpr)))
			continue;
		TypeCastInfo castInfo(pSrc, pTgt);
		if (castInfo.Kind() == TCK_Same)
			continue;

		//Locate the caller expr's NodeIterator inside invoke.Children().
		//For positional bindings this finds the caller expr directly;
		//for named bindings the wrapper SnNamedArgExpr holds it (helper).
		auto iFound = children.find(b.pCallerExpr);
		if (iFound == children.end())
		{
			//Named-arg path: no wrapper holds it → skip the binding.
			if (!TryFixupNamedArgBinding(argsOwner, b, castInfo))
				continue;
		}
		else
		{
			//FixupExprType may replace iFound with a new SnCastExpr node.
			FixupExprType(iFound, castInfo);
			//Refresh the binding's caller pointer to the (possibly new) node.
			b.pCallerExpr = static_cast<SnExpression*>(&*iFound);
		}
	}
}

//Named-arg arm of FixupParamTypesWithBindings: pCallerExpr sits inside a
//SnNamedArgExpr wrapper rather than directly in Children(). Find the
//wrapper, fix up its inner expression and repoint the binding's caller
//pointer. False = no wrapper holds this expr (binding skipped by caller).
//Constructor calls reject named arguments before matching, so in practice
//this arm only ever runs for an SnInvokeExpr owner.
bool ExprResolveAccessor::TryFixupNamedArgBinding(SyntaxNode &argsOwner,
	FormalBinding &b, TypeCastInfo &castInfo)
{
	auto &children = argsOwner.Children();
	for (auto it = children.begin(); it != children.end(); ++it)
	{
		if ((*it).Kind() != NK_NamedArgExpr)
			continue;
		auto &named = static_cast<SnNamedArgExpr&>(*it);
		if (named.Inner() != b.pCallerExpr)
			continue;
		auto &innerChildren = const_cast<SnNamedArgExpr&>(named).Children();
		auto iInner = innerChildren.find(b.pCallerExpr);
		if (iInner == innerChildren.end())
			continue;
		FixupExprType(iInner, castInfo);
		b.pCallerExpr = static_cast<SnExpression*>(&*iInner);
		return true;
	}
	return false;
}

//Class-to-class distance: walk the source's superclass chain; the depth
//where the target appears is the distance (direct superclass = 1).
static int ClassInheritanceDistance(const SnClassDecl &source,
	const SnClassDecl &target)
{
	auto *pParent = source.SuperClass();
	int depth = 1;
	while (pParent)
	{
		if (pParent == &target)
			return depth;
		pParent = pParent->SuperClass();
		++depth;
	}
	return -1;
}

//Class to interface: walk source class's inheritance chain and check
//each ancestor's implements list. Distance is 1 + inheritance depth
//(encourage upcast to direct implementor over a deeper ancestor's
//implementation, but still accept any depth).
static int ClassInterfaceDistance(const SnClassDecl &source,
	const SnInterfaceDecl &target)
{
	auto *pCur = &source;
	int depth = 0;
	while (pCur)
	{
		for (auto *pIface : pCur->ImplementsList())
			if (pIface == &target)
				return depth + 1;
		pCur = pCur->SuperClass();
		++depth;
	}
	return -1;
}

//0.7.5 overload-distance rungs (kDistToFloat / kDistToString) moved to
//ExprResolverCastFit.hpp — the fitted-constant scorer in
//ExprResolverBinding.cpp grades the same ladder.

//The primitive×primitive ladder (0.7.5 registry derivation). Verdicts
//come from the cast table: TCK_None and the explicit-only narrowings
//carry no candidacy for implicit binding flows (`as` never consults
//distance); Same is 0; the Auto verdicts cost their rung.
static int PrimitiveDistance(NodeKind srcKind, NodeKind tgtKind)
{
	const auto verdict = TypeCastInfo::PrimitiveVerdict(srcKind, tgtKind);
	if (verdict == TCK_None || verdict == TCK_Explicit)
		return -1;
	if (verdict == TCK_Same)
		return 0;
	if (tgtKind == NK_String)
		return kDistToString;
	const int si = ScalarPrimIndexOf(srcKind);
	const int ti = ScalarPrimIndexOf(tgtKind);
	if (si >= 0 && ti >= 0)
	{
		const auto &s = kScalarPrims[si];
		const auto &t = kScalarPrims[ti];
		if (s.category != PC_Float && t.category == PC_Float)
			return kDistToFloat;               // integer → float hop
		//Same-category chains and the cross-sign containments share
		//the rank-delta ladder (ubyte→short, ushort→int, uint→long
		//are all 1, like a one-step widening).
		return std::abs(int(s.rank) - int(t.rank));
	}
	return kDistToFloat;
}

//The class/interface arm family of CalcTypeDistance: inheritance
//distance for class pairs, interface realization for class-to-interface,
//identity only between interfaces, and -1 for every mixed shape.
//Both kinds checked by the caller (arrays and primitives never land
//here — SameArrayType unifies the array spellings before the ladder).
static int ClassFamilyDistance(const SnField &source, const SnField &target,
	NodeKind srcKind, NodeKind tgtKind)
{
	if (srcKind == NK_ClassDecl && tgtKind == NK_ClassDecl)
		return ClassInheritanceDistance(
			static_cast<const SnClassDecl&>(source),
			static_cast<const SnClassDecl&>(target));
	if (srcKind == NK_ClassDecl && tgtKind == NK_InterfaceDecl)
		return ClassInterfaceDistance(
			static_cast<const SnClassDecl&>(source),
			static_cast<const SnInterfaceDecl&>(target));
	//Interface to interface: identity only (no inheritance between interfaces).
	if (srcKind == NK_InterfaceDecl && tgtKind == NK_InterfaceDecl)
		return (&source == &target) ? 0 : -1;
	//Interface to class is never valid — interface refs cannot be downcast
	//implicitly (no dynamic cast in this phase).
	return -1;
}

//The source kinds the cast table grants an implicit conversion to a string
//target as TCK_Auto: any class except Object — its edge to text is an
//unboxing (spec 5.5), never an implicit conversion — and the array type
//token (0.7.3 B D5, a runtime toString). A func<...> handle shares the
//class arm. Interface values have no toString at all, and
//same-token array pairs already verdict 0 at the pointer check above.
static bool GrantsImplicitToString(NodeKind srcKind, const SnField &source)
{
	if (srcKind == NK_ClassDecl)
		return source.Name() != "Object";
	return srcKind == NK_ArrayTypeToken || srcKind == NK_StructDecl;
}

//The Object-target rungs of CalcTypeDistance. Array<E> under either spelling
//(the type token and the instantiated class) is a direct Object subclass — one
//hop that the class ladder cannot see, because the instantiation declares no
//Object base (spec 4.1); CanImplicitlyBind reads that same edge through
//CastInfo's TCK_Same verdict. A scalar primitive, string or enumeration value
//entering an Object position boxes; the cast table's TCK_Box verdict is the one
//authority on which kinds that covers, so the ladder asks it rather than
//restating the kind list. Without the boxing rung the box would be granted on
//initialization and assignment only, and the third documented entry point — an
//argument, as in `TakesObject(42)` — would leave the candidate unviable and the
//call a type error (spec 4.11.3). Both rungs outrank every primitive conversion
//the ladder grants, so an exact or widened formal still wins the overload
//sweep. -1 means the target is not Object or grants no rung: the ladder's own
//arms judge the pair.
static int ObjectTargetDistance(const SnField &source, const SnField &target,
	NodeKind srcKind, NodeKind tgtKind)
{
	if (tgtKind != NK_ClassDecl || target.Name() != "Object")
		return -1;
	if (srcKind == NK_ArrayTypeToken
		|| ArrayInstantiationElem(const_cast<SnField*>(&source)))
		return 1;
	//v0.13.15: interface and func handles pass into Object slots (the
	//cast table's TCK_Same passthrough) — the class-family arms below
	//see neither source kind, so the argument entry point needs the
	//rung granted here. Distance 1, the array-passthrough precedent:
	//a handle retype, no conversion work.
	if (srcKind == NK_InterfaceDecl
		|| (srcKind == NK_ClassDecl
			&& static_cast<const SnClassDecl&>(source).IsFuncType()))
	{
		return TypeCastInfo(const_cast<SnField*>(&source),
			const_cast<SnField*>(&target)).Kind() == TCK_Same ? 1 : -1;
	}
	if (TypeCastInfo(const_cast<SnField*>(&source),
		const_cast<SnField*>(&target)).Kind() == TCK_Box)
		return kDistToBox;
	return -1;
}

//The struct boundary of CalcTypeDistance: the same struct type is
//identity; an Object position is the implicit box (v0.13.15 — the cast
//table's TCK_Box verdict, consulted through ObjectTargetDistance, the
//one authority on which kinds box); every other struct boundary stays
//incompatible.
static int StructBoundaryDistance(const SnField &source, const SnField &target,
	NodeKind srcKind, NodeKind tgtKind)
{
	if (srcKind == NK_StructDecl && tgtKind == NK_StructDecl)
		return (&source == &target) ? 0 : -1;
	if (srcKind == NK_StructDecl && tgtKind == NK_String)
		return kDistToString;
	if (srcKind != NK_StructDecl || tgtKind != NK_ClassDecl
		|| target.Name() != "Object")
		return -1;
	return ObjectTargetDistance(source, target, srcKind, tgtKind);
}

int ExprResolveAccessor::CalcTypeDistance(const SnField &source,
	const SnField &target) const
{
	if (&source == &target)
		return 0;
	auto srcKind = CastOperandKind(source.Kind());
	auto tgtKind = CastOperandKind(target.Kind());
	if (srcKind == NK_StructDecl || tgtKind == NK_StructDecl)
		return StructBoundaryDistance(source, target, srcKind, tgtKind);
	//v0.12.7: the two spellings of the single array type are one type —
	//the SameArrayType predicate (CastInfo's TCK_Same rule: elements by
	//node identity, unannotated matches any rank) is distance 0. Must
	//run BEFORE the ClassDecl arms: an Array<E> instantiation is an
	//NK_ClassDecl node and would fall to the class-ladder reject below.
	if (SameArrayType(const_cast<SnField*>(&source),
		const_cast<SnField*>(&target)))
		return 0;
	//The rungs entering an Object position (the Array<E> hop, the boxed kinds)
	//live in ObjectTargetDistance; -1 there leaves the pair to the arms below.
	const int nDist = ObjectTargetDistance(source, target, srcKind, tgtKind);
	if (nDist >= 0)
		return nDist;
	//v0.13.6: the implicit →string conversion is ONE assignable relation over
	//initialization, assignment, argument passing and return (spec 4.4), so
	//the call path grants candidacy on the same single rung the cast table
	//already uses — the class-family arm below must not reject the call
	//before it is consulted (the array rung sat after it until now, leaving
	//a class value coercing on assignment but missing the same formal in a
	//call). An exact match still wins the overload sweep (0 < kDistToString).
	if (tgtKind == NK_String && GrantsImplicitToString(srcKind, source))
		return kDistToString;
	if (srcKind == NK_ClassDecl || srcKind == NK_InterfaceDecl
		|| tgtKind == NK_ClassDecl || tgtKind == NK_InterfaceDecl)
		return ClassFamilyDistance(source, target, srcKind, tgtKind);
	if (IsPrimitiveType(srcKind) && IsPrimitiveType(tgtKind))
	{
		//0.7.5: distances derive from the registry ladder above (the
		//NK reshuffle made kind arithmetic meaningless).
		return PrimitiveDistance(srcKind, tgtKind);
	}
	return -1;
}

//0.7.3 B: a TCK_None verdict between two array tokens (different
//element types) keeps the NAMED array diagnostic — the gate must sit
//before the generic reject in RejectIncompatibleCast, or
//covariant/enum-array conversions surface as the generic "Incompatible
//type". Same-type array flow returned TCK_Same earlier; an array source
//against a scalar target verdicts None without a token target and takes
//the generic message; array→string coerces via TCK_Auto (runtime
//toString dispatch, array-aware — `"${arr}"` yields "[1, 2]").
bool ExprResolveAccessor::RejectArrayTokenCast(SnExpression &srcExpr,
	TypeCastInfo &castInfo)
{
	if (castInfo.Kind() == TCK_None
		&& srcExpr.IsArrayValued()
		&& castInfo.Target()
		&& castInfo.Target()->Kind() == NK_ArrayTypeToken)
	{
		m_Env.Log(CLL_Error, srcExpr.Location(),
			"Invalid conversion \"%s\": an array value only converts "
			"to the same array type.",
			srcExpr.ToString().c_str());
		return true;
	}
	return false;
}

//0.7.5 constant-fit gate (Java/C# rule, spec §2.2): an explicit-only
//narrowing from a constant that fits the target converts implicitly; a
//domain-matching constant that does not fit gets the specific
//out-of-range diagnostic. Runs BEFORE the generic accept-set gate so
//`byte b = 5` passes as TCK_Auto (the wrap then emits the PrimCast).
ExprResolveAccessor::ConstantFitGateResult
	ExprResolveAccessor::ConstantFitGate(SnExpression &srcExpr,
		TypeCastInfo &castInfo)
{
	if (castInfo.Kind() != TCK_Explicit)
		return CFG_NotApplicable;
	auto *pTgt = castInfo.Target();
	int ti = pTgt ? ScalarPrimIndexOf(pTgt->Kind()) : -1;
	if (ti < 0)
		return CFG_NotApplicable;
	ConstantFitOutcome fit = TryConstantFit(srcExpr, kScalarPrims[ti]);
	if (fit.verdict == CF_NotApplicable)
		return CFG_NotApplicable;
	if (fit.verdict == CF_Fits)
	{
		castInfo.Kind(TCK_Auto);
		return CFG_Promoted;
	}
	m_Env.Log(CLL_Error, srcExpr.Location(),
		"constant %s out of range for '%s'",
		fit.constantText, kScalarPrims[ti].name);
	return CFG_Rejected;
}

//The three incompatibility gates of FixupExprType, in their required
//order. True = a diagnostic was logged and the caller must stop.
bool ExprResolveAccessor::RejectIncompatibleCast(SnExpression &srcExpr,
	TypeCastInfo &castInfo)
{
	if (RejectArrayTokenCast(srcExpr, castInfo))
		return true;
	if (ConstantFitGate(srcExpr, castInfo) == CFG_Rejected)
		return true;

	//0.7.5: this accept set (Same/Auto/Box) is the implicit-flow gate —
	//the new TCK_Explicit narrowing verdicts (float→int and friends)
	//are rejected here by construction, keeping every implicit path
	//assignment/argument/return free of silent narrowing.
	if (castInfo.Kind() != TCK_Auto && castInfo.Kind() != TCK_Box)
	{
		m_Env.Log(CLL_Error, srcExpr.Location(),
			"Incompatible type \"%s\".", srcExpr.ToString().c_str());
		return true;
	}

	return RejectNullLiteralCast(srcExpr, castInfo);
}

//The two null-literal gates of the TCK_Auto int bridge. The
//int→class/interface/array bridge exists for the null literal only:
//any other int/enum value would end up as a garbage handle in the slot
//(an array target doubly so — a raw int would reintroduce the
//masquerade). ContainFlags is a flat bit test, so a null literal
//wrapped in `as` propagates the flag explicitly in Access(SnAsExpr).
//The int→string cell is the opposite gate: it is the legitimate
//rendering coercion (`string s = 5` yields "5"), and the null literal
//has no string value — string is a value type (0.13.4).
bool ExprResolveAccessor::RejectNullLiteralCast(SnExpression &srcExpr,
	TypeCastInfo &castInfo)
{
	if (castInfo.Kind() != TCK_Auto || !castInfo.Target())
		return false;
	const NodeKind kind = castInfo.Target()->Kind();
	const bool isNull = srcExpr.ContainFlags(NF_NullLiteral);
	if ((kind == NK_ClassDecl || kind == NK_InterfaceDecl
		|| kind == NK_ArrayTypeToken) && !isNull)
	{
		m_Env.Log(CLL_Error, srcExpr.Location(),
			"Incompatible value \"%s\": only the null literal converts "
			"from int to a class, interface or array type.",
			srcExpr.ToString().c_str());
		return true;
	}
	if (kind == NK_String && isNull)
	{
		m_Env.Log(CLL_Error, srcExpr.Location(),
			"null is not a string value: string is a value type; "
			"use \"\" or string.EMPTY.");
		return true;
	}
	return false;
}

//Null literal (KT_Null is Int32-typed) must reach the slot as the raw
//sentinel 0. Wrapping it destroys the null identity downstream:
//TCK_Box to Object allocates a boxed 0. Class/interface targets already
//treat TCK_Auto as a runtime no-op, so skipping the wrap uniformly is
//safe there too. Null into a string target is rejected outright by the
//value-type gate in RejectIncompatibleCast (0.13.4), so no string wrap
//can leak through; null operands in binary arithmetic/concat are
//rejected by the guard in Access(SnBinaryExpr) (Phase 11 Step 3b).
bool ExprResolveAccessor::SkipNullIdentityWrap(SnExpression &srcExpr,
	TypeCastInfo &castInfo)
{
	return srcExpr.ContainFlags(NF_NullLiteral)
		&& castInfo.Kind() == TCK_Box;
}

bool ExprResolveAccessor::FixupExprType(NodeIterator &iSrcExpr,
	TypeCastInfo &castInfo)
{
	if (castInfo.Kind() == TCK_Same)
		return false;

	NLANG_ASSERT(static_cast<SyntaxNode &>(*iSrcExpr).IsExpression());
	auto &srcExpr = static_cast<SnExpression &>(*iSrcExpr);

	if (RejectIncompatibleCast(srcExpr, castInfo))
		return false;
	if (SkipNullIdentityWrap(srcExpr, castInfo))
		return false;

	//0.7.5: precision-loss warning on the implicitly accepted
	//int-family → float conversions (spec §2.2) — suppressed by
	//--no-warn and exempt for constants the target represents exactly.
	//Runs after the gates so constant-fit promotions (byte b = 5) are
	//already Auto — IsLossyImplicitPair's float-target test excludes
	//them.
	if (castInfo.Kind() == TCK_Auto && !m_Env.Params().m_bNoWarn)
	{
		auto *pSrcT = castInfo.Source();
		auto *pTgtT = castInfo.Target();
		if (pSrcT && pTgtT && IsLossyImplicitPair(pSrcT->Kind(), pTgtT->Kind())
			&& !ConstantExactlyRepresentable(&srcExpr, pTgtT->Kind()))
			m_Env.Log(CLL_Warn, srcExpr.Location(),
				"implicit conversion from '%s' to '%s' loses precision",
				pSrcT->ToString().c_str(), pTgtT->ToString().c_str());
	}

	auto pSrcParent = srcExpr.Parent();
	NLANG_ASSERT(pSrcParent);

	auto iInsertPos = RemoveChildFrom(iSrcExpr, *pSrcParent);
	NLANG_ASSERT(srcExpr.Location());
	auto pCastExpr =
		new SnCastExpr(&srcExpr, castInfo, *srcExpr.Location());
	//Phase 8e-8: propagate target type to the cast expr's EvalDataType so
	//consumers (e.g. binary codegen dispatching on operand type) see the
	//post-cast type without re-walking the cast. The "as T" resolver path
	//sets this explicitly at line 709; FixupExprType must do the same.
	pCastExpr->EvalDataType(castInfo.Target());
	iSrcExpr = InsertChildInto(iInsertPos, pCastExpr, *pSrcParent);
	return true;
}

} //namespace nlang
