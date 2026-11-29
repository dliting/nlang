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

//0.13.1a Task 5: the named diagnosis for the sweep's retained
//generic-inference failure (see ExprResolveAccessor::
//m_pGenericInferFailFunc). Two formals disagreeing on one placeholder
//report the conflict with both candidate types (exact match, no
//implicit numeric promotion — Go/C# precedent); a placeholder bound
//nowhere reports unbound; when the return type is a parameter's only
//mention the text names the working call shape — the assignment
//target IS an inference source (the return-position unification arm
//binds from the expected type; a discarded result has none). Consumes
//the record; false
//(nothing logged) when no failure belongs to this call — the ordinary
//incompatibility report then stands.
bool ExprResolveAccessor::MaybeLogGenericInferFailure(
	SnInvokeExpr &invoke, const std::vector<SnFunction*> &candidates)
{
	SnFunction *pFailed = m_pGenericInferFailFunc;
	m_pGenericInferFailFunc = nullptr;
	if (!pFailed || !std::count(candidates.begin(), candidates.end(),
			pFailed))
		return false;
	const auto &outcome = m_genericInferFail;
	const auto &paramNames = pFailed->TypeParamNames();
	auto paramDisplayName = [&paramNames](size_t ordinal)
	{
		return ordinal < paramNames.size() ? paramNames[ordinal] : "T";
	};
	if (outcome.result == TypeArgInferenceResult::Mismatched
		&& outcome.conflict.pFirst)
	{
		const std::string name = paramDisplayName(outcome.conflict.ordinal);
		m_Env.Log(CLL_Error, invoke.Location(),
			"conflicting type arguments for %s: \"%s\" vs \"%s\" "
			"(inference is exact match; pass arguments of one type).",
			name.c_str(),
			outcome.conflict.pFirst->ToString().c_str(),
			outcome.conflict.pSecond->ToString().c_str());
		return true;
	}
	if (outcome.result == TypeArgInferenceResult::Unbound)
	{
		size_t unboundOrdinal = outcome.bindings.size();
		for (size_t o = 0; o < outcome.bindings.size(); ++o)
			if (!outcome.bindings[o])
			{
				unboundOrdinal = o;
				break;
			}
		const std::string name = paramDisplayName(unboundOrdinal);
		if (outcome.bReturnOnlyUnbound)
			m_Env.Log(CLL_Error, invoke.Location(),
				"cannot infer type argument for %s: %s appears only in "
				"the return type; assign the result to a typed target.",
				name.c_str(), name.c_str());
		else
			m_Env.Log(CLL_Error, invoke.Location(),
				"cannot infer type argument for %s from this call.",
				name.c_str());
		return true;
	}
	return false;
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
		//v0.12.7: the ambiguity report named the providers and the
		//escape already — the generic incompatibility text would only
		//bury it.
		if (bAmbiguityAlreadyLogged)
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
