/*---
    ExprResolverInvokeDiag.cpp — 调用失败诊断（歧义、导入桩、pending 函数引用、通用不兼容/未找到）
    从 ExprResolverInvoke.cpp 抽取（2026-09-27 可维护性重构，零行为变化）。
    未绑定类型实参措辞（LogUnboundTypeArg / LogUnboundMethodTypeArg）移居
    ExprResolverGenericMiss.cpp、参数名助手 ParamDisplayName 移居
    TypeArgInference.cpp（2026-12-12 source-size guard 拆分，零行为变化）。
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

//v0.13.14 (T6): the spelled count disagrees with the declaration —
//the class/interface arity text's function mirror. v0.13.20 Task 4:
//the method face names the receiver shape (the free-function text
//stays byte-identical). Split out of MaybeLogGenericInferFailure
//for the source-size guard.
static bool LogSpelledArityMismatch(BuildEnvironment &env,
	SnInvokeExpr &invoke, const SnFunction &failed,
	size_t spelledTypeArgCount)
{
	const char *pFace = IsMethodOwnedCandidate(failed)
		? "method" : "function";
	env.Log(CLL_Error, invoke.Location(),
		"The generic %s \"%s\" expects %zu type argument(s), "
		"but got %zu.",
		pFace, failed.Name().c_str(),
		TemplateTypeParamArity(failed),
		spelledTypeArgCount);
	return true;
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
		LogUnboundTypeArg(invoke, outcome, *pFailed,
			IsMethodOwnedCandidate(*pFailed));
		return true;
	}
	if (outcome.result == TypeArgInferenceResult::ArityMismatch)
		return LogSpelledArityMismatch(m_Env, invoke, *pFailed,
			outcome.spelledTypeArgCount);
	return false;
}

//v0.13.20 Task 4 size split: the unbound wordings (LogUnboundTypeArg
//with its LogUnboundMethodTypeArg method arm) moved to
//ExprResolverGenericMiss.cpp — the declared-template miss home; the
//method-owned discriminator (IsMethodOwnedCandidate above) is computed
//here and passed down.

//v0.13.20 Task 4: the spelled-non-generic-target escape — the call
//carries an explicit type-argument head and every same-name candidate
//is non-generic (the spelling excluded them all at scoring), so the
//user's target cannot honor the head. The wording mirrors the
//function head's LogValueHeadMiss text on the method face — the spec
//ruling against Java's ignore-the-witness behavior. False (nothing
//logged) when the spelling is absent, the head itself failed to
//resolve (the earlier escape owns that), the candidate set is empty,
//or any candidate is generic (the inference-failure diagnosis owns
//that call).
bool ExprResolveAccessor::MaybeLogNonGenericSpelledTarget(
	SnInvokeExpr &invoke, const std::vector<SnFunction*> &candidates)
{
	if (!invoke.ExplicitTypeArgHead() || candidates.empty())
		return false;
	NLANG_ASSERT(!m_bGenericTypeHeadFailed);
	auto &generics = m_Env.Registry().DeclaredGenerics();
	for (auto *pCandidate : candidates)
		if (TemplateRowOfCallCandidate(generics, *pCandidate))
			return false;
	const char *pFace = IsMethodOwnedCandidate(*candidates.front())
		? "method" : "function";
	m_Env.Log(CLL_Error, invoke.Location(),
		"The %s \"%s\" is not generic: it takes no type arguments.",
		pFace, invoke.CalleeName().c_str());
	return true;
}

//The failure branch of Access(SnInvokeExpr) — not-found, imported-stub
//and generic incompatibility diagnostics. Shared with the module-qualified
//call path so both surfaces report identically (spec §7 / M4).
void ExprResolveAccessor::LogInvokeFailure(SnInvokeExpr &invoke,
	FindFuncResult res, SnFunction *pCallee, bool bNameMatchedImported,
	const std::vector<SnFunction*> &candidates,
	bool bAmbiguityAlreadyLogged, const std::string &modulePath)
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
	//v0.16.30: compile-time named retirement — a deleted stdlib name
	//reports its replacement instead of the generic text (import-state
	//independent; invoke shape only — io_func_chain_retired pins the
	//chain boundary). The arms live in ExprResolverRetiredDiag.cpp.
	if (MaybeLogRetiredNameMiss(invoke, modulePath))
		return;
	m_Env.Log(CLL_Error, invoke.Location(),
		"The function \"%s\" does not exist or is not accessible.",
		invoke.CalleeName().c_str());
	//D10: a stamped package may declare this free function — the bare
	//call missed because package functions are qualified-only
	//(thread.spawn), so the note names the package and the spelling.
	MaybeLogPackageHint(invoke.CalleeName());
	//v0.13.25 B3 (spec §2.2): the callee may live on a type in another
	//module of the package (the deep-chain shape — an enum method on a
	//re-anchored enum receiver). The wrapper no-ops for bare calls and
	//instance receivers, so only type-qualified callee misses reach the
	//note.
	MaybeLogTypeMemberHint(invoke);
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
	//v0.13.20 Task 4: every same-name candidate declined because the
	//spelling excludes non-generic targets — the head's target cannot
	//honor it, so name the target instead of reporting argument noise.
	if (MaybeLogNonGenericSpelledTarget(invoke, candidates))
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
//class values, function values, struct values — so what reaches here is an
//interface value or an Object, and only an Object has a toString: a shared
//"call .toString()" hint would send an interface value hunting for a member it
//does not have. Every kind therefore gets the escape that exists for it, and
//every other formal reports the actual vs expected type.
void ExprResolveAccessor::LogArgumentTypeMismatch(SnExpression &arg,
	const SnField &argType, const SnField &formalType,
	const std::string &callee, int paramIdx)
{
	if (formalType.Kind() == NK_String)
	{
		const char *pEscape = nullptr;
		if (argType.Kind() == NK_InterfaceDecl)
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
