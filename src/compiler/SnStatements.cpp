/*-----------------------------------------------------------------------------
	ncomp/intf/SnStatements.cpp
	This file define the implementation of statement syntax nodes in an nlang 
AST.
-----------------------------------------------------------------------------*/

#include "SnStatements.h"
#include <iosfwd>
#include <sstream>
#include <iostream>
#include "SyntaxNodeVisitor.h"
#include <nlang/runtime/StackDump.h>

namespace nlang
{

SnStatement::SnStatement(NodeKind k, const ISourceLocation& loc) :
	Super_(k, FA_Public, NF_Statement, loc),
	m_upChildren(new ImmutableNodeList())
{
}

SnStatement::~SnStatement()
{
	// m_upChildren is now unique_ptr - auto-deleted
}

ImmutableNodeList * SnStatement::ChildrenPtr() const
{
	return m_upChildren.get();
}

SnParagraph::SnParagraph(UniquePtrList<SnStatement> upStmts,
	const ISourceLocation& loc) :
	Super_(s_Kind, loc),
	m_upStatements(CreateChildNodes(upStmts, this))
{
}

SnParagraph::~SnParagraph()
{
	//v0.16.27: nothing to release. Every SnLocalVar descriptor is owned
	//by its declaring statement (LocalDecl::pNode, SnForeachStmt and
	//SnCatchClause m_pVarLocal — all unique_ptr anchors); m_Locals only
	//borrows the pointers for name lookup. The old NK_FormalParam sweep
	//deleted whatever was still resident in the map and leaked every
	//descriptor a swap window had already erased (the loop heads); anchor
	//ownership frees both cases exactly once, with the statement.
}

std::string SnParagraph::ToString() const
{
	return "!Paragraph";
}

void SnParagraph::Accept(nlang::ISyntaxNodeVisitor& v)
{
	v.Visit(*this);
}

SnField * SnParagraph::FindField(const std::string& sName) const
{
	//Search in local variables first, then delegate to parent.
	SnField *pLocal = FindLocal(sName);
	if (pLocal)
		return pLocal;
	//Delegate to parent's FindField
	auto pParent = Parent();
	if (pParent)
		return pParent->FindField(sName);
	return nullptr;
}

bool SnParagraph::AddLocal(const std::string &sName, SnField *pField)
{
	NLANG_ASSERT(pField);
	auto it = m_Locals.find(sName);
	if (it != m_Locals.end())
		return false;  //duplicate
	m_Locals[sName] = pField;
	//Do NOT call pField->Parent(this) — SnLocalVar is a lightweight
	//descriptor that must not be added as a child of this Paragraph.
	//Unlike regular AST nodes, SnLocalVar only exists in the m_Locals
	//lookup table and does not participate in the child list.
	return true;
}

SnField *SnParagraph::FindLocal(const std::string &sName) const
{
	auto it = m_Locals.find(sName);
	if (it != m_Locals.end())
		return it->second;
	return nullptr;
}

//0.13.10 Task 9 (loop-scoped heads): see SnStatements.h — the resolver
//swaps a head descriptor in ahead of the loop's subtree and restores
//the displaced binding (or erases the name) once the subtree resolves.
SnField *SnParagraph::SwapLocal(const std::string &sName, SnField *pField)
{
	NLANG_ASSERT(pField);
	SnField *pPrevious = nullptr;
	auto it = m_Locals.find(sName);
	if (it != m_Locals.end())
		pPrevious = it->second;
	m_Locals[sName] = pField;
	return pPrevious;
}

void SnParagraph::RestoreLocal(const std::string &sName, SnField *pPrevious)
{
	if (pPrevious)
		m_Locals[sName] = pPrevious;
	else
		m_Locals.erase(sName);
}

SnReturnStmt::SnReturnStmt(SnExpression* pResult, const ISourceLocation& loc) :
	Super_(s_Kind, loc), m_pResult(pResult)
{
	if (m_pResult)
		AddChild(m_pResult);
}

std::string SnReturnStmt::ToString() const
{
	if (!m_pResult)
		return "return;\n";
	return "return " + m_pResult->ToString() + ";\n";
}

void SnReturnStmt::Accept(nlang::ISyntaxNodeVisitor& v)
{
	v.Visit(*this);
}

SnField * SnReturnStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

SnInvokeStmt::SnInvokeStmt(SnMemberExpr* pExpr, const ISourceLocation& loc) :
	Super_(s_Kind, loc), m_pExpr(pExpr)
{
	NLANG_ASSERT(m_pExpr);
	pExpr->Checker(&SnMemberExpr::InvokeExprChecker());
	AddChild(m_pExpr);
}

SnInvokeStmt::SnInvokeStmt(SnInvokeExpr *pExpr, const ISourceLocation& loc) :
	Super_(s_Kind, loc), m_pExpr(pExpr)
{
	NLANG_ASSERT(m_pExpr);
	AddChild(m_pExpr);
}
//v0.13.14 (T6): the generic-receiver statement arm — no invoke-shape
//checker: the node either rewrites to an invoke (the generic-call
//pre-pass) or resolves as a discarded construction.
SnInvokeStmt::SnInvokeStmt(SnNewExpr *pExpr, const ISourceLocation& loc) :
	Super_(s_Kind, loc), m_pExpr(pExpr)
{
	NLANG_ASSERT(m_pExpr);
	AddChild(m_pExpr);
}

std::string SnInvokeStmt::ToString() const
{
	if (m_pExpr)
		return m_pExpr->ToString() + ";\n";
	return "";
}

void SnInvokeStmt::Accept(nlang::ISyntaxNodeVisitor& v)
{
	v.Visit(*this);
}

SnField * SnInvokeStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

//SnLocalDeclStmt

//v0.12.6: the two legacy ctors delegate to the flags ctor — the child
//registration (init exprs, ctor args, array sizes) lives in one place.
SnLocalDeclStmt::SnLocalDeclStmt(SnFieldExpr *pType,
	std::vector<LocalDecl> *pDecls, const ISourceLocation &loc) :
	SnLocalDeclStmt(pType, pDecls, NF_NONE, loc)
{
}

//Phase 9a: const local variant.
SnLocalDeclStmt::SnLocalDeclStmt(SnFieldExpr *pType,
	std::vector<LocalDecl> *pDecls, bool isConst,
	const ISourceLocation &loc) :
	SnLocalDeclStmt(pType, pDecls, isConst ? NF_Const : NF_NONE, loc)
{
}

SnLocalDeclStmt::SnLocalDeclStmt(SnFieldExpr *pType,
	std::vector<LocalDecl> *pDecls, NodeBits nodeFlags,
	const ISourceLocation &loc) :
	Super_(s_Kind, loc), m_pType(pType), m_upDecls(pDecls),
	m_nodeFlags(nodeFlags)
{
	NLANG_ASSERT(m_pType);
	AddChild(m_pType);
	//Phase 13 Step 0.5 container unification: init expressions are
	//regular children. Ownership lives with the children list until the
	//resolver's decomposition detaches them into SnAssignStmts
	//(SyntaxNode::DetachChild); if resolution never runs, the base
	//destructor still frees them through the list.
	for (auto &decl : *m_upDecls)
		if (decl.pInitExpr)
			AddChild(decl.pInitExpr);
	//0.9.0: ctor args of `T name(args)` follow the same dual-storage
	//model — children until the resolver detaches them into the
	//synthesized SnNewExpr. The pArraySize slot of `T name[n]` does too.
	for (auto &decl : *m_upDecls)
		if (decl.pCtorArgs)
			for (auto *pArg : *decl.pCtorArgs)
				AddChild(pArg);
	for (auto &decl : *m_upDecls)
		if (decl.pArraySize)
			AddChild(decl.pArraySize);
}

SnLocalDeclStmt::~SnLocalDeclStmt()
{
	//v0.16.27: mirrors the resolver's own delete-and-null
	//(StatementResolverDeclCtor) for the paths resolution never
	//reaches — a parse-abort discard through the grammar destructors
	//or a tree teardown before resolution. The argument nodes
	//themselves are children (freed by the base dtor); only the raw
	//list shell needs this sweep, and the null-out keeps a later
	//destruction from ever seeing a dangling pointer.
	for (auto &decl : *m_upDecls)
	{
		delete decl.pCtorArgs;
		decl.pCtorArgs = nullptr;
	}
}

std::string SnLocalDeclStmt::ToString() const
{
	std::stringstream ss;
	ss << m_pType->ToString() << " ";
	for (size_t i = 0; i < Decls().size(); ++i)
	{
		if (i > 0)
			ss << ", ";
		ss << Decls()[i].name;
		if (Decls()[i].pInitExpr)
			ss << " = " << Decls()[i].pInitExpr->ToString();
	}
	ss << ";\n";
	return ss.str();
}

void SnLocalDeclStmt::Accept(nlang::ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

SnField *SnLocalDeclStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

bool SnLocalDeclStmt::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
{
	if (m_pType == pOld)
	{
		ResetChild(m_pType, static_cast<SnFieldExpr *>(pNew));
		return true;
	}
	//Init slots share the dual-storage invariant after the container
	//unification; keep every typed slot in sync on splice.
	for (auto &decl : *m_upDecls)
	{
		if (decl.pInitExpr == pOld)
		{
			ResetChild(decl.pInitExpr, static_cast<SnExpression *>(pNew));
			return true;
		}
		//0.9.0: the array-size slot is dual-storage too.
		if (decl.pArraySize == pOld)
		{
			ResetChild(decl.pArraySize,
				static_cast<SnExpression *>(pNew));
			return true;
		}
		//0.9.0: ctor-arg slots are dual-storage too.
		if (decl.pCtorArgs)
		{
			for (auto *&rpArg : *decl.pCtorArgs)
			{
				if (rpArg == pOld)
				{
					ResetChild(rpArg,
						static_cast<SnExpression *>(pNew));
					return true;
				}
			}
		}
	}
	return Super_::ReplaceChildNode(pOld, pNew);
}

//SnAssignStmt

SnAssignStmt::SnAssignStmt(SnExpression *pLeft, SnExpression *pRight,
	const ISourceLocation &loc) :
	Super_(s_Kind, loc), m_pLeft(pLeft), m_pRight(pRight)
{
	NLANG_ASSERT(m_pLeft);
	NLANG_ASSERT(m_pRight);
	AddChild(m_pLeft);
	AddChild(m_pRight);
}

std::string SnAssignStmt::ToString() const
{
	return m_pLeft->ToString() + " = " + m_pRight->ToString() + ";\n";
}

void SnAssignStmt::Accept(nlang::ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

SnField *SnAssignStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

//SnCompoundAssignStmt

SnCompoundAssignStmt::SnCompoundAssignStmt(SnBinaryExpr::Operator op,
	SnExpression *pLeft, SnExpression *pRight,
	const ISourceLocation &loc) :
	Super_(s_Kind, loc), m_op(op), m_pLeft(pLeft), m_pRight(pRight)
{
	NLANG_ASSERT(m_pLeft);
	NLANG_ASSERT(m_pRight);
	AddChild(m_pLeft);
	AddChild(m_pRight);
}

std::string SnCompoundAssignStmt::ToString() const
{
	const char* opStr = "+=";
	switch (m_op) {
	case SnBinaryExpr::OP_Sub: opStr = "-="; break;
	case SnBinaryExpr::OP_Mul: opStr = "*="; break;
	case SnBinaryExpr::OP_Div: opStr = "/="; break;
	case SnBinaryExpr::OP_Mod: opStr = "%="; break;
	default: break;
	}
	return m_pLeft->ToString() + " " + opStr + " " + m_pRight->ToString() + ";\n";
}

void SnCompoundAssignStmt::Accept(nlang::ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

SnField *SnCompoundAssignStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

//SnAssertStmt

SnAssertStmt::SnAssertStmt(SnExpression *pCond, const ISourceLocation &loc, Mode mode) :
	Super_(s_Kind, loc), m_mode(mode), m_pCond(pCond)
{
	NLANG_ASSERT(m_pCond);
	AddChild(m_pCond);
}

std::string SnAssertStmt::ToString() const
{
	if (IsVerification()) {
		const char *name = m_mode == Mode::Requires ? "@requires" :
			m_mode == Mode::Invariant ? "@invariant" :
            m_mode == Mode::Decreases ? "@decreases" :
            m_mode == Mode::Ensures ? "@ensures" : "@assert";
		return std::string(name) + "(" + m_pCond->ToString() +
			(m_mode == Mode::Verify ? ");\n" : ")\n");
	}
	return "NLANG_ASSERT(" + m_pCond->ToString() + ");\n";
}

void SnAssertStmt::Accept(nlang::ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

SnField *SnAssertStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

//SnSubscriptAssignStmt

SnSubscriptAssignStmt::SnSubscriptAssignStmt(SnExpression *pArray,
	SnExpression *pIndex, SnExpression *pValue, const ISourceLocation &loc) :
	Super_(s_Kind, loc), m_pArray(pArray), m_pValue(pValue)
{
	NLANG_ASSERT(m_pArray);
	NLANG_ASSERT(pIndex);
	NLANG_ASSERT(m_pValue);
	AddChild(m_pArray);
	m_pIndices.push_back(pIndex);
	AddChild(pIndex);
	AddChild(m_pValue);
}

SnSubscriptAssignStmt::SnSubscriptAssignStmt(SnExpression *pArray,
	UniquePtrList<SnExpression> upIndices, SnExpression *pValue,
	const ISourceLocation &loc) :
	Super_(s_Kind, loc), m_pArray(pArray), m_pValue(pValue)
{
	NLANG_ASSERT(m_pArray);
	NLANG_ASSERT(m_pValue);
	AddChild(m_pArray);
	for (auto *pIndex : upIndices)
	{
		NLANG_ASSERT(pIndex);
		m_pIndices.push_back(pIndex);
		AddChild(pIndex);
	}
	//Ownership transferred to this node's children — release the
	//source list so it does not double-delete at scope exit.
	upIndices.Release();
	NLANG_ASSERT(!m_pIndices.empty());
	AddChild(m_pValue);
}

std::string SnSubscriptAssignStmt::ToString() const
{
	std::string indices;
	for (size_t i = 0; i < m_pIndices.size(); ++i)
	{
		if (i) indices += ", ";
		indices += m_pIndices[i]->ToString();
	}
	return m_pArray->ToString() + "[" + indices + "] = " +
		m_pValue->ToString() + ";\n";
}

void SnSubscriptAssignStmt::Accept(nlang::ISyntaxNodeVisitor& v)
{
	v.Visit(*this);
}

SnField *SnSubscriptAssignStmt::FindField(const std::string& sName) const
{
	return nullptr;
}


//SnSuperCallStmt (Phase 9d-2)

SnSuperCallStmt::SnSuperCallStmt(const PtrList<SnExpression>& args,
	const ISourceLocation &loc) :
	Super_(s_Kind, loc), m_upArgs(new SnExpressionList(this)),
	m_pCtorFunction(nullptr)
{
	//push_back goes through Node::AddChild, so the statement owns the
	//arguments and Args() stays a live view over them.
	for (auto* pArg : args)
		m_upArgs->push_back(pArg);
}

std::string SnSuperCallStmt::ToString() const
{
	std::stringstream ss;
	ss << "super(";
	bool first = true;
	for (auto &arg : Args()) {
		if (!first) ss << ", ";
		first = false;
		ss << arg.ToString();
	}
	ss << ");";
	return ss.str();
}

SnField *SnSuperCallStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

void SnSuperCallStmt::Accept(nlang::ISyntaxNodeVisitor& v)
{
	v.Visit(*this);
}

}