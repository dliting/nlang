/*---
    ExprResolverMember.cpp — 成员表达式解析编排：Access(SnMemberExpr&) 阶段序 +头部拦截 + 收尾绑定。
    从 ExprResolver.cpp 抽取（2026-09-25 可维护性重构，零行为变化）。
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
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//Phase 9e (pre-existing gap exposed by out params): a method invoke's
//ARGUMENTS must resolve in the caller's scope. m_pContext is the
//receiver's class here (set for the callee lookup) and
//ERF_SearchInParentOnly hides the calling function's locals — so
//`c.f(v)` failed with "Cannot resolve the field: v". Existing tests
//never hit this because they only pass literals. Resolve the args in
//the caller scope first (mirroring the stream/generic early-return
//paths above), then re-enter the class scope so Access(SnInvokeExpr)
//finds the callee; its ResolveExpressionList skips resolved params.
void ExprResolveAccessor::ResolveInvokeArgsInCallerScope(
	SnFieldExpr *pInnerExpr, SyntaxNode *pSavedContext)
{
	if (pInnerExpr->Kind() == NK_InvokeExpr)
	{
		auto& invoke = static_cast<SnInvokeExpr&>(*pInnerExpr);
		auto* pClassCtx = m_pContext;
		m_pContext = pSavedContext;
		RemoveFlags(ERF_SearchInParentOnly);
		//0.13.10: deferred shapes (bare brace / lambda) skip here — their
		//target can only come from the chosen overload's formal, which
		//the inner Access(SnInvokeExpr) supplies through its own deferred
		//channel. Resolving them now would kill them with no expected
		//type before that channel opens.
		auto deferredArgs = CollectDeferredArgs(invoke);
		ResolveExpressionList(invoke.Params(), &deferredArgs);
		m_pContext = pClassCtx;
		AddFlags(ERF_SearchInParentOnly);
	}
}

//v0.13.20 Task 4 fix round (review F1): a spelled method invoke's
//HEAD type arguments must resolve in the caller's scope too — the
//ARGUMENT carve-out above's twin. The spelled head rides the rewritten
//invoke (ExplicitTypeArgHead) and resolves at MatchInvokeAgainst's
//convergence point, deep under Access(SnInvokeExpr) — still inside
//the receiver's context with ERF_SearchInParentOnly set (the scope
//walk stops at the receiver's scope), so a module-level user class or
//an imported type as the head failed with "Cannot resolve the field:
//Base." while the free-function twin passed. Existing tests never hit
//this because the spelled heads only spelled int/float. Resolve the
//head's type-argument expressions in the caller scope here (resolve
//ONLY — extraction and validation stay at the convergence point,
//TryResolveGenericTypeArgs), then re-enter the receiver scope so the
//callee lookup keeps its discipline: the head names TYPES by the
//caller's lexical scope, the callee NAME stays the receiver's.
//Already-resolved arguments skip (idempotent); a caller-scope miss
//leaves the argument unresolved for the convergence point's own
//Accept, which keeps every pre-existing miss behavior.
void ExprResolveAccessor::ResolveExplicitHeadInCallerScope(
	SnFieldExpr *pInnerExpr, SyntaxNode *pSavedContext)
{
	if (pInnerExpr->Kind() != NK_InvokeExpr)
		return;
	auto &invoke = static_cast<SnInvokeExpr &>(*pInnerExpr);
	auto *pHead = invoke.ExplicitTypeArgHead();
	if (!pHead)
		return;
	bool bAnyUnresolved = false;
	for (auto *pTA : pHead->TypeArgs())
	{
		if (pTA && !pTA->IsResolved())
		{
			bAnyUnresolved = true;
			break;
		}
	}
	if (!bAnyUnresolved)
		return;
	auto *pClassCtx = m_pContext;
	m_pContext = pSavedContext;
	RemoveFlags(ERF_SearchInParentOnly);
	for (auto *pTA : pHead->TypeArgs())
	{
		if (!pTA || pTA->IsResolved())
			continue;
		pTA->Accept(*m_pVisitor);
	}
	m_pContext = pClassCtx;
	AddFlags(ERF_SearchInParentOnly);
}

//Tail of the normal (non-builtin) path: the inner expression resolved.
//Delegate invokes keep the invoke's own return type (ResolveFieldExprAs
//would re-type the member as the delegate VALUE's declared type).
void ExprResolveAccessor::FinishResolvedMember(SnMemberExpr &snMember,
	SnFieldExpr *pInnerExpr)
{
	//Phase 13 Step 2: a delegate member invoke (obj.cb(x)) resolved
	//the invoke against the FIELD's func signature — the member's type
	//is the invoke's own return type. ResolveFieldExprAs would instead
	//re-type the member as the delegate VALUE's declared type
	//(func<...>), masking the call result at every consumer.
	if (pInnerExpr->Kind() == NK_InvokeExpr
		&& pInnerExpr->Field()
		&& pInnerExpr->Field()->Kind() != NK_Function)
	{
		snMember.m_pField = pInnerExpr->Field();
		if (pInnerExpr->EvalDataType())
			snMember.EvalDataType(pInnerExpr->EvalDataType());
		snMember.AddFlags(NF_Resolved);
		BindArrayTypeToken(snMember);
		return;
	}
	//v0.13.20 Task 3: an inferred generic method invoke (obj.pick(3))
	//takes the value-is-the-call-result discipline — the callee (the
	//instance clone; the sweep consulted its template ROW) spells the
	//method's own placeholder in its declared return, while the
	//invoke's EvalDataType already holds the call-site substitution
	//(the row is SubstituteInvokeReturnType's window). A module-
	//qualified generic free function's rewritten call takes the same
	//arm (its row is the function itself). An inferred generic never
	//reaches here with empty InferredTypeArgs; non-generic method
	//calls keep the ResolveFieldExprAs tail unchanged.
	if (pInnerExpr->Kind() == NK_InvokeExpr && pInnerExpr->Field()
		&& pInnerExpr->Field()->Kind() == NK_Function)
	{
		auto &invoke = static_cast<SnInvokeExpr &>(*pInnerExpr);
		auto *pCallee = static_cast<SnFunction *>(pInnerExpr->Field());
		if (TemplateRowOfCallCandidate(
				m_Env.Registry().DeclaredGenerics(), *pCallee)
			&& !invoke.InferredTypeArgs().empty())
		{
			snMember.m_pField = pCallee;
			if (invoke.EvalDataType())
				snMember.EvalDataType(invoke.EvalDataType());
			snMember.AddFlags(NF_Resolved);
			BindArrayTypeToken(snMember);
			return;
		}
	}
	ResolveFieldExprAs(snMember, pInnerExpr->Field());
	//Plain member-field path: the shared helper above sets NF_Resolved internally.
	BindArrayTypeToken(snMember);
}

//Round-12/14 shared rejection for the builtin by-name method families:
//by-name dispatch cannot bind named arguments, and intrinsics return
//through pResult only — out arguments can never write back.
bool ExprResolveAccessor::RejectNamedOrOutArguments(SnInvokeExpr &invoke)
{
	if (HasNamedArgument(invoke))
	{
		m_Env.Log(CLL_Error, invoke.Location(),
			"Named arguments are not supported by built-in methods.");
		return true;
	}
	if (HasOutArgument(invoke))
	{
		m_Env.Log(CLL_Error, invoke.Location(),
			"out arguments are not supported by built-in methods.");
		return true;
	}
	return false;
}

//v0.12.6: inside the class's own member bodies the bare class name
//binds to the same-named constructor member first (a function is a
//data value, so the receiver switch's data branch would take the
//ctor's void return as the receiver type). In a member-expr qualifier
//that shadow is never the intent — a function value exposes no member
//lookup but the by-name toString (and even there the rebind makes the
//inside spelling reject instance-method-through-type like the outside
//one, pinned by err_ctor_shadow_tostring), and no variable may share
//a visible type's name (0.9.0) — so a ctor-shaped binding rebinds to
//the owning type: `Counter.total` inside Counter resolves exactly
//like the outside spelling, all the way to codegen.
void ExprResolveAccessor::RebindCtorShadowedQualifier(
	SnMemberExpr &snMember)
{
	if (snMember.Outer()->Kind() != NK_IdentifierExpr)
		return;
	auto &outerFieldExpr =
		static_cast<SnIdentifierExpr &>(*snMember.Outer());
	SnField *pBound = outerFieldExpr.Field();
	if (!pBound || pBound->Kind() != NK_Function)
		return;
	auto* pOwner = pBound->Parent();
	const bool bCtorNamed =
		(pOwner->Kind() == NK_ClassDecl
		 && static_cast<SnClassDecl*>(pOwner)->Name() == pBound->Name())
		|| (pOwner->Kind() == NK_StructDecl
		 && static_cast<SnStructDecl*>(pOwner)->Name()
			== pBound->Name());
	if (!bCtorNamed)
		return;
	outerFieldExpr.m_pField = static_cast<SnField*>(pOwner);
	outerFieldExpr.EvalDataType(
		static_cast<SnField*>(pOwner)->EvalDataType());
}

//Receiver-scope switch: a data-typed outer resolves in its type context;
//a type outer (namespace/class name) resolves in the type's scope, with
//the enum-member re-anchor for `Color.Blue.rank()` receivers (the member
//masquerades as Int32, which would land the context on the int builtin).
void ExprResolveAccessor::SwitchContextToReceiver(SnMemberExpr &snMember)
{
	RebindCtorShadowedQualifier(snMember);
	//v0.13.16 D-6: a postfix invoke on a func-typed value (fs[0](5),
	//fs.get(0)(5)) binds no callee field — codegen evaluates the callee
	//expression itself, so ResolveCalleeExprInvoke closes the call with
	//a null value field — and the field-based IsDataExpr() test below
	//asserted on that null. A call result is a data value by
	//construction: name-shape invokes already reach the data branch
	//through their function field (a function is a data value), so an
	//invoke receiver takes the expression-receiver path directly. The
	//non-data arm owns type/namespace/enum receivers, which a call
	//never is (module-qualified calls are consumed at the chain head),
	//and a void call result keeps leaving EvalDataType null so the
	//void-receiver guard in Access names it.
	if (snMember.Outer()->Kind() == NK_InvokeExpr
		|| snMember.Outer()->IsDataExpr())
		m_pContext = snMember.Outer()->EvalDataType();
	else
	{
		auto &outerFieldExpr = static_cast<SnFieldExpr &>(*snMember.Outer());
		auto* pOuterField = static_cast<SnField *>(outerFieldExpr.Field());
		m_pContext = pOuterField;
		//A namespace receiver must stay on the namespace node so a non-function
		//member (enum value, constant, nested type: `shapes.Color.Green`) is
		//looked up inside it. SnNamespace carries no NF_Type, so the generic
		//IsTypeField() test below is false and would switch to its
		//EvalDataType() — the meta SnType singleton, which has none of the
		//namespace's members. Function calls (`ns.f(...)`) never reach here:
		//TryResolveModuleQualified consumes them at the chain head.
		if (pOuterField && pOuterField->Kind() == NK_Namespace)
			m_pContext = pOuterField;
		else if (pOuterField && !pOuterField->IsTypeField())
			m_pContext = snMember.Outer()->EvalDataType();
		//Phase 12: enum member receiver (`Color.Blue.rank()`). The member
		//masquerades as Int32 (SnEnumMember::EvalDataType), which would
		//land the context on the int builtin — re-anchor to the owning
		//enum decl so the method search starts at the enum scope.
		if (pOuterField && pOuterField->Kind() == NK_EnumMember)
			m_pContext = pOuterField->Parent();
	}
}

//Face membership decides the array exemption (v0.12.2): length/rank/
//shape are declared on the prelude Array class. Prelude identity — a
//user class named Array never widens the array face. The fast path
//keeps the three historical names working even if the prelude is
//corrupt.
static bool IsArrayFaceMethodName(const ModuleRegistry &reg,
	const std::string &name)
{
	if (name == "length" || name == "rank" || name == "shape")
		return true;
	auto* pFace = FindPreludeClassDecl(reg, "Array");
	if (!pFace)
		return false;
	for (auto& child : pFace->Members())
		if (child.Kind() == NK_Function
			&& static_cast<SnFunction&>(child).Name() == name)
			return true;
	return false;
}

//Array-valued receivers expose no user methods — the gate gives the
//named, actionable rejection ("index an element first") instead of
//the generic resolution failure a token-typed receiver produces.
//The builtin exemption is face membership (v0.12.2): the methods
//declared on the prelude Array class (length/rank/shape) always fall
//through to the builtin dispatch in Access(), which owns the arity
//error (a dedicated "takes no arguments" message). toString is
//declared on the face too but keeps its plain-lvalue shape
//restriction (identifier / member field): the non-class toString
//dispatch below detects exactly those shapes via the IsArrayType()
//field check. Call-result array values (l.get(0), obj.mk(), l[0],
//delegate calls) route nowhere in that dispatch — their string
//conversion is the cast table's array→string coercion in expression
//positions, not a method call.
//(Pre-token this was worse: the element masquerade bound the
//ELEMENT type's method table — string[] receivers entered the
//string-builtin block, enum/class receivers bound user methods —
//and codegen passed the array's heap index as the receiver; verified
//enum[].rank() returned heapIdx+10. Phase 12 review MAJOR-1, trap-12
//family instance #7.)
bool ExprResolveAccessor::RejectArrayReceiverMethodCall(
	SnMemberExpr &snMember, SnExpression *pOuterExpr,
	SyntaxNode *pSavedContext)
{
	auto* pInnerForGate = snMember.Inner();
	if (pInnerForGate && pInnerForGate->Kind() == NK_InvokeExpr
		&& pOuterExpr->IsArrayValued())
	{
		auto& invoke = static_cast<SnInvokeExpr&>(*pInnerForGate);
		if (invoke.CalleeName() == "toString")
		{
			//Plain-lvalue receivers fall through to the non-class
			//toString dispatch; every other shape takes the
			//actionable rejection below.
			if (IsPlainLvalueShape(*pOuterExpr))
				return false;
		}
		else if (IsArrayFaceMethodName(m_Env.Registry(),
			invoke.CalleeName()))
		{
			return false;
		}
		m_Env.Log(CLL_Error, invoke.Location(),
			"methods cannot be called on an array; index an element "
			"first (e.g. a[i].%s(...)).",
			invoke.CalleeName().c_str());
		m_pContext = pSavedContext;
		return true;
	}
	return false;
}

//Void-support: a receiver that resolved to a call result with no
//type leaves no context to search — the dispatches in Access would
//dereference the null. Name the void result (the assign arm's wording
//family) and consume the member so the chain cannot re-report. True =
//rejected (already diagnosed).
bool ExprResolveAccessor::RejectVoidReceiverMemberAccess(
	SnMemberExpr &snMember, SyntaxNode *pSavedContext)
{
	if (m_pContext)
		return false;
	m_Env.Log(CLL_Error, snMember.Location(),
		"cannot access a member of the result of void function \"%s\".",
		snMember.Outer()->ToString().c_str());
	FinishConsumedMember(snMember);
	m_pContext = pSavedContext;
	return true;
}

//Chain-head resolution: the library namespace interception, the module-table
//fallback, and the outer expression's own resolution. Returns true when
//the member is consumed (resolved or diagnosed).
bool ExprResolveAccessor::TryResolveMemberHead(SnMemberExpr &snMember,
	SnExpression *pOuterExpr)
{
	//Module import visibility (spec §6.2 rule 5): module-table fallback
	//K3 thread-package materialization: the typed-spawn narrow arm rides
	//the same head position, ahead of the module-qualified fallback, so
	//its diagnostics never double. Every other thread.* shape declines
	//to the fallback — thread is an ordinary stdlib package now. m12
	//priority lives inside both helpers via the same probes — a user
	//local/field/type named `thread` wins.
	if (TryResolveThreadSpawn(snMember))
		return true;
	//Static faces on builtin generic type names (Future.selectAny):
	//same head position, same consumption contract. m12 priority lives
	//inside the arm — a user local/field/type named like the face's
	//type wins and the ordinary paths keep the chain.
	if (TryResolveBuiltinStaticFace(snMember))
		return true;
	//Module/package path in head position: every module-path form answers
	//BEFORE the outer expression resolves — a module diagnostic must not
	//double with a spurious "Cannot resolve the field", and a declined
	//chain leaves normal resolution untouched.
	if (TryResolveModulePathHeads(snMember))
		return true;
	pOuterExpr->Accept(*m_pVisitor);
	if (!pOuterExpr->IsResolved())
	{
		//spec §6.2 last line: the outer chain died as a whole (its head
		//resolved as nothing, or a shadowing class failed mid-chain) —
		//note a module path sharing the dotted name, if one exists.
		MaybeLogModuleHint(JoinDots(OuterIdentifierChain(snMember)));
		return true;
	}
	return false;
}

//The module/package-path arms of the chain head, in dispatch order: the
//module-qualified call, the pending function reference, the module
//variable value, the package-qualified type value, and the module-
//qualified type reference. Each arm consumes the member expression or
//declines to the next; the whole run declines to the caller (split from
//TryResolveMemberHead for the 50-line function cap).
bool ExprResolveAccessor::TryResolveModulePathHeads(SnMemberExpr &snMember)
{
	if (TryResolveModuleQualified(snMember))
		return true;
	//v2.2: `lib.funcName` in a value position — the pending function
	//reference (shared channel with bound method references). Non-function
	//tips decline to the package-value path below.
	if (TryResolveModuleFuncValue(snMember))
		return true;
	//v0.13.13b D-1: `lib1g.counter` in a value position — the module
	//variable twin of the function-value arm (read and write forms).
	//A declined chain leaves the package-value / type arms untouched.
	if (TryResolveModuleVarValue(snMember))
		return true;
	//Phase 5: the package-qualified value chain (`alib.Color.Green`) —
	//same position, same consumption contract (declines leave the generic
	//path untouched).
	if (TryResolveQualifiedTypeValue(snMember))
		return true;
	//0.9.12 D4: the module-qualified type reference (`lib.Mix`) — binds
	//the type declaration so the generic path continues in the type scope.
	if (TryResolveModuleTypeRef(snMember))
		return true;
	return false;
}

//Access's builtin by-name method families, in the historical dispatch
//order (each family logs its own rejections; the string family runs
//before the stream family — close() is a stream method name too).
bool ExprResolveAccessor::TryResolveBuiltinMethodFamilies(
	SnMemberExpr &snMember, SnExpression *pOuterExpr,
	SnFieldExpr *pInnerExpr, SyntaxNode *pSavedContext)
{
	if (TryResolveStringBuiltinMethod(snMember, pInnerExpr, pSavedContext))
		return true;
	if (TryResolveStringBuiltinConstant(snMember, pInnerExpr, pSavedContext))
		return true;
	if (TryResolveArrayLengthMethod(snMember, pOuterExpr, pInnerExpr,
		pSavedContext))
		return true;
	if (TryResolveStreamBuiltinMethod(snMember, pInnerExpr, pSavedContext))
		return true;
	if (TryResolveNonClassToString(snMember, pInnerExpr, pSavedContext))
		return true;
	if (TryResolveFuncHandleMethod(snMember, pInnerExpr, pSavedContext))
		return true;
	return false;
}

void ExprResolveAccessor::Access(SnMemberExpr &snMember)
{
	NLANG_ASSERT(!snMember.IsResolved());

	auto pOuterExpr = snMember.Outer();
	NLANG_ASSERT(pOuterExpr);

	if (TryResolveMemberHead(snMember, pOuterExpr))
		return;

	auto pSavedContext = m_pContext;
	SwitchContextToReceiver(snMember);

	if (RejectVoidReceiverMemberAccess(snMember, pSavedContext))
		return;
	if (RejectArrayReceiverMethodCall(snMember, pOuterExpr, pSavedContext))
		return;

	SCOPED_FLAG_RESETER(*this);
	AddFlags(ERF_SearchInParentOnly);
	auto pInnerExpr = snMember.Inner();
	NLANG_ASSERT(pInnerExpr);

	//Builtin by-name method families, in the historical dispatch order
	//(each family logs its own rejections).
	if (TryResolveBuiltinMethodFamilies(snMember, pOuterExpr, pInnerExpr,
		pSavedContext))
		return;

	ResolveInvokeArgsInCallerScope(pInnerExpr, pSavedContext);
	//v0.13.20 Task 4 fix round: the spelled head's caller-scope twin of
	//the argument carve-out above (review F1).
	ResolveExplicitHeadInCallerScope(pInnerExpr, pSavedContext);

	//Element-typed actuals (an int into List<Object>.add) wrap against
	//the type argument before the ordinary binding — the strict type
	//distance would reject them; the wrap admits the Same/Box/Auto
	//casts the retired synthetic arm granted.
	WrapGenericElemArgs(pInnerExpr);

	pInnerExpr->Accept(*m_pVisitor);
	if (pInnerExpr->IsResolved())
		FinishResolvedMember(snMember, pInnerExpr);

	m_pContext = pSavedContext;
}

} //namespace nlang
