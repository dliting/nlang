/*-----------------------------------------------------------------------------
	SnExpressionsDefault.cpp
	The default(T) zero-value expression's node methods (v0.13.20
	Task 10, spec D-9). Own TU per the source-size guard — the Values
	TU sits at the cap.
-----------------------------------------------------------------------------*/

#include "SnExpressions.h"
#include "SyntaxNodeVisitor.h"
#include <sstream>

namespace nlang
{

SnDefaultExpr::SnDefaultExpr(SnFieldExpr *pType,
	const ISourceLocation &loc)
	: Super_(s_Kind, loc), m_pType(pType)
{
	NLANG_ASSERT(pType);
	AddChild(m_pType);
}

void SnDefaultExpr::SetResolved(SnField *pTarget)
{
	m_pResolved = pTarget;
	AddFlags(NF_Resolved);
}

bool SnDefaultExpr::IsDataExpr() const
{
	return true;
}

void SnDefaultExpr::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

std::string SnDefaultExpr::ToString() const
{
	std::stringstream ss;
	ss << "default<";
	if (m_pResolved) ss << m_pResolved->ToString();
	else if (m_pType) ss << m_pType->ToString();
	else ss << "<null>";
	ss << ">";
	return std::move(ss.str());
}

} //namespace nlang
