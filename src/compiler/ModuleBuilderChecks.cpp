/*-----------------------------------------------------------------------------
	ModuleBuilderChecks.cpp
	Post-resolution validation (circular struct/class checks) of
	ModuleBuilder.
	Split from ModuleBuilder.cpp (2026-09-27 maintainability refactor,
	zero behavior change). Method-contract (override-signature/
	interface) checks split to ModuleBuilderMethodContracts.cpp
	(2026-10-17, zero behavior change).
-----------------------------------------------------------------------------*/

#include "ModuleBuilder.h"
#include "ModuleBuilderChecks.h"
#include "SyntaxTree.h"
#include "ModuleRegistry.h"
#include "builder/InheritanceCycleGuard.hpp"
#include <functional>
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
	sig += name + "(";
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
