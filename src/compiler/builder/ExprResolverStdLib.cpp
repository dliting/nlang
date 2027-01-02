/*---
    ExprResolverStdLib.cpp — 库命名空间调用与跨模块限定名解析（TryResolveModuleQualified / 模块提示）。
    从 ExprResolver.cpp 抽取（2026-09-25 可维护性重构，零行为变化）。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnTypes.h"
#include "SnArrayTypeToken.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include "BindingTable.h"   //IsBuiltinHandleDeclName (D11), BindingPackageForName (D10)
#include "NoteText.h"
#include <nlang/langservice/SymbolIndex.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include "CastInfo.h"
#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace nlang
{

//Close out a member whose resolution is decided: sentinel-bind an
//unwired callee, then mark resolved so no later phase re-reports the
//chain. Shared tail of every module-qualified path (diagnosed
//failures and the success tail alike) and of the void-receiver guard
//in Access. A diagnosed failure reaches here with the callee never
//bound, yet the resolved flag makes an enclosing member access trust
//the chain: SnFieldExpr::IsDataExpr() dereferences the null field and
//crashes ncc (0xC0000005) — hence the sentinel: the AST's meta SnType
//singleton (concrete, per-build — its NF_Type|NF_Field marks keep
//IsDataField false), so an enclosing chain degrades to a plain
//member-not-found. The sentinel only decorates diagnosed, never-
//codegen'd trees; it must be fetched per use (a function-local static
//would leak the previous build's node into the next).
void ExprResolveAccessor::FinishConsumedMember(
	SnMemberExpr &snMember)
{
	if (!snMember.m_pField)
	{
		auto *pSentinel = SyntaxTree::Current().FindNodeT<SnType>(
			*RnType::Instance());
		snMember.m_pField = pSentinel;
		snMember.EvalDataType(pSentinel);
	}
	snMember.AddFlags(NF_Resolved);
	BindArrayTypeToken(snMember);
}

//Decline tests of the module-qualified fallback: the chain shape (plain
//identifiers with the invoke at the tip; qualified VALUE access is out
//of the v1 surface), the m12 priority test (a local / field / type with
//the LEFTMOST name wins — the module table is only a fallback for names
//that resolve as nothing else; function candidates are excluded by the
//probe, so a cross-directory function name never shadows a module
//path's first segment, and a same-named class wins, spec §6.2 last
//line) and the module-table lookup itself. True = the chain addresses
//a known module (rpInvoke/rModulePath out); false = decline, the normal
//path keeps the expression.
bool ExprResolveAccessor::TryResolveModuleCallTarget(
	SnMemberExpr &snMember, SnInvokeExpr *&rpInvoke,
	std::string &rModulePath)
{
	if (!snMember.Outer() || !snMember.Inner()
		|| snMember.Inner()->Kind() != NK_InvokeExpr)
		return false;

	const std::vector<std::string> pathSegs =
		OuterIdentifierChain(snMember);
	if (pathSegs.empty())
		return false;
	rModulePath = JoinDots(pathSegs);
	rpInvoke = &static_cast<SnInvokeExpr &>(*snMember.Inner());

	if (ProbeNonFunctionField(pathSegs.front())
		|| IsBuiltinClassName(pathSegs.front()))
		return false;

	//D-29 rule 1 (ruling 45): one question decides the claim — where the
	//module path ends. The chain addresses a module-level call when its
	//longest known module-path prefix is the whole chain (a package
	//function, `io.printLine`) and no type is anchored anywhere along the way.
	//A type at any known prefix (`lib.Mix.f`, `utils.helper.Widget.answer`,
	//`http.HttpResponse.reasonPhraseFor`) is a qualified type access at any
	//depth and the type-receiver path owns it; the m12 tie is its shallowest
	//case — with class helper in utils beside the submodule utils.helper, the
	//anchor at `utils` captures `utils.helper.answer()` too. Everything else
	//that extends a known module addresses an unimported child package
	//(`lib.sub.f`, spec §6.2: a parent import does not open the child) and
	//stays claimed: an unimported project child is exactly an unregistered
	//one, so existence is not checkable here, and RejectUnimportedModuleCall
	//names the path instead of letting the chain descend into mid-chain
	//members and die as follow-on noise.
	std::string knownPrefix;
	size_t tailStart = 0;
	if (!LongestKnownModulePrefix(pathSegs, knownPrefix, tailStart))
		return false;
	if (TypeAnchorCapturesChain(pathSegs, pathSegs.size()))
		return false;
	return true;
}

//Argument handling mirrors Access(SnInvokeExpr), in the same order —
//params resolve first, then the caller-side syntax check (the caller
//context is still active here; the receiver scope switch happens
//later). 0.13.10: deferred shapes (bare brace / lambda) skip — the
//chosen formal hands them their target in BindQualifiedInvoke's
//ResolveDeferredArgs, exactly as the bare path does; the failure exits
//sweep them so the missing-target diagnostic still fires once the
//consumed member stops the walker. False = a failure was diagnosed and
//the member consumed; true = both steps passed.
bool ExprResolveAccessor::TryResolveModuleQualifiedArgs(
	SnMemberExpr &snMember, SnInvokeExpr &invoke)
{
	auto deferredArgs = CollectDeferredArgs(invoke);
	if (!ResolveExpressionList(invoke.Params(), &deferredArgs))
	{
		SweepDeferredInvokeArgs(*m_pVisitor, invoke);
		FinishConsumedMember(snMember);
		return false;
	}
	if (!ValidateInvokeSyntax(invoke))
	{
		SweepDeferredInvokeArgs(*m_pVisitor, invoke);
		FinishConsumedMember(snMember);
		return false;
	}
	return true;
}


//Module import visibility (spec §6.2 rule 5): the module-table fallback
//for dotted call chains. Runs BEFORE the outer identifier resolves, so a
//module-path diagnostic never doubles with a spurious "Cannot resolve the
//field". Declines (returns false) whenever the chain belongs to something
//else — the normal path then keeps the expression; every matching branch
//consumes the member (resolved or diagnosed).
bool ExprResolveAccessor::TryResolveModuleQualified(SnMemberExpr &snMember)
{
	SnInvokeExpr *pInvoke = nullptr;
	std::string modulePath;
	if (!TryResolveModuleCallTarget(snMember, pInvoke, modulePath))
		return false;
	auto &invoke = *pInvoke;

	if (RejectUnimportedModuleCall(snMember, modulePath))
	{
		SweepDeferredInvokeArgs(*m_pVisitor, invoke);
		return true;
	}

	if (!TryResolveModuleQualifiedArgs(snMember, invoke))
		return true;

	if (!ResolveModuleQualifiedCallee(snMember, invoke, modulePath))
	{
		//The callee-side failures consumed the member above; any argument
		//still deferred (never claimed by a formal) takes its
		//missing-target diagnostic here.
		SweepDeferredInvokeArgs(*m_pVisitor, invoke);
		return true;
	}

	FinishConsumedMember(snMember);
	return true;
}

//Non-function probe for the m12 priority test: true when the name
//resolves as a local / field / type in the current context. A FUNCTION
//with the same name counts as a miss — function names must not shadow a
//module path's first segment. using-imported namespaces are not probed
//(spec §5.2 rule 7: using never applies to module paths), so a user
//namespace sharing an exact module path name is outside the v1 surface.
bool ExprResolveAccessor::ProbeNonFunctionField(const std::string &name)
{
	auto *pField = FindFieldInAncestor(name, *m_pContext, *m_pAccessor,
		Flags());
	if (pField && pField->Kind() == NK_Function)
		return false;
	//An inlined library namespace is reached through the module-qualified
	//path, not as a non-function field that declines that path.
	if (pField && pField->Kind() == NK_Namespace
		&& m_Env.Registry().IsLibraryModule(
			m_Env.Registry().OwnerOf(*pField)))
		return false;
	//m12 semantics: a USER declaration shadows the built-in surfaces.
	//The builtin declaration itself is not a user shadow — the declared
	//generic classes (Future, Channel, ...) are prelude members every
	//scope probe can see, and treating them as shadows would retire
	//the static faces (Future.selectAny) and every name-keyed arm that
	//shares this probe. D11: the builtin test is the shared predicate,
	//so a stamped package's handle classes stay exempt after the
	//concurrency classes leave the prelude.
	if (pField)
	{
		auto &registry = m_Env.Registry();
		const uint32_t owner = registry.OwnerOf(*pField);
		if (owner != ModuleRegistry::NO_OWNER
			&& IsBuiltinHandleDeclName(registry, owner, name))
			return false;
	}
	return pField != nullptr;
}

//spec §6.2 last line: after a failed resolution whose dotted name is also
//a module path, note the conflict (silent when none does).
void ExprResolveAccessor::MaybeLogModuleHint(const std::string &name)
{
	if (name.empty() || !m_Env.Registry().IsKnownModule(name))
		return;
	m_Env.Log(CLL_Error, "(note: a module path '%s' exists; module access "
		"requires an import and qualification)", name.c_str());
}

//D10 (concurrency import redesign), v0.12.7 V1 revision: an unqualified-name
//miss where a stamped package declares the name — name the package and
//the fix (the binding table is the package->symbol map for these
//classes). An explicit import now admits bare use for functions and
//classes alike (the old qualified-only function note was wrong for the
//unified model), so one text serves both forms. Suppressed when this
//TU already imports the package: the miss then has another cause (the
//"add import" advice would be noise). True = note logged (the caller
//suppresses the generic visibility/module-path guesses).
bool ExprResolveAccessor::MaybeLogPackageHint(const std::string &name,
	const void* pDedupKey)
{
	std::string package;
	if (!BindingPackageForName(name, package))
		return false;
	const uint32_t curModule =
		m_Env.Registry().OwnerOfContext(*m_pContext);
	if (curModule != ModuleRegistry::NO_OWNER
		&& m_Env.Registry().ImportGateAllows(curModule, package))
		return false;
	//With a node key (the generic-use miss family), the note dedupes
	//with its miss — the same re-walk would repeat both otherwise.
	//Site tag 1: the miss itself owns tag 0 on the same node.
	if (pDedupKey)
		m_Env.LogClassLevelDiag(pDedupKey, 1, CLL_Error, nullptr,
			"(note: \"%s\" is provided by package '%s'; "
			"add 'import %s';)",
			name.c_str(), package.c_str(), package.c_str());
	else
		m_Env.Log(CLL_Error,
			"(note: \"%s\" is provided by package '%s'; "
			"add 'import %s';)",
			name.c_str(), package.c_str(), package.c_str());
	return true;
}

namespace
{
//Render the D-9 advice line — the family-specific thin wrapper over the
//shared MemberNoteText skeleton (NoteText.h): the module dimension's
//owning clause and its ".member" reference spelling.
std::string SubmoduleNoteText(const std::string &packagePath,
	const std::string &memberName,
	const std::vector<std::string> &candidates, bool needsImport)
{
	return MemberNoteText(memberName, "is provided by", packagePath,
		"." + memberName, candidates, needsImport);
}

} //namespace

//v0.13.25 B3: the D-9 note family's shared skeleton (NoteText.h) — the
//single source of the candidate listing and the import clause so the
//family's faces (this dimension's SubmoduleNoteText above, the
//owner-type dimension's note in ExprResolverTypeMemberHint.cpp) cannot
//drift apart.
std::string MemberNoteText(const std::string &memberName,
	const std::string &owningClause, const std::string &packagePath,
	const std::string &referenceSuffix,
	const std::vector<std::string> &candidates, bool needsImport)
{
	std::string note = "(note: \"" + memberName + "\" " + owningClause + " ";
	std::string importName = "<module>";
	if (candidates.size() == 1)
	{
		note += "module '" + candidates[0] + "'; write '" + candidates[0]
			+ referenceSuffix + "'";
		importName = candidates[0];
	}
	else
	{
		std::string listed;
		for (const std::string &candidate : candidates)
		{
			if (!listed.empty())
				listed += ", ";
			listed = listed + "'" + candidate + "'";
		}
		note += "modules " + listed + "; write '<module>" + referenceSuffix
			+ "'";
	}
	if (!needsImport)
		return note + ";)";
	return note + " and add 'import " + importName + ";' (or 'import "
		+ packagePath + ".*');)";
}


//spec D-9 (0.13.14d): the multi-module package shape turns a plain member
//miss into "the member is one import away" - the package answered, so the
//consumer spelled the prefix right and stopped short. Name the sub-modules
//that declare the member and say what to do about each. A package-qualified
//name resolves against the root module's own members only: `import k;`
//admits that root alone, and `import k.*;` admits the sub-modules for
//qualification without folding their names into the prefix (both forms
//probed against a k/inner sub-module, and `k.deepTwo()` stayed a miss in
//each), so the qualified spelling is the part of the advice that actually
//lands - an import-only note left that miss exactly as silent as before
//(probed). The import clause therefore only rides along for candidates this
//TU is not yet admitted to; when every candidate is admitted, the spelling
//is all there is to advise, and suppressing the note there would hide the
//answer from the consumer who already followed the first round of advice.
//With no candidate at all the miss keeps the wording it always had.
//Candidates come in lexicographic module-path order, which the plural
//listing pins.
bool ExprResolveAccessor::MaybeLogSubmoduleHint(
	const std::string &packagePath, const std::string &memberName)
{
	//An empty package path would make the reverse lookup walk every unit on
	//the search path for nothing; the two callers always hold both halves.
	if (packagePath.empty() || memberName.empty())
		return false;
	const uint32_t curModule =
		m_Env.Registry().OwnerOfContext(*m_pContext);
	std::vector<std::string> unadmitted;
	std::vector<std::string> admitted;
	for (const std::string &candidate
		: m_Env.SubModulesDeclaringMember(packagePath, memberName,
			curModule))
	{
		if (curModule != ModuleRegistry::NO_OWNER
			&& m_Env.Registry().ImportGateAllows(curModule, candidate))
			admitted.push_back(candidate);
		else
			unadmitted.push_back(candidate);
	}
	//Advice goes to the candidates that still need an import when there are
	//any: naming an admitted one beside its own import line is noise, and
	//the unadmitted one is where the member actually is for this file.
	if (!unadmitted.empty())
	{
		m_Env.Log(CLL_Error, "%s", SubmoduleNoteText(
			packagePath, memberName, unadmitted, true).c_str());
		return true;
	}
	if (admitted.empty())
		return false;
	m_Env.Log(CLL_Error, "%s", SubmoduleNoteText(
		packagePath, memberName, admitted, false).c_str());
	return true;
}

} //namespace nlang
