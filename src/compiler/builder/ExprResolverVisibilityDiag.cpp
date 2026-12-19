/*---
	ExprResolverVisibilityDiag.cpp — bare-pool visibility diagnostics: the
	sentences logged when a bare name exists somewhere in the merged tree
	but this accessor may not use it, including spec D-2's protected
	package fork. Extracted from ExprResolverMemberFields.cpp
	(maintainability refactor, zero behavior change).
---*/
#include "ExprResolver.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "ModuleRegistry.h"
#include <algorithm>
#include <functional>
#include <string>
#include <vector>
//NLANG_ASSERT (diagnostic assert with stack dump) for the invariant below.
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//True when the package rule — and only the package rule — refuses this
//function to the accessor module: FA_Protected whose owner's package
//shares no first-full-segment with the accessor's
//(ModuleRegistry::SamePackagePaths). The hint's candidate filter and its
//wording fork both ask this one question (spec D-2), and an import can
//never fix such a refusal: only the owning package's modules may use the
//name unqualified.
static bool IsPackageRefusedProtected(ModuleRegistry &reg,
	const SnFunction &func, uint32_t curModule)
{
	return func.AccessType() == FA_Protected
		&& !reg.SamePackage(reg.OwnerOf(func), curModule);
}

//Every same-name function the bare pool scan would hide: name-dict
//range order within a scope, then child namespaces in insertion order.
//v0.12.7 V4: the full provider set (was: an arbitrary first hit) — the
//collision hint must name every module so the escape is actionable.
static void CollectOwnedFunctionsElsewhere(SnFunctionParentField &scope,
	const std::string &name,
	const std::function<bool(SnFunction &)> &isVisible,
	std::vector<SnFunction*> &rOut)
{
	auto range = scope.Members().NameDict().equal_range(name);
	for (auto iField = range.first; iField != range.second; ++iField)
	{
		if (iField->second->Kind() != NK_Function)
			continue;
		auto *pFunc = static_cast<SnFunction *>(iField->second);
		if (!isVisible(*pFunc))
			rOut.push_back(pFunc);
	}
	for (auto &member : scope.Members())
	{
		if (!IsBarePoolScope(member))
			continue;
		CollectOwnedFunctionsElsewhere(
			static_cast<SnNamespace &>(member), name, isVisible, rOut);
	}
}

//D-2 wording fork (spec D-2): a SOLE protected provider the package rule
//refused gets the named explanation instead of the import advice — an
//import cannot fix the refusal, only modules of the owning package may
//use the name unqualified. The two slots stay separate (M4): the full
//module path and the first segment as the package root.
static bool LogProtectedPackageHint(BuildEnvironment &env,
	const std::string &name, const std::string &firstModule,
	const ISourceLocation *pLoc)
{
	const size_t pkgEnd = firstModule.find('.');
	env.Log(CLL_Error, pLoc,
		"Function '%s' lives in module '%s' but is not public "
		"there; only modules of package '%s' may use it "
		"unqualified.",
		name.c_str(), firstModule.c_str(),
		firstModule.substr(0, pkgEnd).c_str());
	return true;
}

//v0.12.7: name EVERY provider and give both fixes — an explicit import
//admits bare use too (V1), and the qualified spelling always works once
//the module is admissible. Private candidates and channel-less ones keep
//today's sentences (the spec ruled only the protected fork — a private
//refusal's import advice is imperfect for the same reason, but out of
//this ruling's scope). A multi-provider list never carries the import
//advice: with any tier-rejected candidate in the set that advice can
//never work, and one sentence shape per list keeps the wording honest.
static bool LogImportAdviceHint(BuildEnvironment &env,
	const std::string &name, const std::string &modules,
	const std::string &firstModule, bool soleProvider,
	const ISourceLocation *pLoc)
{
	env.Log(CLL_Error, pLoc,
		soleProvider
			? "Function '%s' is not visible here. It lives in module "
			  "%s. Add an explicit import ('import %s;') or qualify "
			  "the call ('%s.%s')."
			: "Function '%s' is not visible here. It lives in modules: "
			  "%s. Qualify the call ('%s.%s').",
		name.c_str(), modules.c_str(), firstModule.c_str(),
		firstModule.c_str(), name.c_str());
	return true;
}

//Log the bare-name visibility diagnosis: every hidden same-name provider
//the scan found, in the wording its verdict cause deserves. A candidate is
//hidden when the bare channel does not admit it or the package rule
//refuses it: a protected provider outside the accessor's package is
//access-rejected even when the channel admits it, so it must reach the
//hint set for the wording fork to name it. Returns true when a diagnosis
//was logged (the caller then skips its generic not-found sentence).
bool ExprResolveAccessor::MaybeLogVisibilityHint(const std::string &name,
	const ISourceLocation *pLoc, uint32_t curModule)
{
	//Method-call context: a same-named global function was never reachable
	//through member resolution, so suggesting it would mislead.
	if (ContainFlags(ERF_SearchInParentOnly))
		return false;
	//Walk up to the merged tree root, then scan the bare pool's surface.
	auto *pRoot = m_pContext;
	while (pRoot->Parent())
		pRoot = pRoot->Parent();
	NLANG_ASSERT(IsBarePoolScope(*pRoot));
	auto &reg = m_Env.Registry();
	std::vector<SnFunction*> hidden;
	CollectOwnedFunctionsElsewhere(
		static_cast<SnNamespace &>(*pRoot), name,
		[this, curModule, &reg](SnFunction &func)
		{
			return IsBareVisible(func, curModule)
				&& !IsPackageRefusedProtected(reg, func, curModule);
		}, hidden);
	if (hidden.empty())
		return false;
	std::string modules;
	for (auto *pFunc : hidden)
	{
		if (!modules.empty())
			modules += ", ";
		modules += "'" + reg.ModulePathOf(
			reg.OwnerOf(*pFunc)) + "'";
	}
	const std::string firstModule = reg.ModulePathOf(
		reg.OwnerOf(*hidden.front()));
	//The fork's set is exactly the filter's new arm: bare channel open AND
	//package-refused protected — a channel-less protected candidate is
	//refused by the channel, not the tier, so the import advice stays its
	//honest wording.
	const bool anyTierRejected = std::any_of(hidden.begin(),
		hidden.end(), [&](SnFunction *pFunc)
		{
			return IsBareVisible(*pFunc, curModule)
				&& IsPackageRefusedProtected(reg, *pFunc, curModule);
		});
	if (hidden.size() == 1 && anyTierRejected)
		return LogProtectedPackageHint(m_Env, name, firstModule, pLoc);
	return LogImportAdviceHint(m_Env, name, modules, firstModule,
		hidden.size() == 1, pLoc);
}

} //namespace nlang
