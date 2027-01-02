/*---
    ExprResolverInvokeScopes.cpp — 调用候选的作用域搜索族：单作用域与父类链搜索
    （SearchFuncScope / SearchEnumScope / SearchSuperclassChain）、约束目标侧查
    （SearchConstraintTargetScope）、scope 链走查（WalkScopeChainForCandidates）
    与候选收集入口（CollectInvokeCandidates）。
    从 ExprResolverInvokeMatch.cpp 抽取（2026-12-09 source-size 拆分，零行为变化；
    scope 链走查自 CollectInvokeCandidates 拆出为独立成员函数）。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "ModuleRegistry.h"
#include "ModuleBuilderChecks.h"
#include "TypeParamConstraintChecks.h"
#include <vector>

namespace nlang
{

namespace
{

bool MatchesReceiverForm(const SnFunction &func, InvokeReceiverForm form)
{
	if (form == InvokeReceiverForm::TypeName)
		return func.ContainFlags(NF_Static);
	if (form == InvokeReceiverForm::Value)
		return !func.ContainFlags(NF_Static);
	return true;
}

//0.9.12 D-new-6: a non-static member named after its class is that
//class's ctor (T1.5c makes every other same-name shape illegal). It
//stays out of the bare-invoke pool — a bare binding hides the ctor
//fallback (TryResolveCtorInvoke); other forms/statics keep their paths.
bool IsConstructorMember(const SnFunction &func, const SnField &parent)
{
	return parent.Kind() == NK_ClassDecl
		&& !func.ContainFlags(NF_Static)
		&& func.Name() == static_cast<const SnClassDecl &>(parent).Name();
}

} //namespace

//Search a single scope's NameDict for matching functions. Bare-pool
//scopes (root / namespaces) additionally drop foreign owned functions
//(D1/D7) — skipped entirely, so they never set bImportedMatch either.
//Candidates are filtered by call form first: statics and instance
//members live in separate namespaces (0.9.10 D2.4).
void ExprResolveAccessor::SearchFuncScope(SnFunctionParentField &parent,
	bool bBarePool, const std::string &sFuncName, uint32_t curModule,
	InvokeReceiverForm form, std::vector<SnFunction*> &candidates,
	bool &rbImportedMatch)
{
	auto range = parent.Members().NameDict().equal_range(sFuncName);
	for (auto iField = range.first; iField != range.second; ++iField)
	{
		SnField *pField = iField->second;
		if (pField->Kind() != NK_Function)
			continue;

		auto pFunc = static_cast<SnFunction *>(pField);
		if (!MatchesReceiverForm(*pFunc, form))
			continue;
		if (form == InvokeReceiverForm::Bare && IsConstructorMember(*pFunc, parent))
			continue;
		if (!AccessAdmitted(m_Env.Registry(), *pFunc, *m_pAccessor))
			continue;
		if (bBarePool && !IsBareVisible(*pFunc, curModule))
			continue;

		//v0.13.20 Task 3: the candidate pushed is ALWAYS the node the
		//user addressed — a generic method's instance CLONE included
		//(owner-class leaves baked concrete by the instantiation
		//window, method-own R the same interned leaf). The clone
		//carries no typeParamNames, so the sweep's generic arm consults
		//the TEMPLATE ROW for the generic identity (arity / names /
		//window / diagnostics) via TemplateRowOfCallCandidate while
		//unifying on this clone — the mainstream substituted-member
		//model (Go's instantiated-surface inference; the swap this
		//comment replaces fed the row's signature to the unifier,
		//where owner-class ordinals collide with method-own ordinals
		//in the single bindings table). Compiled-record identity was
		//never at stake either way: FunctionSlotFor maps every clone
		//back to its row (v0.12.3 dictionary model).
		if (pFunc->ContainFlags(NF_Imported))
			rbImportedMatch = true;
		candidates.push_back(pFunc);
	}
}

//Phase 12: enum method scan. SnEnumDecl is not a SnFunctionParentField —
//its members and methods are separate kind-filtered child lists — so
//SearchFuncScope cannot be reused. Enums have no inheritance chain and
//no bare-pool filtering (methods are owned by the enum itself).
void ExprResolveAccessor::SearchEnumScope(SnEnumDecl &enumDecl,
	const std::string &sFuncName, InvokeReceiverForm form,
	std::vector<SnFunction*> &candidates, bool &rbImportedMatch)
{
	auto range = enumDecl.Methods().NameDict().equal_range(sFuncName);
	for (auto iField = range.first; iField != range.second; ++iField)
	{
		auto *pFunc = static_cast<SnFunction *>(iField->second);
		if (!MatchesReceiverForm(*pFunc, form))
			continue;
		if (!AccessAdmitted(m_Env.Registry(), *pFunc, *m_pAccessor))
			continue;
		if (pFunc->ContainFlags(NF_Imported))
			rbImportedMatch = true;
		candidates.push_back(pFunc);
	}
}

//For class contexts, also search the inheritance chain when the method
//is not found in the current class's Members(). A superclass is a class
//scope, never a bare-pool scope.
void ExprResolveAccessor::SearchSuperclassChain(SnClassDecl &classDecl,
	const std::string &sFuncName, uint32_t curModule,
	InvokeReceiverForm form, std::vector<SnFunction*> &candidates,
	bool &rbImportedMatch)
{
	//v0.14.32: same-name overloads accumulate across the chain. A
	//descendant declaration of an identical signature wins; a different
	//signature stays a separate candidate for overload resolution.
	auto &generics = m_Env.Registry().DeclaredGenerics();
	auto *pSuper = classDecl.SuperClass();
	while (pSuper)
	{
		std::vector<SnFunction*> batch;
		bool bImported = false;
		SearchFuncScope(*pSuper, false, sFuncName, curModule, form,
			batch, bImported);
		rbImportedMatch = rbImportedMatch || bImported;
		for (auto *pCandidate : batch)
		{
			bool bShadowed = false;
			for (auto *pKept : candidates)
				if (SignaturesIdentical(generics, *pKept, *pCandidate))
				{
					bShadowed = true;
					break;
				}
			if (!bShadowed)
				candidates.push_back(pCandidate);
		}
		pSuper = pSuper->SuperClass();
	}
}

//v0.13.19 Task 4 (spec D-4, mechanism (b)): the member-unlock side-lookup
//of the method channel — called by CollectInvokeCandidates once the
//plain scope walk over a type-parameter receiver came up empty (the
//placeholder's own scope is empty by construction). A constrained
//placeholder resolves its method name against the conjunction's
//nominal faces (v0.13.21 D-5) in declaration order, the first face
//yielding candidates owning the call: an interface face is searched
//through the same scope primitive the plain walk uses (NLang
//interfaces extend nothing, so the own table is the whole face), a
//class face through the own-scope plus superclass-chain pair — the
//constraint guarantees the actual argument descends from the base, so
//the base's chain is a prefix of the argument's. Both run the plain
//SearchFuncScope filter, so call form, admission, ctor exclusion and
//import tracking all stay the plain walk's and the matching core plus
//the argument-binding arms run unchanged downstream. Every other
//context shape — a real class or interface scope, an instantiation, an
//unconstrained or family-constrained placeholder — answers nothing and
//the walk's not-found verdict stands (the unconstrained shape is
//pinned byte-identical by the err legs).
void ExprResolveAccessor::SearchConstraintTargetScope(SyntaxNode &context,
	const std::string &sFuncName, uint32_t curModule,
	InvokeReceiverForm form, std::vector<SnFunction*> &candidates,
	bool &rbImportedMatch)
{
	//Only an interned placeholder is an admissible receiver here: real
	//classes and instantiations answer null in the registry lookup.
	if (context.Kind() != NK_ClassDecl)
		return;
	//v0.13.21 (D-5): the conjunction's faces answer in declaration
	//order; the first face yielding candidates owns the call — the
	//bound callee's declaring ancestor is that face, so the backend's
	//by-name dispatch lands the right own row.
	std::vector<SnField*> targets;
	CollectNominalTargetsOfPlaceholder(m_Env,
		static_cast<SnField&>(context), targets);
	for (auto *pTarget : targets)
	{
		if (pTarget->Kind() == NK_InterfaceDecl)
			SearchFuncScope(*static_cast<SnInterfaceDecl*>(pTarget), false,
				sFuncName, curModule, form, candidates, rbImportedMatch);
		else if (pTarget->Kind() == NK_ClassDecl)
		{
			auto &target = *static_cast<SnClassDecl*>(pTarget);
			SearchFuncScope(target, false, sFuncName, curModule, form,
				candidates, rbImportedMatch);
			SearchSuperclassChain(target, sFuncName, curModule, form,
				candidates, rbImportedMatch);
		}
		if (!candidates.empty())
			return;
	}
}

//The plain scope-chain walk of the bare invoke path — the loop half
//split out of CollectInvokeCandidates (2026-12-09 source-size split,
//zero behavior change): every function-parent and enum scope from the
//resolution context upward, searched for accessible same-name
//functions. A member-call context (ERF_SearchInParentOnly) stops at
//its own scope — method-call syntax does not fall through to namespace
//scope; bSearchInAncestor false stops after the first scope either way.
//
//D1/D7: the bare pool only spans the current TU's directory; the
//candidate filter below is fed with the context owner computed once by
//the caller (curModule). This is the BARE-POOL owner filter
//(ShareBarePool), not the import gate — the gate policy lives in
//ModuleRegistry::ImportGateAllows. 0.9.10 D2.4: the receiver form
//selects which method namespace this invoke may bind to (statics vs
//instance members).
void ExprResolveAccessor::WalkScopeChainForCandidates(
	const std::string &sFuncName, uint32_t curModule,
	InvokeReceiverForm form, bool bSearchInAncestor,
	std::vector<SnFunction*> &candidates, bool &rbImportedMatch)
{
	SyntaxNode *pParent = m_pContext;
	while (pParent)
	{
		if (CanBeFuncParentEx(pParent->Kind()))
		{
			auto pParentType = static_cast<SnFunctionParentField*>(pParent);
			//Root and namespaces are the bare pool (IsBarePoolScope); class
			//and interface scopes keep full visibility (D1/D7).
			SearchFuncScope(*pParentType, IsBarePoolScope(*pParent),
				sFuncName, curModule, form, candidates, rbImportedMatch);
			if (pParent->Kind() == NK_ClassDecl)
				SearchSuperclassChain(
					*static_cast<SnClassDecl*>(pParent), sFuncName,
					curModule, form, candidates, rbImportedMatch);
			if (!bSearchInAncestor)
				break;
		}
		else if (pParent->Kind() == NK_EnumDecl)
		{
			SearchEnumScope(static_cast<SnEnumDecl&>(*pParent), sFuncName,
				form, candidates, rbImportedMatch);
			if (!bSearchInAncestor)
				break;
		}
		pParent = pParent->Parent();
	}
}

//Phase 9c candidate collection for the bare invoke path: the plain
//scope-chain walk (WalkScopeChainForCandidates above), then the F20
//visibility-hint adjudication. Returns false when the pool came up
//empty, with the F20 visibility hint already adjudicated
//(rbVisibilityHintLogged set when it fired).
bool ExprResolveAccessor::CollectInvokeCandidates(SnInvokeExpr &invoke,
	bool bSearchInAncestor, std::vector<SnFunction*> &candidates,
	bool &rbImportedMatch, bool &rbVisibilityHintLogged)
{
	auto &sFuncName = invoke.CalleeName();
	const uint32_t curModule = m_Env.Registry().OwnerOfContext(*m_pContext);
	const InvokeReceiverForm form = ClassifyInvokeReceiver(invoke);
	WalkScopeChainForCandidates(sFuncName, curModule, form,
		bSearchInAncestor, candidates, rbImportedMatch);

	//v0.13.19 Task 4 (spec D-4): the constrained type-parameter receiver's
	//side-lookup — runs only when the plain walk came up empty, so no
	//other receiver shape (a real class or interface scope, an
	//instantiation) changes behavior, and an unconstrained placeholder
	//answers nothing there so the not-found verdict stands (pinned
	//byte-identical by the err legs).
	if (candidates.empty())
		SearchConstraintTargetScope(*m_pContext, sFuncName, curModule,
			form, candidates, rbImportedMatch);

	//F20: nothing on the (narrowed) bare pool carries the name. When the
	//name does exist elsewhere on the pool's surface, the visibility hint
	//is the real diagnosis — rbVisibilityHintLogged tells the caller to
	//skip its generic text (M4). The verdict stays FuncNameNotFound: the
	//name IS unknown to this pool, no type mismatch happened.
	if (candidates.empty()
		&& MaybeLogVisibilityHint(sFuncName, invoke.Location(), curModule))
		rbVisibilityHintLogged = true;
	return !candidates.empty();
}

} //namespace nlang
