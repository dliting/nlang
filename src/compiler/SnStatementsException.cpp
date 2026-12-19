/*-----------------------------------------------------------------------------
	SnStatementsException.cpp
	Exception-handling and deferred-action statement syntax nodes:
	try/catch/throw and the v0.13.23 defer statement. Split from
	SnStatementsFlow.cpp (2026-12-13 source-size guard split, zero
	behavior change).
-----------------------------------------------------------------------------*/

#include "SnStatements.h"
#include "SyntaxNodeVisitor.h"
#include <iosfwd>
#include <sstream>
#include <string>

namespace nlang
{

//SnCatchClause (Phase 9d; v0.13.23 alternative type list + when filter)

SnCatchClause::SnCatchClause(std::vector<SnFieldExpr*> types,
	const std::string& varName, SnStatement *pBody, SnExpression *pFilter,
	const ISourceLocation &loc) :
	Super_(s_Kind, FA_Public, s_DefaultFlags, loc), m_types(std::move(types)),
	m_sVarName(varName), m_pBody(pBody), m_pFilter(pFilter),
	m_upChildren(new ImmutableNodeList())
{
	NLANG_ASSERT(!m_types.empty());
	//Child order: the whole type table, then the body, then the filter —
	//the order every child-walking pass (visitor, resolver, emission
	//scans) relies on.
	for (auto *pType : m_types)
	{
		NLANG_ASSERT(pType);
		AddChild(pType);
	}
	if (m_pBody)
		AddChild(m_pBody);
	if (m_pFilter)
		AddChild(m_pFilter);
}

std::string SnCatchClause::ToString() const
{
	std::string types;
	for (auto *pType : m_types)
	{
		if (!types.empty())
			types += " | ";
		types += pType->ToString();
	}
	return "catch (" + types + " " + m_sVarName + ")" +
		(m_pFilter ? " when (" + m_pFilter->ToString() + ")" : "") + " " +
		(m_pBody ? m_pBody->ToString() : std::string("{}"));
}

bool SnCatchClause::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
{
	for (auto &pType : m_types)
	{
		if (pType == pOld)
		{
			ResetChild(pType, static_cast<SnFieldExpr *>(pNew));
			return true;
		}
	}
	if (m_pFilter == pOld)
	{
		ResetChild(m_pFilter, static_cast<SnExpression *>(pNew));
		return true;
	}
	return Super_::ReplaceChildNode(pOld, pNew);
}

void SnCatchClause::Accept(nlang::ISyntaxNodeVisitor& v)
{
	v.Visit(*this);
}

SnField *SnCatchClause::FindField(const std::string& sName) const
{
	return nullptr;
}

ImmutableNodeList *SnCatchClause::ChildrenPtr() const
{
	return m_upChildren.get();
}

//SnTryStmt (Phase 9d)

SnTryStmt::SnTryStmt(SnStatement *pTryBody,
	std::vector<SnCatchClause*> *pCatches, SnStatement *pFinallyBody,
	const ISourceLocation &loc) :
	Super_(s_Kind, loc), m_pTryBody(pTryBody), m_upCatches(pCatches),
	m_pFinallyBody(pFinallyBody)
{
	if (m_pTryBody)
		AddChild(m_pTryBody);
	if (m_upCatches) {
		for (auto* pCatch : *m_upCatches)
			AddChild(pCatch);
	}
	if (m_pFinallyBody)
		AddChild(m_pFinallyBody);
}

SnTryStmt::~SnTryStmt()
{
	//Catches are owned by the child list — no manual delete.
}

std::string SnTryStmt::ToString() const
{
	std::stringstream ss;
	ss << "try " << (m_pTryBody ? m_pTryBody->ToString() : std::string("{}"));
	if (m_upCatches) {
		for (auto* pCatch : *m_upCatches)
			ss << " " << pCatch->ToString();
	}
	if (m_pFinallyBody)
		ss << " finally " << m_pFinallyBody->ToString();
	ss << "\n";
	return ss.str();
}

SnField *SnTryStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

void SnTryStmt::Accept(nlang::ISyntaxNodeVisitor& v)
{
	v.Visit(*this);
}

//SnThrowStmt (Phase 9d)

SnThrowStmt::SnThrowStmt(SnExpression *pExpr, const ISourceLocation &loc) :
	Super_(s_Kind, loc), m_pExpr(pExpr)
{
	if (m_pExpr)
		AddChild(m_pExpr);
}

std::string SnThrowStmt::ToString() const
{
	if (m_pExpr)
		return "throw " + m_pExpr->ToString() + ";";
	return "throw;";
}

SnField *SnThrowStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

void SnThrowStmt::Accept(nlang::ISyntaxNodeVisitor& v)
{
	v.Visit(*this);
}

//SnDeferStmt (v0.13.23)

SnDeferStmt::SnDeferStmt(SnExpression *pCall, const ISourceLocation &loc) :
	Super_(s_Kind, loc), m_pCall(pCall)
{
	NLANG_ASSERT(m_pCall);
	AddChild(m_pCall);
}

std::string SnDeferStmt::ToString() const
{
	return "defer " + m_pCall->ToString() + ";";
}

SnField *SnDeferStmt::FindField(const std::string& sName) const
{
	return nullptr;
}

void SnDeferStmt::Accept(nlang::ISyntaxNodeVisitor& v)
{
	v.Visit(*this);
}

bool SnDeferStmt::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
{
	if (m_pCall == pOld)
	{
		ResetChild(m_pCall, static_cast<SnExpression *>(pNew));
		return true;
	}
	return Super_::ReplaceChildNode(pOld, pNew);
}

} //namespace nlang
