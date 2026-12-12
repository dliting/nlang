/*---
    ExprResolverInvokeDiag.cpp — 调用失败诊断（歧义、导入桩、pending 函数引用、通用不兼容/未找到）
    从 ExprResolverInvoke.cpp 抽取（2026-09-27 可维护性重构，零行为变化）。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "CastInfo.h"
#include "ModuleRegistry.h"
#include <algorithm>
#include <string>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//M3b: the ambiguity diagnostic of MatchInvokeAgainst — logged at the
//matching core (candidate-set independent) so the bare and
//module-qualified paths report identically.
void ExprResolveAccessor::LogAmbiguousCall(SnInvokeExpr &invoke,
	SnFunction *pFirst, SnFunction *pTied)
{
	//v0.12.7 V4: name the equal-distance providers so the escape is
	//actionable (Rust E0659 / C# CS0104 precedent). Two modules → the
	//module-path qualification resolves it; one module → two overloads
	//of the same shape, and only the argument types can.
	auto &reg = m_Env.Registry();
	const bool bFirstOwned = pFirst
		&& reg.OwnerOf(*pFirst) != ModuleRegistry::NO_OWNER;
	const bool bTiedOwned = pTied
		&& reg.OwnerOf(*pTied) != ModuleRegistry::NO_OWNER;
	if (bFirstOwned && bTiedOwned
		&& reg.OwnerOf(*pFirst) != reg.OwnerOf(*pTied))
	{
		m_Env.Log(CLL_Error, invoke.Location(),
			"ambiguous call to function \"%s\": module '%s' and module "
			"'%s' both match with equal distance; qualify the call with "
			"the module path.",
			invoke.CalleeName().c_str(),
			reg.ModulePathOf(reg.OwnerOf(*pFirst)).c_str(),
			reg.ModulePathOf(reg.OwnerOf(*pTied)).c_str());
		return;
	}
	if (bFirstOwned && bTiedOwned)
	{
		m_Env.Log(CLL_Error, invoke.Location(),
			"ambiguous call to function \"%s\": two overloads in module "
			"'%s' match with equal distance.",
			invoke.CalleeName().c_str(),
			reg.ModulePathOf(reg.OwnerOf(*pFirst)).c_str());
		return;
	}
	m_Env.Log(CLL_Error, invoke.Location(),
		"ambiguous call to function \"%s\": multiple overloads match "
		"with equal distance.",
		invoke.CalleeName().c_str());
}

//Phase 13 (Step 2, cross-module): a name-matched imported call failed
//while an argument is a function reference — since v2.2 the stub's func
//formals carry real signatures, so the failure means no parameter
//signature matched the reference. Name that before any generic message.
//True = the named diagnostic fired (caller skips the generic text).
bool ExprResolveAccessor::MaybeLogImportedFuncRef(SnInvokeExpr &invoke,
	bool bNameMatchedImported)
{
	if (!bNameMatchedImported)
		return false;
	for (auto &arg : invoke.Params())
	{
		SnExpression *pValue = (arg.Kind() == NK_NamedArgExpr)
			? static_cast<SnNamedArgExpr&>(arg).Inner() : &arg;
		if (IsUnboundFuncRef(*pValue)
			|| IsUnboundMemberFuncRef(*pValue)
			|| IsFuncTypeDecl(pValue->EvalDataType()))
		{
			m_Env.Log(CLL_Error, invoke.Location(),
				"cannot pass a function reference to the imported "
				"function \"%s\": no parameter signature matches it.",
				invoke.CalleeName().c_str());
			return true;
		}
	}
	return false;
}

//Phase 13: a still-pending function reference among the arguments had
//no matching func-typed formal — sweep it with the named diagnostic
//(the generic incompatibility text would not say why). True = the named
//diagnostic fired.
bool ExprResolveAccessor::MaybeLogPendingFuncRef(SnInvokeExpr &invoke)
{
	for (auto &arg : invoke.Params())
	{
		SnExpression *pValue = (arg.Kind() == NK_NamedArgExpr)
			? static_cast<SnNamedArgExpr&>(arg).Inner() : &arg;
		if (IsUnboundFuncRef(*pValue))
		{
			m_Env.Log(CLL_Error, pValue->Location(),
				"function reference \"%s\" requires an expected "
				"function type.",
				pValue->ToString().c_str());
			return true;
		}
		if (IsUnboundMemberFuncRef(*pValue))
		{
			//Wording follows the form: a receiverless target (module-
			//qualified free function or static method — the shared
			//IsReceiverlessFuncRefTarget test) is a function reference;
			//only a receiver-bound member is a method one.
			auto *pRef = static_cast<SnIdentifierExpr*>(
				static_cast<SnMemberExpr*>(pValue)->Inner())->Field();
			const bool bReceiverless = pRef && IsReceiverlessFuncRefTarget(*pRef);
			m_Env.Log(CLL_Error, pValue->Location(),
				bReceiverless
					? "function reference \"%s\" requires an expected "
					  "function type."
					: "bound method reference \"%s\" requires an expected "
					  "function type.",
				pValue->ToString().c_str());
			return true;
		}
	}
	return false;
}

//The type parameter's declared name at an ordinal ("T" when the
//declaration spelled none).
static std::string ParamDisplayName(const SnFunction &failed,
	size_t ordinal)
{
	const auto &paramNames = failed.TypeParamNames();
	return ordinal < paramNames.size() ? paramNames[ordinal] : "T";
}

//v0.13.20 Task 3: the method-form discriminator of the unbound arm — a
//failed candidate (always a template row or a free function; the sweep
//retains the ROW) owned by a type declaration reports the receiver call
//shape; free-function texts stay byte-identical below. A wording
//discriminator only — ownership decisions stay identity-keyed
//(the dispatch-prep ruling).
static bool IsMethodOwnedCandidate(const SnFunction &failed)
{
	auto *pParent = failed.Parent();
	if (!pParent)
		return false;
	switch (pParent->Kind())
	{
	case NK_ClassDecl:
	case NK_InterfaceDecl:
	case NK_StructDecl:
	case NK_EnumDecl:
		return true;
	default:
		return false;
	}
}

//0.13.1a Task 5: the named diagnosis for the sweep's retained
//generic-inference failure (m_pGenericInferFailFunc). Two formals
//disagreeing on one placeholder report the conflict with both
//candidate types (exact match, no promotion); a placeholder bound
//nowhere reports unbound (the return-only text names the assignment
//target — the inference source). Consumes the record; false (nothing
//logged) when no failure belongs to this call — the ordinary
//incompatibility report then stands.
bool ExprResolveAccessor::MaybeLogGenericInferFailure(
	SnInvokeExpr &invoke, const std::vector<SnFunction*> &candidates)
{
	SnFunction *pFailed = m_pGenericInferFailFunc;
	m_pGenericInferFailFunc = nullptr;
	//v0.13.20 Task 3: the retained record is the failed candidate's
	//template ROW while the pool holds the nodes the caller addressed
	//(the instance clones) — a candidate's own row belongs to this
	//call just like the candidate itself (free functions: row ==
	//candidate, byte-identical behavior).
	auto &generics = m_Env.Registry().DeclaredGenerics();
	const bool bBelongsToCall = pFailed && std::any_of(
		candidates.begin(), candidates.end(),
		[&](SnFunction *pCandidate)
		{ return pCandidate == pFailed
			|| TemplateRowOfCallCandidate(generics, *pCandidate)
				== pFailed; });
	if (!bBelongsToCall)
		return false;
	const auto &outcome = m_genericInferFail;
	if (outcome.result == TypeArgInferenceResult::Mismatched
		&& outcome.conflict.pFirst)
	{
		m_Env.Log(CLL_Error, invoke.Location(),
			"conflicting type arguments for %s: \"%s\" vs \"%s\" "
			"(inference is exact match; pass arguments of one type).",
			ParamDisplayName(*pFailed, outcome.conflict.ordinal).c_str(),
			outcome.conflict.pFirst->ToString().c_str(),
			outcome.conflict.pSecond->ToString().c_str());
		return true;
	}
	if (outcome.result == TypeArgInferenceResult::Unbound)
	{
		LogUnboundTypeArg(invoke, outcome, *pFailed);
		return true;
	}
	//v0.13.14 (T6): the spelled count disagrees with the declaration —
	//the class/interface arity text's function mirror.
	if (outcome.result == TypeArgInferenceResult::ArityMismatch)
	{
		m_Env.Log(CLL_Error, invoke.Location(),
			"The generic function \"%s\" expects %zu type argument(s), "
			"but got %zu.",
			pFailed->Name().c_str(),
			TemplateTypeParamArity(*pFailed),
			outcome.spelledTypeArgCount);
		return true;
	}
	return false;
}

//v0.13.20 Task 3: the method arm of the unbound wording — the receiver
//call shape names the parameter, with the obj.m<int>(...) spelling
//hint; the free-function texts below stay byte-identical.
static void LogUnboundMethodTypeArg(BuildEnvironment &env,
	SnInvokeExpr &invoke, const std::string &name,
	const SnFunction &failed, const TypeArgInferenceOutcome &outcome)
{
	if (outcome.bMentionedInDeferredFormal)
		env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s in %s(...): a deferred "
			"argument binds it only through its formal; pass a "
			"non-deferred argument or spell the type arguments on the "
			"receiver (e.g. obj.%s<int>(...)).",
			name.c_str(), failed.Name().c_str(),
			failed.Name().c_str());
	else if (outcome.bReturnOnlyUnbound)
		env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s in %s(...): %s appears "
			"only in the return type; assign the result to a typed "
			"target or spell it on the receiver (e.g. obj.%s<int>(...)).",
			name.c_str(), failed.Name().c_str(), name.c_str(),
			failed.Name().c_str());
	else
		env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s in %s(...): no argument "
			"of this call determines it; spell the type arguments on "
			"the receiver (e.g. obj.%s<int>(...)).",
			name.c_str(), failed.Name().c_str(),
			failed.Name().c_str());
}

//v0.13.14 (T6, D7): the unbound-parameter arm of
//MaybeLogGenericInferFailure — locates the first unbound ordinal, then
//picks the wording by what bound: a deferred argument's formal mentions
//the parameter (C# CS0411 precedent), a return-only parameter points at
//an assignment target, the plain shape names the parameter alone.
void ExprResolveAccessor::LogUnboundTypeArg(SnInvokeExpr &invoke,
	const TypeArgInferenceOutcome &outcome, const SnFunction &failed)
{
	size_t unboundOrdinal = outcome.bindings.size();
	for (size_t o = 0; o < outcome.bindings.size(); ++o)
		if (!outcome.bindings[o])
		{
			unboundOrdinal = o;
			break;
		}
	const std::string name = ParamDisplayName(failed, unboundOrdinal);
	//v0.13.20 Task 3: the method arm takes the receiver-form wording
	//(LogUnboundMethodTypeArg above).
	if (IsMethodOwnedCandidate(failed))
	{
		LogUnboundMethodTypeArg(m_Env, invoke, name, failed, outcome);
		return;
	}
	if (outcome.bMentionedInDeferredFormal)
		m_Env.Log(CLL_Error, invoke.Location(),
			"cannot infer the type argument %s for the function "
			"\"%s\": a deferred argument binds it only through its "
			"formal; pass a non-deferred argument or spell the "
			"type arguments explicitly.",
			name.c_str(), failed.Name().c_str());
	else if (outcome.bReturnOnlyUnbound)
		m_Env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s: %s appears only in "
			"the return type; assign the result to a typed target.",
			name.c_str(), name.c_str());
	else
		m_Env.Log(CLL_Error, invoke.Location(),
			"cannot infer type argument for %s from this call.",
			name.c_str());
}

//The failure branch of Access(SnInvokeExpr) — not-found, imported-stub
//and generic incompatibility diagnostics. Shared with the module-qualified
//call path so both surfaces report identically (spec §7 / M4).
void ExprResolveAccessor::LogInvokeFailure(SnInvokeExpr &invoke,
	FindFuncResult res, SnFunction *pCallee, bool bNameMatchedImported,
	const std::vector<SnFunction*> &candidates,
	bool bAmbiguityAlreadyLogged)
{
	NLANG_ASSERT((res == FFR_Incompatible || res == FFR_FuncNameNotFound)
		&& "failure logging takes failure results only");

	if (res == FFR_Incompatible)
	{
		LogIncompatibleInvoke(invoke, pCallee, bNameMatchedImported,
			candidates, bAmbiguityAlreadyLogged);
		return;
	}

	NLANG_ASSERT(res == FFR_FuncNameNotFound);
	m_Env.Log(CLL_Error, invoke.Location(),
		"The function \"%s\" does not exist or is not accessible.",
		invoke.CalleeName().c_str());
	//D10: a stamped package may declare this free function — the bare
	//call missed because package functions are qualified-only
	//(thread.spawn), so the note names the package and the spelling.
	MaybeLogPackageHint(invoke.CalleeName());
}

//The FFR_Incompatible arm of LogInvokeFailure — the escape ladder
//(ambiguity already reported, the type-argument head's own complete
//diagnostic, the named generic-inference diagnosis, imported-stub and
//pending-function-reference notes) before the generic incompatibility
//summary with its per-argument notes and the declaration pointer.
void ExprResolveAccessor::LogIncompatibleInvoke(SnInvokeExpr &invoke,
	SnFunction *pCallee, bool bNameMatchedImported,
	const std::vector<SnFunction*> &candidates,
	bool bAmbiguityAlreadyLogged)
{
	//v0.12.7: the ambiguity report named the providers and the
	//escape already — the generic incompatibility text would only
	//bury it.
	if (bAmbiguityAlreadyLogged)
		return;
	//v0.13.14 (T6): the explicit type-argument head failed to
	//resolve and its own diagnostic ("Cannot resolve type argument"
	//etc.) is already complete — same discipline as the ambiguity
	//escape above.
	if (m_bGenericTypeHeadFailed)
		return;
	//0.13.1a Task 5: a generic free function's failed unification
	//gets the named diagnosis (conflict / unbound) instead of the
	//incompatibility noise ("class T expected" per-argument notes).
	if (MaybeLogGenericInferFailure(invoke, candidates))
		return;
	//pCallee is null by contract on the imported-stub path; the flag
	//comes from the name-matched candidate scan.
	if (MaybeLogImportedFuncRef(invoke, bNameMatchedImported))
		return;
	if (MaybeLogPendingFuncRef(invoke))
		return;
	m_Env.Log(CLL_Error, invoke.Location(),
		"The function invoke \"%s\" is not compatible with the "
		"declaration.", invoke.ToString().c_str());
	//Per-argument notes name the actual vs expected type so the user
	//sees which argument is wrong (void result, non-printable value,
	//scalar/array mismatch) instead of only the generic summary.
	MaybeLogArgumentMismatch(invoke, candidates);
	if (pCallee) {
		m_Env.Log(CLL_More, pCallee->Location(),
			"See also the declaration of \"%s\".",
			pCallee->ToString().c_str());
	}
}

//Two-gate implicit-binding test; see the header note for why both the
//distance and the cast kind are required (each alone has a blind spot).
bool ExprResolveAccessor::CanImplicitlyBind(const SnField &argType,
	const SnField &formalType) const
{
	if (CalcTypeDistance(argType, formalType) < 0)
		return false;
	TypeCastInfo ci(const_cast<SnField*>(&argType),
		const_cast<SnField*>(&formalType));
	const TypeCastKind k = ci.Kind();
	return k == TCK_Same || k == TCK_Auto || k == TCK_Box;
}

//One argument's mismatch note. Against a string formal the binder admits the
//whole §4.4 implicit-conversion set — scalar primitives, enumerations, arrays,
//class values, function values — so what reaches here is a struct, an interface
//value or an Object, and only an Object has a toString: a shared "call
//.toString()" hint would send the other two hunting for a member they do not
//have. Every kind therefore gets the escape that exists for it, and every other
//formal reports the actual vs expected type.
void ExprResolveAccessor::LogArgumentTypeMismatch(SnExpression &arg,
	const SnField &argType, const SnField &formalType,
	const std::string &callee, int paramIdx)
{
	if (formalType.Kind() == NK_String)
	{
		const char *pEscape = nullptr;
		if (argType.Kind() == NK_StructDecl)
			pEscape = "a struct has no toString: format its fields into a "
				"string.";
		else if (argType.Kind() == NK_InterfaceDecl)
			pEscape = "an interface value has no members beyond its own "
				"declaration: pass a string it returns.";
		else if (argType.Kind() == NK_ClassDecl && argType.Name() == "Object")
			pEscape = "call .toString() or unbox with an as cast.";
		if (pEscape != nullptr)
		{
			m_Env.Log(CLL_Error, arg.Location(),
				"Argument %d of \"%s\" has type \"%s\"; %s",
				paramIdx + 1, callee.c_str(),
				argType.ToString().c_str(), pEscape);
			return;
		}
	}
	m_Env.Log(CLL_Error, arg.Location(),
		"Argument %d of \"%s\" has type \"%s\"; \"%s\" expected.",
		paramIdx + 1, callee.c_str(), argType.ToString().c_str(),
		formalType.ToString().c_str());
}

//Among name-matched candidates, return the first whose arguments route
//(the structural bind passes); its formals are the declaration reference
//for the per-argument comparison. nullptr when none routes.
SnFunction *ExprResolveAccessor::SelectRoutableCandidate(
	SnInvokeExpr &invoke, const std::vector<SnFunction*> &candidates,
	std::vector<FormalBinding> &outBindings)
{
	//0.9.11 T6: the binding core takes the resolved actual-pointer list;
	//built once for the whole candidate sweep.
	std::vector<SnExpression*> actuals;
	for (auto &param : invoke.Params())
		actuals.push_back(&param);
	for (auto *pCandidate : candidates)
	{
		if (TryBindArgs(actuals, *pCandidate, outBindings))
			return pCandidate;
	}
	return nullptr;
}

//Log one argument's mismatch note: a void result, a null literal for a
//string formal, or a type that cannot implicitly bind. True when logged.
bool ExprResolveAccessor::LogSingleArgumentMismatch(SnExpression &arg,
	const SnFormalParam &formal, const std::string &callee, int paramIdx)
{
	const SnField *pArgType = arg.EvalDataType();
	const SnField *pFormalType = formal.EvalDataType();
	if (!pArgType)
	{
		//A resolved call with no type returned void; it has no value to
		//place in the argument slot.
		m_Env.Log(CLL_Error, arg.Location(),
			"Argument %d of \"%s\" has no value: a void function result "
			"cannot be used as an argument.",
			paramIdx + 1, callee.c_str());
		return true;
	}
	if (arg.ContainFlags(NF_NullLiteral) && pFormalType
		&& pFormalType->Kind() == NK_String)
	{
		m_Env.Log(CLL_Error, arg.Location(),
			"Argument %d of \"%s\" cannot be null: string is a value "
			"type; use \"\" or string.EMPTY.",
			paramIdx + 1, callee.c_str());
		return true;
	}
	//A null literal against a class/interface formal binds (NullBindingVerdict
	//accepts it at one hop); the desugared Int32 must not forge a
	//per-argument mismatch line here. A genuinely failing candidate still
	//gets the call-level "not compatible" line from the sweep's failure path.
	if (arg.ContainFlags(NF_NullLiteral) && pFormalType
		&& (pFormalType->Kind() == NK_ClassDecl
			|| pFormalType->Kind() == NK_InterfaceDecl))
		return false;
	if (pFormalType && !CanImplicitlyBind(*pArgType, *pFormalType))
	{
		LogArgumentTypeMismatch(arg, *pArgType, *pFormalType,
			callee, paramIdx);
		return true;
	}
	return false;
}

bool ExprResolveAccessor::MaybeLogArgumentMismatch(SnInvokeExpr &invoke,
	const std::vector<SnFunction*> &candidates)
{
	std::vector<FormalBinding> refBindings;
	if (!SelectRoutableCandidate(invoke, candidates, refBindings))
		return false;
	const std::string callee = invoke.CalleeName();
	bool bLogged = false;
	int paramIdx = 0;
	for (auto &b : refBindings)
	{
		if (b.kind != FormalBinding::B_Default && b.pCallerExpr)
			bLogged = LogSingleArgumentMismatch(*b.pCallerExpr,
				*b.pFormal, callee, paramIdx) || bLogged;
		++paramIdx;
	}
	return bLogged;
}

} //namespace nlang
