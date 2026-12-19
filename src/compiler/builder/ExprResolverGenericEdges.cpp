/*---
    ExprResolverGenericEdges.cpp — instantiation-edge substitution: the
    superclass shell refresh and the implements-edge re-creation against
    a creation's concrete arguments. Split from
    ExprResolverGenericInstantiation.cpp (source-size guard; the file
    holds the creation machinery, this one the edge substitution family).
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include <vector>

namespace nlang
{

//One implements-edge type argument, substituted against the creation's
//argument vector (contract on the declaration in ExprResolver.h).
//v0.13.20: index-keyed WITHOUT the window-identity check the
//BindSubstitutedLeaf family carries — scope-shaped safe: edge type
//expressions sit in the class/interface HEAD, outside every method's
//own-type-parameter scope (a method's parameters never reach the
//implements/superclass list or the constraint targets these are
//consumed for), so only owner-own placeholders can arrive here.
SnField* ExprResolveAccessor::SubstitutedEdgeTypeArg(SnField* pArg,
	const std::vector<SnField*>& typeArgs)
{
	auto& generics = m_Env.Registry().DeclaredGenerics();
	if (generics.IsPlaceholder(pArg))
		return typeArgs[generics.PlaceholderIndex(pArg)];
	//A nested instantiation whose arguments embed placeholders
	//(`Wrapper<Box<X>>` as an edge argument): re-create it substituted —
	//the same registry channels the use-site resolution reaches, so
	//both paths land on one canonical node.
	if (pArg->Kind() == NK_InterfaceDecl)
	{
		auto* pNested = static_cast<SnInterfaceDecl*>(pArg);
		auto* pNestedTmpl = generics.InstanceOfInterface(pNested);
		if (!pNestedTmpl)
			return pArg;
		std::vector<SnField*> nestedArgs;
		nestedArgs.reserve(pNested->GenericTypeArgs().size());
		for (auto* pNestedArg : pNested->GenericTypeArgs())
			nestedArgs.push_back(
				SubstitutedEdgeTypeArg(pNestedArg, typeArgs));
		if (auto* pCreated = GetDeclaredGenericInterfaceDecl(
				*pNestedTmpl, nestedArgs, nullptr))
			return pCreated;
		return pArg;
	}
	if (pArg->Kind() == NK_ClassDecl)
	{
		auto* pNested = static_cast<SnClassDecl*>(pArg);
		auto* pNestedTmpl = generics.InstanceOf(pNested);
		if (!pNestedTmpl)
			return pArg;
		std::vector<SnField*> nestedArgs;
		nestedArgs.reserve(pNested->GenericTypeArgs().size());
		for (auto* pNestedArg : pNested->GenericTypeArgs())
			nestedArgs.push_back(
				SubstitutedEdgeTypeArg(pNestedArg, typeArgs));
		if (auto* pCreated = GetDeclaredGenericClassDecl(
				*pNestedTmpl, nestedArgs, nullptr))
			return pCreated;
		return pArg;
	}
	return pArg;
}

//The creation's implements-edge substitution (contract on the declaration
//in ExprResolver.h).
void ExprResolveAccessor::FillInstanceImplementsEdges(SnClassDecl& tmpl,
	const std::vector<SnField*>& typeArgs, SnClassDecl& inst)
{
	auto& generics = m_Env.Registry().DeclaredGenerics();
	for (auto* pEdge : tmpl.ImplementsList())
	{
		if (!pEdge->IsGenericInstantiation())
		{
			//Bare interface: module-global node, shared directly.
			inst.AddImplements(pEdge);
			continue;
		}
		auto* pEdgeTmpl = generics.InstanceOfInterface(pEdge);
		if (!pEdgeTmpl)
		{
			//Defensive: an unresolved edge cannot be substituted —
			//share it and let the template's own contract check speak.
			inst.AddImplements(pEdge);
			continue;
		}
		std::vector<SnField*> substitutedArgs;
		substitutedArgs.reserve(pEdge->GenericTypeArgs().size());
		for (auto* pArg : pEdge->GenericTypeArgs())
			substitutedArgs.push_back(
				SubstitutedEdgeTypeArg(pArg, typeArgs));
		if (auto* pSubstituted = GetDeclaredGenericInterfaceDecl(
				*pEdgeTmpl, substitutedArgs, nullptr))
			inst.AddImplements(pSubstituted);
	}
}

} //namespace nlang
