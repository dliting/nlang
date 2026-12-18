/*---
    ExprResolverMemberFields.cpp — 字段路径解析：ResolveFieldExprAs / 祖先与 using 查找 / 裸池可见性与诊断提示。
    从 ExprResolver.cpp 抽取（2026-09-25 可维护性重构，零行为变化）；
    裸池类型名消解家族移居 ExprResolverTypeNameLookup.cpp（2026-12-09 source-size 拆分，零行为变化）。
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
#include "TypeParamConstraintChecks.h"
#include <algorithm>
#include <map>
#include <set>
#include <vector>
//NLANG_ASSERT (diagnostic assert with stack dump) for the invariant below.
#include <nlang/runtime/StackDump.h>

namespace nlang
{

void ExprResolveAccessor::ResolveFieldExprAs(SnFieldExpr &expr, SnField *pField)
{
	NLANG_ASSERT(pField != nullptr);
	//Idempotent re-binding (the resolution passes' stated contract, at
	//this chokepoint): the declared-generic creation's completion window can
	//resolve a member type expression while the outer attempt that
	//TRIGGERED the creation is still on its own binding path — a fixed-key
	//self-reference (`List<T> copy()` inside `List<T>`) hands the same
	//node to this function twice, and the second visit carries the SAME
	//two-phase cached instance. A consistent re-binding is a no-op; only
	//a CONFLICTING one (different target) breaks the invariant.
	if (expr.IsResolved())
	{
		NLANG_ASSERT(expr.Field() == pField);
		return;
	}

	expr.m_pField = pField;
	if (!expr.PostResolveCheck(m_Env))
	{
		expr.AddFlags(NF_Invalid);
		return;
	}

	expr.EvalDataType(pField->EvalDataType());
	expr.AddFlags(NF_Resolved);
	return;
}

//Module import visibility (D1/D7): THE single authority for "this scope
//is part of the bare pool" — the merged tree root (a namespace itself:
//Runtime::GlobalNamespace's mirror) and every namespace. Every consumer
//of the narrowing rule (FindFieldInAncestor's filter gate,
//FindFuncByInvoke's scope walk, FindOwnedFunctionElsewhere's scan
//surface) must ask THIS predicate, so Tasks 7/9 can evolve the rule
//in one place. (Same-source discipline as the EvalDataType dispatch-order
//bug family: several sites, one definition.) Kind, not parentage: a
//parentless node is NOT necessarily the root — an R10-1 detached import
//stub also has no parent, and treating one as a pool scope would hand
//it to FindTypeInPoolScope's SnFunctionParentField cast, a sibling
//class of SnFunction (v0.13.14 T6 review F1).
bool IsBarePoolScope(const SyntaxNode &scope)
{
	return scope.Kind() == NK_Namespace;
}

SnField *ExprResolveAccessor::FindFieldInAncestor(const std::string &sName,
	SyntaxNode &parent, const SnField &accessor, ExprResolveFlagSet flags,
	std::function<bool(SnField &)> pFuncFilter,
	const ISourceLocation *pSpillLoc)
{
	SnField *pField = parent.FindField(sName);
	if (pField && AccessAdmitted(m_Env.Registry(), *pField, accessor))
	{
		//Module import visibility (D1/D7): the caller may narrow the bare
		//pool — a function candidate sitting in a bare-pool scope
		//(IsBarePoolScope) must also pass the filter. Every other scope
		//(class members etc.) and every non-function field is untouched.
		const bool rejectedByFilter = pFuncFilter && IsBarePoolScope(parent)
			&& pField->Kind() == NK_Function
			&& !pFuncFilter(*pField);
		if (!rejectedByFilter)
			return pField;
		//A filter-rejected candidate reads as "not found": without SPO the
		//fall-through below keeps walking ancestors (a same-name function
		//higher up may still be visible); with SPO the single miss return
		//below reports the rejection. (The filter and SPO flag sets never
		//co-occur today — the sole filter call site Access(SnIdentifierExpr)
		//never runs with SPO — re-verify when call-site configs change.)
	}
	//v0.12.6: the scope's child enums answer after its own members miss
	//(the unscoped-enum spill, FindEnumMemberSpill below). Runs on every
	//miss path — a found-but-inaccessible or filter-rejected direct
	//member is a miss here too, matching the doctrine above.
	if (SnField *pSpill = FindEnumMemberSpill(parent, sName, accessor,
			pSpillLoc))
		return pSpill;
	//A found-but-inaccessible field is a miss too: under SPO (member
	//access, using-directive lookup) the search stops here and the caller
	//diagnoses "cannot resolve"; without SPO an ancestor scope with a
	//visible same-named member may still answer.
	if (flags & ERF_SearchInParentOnly)
		return nullptr;
	auto pParent = parent.Parent();
	if (!pParent)
		return nullptr;
	return FindFieldInAncestor(sName, *pParent, accessor, flags, pFuncFilter,
		pSpillLoc);
}

//v0.13.19 Task 4 (spec D-4, mechanism (b)): the member-unlock side-lookup
//of the field channel — called by Access(SnIdentifierExpr) once the
//plain scope walk over a type-parameter receiver came up empty (the
//placeholder's own scope is empty by construction). Only CLASS
//constraint faces search (v0.13.21 D-5: the conjunction's class faces
//answer in declaration order, the first holding an admitted field
//owning the read): SnClassDecl::FindField chain-walks the
//target's own and inherited fields — the same lookup the target's own
//members use — and the argument-point check guarantees the actual
//argument descends from the base, so the bound field sits at the same
//flattened offset on the argument. An interface target carries no
//instance fields (its constants are qualified-only through a value
//receiver, the same namespace filter any interface-typed value faces),
//so interface targets answer nothing. Every other context shape — a
//real class or interface scope, an instantiation, an unconstrained or
//family-constrained placeholder — answers null and the caller's
//not-found verdict stands (the unconstrained shape is pinned
//byte-identical by the err legs). Admission runs here like
//FindFieldInAncestor's inline gate; the caller's downstream gates
//(type-declaration refinement, interface-constant and implicit-this
//rejections, the receiver namespace filter) run on the answer
//unchanged.
SnField *ExprResolveAccessor::FindConstraintTargetField(
	const SnIdentifierExpr &idExpr)
{
	//Only an interned placeholder is an admissible receiver here: real
	//classes and instantiations answer null in the registry lookup.
	if (m_pContext->Kind() != NK_ClassDecl)
		return nullptr;
	//v0.13.21 (D-5): the conjunction's faces answer fields in
	//declaration order (interface faces carry no instance fields);
	//the first class face holding an admitted field owns the read.
	std::vector<SnField*> targets;
	CollectNominalTargetsOfPlaceholder(m_Env,
		static_cast<SnField&>(*m_pContext), targets);
	for (auto *pTarget : targets)
	{
		if (pTarget->Kind() != NK_ClassDecl)
			continue;
		SnField *pField = static_cast<SnClassDecl*>(pTarget)->FindField(
			idExpr.Name());
		if (pField && AccessAdmitted(m_Env.Registry(), *pField, *m_pAccessor))
			return pField;
	}
	return nullptr;
}

SnField *ExprResolveAccessor::FindEnumMemberSpill(SyntaxNode &scope,
	const std::string &sName, const SnField &accessor,
	const ISourceLocation *pLoc)
{
	SnEnumMember *pHit = nullptr;
	SnEnumDecl *pHitOwner = nullptr;
	for (auto &node : scope.Children())
	{
		if (node.Kind() != NK_EnumDecl)
			continue;
		auto &decl = static_cast<SnEnumDecl &>(node);
		if (decl.IsImported())
			continue;
		auto *pMember = static_cast<SnEnumMember *>(decl.FindField(sName));
		if (!pMember || !AccessAdmitted(m_Env.Registry(), *pMember, accessor))
			continue;
		if (pHit)
		{
			//Same scope, two enums, one member name: answering with either
			//would bind a possibly wrong constant silently. The logged
			//error fails the build, so the first hit is returned.
			m_Env.Log(CLL_Error, pLoc,
				"The name \"%s\" is ambiguous: it matches members of the "
				"enums \"%s\" and \"%s\". Qualify the member with its "
				"enum name.",
				sName.c_str(), pHitOwner->Name().c_str(),
				decl.Name().c_str());
			return pHit;
		}
		pHit = pMember;
		pHitOwner = &decl;
	}
	return pHit;
}

//0.9.x shadow guard (see ExprResolver.h).
bool IsTypeOrNamespaceBinding(const SnField *pField)
{
	return pField->IsTypeField() || pField->Kind() == NK_Namespace;
}

//Module import visibility (D1/D7 + v0.12.7 V1): the owner-side half of
//the bare-pool rule (scope side: IsBarePoolScope above). Ownerless
//symbols (root built-ins, runtime tables) stay visible — the filter
//applies ONLY to owned NK_Function members of bare-pool scopes (M2: a
//namespace declared in another directory is just as foreign);
//class/interface/enum scopes are untouched (types stay global, spec
//§5.5). Cross-module admission is the EXACT import gate (explicit
//`import a.b;` admits bare use — same-directory auto-adds ride the same
//list), so a wildcard never floods the bare pool. The same-directory
//pair check stays for the flat-library coincidence (library TU gates do
//not auto-add each other).
bool ExprResolveAccessor::IsBareVisible(SnFunction &func, uint32_t curModule)
{
	auto &reg = m_Env.Registry();
	const uint32_t owner = reg.OwnerOf(func);
	if (owner == ModuleRegistry::NO_OWNER)
		return true;
	if (owner == curModule)
		return true;
	if (reg.IsExactImportedBy(curModule, owner))
		return true;
	//Defensive: an untagged context cannot share a directory with anyone.
	//Reachable only if a caller skips the OwnerOfContext precondition —
	//ModuleRegistry.h (DirectoryOf contract, ~:84) requires callers to
	//rule NO_OWNER out before directory comparison, since NO_OWNER maps
	//to the same "" directory as the root.
	if (curModule == ModuleRegistry::NO_OWNER)
		return false;
	return reg.ShareBarePool(owner, curModule);
}

//v0.13.13b D-1: the cross-unit module-variable bare arm. The pool verdict
//is the function side's rule (IsBareVisible): an exact-imported unit or a
//same-directory unit — external units qualify through the exact import
//only (ShareBarePool's external arm is false for them, same as functions).
//A private variable of a foreign unit stays invisible by bare name
//(AccessAdmitted), the way the qualified spelling folds it into not-found;
//the same-module arm in ExprResolverTypes.cpp never asks that question
//(own private names are own names).
SnField *ExprResolveAccessor::FindCrossUnitModuleVarField(
	const std::string &name, uint32_t curModule)
{
	auto &reg = m_Env.Registry();
	//NO_OWNER accessors (root built-in scopes) never reach a foreign
	//pool — the gate queries are NO_OWNER-safe but the answer is fixed.
	if (curModule == ModuleRegistry::NO_OWNER)
		return nullptr;
	const uint32_t count = reg.ModuleCount();
	for (uint32_t idx = 0; idx < count; ++idx)
	{
		if (idx == curModule)
			continue;   //own unit answered before this arm
		if (!reg.IsExactImportedBy(curModule, idx)
			&& !reg.ShareBarePool(idx, curModule))
			continue;
		SnField *pField = reg.FindModuleVarField(name, idx);
		if (pField && AccessAdmitted(reg, *pField, *m_pAccessor))
			return pField;
	}
	return nullptr;
}

SnField *ExprResolveAccessor::FindFieldInUsings(std::string &sName,
	const UsingList &usings, const SnField & accessor)
{
	for (auto pUsing : usings)
	{
		if (!pUsing->IsResolved())
			continue;
		auto pNamespace = pUsing->Namespace();
		NLANG_ASSERT(pNamespace);
		auto pField = FindFieldInAncestor(sName, *pNamespace, accessor,
			ERF_SearchInParentOnly);
		if (pField)
			return pField;
	}
	return nullptr;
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
	std::vector<SnFunction*> hidden;
	CollectOwnedFunctionsElsewhere(
		static_cast<SnNamespace &>(*pRoot), name,
		[this, curModule](SnFunction &func)
		{
			return IsBareVisible(func, curModule);
		}, hidden);
	if (hidden.empty())
		return false;
	//v0.12.7: name EVERY provider and give both fixes — an explicit
	//import admits bare use too (V1), and the qualified spelling always
	//works once the module is admissible.
	std::string modules;
	for (auto *pFunc : hidden)
	{
		if (!modules.empty())
			modules += ", ";
		modules += "'" + m_Env.Registry().ModulePathOf(
			m_Env.Registry().OwnerOf(*pFunc)) + "'";
	}
	const std::string firstModule = m_Env.Registry().ModulePathOf(
		m_Env.Registry().OwnerOf(*hidden.front()));
	m_Env.Log(CLL_Error, pLoc,
		hidden.size() == 1
			? "Function '%s' is not visible here. It lives in module "
			  "%s. Add an explicit import ('import %s;') or qualify "
			  "the call ('%s.%s')."
			: "Function '%s' is not visible here. It lives in modules: "
			  "%s. Add an explicit import ('import %s;') or qualify "
			  "the call ('%s.%s').",
		name.c_str(), modules.c_str(), firstModule.c_str(),
		firstModule.c_str(), name.c_str());
	return true;
}

} //namespace nlang
