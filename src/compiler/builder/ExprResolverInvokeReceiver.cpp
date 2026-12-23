/*---
    ExprResolverInvokeReceiver.cpp — 调用头接收者分类与命名空间过滤
    （0.9.10 D2.4 家族）。从 ExprResolverInvokeMatch.cpp 抽取
    （2026-10-30 source-size 拆分，零行为变化）；调用形态拒绝三闸
    （bare 方法调用 / 类型名实例调用 / 跨命名空间调用）自
    ExprResolverInvoke.cpp 迁入（2026-11-29 source-size 拆分，零行为
    变化——三闸皆按接收者形态判定，与分类家族同主题）。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include <set>

namespace nlang
{

namespace
{

//0.9.10 D2.4: the member expr whose inner identifier is idExpr (the
//receiver.name value shape), or null for every other position.
SnMemberExpr *AsMemberInner(SnIdentifierExpr &idExpr)
{
	auto *pParent = idExpr.Parent();
	if (pParent && pParent->Kind() == NK_MemberExpr
		&& static_cast<SnMemberExpr*>(pParent)->Inner() == &idExpr)
		return static_cast<SnMemberExpr*>(pParent);
	return nullptr;
}

//A namespace qualifier is not a receiver — module-level function
//references keep their own channel, unfiltered.
bool OuterIsNamespaceQualifier(SnExpression *pOuter)
{
	if (pOuter && (pOuter->Kind() == NK_IdentifierExpr
		|| pOuter->Kind() == NK_MemberExpr))
	{
		auto *pOuterField = static_cast<SnFieldExpr*>(pOuter)->Field();
		return pOuterField && pOuterField->Kind() == NK_Namespace;
	}
	return false;
}

} //namespace

//0.9.10 D2.4: a receiver expression that names a type (class / struct /
//interface / enum) — that form selects the static namespace; a struct
//carries instance fields like a class, so its type name is the same
//receiver-only shape (v0.15.0.f2 H3). Spellings: a bare identifier
//(spec D2.1) and, since 0.13.1a Task 3, the explicit instantiation
//`Pair<int, string>` — the probe-created SnGenericTypeExpr resolves
//through Access(SnGenericTypeExpr&) to the synthetic class decl, so
//Field() carries NK_ClassDecl exactly like the bare spelling. A
//package-qualified type receiver resolves too: `lib.Util.f(...)` and
//`lib.Point.x` reach the imported decl through the member field.
bool ReceiverNamesType(SnExpression *pOuter)
{
	if (!pOuter)
		return false;
	if (pOuter->Kind() != NK_IdentifierExpr
		&& pOuter->Kind() != NK_MemberExpr
		&& pOuter->Kind() != NK_GenericTypeExpr)
		return false;
	auto *pField = static_cast<SnFieldExpr*>(pOuter)->Field();
	return pField && (pField->Kind() == NK_ClassDecl
		|| pField->Kind() == NK_StructDecl
		|| pField->Kind() == NK_InterfaceDecl
		|| pField->Kind() == NK_EnumDecl);
}

//v0.12.6 D3: the FIELD channel of the receiver namespace split — same
//policy as the method arm in ApplyReceiverNamespaceFilter: a type-name
//receiver only sees statics, a value receiver only instance fields, and
//no instance/static rebind exists for fields. False = rejected with
//the diagnostic logged.
static bool ApplyReceiverFieldNamespace(SnIdentifierExpr &idExpr,
	SnField *&rpField, SnExpression *pOuter, BuildEnvironment &env)
{
	//Type-name receiver: the static namespace is the only legal one for
	//a field — an instance field through the class name is the mirror
	//error of the method arm.
	if (ReceiverNamesType(pOuter))
	{
		if (rpField->ContainFlags(NF_Static))
			return true;
		env.Log(CLL_Error, idExpr.Location(),
			"the instance field \"%s\" must be accessed through a "
			"receiver object.",
			idExpr.Name().c_str());
		return false;
	}
	//Value receiver: static members belong to the class, not to
	//instances (D3).
	if (rpField->ContainFlags(NF_Static))
	{
		env.Log(CLL_Error, idExpr.Location(),
			"the static field \"%s\" must be accessed through its class.",
			idExpr.Name().c_str());
		return false;
	}
	return true;
}

//0.9.10 D2.4: first same-name member of ONE namespace (static vs
//instance) along the receiver's chain — the rebind and cross-namespace
//diagnostic search. 0.9.10 D5: imported class stubs carry their
//exported public statics, so the walk continues through them; builtins
//still stop the walk (their members are intrinsic stubs, never user
//statics). The enum and interface arms scan their own members only.
SnFunction *FindMethodInNamespace(SyntaxNode *pContext,
	const std::string &name, bool bStatic)
{
	if (pContext && pContext->Kind() == NK_EnumDecl)
	{
		for (auto &method : static_cast<SnEnumDecl*>(pContext)->Methods())
			if (method.Name() == name
				&& method.ContainFlags(NF_Static) == bStatic)
				return &method;
		return nullptr;
	}
	if (pContext && pContext->Kind() == NK_InterfaceDecl)
	{
		for (auto &member : static_cast<SnInterfaceDecl*>(pContext)->Members())
			if (member.Kind() == NK_Function && member.Name() == name
				&& member.ContainFlags(NF_Static) == bStatic)
				return static_cast<SnFunction*>(&member);
		return nullptr;
	}
	if (!(pContext && pContext->Kind() == NK_ClassDecl))
		return nullptr;
	std::set<SnClassDecl*> seen;
	for (auto *p = static_cast<SnClassDecl*>(pContext); p && !seen.count(p);
		p = p->SuperClass())
	{
		seen.insert(p);
		if (p->IsBuiltinClass())
			break;
		for (auto &member : p->Members())
			if (member.Kind() == NK_Function && member.Name() == name
				&& member.ContainFlags(NF_Static) == bStatic)
				return static_cast<SnFunction*>(&member);
	}
	return nullptr;
}

//Shared tail of the method namespace arms: search ONE namespace
//(static vs instance) and rebind on an accessible hit; otherwise log
//the arm's diagnostic and reject (AllowAccess gates the rebind;
//FindMethodInNamespace does not).
static bool RebindMethodOrReject(SnIdentifierExpr &idExpr,
	SnField *&rpField, bool bStaticWanted, SyntaxNode *pContext,
	SnField *pAccessor, BuildEnvironment &env, const char *pErrText)
{
	auto *pHit = FindMethodInNamespace(pContext, idExpr.Name(),
		bStaticWanted);
	if (pHit && AccessAdmitted(env.Registry(), *pHit, *pAccessor))
	{
		rpField = pHit;
		return true;
	}
	env.Log(CLL_Error, idExpr.Location(), pErrText,
		idExpr.Name().c_str());
	return false;
}

//0.9.10 D2.4: the member VALUE channel (receiver.name with no invoke)
//gets the same namespace split as calls. Called from
//Access(SnIdentifierExpr) once the plain search bound the inner name —
//that search walks the receiver's whole chain (own members first), so
//it is namespace-blind. Without the split, an own static shadows an
//inherited instance method, and a static-only name binds as a
//receiver-bearing handle (silent garbage at runtime).
//v0.12.6 D3: static FIELDS join the split — the field arms mirror the
//method arms (interface constants are excluded: their bare form never
//gets here — RejectBareInterfaceConstant ran first — and the qualified
//form is the legal literal read all along).
bool ExprResolveAccessor::ApplyReceiverNamespaceFilter(
	SnIdentifierExpr &idExpr, SnField *&rpField)
{
	auto *pMember = AsMemberInner(idExpr);
	if (!pMember)
		return true;
	auto *pOuter = pMember->Outer();
	if (OuterIsNamespaceQualifier(pOuter))
		return true;
	if ((rpField->Kind() == NK_ClassField
			|| rpField->Kind() == NK_StructField)
		&& !IsInterfaceConstantField(*rpField))
		return ApplyReceiverFieldNamespace(idExpr, rpField, pOuter,
			m_Env);
	if (rpField->Kind() != NK_Function)
		return true;
	if (ReceiverNamesType(pOuter))
	{
		//0.9.14 D-new-1: the type-name receiver sees the static namespace,
		//symmetric with the value receiver below — a static method binds as
		//a receiverless function value. An own instance method gives way
		//to the inherited static.
		if (rpField->ContainFlags(NF_Static))
			return true;
		return RebindMethodOrReject(idExpr, rpField, true, m_pContext,
			m_pAccessor, m_Env,
			"the instance method \"%s\" must be called through a "
			"receiver object.");
	}
	if (!rpField->ContainFlags(NF_Static))
		return true;
	//Value receiver: the instance namespace is the only one it sees — a
	//shadowing own static gives way to the inherited instance method.
	return RebindMethodOrReject(idExpr, rpField, false, m_pContext,
		m_pAccessor, m_Env,
		"the static method \"%s\" must be called through the type name.");
}

//0.9.10 D2.4: classify the call site by receiver syntax. A bare call
//(any position other than the inner invoke of a member access) keeps the
//namespace-level lookup; a namespace qualifier is not a receiver object
//either (TryResolveModuleQualified owns that path).
InvokeReceiverForm ClassifyInvokeReceiver(const SnInvokeExpr &invoke)
{
	auto *pParent = invoke.Parent();
	if (!(pParent && pParent->Kind() == NK_MemberExpr))
		return InvokeReceiverForm::Bare;
	auto *pMember = static_cast<SnMemberExpr*>(pParent);
	if (pMember->Inner() != &invoke)
		return InvokeReceiverForm::Bare;
	auto *pOuter = pMember->Outer();
	if (pOuter && (pOuter->Kind() == NK_IdentifierExpr
		|| pOuter->Kind() == NK_MemberExpr))
	{
		auto *pField = static_cast<SnFieldExpr*>(pOuter)->Field();
		if (pField && pField->Kind() == NK_Namespace)
			return InvokeReceiverForm::Bare;
	}
	return ReceiverNamesType(pOuter)
		? InvokeReceiverForm::TypeName : InvokeReceiverForm::Value;
}

//Phase 12 (D9): a bare (receiver-less) invoke that binds to a METHOD
//is a frame-shift bug — codegen's bare-invoke path emits OP_CallStatic
//with slotBase 0 while the callee's frame expects `this` at slot 0,
//so the first argument is read as the receiver (enum methods return
//silent garbage; class methods fail with a field-access error — the
//class side pre-dates Phase 12). The grammar only produces method
//calls as the Inner of a MemberExpr (`c.f()`, `this.f()`); an invoke
//in any other position (statement, nested argument, outer of a member
//access) that binds to a method is bare. Free functions (parent
//namespace) are unaffected. True = rejected (diagnostic logged).
bool ExprResolveAccessor::RejectBareMethodCall(SnInvokeExpr &snInvoke,
	SnFunction *pCallee)
{
	if (!pCallee)
		return false;
	//0.9.10: a static callee has no receiver expectation — the bare form
	//emits OP_CallStatic slotBase 0 against a frame with no __this slot.
	if (pCallee->ContainFlags(NF_Static))
		return false;
	auto *pInvokeParent = snInvoke.Parent();
	bool bIsMethodCallShape = pInvokeParent
		&& pInvokeParent->Kind() == NK_MemberExpr
		&& static_cast<SnMemberExpr*>(pInvokeParent)->Inner() == &snInvoke;
	if (bIsMethodCallShape)
		return false;
	auto *pCalleeParent = pCallee->Parent();
	if (pCalleeParent && (pCalleeParent->Kind() == NK_ClassDecl
		|| pCalleeParent->Kind() == NK_InterfaceDecl
		|| pCalleeParent->Kind() == NK_EnumDecl))
	{
		m_Env.Log(CLL_Error, snInvoke.Location(),
			"method \"%s\" must be called through a receiver "
			"(e.g. this.%s(...)).",
			pCallee->Name().c_str(), pCallee->Name().c_str());
		return true;
	}
	return false;
}

//0.9.10: an instance method cannot be reached through the type name —
//`Util.inst()` has no receiver value (before this gate the shape slipped
//through the resolver and crashed the backend's receiver emission).
//A bare enum name is the same shape (`Color.rank()`); the enum VALUE
//receiver (`Color.Blue.rank()`) has a MemberExpr outer and is unaffected.
//True = rejected (diagnostic logged).
bool ExprResolveAccessor::RejectTypeNameInstanceCall(SnInvokeExpr &snInvoke,
	SnFunction *pCallee)
{
	if (!pCallee || pCallee->ContainFlags(NF_Static))
		return false;
	auto *pInvokeParent = snInvoke.Parent();
	if (!(pInvokeParent && pInvokeParent->Kind() == NK_MemberExpr
		&& static_cast<SnMemberExpr*>(pInvokeParent)->Inner() == &snInvoke))
		return false;
	auto *pOuter = static_cast<SnMemberExpr*>(pInvokeParent)->Outer();
	if (!(pOuter && pOuter->Kind() == NK_IdentifierExpr))
		return false;
	auto *pOuterField = static_cast<SnIdentifierExpr*>(pOuter)->Field();
	if (!(pOuterField && (pOuterField->Kind() == NK_ClassDecl
		|| pOuterField->Kind() == NK_StructDecl
		|| pOuterField->Kind() == NK_InterfaceDecl
		|| pOuterField->Kind() == NK_EnumDecl)))
		return false;
	m_Env.Log(CLL_Error, snInvoke.Location(),
		"the instance method \"%s\" must be called through a receiver "
		"object.",
		pCallee->Name().c_str());
	return true;
}

//0.9.10 D2.4: the namespace-filtered search found no callee, but the
//other namespace holds a same-name member on the receiver's chain — the
//call form is wrong, not the name. Keeps the pre-existing type-name
//wording and mirrors it for a static reached through an object.
bool ExprResolveAccessor::RejectCrossNamespaceCall(SnInvokeExpr &snInvoke)
{
	const InvokeReceiverForm form = ClassifyInvokeReceiver(snInvoke);
	if (form == InvokeReceiverForm::Bare)
		return false;
	const bool bTypeName = form == InvokeReceiverForm::TypeName;
	if (!FindMethodInNamespace(m_pContext, snInvoke.CalleeName(), !bTypeName))
		return false;
	if (bTypeName)
		m_Env.Log(CLL_Error, snInvoke.Location(),
			"the instance method \"%s\" must be called through a receiver "
			"object.",
			snInvoke.CalleeName().c_str());
	else
		m_Env.Log(CLL_Error, snInvoke.Location(),
			"the static method \"%s\" must be called through the type name.",
			snInvoke.CalleeName().c_str());
	return true;
}

} //namespace nlang
