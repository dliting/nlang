/*-----------------------------------------------------------------------------
	ModuleBuilderChecks.cpp
	Post-resolution validation (circular struct/class checks) of
	ModuleBuilder.
	Split from ModuleBuilder.cpp (2026-09-27 maintainability refactor,
	zero behavior change). Method-contract (override-signature/
	interface) checks split to ModuleBuilderMethodContracts.cpp
	(2026-10-17, zero behavior change); the signature-comparison
	primitives the contract TUs share live here since v0.13.20
	(placeholder ordinal equivalence + the own type-parameter count,
	spec D-6), behind the internal seam (ModuleBuilderChecks.h).
-----------------------------------------------------------------------------*/

#include "ModuleBuilder.h"
#include "ModuleBuilderChecks.h"
#include "SyntaxTree.h"
#include "ModuleRegistry.h"
#include "builder/InheritanceCycleGuard.hpp"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <algorithm>
#include <functional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nlang
{

//Collect the struct declarations of the root namespace and of its
//function-parent members (two-level scan, matching the historical
//collect lambda).
static void CollectStructs(SnNamespace &ns,
	std::vector<SnStructDecl*> &structs)
{
	for (auto &member : ns.Members()) {
		if (member.Kind() == NK_StructDecl)
			structs.push_back(static_cast<SnStructDecl*>(&member));
		else if (CanBeFuncParent(member.Kind())) {
			for (auto &child : static_cast<SnFunctionParentField&>(member).Members()) {
				if (child.Kind() == NK_StructDecl)
					structs.push_back(static_cast<SnStructDecl*>(&child));
			}
		}
	}
}

//Collect all class declarations directly under the root or nested in
//function-parent members. Shared by the circular-inheritance and the
//method-contract checks.
void CollectClasses(SnNamespace &root,
	std::vector<SnClassDecl*> &classes)
{
	for (auto &member : root.Members()) {
		if (member.Kind() == NK_ClassDecl)
			classes.push_back(static_cast<SnClassDecl*>(&member));
		else if (CanBeFuncParentEx(member.Kind())) {
			for (auto &child : static_cast<SnFunctionParentField&>(member).Members()) {
				if (child.Kind() == NK_ClassDecl)
					classes.push_back(static_cast<SnClassDecl*>(&child));
			}
		}
	}
}

//Shared cycle reporter of the two circular-reference checks below:
//FormatCycleText — moved to InheritanceCycleGuard.hpp (v0.13.15: the
//binding-time guard reports through the same text).

//Dependency edges between structs: for each struct, the other structs
//its fields reference (value-typed struct fields only).
static std::unordered_map<SnStructDecl*, std::vector<SnStructDecl*>>
	CollectStructDeps(const std::vector<SnStructDecl*> &structs)
{
	std::unordered_map<SnStructDecl*, std::vector<SnStructDecl*>> deps;
	for (auto *sd : structs) {
		for (auto &field : sd->Fields()) {
			auto *fieldType = field.EvalDataType();
			if (fieldType && fieldType->Kind() == NK_StructDecl) {
				deps[sd].push_back(static_cast<SnStructDecl*>(fieldType));
			}
		}
	}
	return deps;
}

void ModuleBuilder::CheckStructCircularRefs()
{
	SnNamespace &root = TreeRoot();
	//Collect all SnStructDecl nodes.
	std::vector<SnStructDecl*> structs;
	CollectStructs(root, structs);

	//Dependency sets: which other structs does each struct reference?
	auto deps = CollectStructDeps(structs);

	//DFS cycle detection.
	std::unordered_set<SnStructDecl*> visited;
	std::unordered_set<SnStructDecl*> inStack;
	std::function<bool(SnStructDecl*, std::vector<SnStructDecl*>&)> dfs =
		[&](SnStructDecl *node, std::vector<SnStructDecl*> &path) -> bool {
		if (inStack.count(node)) {
			//Found a cycle. Report it.
			path.push_back(node);
			m_upEnv->Log(CLL_Error, "Circular struct reference: %s.",
				FormatCycleText(path, node).c_str());
			return true;
		}
		if (visited.count(node))
			return false;
		visited.insert(node);
		inStack.insert(node);
		path.push_back(node);
		for (auto *dep : deps[node]) {
			if (dfs(dep, path))
				return true;
		}
		path.pop_back();
		inStack.erase(node);
		return false;
	};

	for (auto *sd : structs) {
		if (!visited.count(sd)) {
			std::vector<SnStructDecl*> path;
			if (dfs(sd, path))
				return;
		}
	}
}

//v0.13.15 (D-F): the template-level instantiation graph check. The
//binding-time guard (InheritanceCycleGuard.hpp, reached through
//BindSuperclassIfClass) refuses an edge that closes a cycle BEFORE it
//materializes, so this pass is the backstop: it re-verifies the same
//predicate over the final graph — a cycle here means a future writer
//bypassed the binding throat, and the resolution phase's
//chain-walking consumers would hang or crash before the report ever
//mattered. One instantiation's reference edges come from the shared
//CollectInstantiationRefs (InheritanceCycleGuard.hpp): the template it
//instantiates plus, recursively, the templates its arguments name.
static void CheckBaseInstantiationCycle(BuildEnvironment &env,
	const std::vector<SnClassDecl*> &classes)
{
	std::unordered_map<SnClassDecl*, std::vector<SnClassDecl*>> refs;
	for (auto *pClass : classes)
	{
		auto *pBase = pClass->SuperClass();
		if (pBase && pBase->IsGenericInstantiation())
			CollectInstantiationRefs(env, pBase, refs[pClass]);
	}
	std::unordered_set<SnClassDecl*> visited;
	std::unordered_set<SnClassDecl*> inStack;
	std::function<bool(SnClassDecl*, std::vector<SnClassDecl*>&)> dfs =
		[&](SnClassDecl *node, std::vector<SnClassDecl*> &path) -> bool {
		if (inStack.count(node)) {
			path.push_back(node);
			env.Log(CLL_Error, "Circular class inheritance: %s.",
				FormatCycleText(path, node).c_str());
			return true;
		}
		if (visited.count(node))
			return false;
		visited.insert(node);
		inStack.insert(node);
		path.push_back(node);
		for (auto *pRef : refs[node]) {
			if (dfs(pRef, path))
				return true;
		}
		path.pop_back();
		inStack.erase(node);
		return false;
	};
	for (auto *pClass : classes) {
		if (!visited.count(pClass)) {
			std::vector<SnClassDecl*> path;
			if (dfs(pClass, path))
				return;
		}
	}
}

void ModuleBuilder::CheckClassCircularInheritance()
{
	SnNamespace &root = TreeRoot();
	//Collect all SnClassDecl nodes (including nested in function parents).
	std::vector<SnClassDecl*> classes;
	CollectClasses(root, classes);

	//DFS cycle detection on the inheritance chain.
	std::unordered_set<SnClassDecl*> visited;
	std::unordered_set<SnClassDecl*> inStack;
	std::function<bool(SnClassDecl*, std::vector<SnClassDecl*>&)> dfs =
		[&](SnClassDecl *node, std::vector<SnClassDecl*> &path) -> bool {
		if (inStack.count(node)) {
			path.push_back(node);
			m_upEnv->Log(CLL_Error, "Circular class inheritance: %s.",
				FormatCycleText(path, node).c_str());
			return true;
		}
		if (visited.count(node))
			return false;
		visited.insert(node);
		inStack.insert(node);
		path.push_back(node);
		auto *pSuper = node->SuperClass();
		if (pSuper && dfs(pSuper, path))
			return true;
		path.pop_back();
		inStack.erase(node);
		return false;
	};

	for (auto *cd : classes) {
		if (!visited.count(cd)) {
			std::vector<SnClassDecl*> path;
			if (dfs(cd, path))
				return;
		}
	}

	//v0.13.15 (D-F): the pointer walk covers direct chains; cycles that
	//route through instantiation arguments need the template-level graph.
	CheckBaseInstantiationCycle(*m_upEnv, classes);
}

//=========== shared contract primitives (v0.13.20) ===========
//
//The signature-comparison family the method-contract TUs share: the
//override bijection (ModuleBuilderMethodContracts.cpp) and the
//interface-completeness walk (ModuleBuilderInterfaceContracts.cpp)
//compare the same identity relation, so the primitives live once here
//behind the internal seam (ModuleBuilderChecks.h).

//Interfaces reachable along the inheritance chain (the dispatch domain
//walks ancestors' implements lists too — ExprResolverFuncRef), deduped
//by pointer. Chain walks stop only at the synthesized builtin base
//classes (ByteStream/FileStream — native-binding domain, not
//AST-comparable); the declared prelude Object is a full AST class and
//the walks enter it like any base. Imported stubs carry the full
//member surface since 0.9.12 (D-new-10) and are walked like own-unit
//classes. Every chain walk guards against inheritance cycles with a
//seen set: CheckClassCircularInheritance reports the cycle but does
//not stop the build, so a cyclic tree reaches these checks and a bare
//SuperClass() walk would loop forever.
void CollectChainImplements(const SnClassDecl &cls,
	std::vector<const SnInterfaceDecl*> &out)
{
	std::set<const SnClassDecl*> seen;
	for (auto *pChain = &cls; pChain && !seen.count(pChain);
		pChain = pChain->SuperClass())
	{
		seen.insert(pChain);
		if (pChain->IsBuiltinClass())
			break;
		for (auto *pIface : pChain->ImplementsList())
			if (std::find(out.begin(), out.end(), pIface) == out.end())
				out.push_back(pIface);
	}
}

//Two type expressions identical. v0.13.20 (spec D-6) added the
//placeholder arm AHEAD of the leaf pointer comparison: the registry
//interns one placeholder node per (declaration, parameter) pair, so
//two same-shape methods — a generic virtual and its same-shape
//override — carry DISTINCT nodes for their R, and the pointer
//comparison alone rejects every such pair (pre-v0.13.20 that was
//harmless: no positive corpus existed, spec M1). Two placeholders are
//equivalent iff their tables have the same kind (the owning
//declaration's node kind — a method-own table vs a class/interface
//table) and the same in-declaration ordinal: owner-class leaves
//compare by owner-table ordinal, method-own leaves by own-table
//ordinal. A placeholder against a concrete field is never identical
//(a non-generic override of a generic virtual, or the reverse).
bool TypeExprsIdentical(const GenericInstanceRegistry &generics,
	const SnFieldExpr *pA, const SnFieldExpr *pB)
{
	if (pA == pB)
		return true;
	if (!pA || !pB)
		return false;
	if (pA->IsArrayType() != pB->IsArrayType())
		return false;
	const SnField *pLeafA = pA->Field();
	const SnField *pLeafB = pB->Field();
	const bool bPlaceA = generics.IsPlaceholder(pLeafA);
	const bool bPlaceB = generics.IsPlaceholder(pLeafB);
	if (bPlaceA || bPlaceB)
	{
		if (!bPlaceA || !bPlaceB)
			return false;
		return generics.OwningTemplateOfPlaceholder(pLeafA)->Kind()
				== generics.OwningTemplateOfPlaceholder(pLeafB)->Kind()
			&& generics.PlaceholderIndex(pLeafA)
				== generics.PlaceholderIndex(pLeafB);
	}
	return pLeafA == pLeafB;
}

//The value surface of one method signature: static flag, param count,
//per-param and return type identity. Access levels and default values
//are deliberately NOT compared (spec D5/D6/D8). The own type-parameter
//table is NOT part of the value surface — the bijection's mismatch
//classification reads the value relation alone to name which face of
//the override identity differs.
bool ValueSignaturesIdentical(const GenericInstanceRegistry &generics,
	const SnFunction &a, const SnFunction &b)
{
	//0.9.10: contract candidates are instance-only (the static namespace
	//is filtered out before matching), so this guard is a safety net: a
	//static can never be mistaken for an instance signature.
	if (a.ContainFlags(NF_Static) != b.ContainFlags(NF_Static))
		return false;
	if (a.Params().size() != b.Params().size())
		return false;
	if (!TypeExprsIdentical(generics, a.ReturnType(), b.ReturnType()))
		return false;
	//Index-compare via range-for collection: the ChildFieldList iterator
	//pairing idiom elsewhere only ever walks one list at a time.
	std::vector<const SnFormalParam*> pa, pb;
	for (auto &p : a.Params()) pa.push_back(&p);
	for (auto &p : b.Params()) pb.push_back(&p);
	for (size_t i = 0; i < pa.size(); ++i)
	{
		if (!TypeExprsIdentical(generics, pa[i]->Type(), pb[i]->Type()))
			return false;
		//v0.13.9 phase 4: the out-flag comparison arm retired with the
		//out mechanism (the & mark rides the type node compared above).
	}
	return true;
}

//The own type-parameter count of one contract side. Instantiation
//clones drop the own names (GenericMemberClone copies the signature
//only — a clone is not a generic declaration), so their count resolves
//through the record-owning template row; every other member owns its
//own table (empty for ordinary methods).
size_t OwnTypeParamCount(const GenericInstanceRegistry &generics,
	const SnFunction &f)
{
	if (!f.TypeParamNames().empty())
		return f.TypeParamNames().size();
	auto *pOwner = generics.RecordOwnerOfMember(&f);
	if (pOwner && pOwner->Kind() == NK_Function)
		return static_cast<const SnFunction*>(pOwner)
			->TypeParamNames().size();
	return 0;
}

//Full override identity (spec D-6): the value surface plus the own
//type-parameter table. A call site bound to the base record mints a
//method type-argument row the override must consume with the same
//shape — count included, even when the value surface never mentions a
//parameter (an unused own parameter still sizes the frame row).
bool SignaturesIdentical(const GenericInstanceRegistry &generics,
	const SnFunction &a, const SnFunction &b)
{
	if (!ValueSignaturesIdentical(generics, a, b))
		return false;
	return OwnTypeParamCount(generics, a) == OwnTypeParamCount(generics, b);
}

//Render a method signature for diagnostics; shared with the contracts,
//Object-protocol and static-namespace TUs (declaration in
//ModuleBuilderChecks.h).
std::string FormatSignature(const std::string &name, const SnFunction &f)
{
	std::string sig;
	//A static mismatch must not render identical to the instance
	//signature it is compared against.
	if (f.ContainFlags(NF_Static))
		sig += "static ";
	sig += name;
	//v0.13.20: the own type-parameter face renders between the name
	//and the parameter list — placeholder-typed value signatures are
	//otherwise indistinguishable in the diagnostics (a one-parameter
	//and a two-parameter method render the same "pick(class R)").
	//Instantiation clones render bare (their own names were dropped
	//with the rest of the declaration face at clone time).
	if (!f.TypeParamNames().empty())
	{
		sig += "<";
		bool firstName = true;
		for (auto &paramName : f.TypeParamNames())
		{
			if (!firstName)
				sig += ", ";
			firstName = false;
			sig += paramName;
		}
		sig += ">";
	}
	sig += "(";
	bool first = true;
	for (auto &param : f.Params())
	{
		if (!first)
			sig += ", ";
		first = false;
		sig += (param.Type() && param.Type()->Field())
			? param.Type()->Field()->ToString() : "?";
	}
	sig += "): ";
	sig += (f.ReturnType() && f.ReturnType()->Field())
		? f.ReturnType()->Field()->ToString() : "void";
	return sig;
}

} //namespace nlang
