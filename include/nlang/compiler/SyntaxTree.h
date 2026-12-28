/*-----------------------------------------------------------------------------
	ncomp/intf/SyntaxTree.h
	This file define the interface of an nlang abstract syntax tree.
-----------------------------------------------------------------------------*/

#pragma once
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnTypes.h"
#include <map>
#include <memory>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

class BuildEnvironment;

//The abstract syntax tree for nlang compilation.
class NLANG_COMPILER_API SyntaxTree : CopyDisabled
{
	friend class ImportedNodeBuilder;
	typedef std::map<const RuntimeNode*, SyntaxNode*> NodeRegistry;
public:
	SyntaxTree();

	~SyntaxTree();

	//Get the root namespace.
	SnNamespace *Root() const
	{
		return m_pRoot.get();
	}

	//Get node a by meta node.
	SyntaxNode *FindNode(const RuntimeNode &rtti) const
	{
		auto it = m_upNodeMap->find(&rtti);
		return it == m_upNodeMap->cend() ? 0 : it->second;
	}

	//Get the cast node type by a meta field.
	template<class FIELD_T>
	FIELD_T *FindNodeT(const RuntimeNode &rtti) const
	{
		SyntaxNode *pNode = FindNode(rtti);
		NLANG_ASSERT(dynamic_cast<FIELD_T*>(pNode));
		return static_cast<FIELD_T*>(pNode);
	}

	void RegNode(const RuntimeNode &rtti, SyntaxNode &node)
	{
		NLANG_ASSERT(m_upNodeMap->find(&rtti) == m_upNodeMap->cend());
		m_upNodeMap->emplace(std::make_pair(&rtti, &node));
	}
	
	//Destroy all nodes.
	void Clear();

	//Rebuild the tree from existing runtime information.
	void BuildFromRuntime(BuildEnvironment &);

	//Print the tree nodes.
	void Print(std::ostream &os);

	//v0.16.29 de-singleton (design docs/dev/ast_desingleton_v01629_design.md
	//§1.3): the process-level non-owning "current tree" slot the runtime
	//reverse lookups resolve through. Debug: an empty slot is a misuse
	//and the assert names the contract (a mirror reverse lookup needs a
	//live builder or a primed guard scope). Release: an empty slot
	//returns a process-level read-only empty tree — FindNode misses
	//answer null and Root() is null, the same answers the pre-v0.16.29
	//cleared singleton gave, so empty-slot call sites behave
	//identically (design: 空槽点行为零变化).
	static SyntaxTree& Current();

	static SyntaxTree s_Instance;
private:
	friend class CurrentTreeGuard;
	static SyntaxTree *s_pCurrent;
	//Build type name references of existing nodes.
	void CreateNodesFromRuntime();
	void ResolveNamesFromRuntime(BuildEnvironment &env);
	//The tree root is owned by the tree (v0.16.27 smart-pointer
	//conversion, design docs/dev/smart_pointer_conversion_design.md
	//pattern A); every reader borrows it as a raw pointer.
	std::unique_ptr<SnNamespace> m_pRoot;
	std::unique_ptr<NodeRegistry> m_upNodeMap;
};

//v0.16.29: RAII owner of the current-tree slot. Construction installs
//tree (saving the previous slot value); destruction (Debug) asserts
//the slot still holds this guard's tree — the detector for the two
//slot preconditions (destruction stack order, mirror-resolution work
//ownership; design §1.3) — then restores the saved value. House naming
//follows the SynthTreeGuard family.
class NLANG_COMPILER_API CurrentTreeGuard : CopyDisabled
{
public:
	explicit CurrentTreeGuard(SyntaxTree &tree)
		: m_pTree(&tree), m_pSaved(SyntaxTree::s_pCurrent)
	{
		SyntaxTree::s_pCurrent = &tree;
	}

	~CurrentTreeGuard()
	{
		NLANG_ASSERT(SyntaxTree::s_pCurrent == m_pTree
			&& "current-tree slot no longer holds this guard's tree: "
			"guards must be destroyed in reverse construction order "
			"(destruction stack order; design §1.3 preconditions)");
		SyntaxTree::s_pCurrent = m_pSaved;
	}
private:
	SyntaxTree *m_pTree;
	SyntaxTree *m_pSaved;
};

//Get the global syntax tree instance.
inline SyntaxTree &TheAST()
{
	return SyntaxTree::s_Instance;
}

} //namespace nlang
