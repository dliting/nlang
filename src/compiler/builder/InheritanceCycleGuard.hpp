/*--- InheritanceCycleGuard.hpp — the shared graph utilities of the
    inheritance-cycle refusal: the instantiation-reference edges, the
    cycle reporter, and the binding-time reachability guard. One
    predicate, two consumers — the base binding (BindSuperclassIfClass)
    refuses an edge before it materializes; the post-resolution check
    (ModuleBuilder::CheckClassCircularInheritance) re-verifies the same
    graph as a backstop. ---*/

#ifndef NLANG_INHERITANCE_CYCLE_GUARD_HPP
#define NLANG_INHERITANCE_CYCLE_GUARD_HPP

#include "BuildEnvironment.h"
#include "ModuleRegistry.h"
#include "SnMisc.h"
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace nlang
{

//One instantiation node's template-reference edges: its template plus,
//recursively, the templates its arguments name. Placeholders and
//non-class leaves name no template; interface instantiations never
//join a superclass chain.
inline void CollectInstantiationRefs(BuildEnvironment &env,
	SnClassDecl *pInst, std::vector<SnClassDecl*> &refs)
{
	auto &generics = env.Registry().DeclaredGenerics();
	if (auto *pTmpl = generics.InstanceOf(pInst))
		refs.push_back(pTmpl);
	for (auto *pArg : pInst->GenericTypeArgs())
	{
		//Placeholders and non-class leaves name no template; interface
		//instantiations never join a superclass chain.
		if (pArg->Kind() != NK_ClassDecl)
			continue;
		auto *pArgClass = static_cast<SnClassDecl*>(pArg);
		if (pArgClass->IsGenericInstantiation())
			CollectInstantiationRefs(env, pArgClass, refs);
	}
}

//Shared cycle reporter: renders the tail of a DFS path starting at the
//repeated node ("A -> B -> A").
template <typename T>
inline std::string FormatCycleText(const std::vector<T*> &path, T *pRepeat)
{
	std::string cycle;
	bool found = false;
	for (auto *p : path) {
		if (p == pRepeat) found = true;
		if (found) {
			if (!cycle.empty()) cycle += " -> ";
			cycle += p->Name();
		}
	}
	return cycle;
}

//The binding guard's path renders through the template layer: an
//instantiation folds to its template row (every shell shares the
//template's name anyway) and consecutive duplicates collapse, so the
//three mutual shapes all report "A -> B -> A" and the single form
//"Wrap -> Wrap" — one stable text per family, not a node dump.
inline std::string FoldCyclePathToTemplates(BuildEnvironment &env,
	const std::vector<SnClassDecl*> &path)
{
	auto &generics = env.Registry().DeclaredGenerics();
	std::string cycle;
	const SnClassDecl *pPrev = nullptr;
	auto append = [&](const SnClassDecl *pNode)
	{
		if (pNode == pPrev)
			return;
		pPrev = pNode;
		if (!cycle.empty()) cycle += " -> ";
		cycle += pNode->Name();
	};
	for (auto *pNode : path)
	{
		if (pNode->IsGenericInstantiation())
		{
			if (auto *pTmpl = generics.InstanceOf(pNode))
			{
				append(pTmpl);
				continue;
			}
		}
		append(pNode);
	}
	return cycle;
}

//v0.13.15: the binding-time guard of one superclass edge. Binding sn's
//base to pCandidate closes a cycle exactly when sn is reachable from
//pCandidate over the class graph — superclass links plus the
// instantiation-reference edges above. On refusal pathOut carries the
//cycle in chain order starting and ending at sn ([sn, candidate, ...,
//sn]) for the shared reporter. The DFS's visited set bounds the walk
//over the finite node set, so the guard itself is termination-safe on
//any input graph.
inline bool BaseEdgeClosesCycle(BuildEnvironment &env, SnClassDecl &sn,
	SnClassDecl *pCandidate, std::vector<SnClassDecl*> &pathOut)
{
	if (!pCandidate)
		return false;
	pathOut.push_back(&sn);
	if (pCandidate == &sn)
	{
		pathOut.push_back(&sn);
		return true;
	}
	std::unordered_set<SnClassDecl*> visited;
	std::function<bool(SnClassDecl*)> dfs = [&](SnClassDecl *node) -> bool {
		if (node == &sn)
			return true;
		if (!visited.insert(node).second)
			return false;
		pathOut.push_back(node);
		if (auto *pSuper = node->SuperClass())
		{
			if (dfs(pSuper))
				return true;
		}
		if (node->IsGenericInstantiation())
		{
			std::vector<SnClassDecl*> refs;
			CollectInstantiationRefs(env, node, refs);
			for (auto *pRef : refs)
			{
				if (pRef && dfs(pRef))
					return true;
			}
		}
		pathOut.pop_back();
		return false;
	};
	if (dfs(pCandidate))
	{
		pathOut.push_back(&sn);
		return true;
	}
	pathOut.clear();
	return false;
}

} //namespace nlang

#endif //NLANG_INHERITANCE_CYCLE_GUARD_HPP
