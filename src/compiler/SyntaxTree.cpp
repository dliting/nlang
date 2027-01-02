/*-----------------------------------------------------------------------------
	ncomp/intf/SyntaxTree.cpp
	This file define the implementation of an nlang abstract syntax tree.
-----------------------------------------------------------------------------*/

#include "SyntaxTree.h"
#include "SnTypes.h"
#include "Utils.h"
#include "BuildEnvironment.h"
#include "builder/ImportedNodeBuilder.hpp"
#include "builder/ExprResolver.h"
#include <nlang/runtime/StackDump.h>

namespace nlang
{

SyntaxTree *SyntaxTree::s_pCurrent = nullptr;

SyntaxTree &SyntaxTree::Current()
{
	NLANG_ASSERT(s_pCurrent && "no current syntax tree: a mirror "
		"reverse lookup needs a live builder or a primed guard scope "
		"(design §1.3)");
	//Release fallback: one process-level read-only empty tree. It is
	//never cleared and never primed; FindNode misses return null and
	//Root() is null — an empty-slot call site gets the same answers
	//the pre-v0.16.29 cleared singleton gave.
	static SyntaxTree s_Empty;
	return s_pCurrent ? *s_pCurrent : s_Empty;
}

SyntaxTree::SyntaxTree() :
	m_upNodeMap(new NodeRegistry())
{
}

SyntaxTree::~SyntaxTree()
{
	// v0.16.29: trees are owned (the builder's unique_ptr; a test's
	// local or member tree) and die by RAII; Clear() remains the
	// between-builds reset a reused builder runs. The map goes first
	// while the root still lives, mirroring Clear()'s teardown order.
	if (m_pRoot)
		m_upNodeMap->clear();
	m_pRoot.reset();
}

void SyntaxTree::Print(std::ostream &os)
{
	if (!m_pRoot)
		return;
	m_pRoot->Dump(os);
}

void SyntaxTree::BuildFromRuntime(BuildEnvironment &env)
{
	CreateNodesFromRuntime();
	ResolveNamesFromRuntime(env);
}

void SyntaxTree::Clear()
{
	m_pRoot.reset();
	m_upNodeMap->clear();
}

void SyntaxTree::CreateNodesFromRuntime()
{

	NLANG_ASSERT(m_pRoot == nullptr);
	//Build type information except type name references from imported node.
	ImportedNodeBuilder builder(*this);
	RuntimeNodeVisitor<ImportedNodeBuilder> visitor(builder);
	Runtime::GlobalNamespace().Accept(visitor);
}

void SyntaxTree::ResolveNamesFromRuntime(BuildEnvironment &env)
{
	ExprResolver resolver(env);
	for (auto pair : *m_upNodeMap)
	{
		auto pNode = pair.second;
		if (pNode->Kind() != NK_NameExpr)
			continue;
		NLANG_ASSERT(!pNode->IsResolved() && pNode->IsImported());
		auto pNameExpr = static_cast<SnNameExpr*>(pNode);
		NLANG_ASSERT(pNameExpr->ImportedField());
		SyntaxNode *pType = FindNode(*pNameExpr->ImportedField());
		NLANG_ASSERT(pType && pType->IsField());
		resolver.ResolveFieldExprAs(*pNameExpr, static_cast<SnField*>(pType));
	}
}

} //namespace nlang