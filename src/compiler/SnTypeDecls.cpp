/*-----------------------------------------------------------------------------
	SnTypeDecls.cpp
	Type-declaration syntax nodes: enum members and decls, struct fields
	and decls. Split from SnMisc.cpp (2026-09-27 maintainability refactor,
	zero behavior change); class and interface declarations moved to
	SnClassDecls.cpp (2026-12-08 generic-constraints Task 1, size-guard
	split, zero behavior change).
-----------------------------------------------------------------------------*/

#include "SnMisc.h"
#include "SyntaxNodeVisitor.h"
#include "BuildEnvironment.h"
#include <nlang/compiler/SnTypes.h>
#include <nlang/runtime/StackDump.h>
#include <set>
#include <vector>

namespace nlang
{
//--- SnEnumMember ---

SnEnumMember::SnEnumMember(std::string *pName, SnExpression *pValue,
	const ISourceLocation &loc) :
	Super_(s_Kind, FA_Public, s_DefaultFlags, pName, loc),
	m_pValueExpr(pValue), m_value(0),
	m_upChildren(new ImmutableNodeList())
{
	if (m_pValueExpr)
		AddChild(m_pValueExpr);
}

SnEnumMember::~SnEnumMember()
{
}

SnField *SnEnumMember::EvalDataType() const
{
	return SnBuiltinDataType::InstanceOf(NK_Int32);
}

SnField *SnEnumMember::FindField(const std::string&) const
{
	return nullptr;
}

void SnEnumMember::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

std::string SnEnumMember::ToString() const
{
	return Name() + " = " + std::to_string(m_value);
}

ImmutableNodeList *SnEnumMember::ChildrenPtr() const
{
	return m_upChildren.get();
}

//--- SnEnumDecl ---

SnEnumDecl::SnEnumDecl(std::string *pName, UniquePtrList<SnEnumMember> upMembers,
	UniquePtrList<SnFunction> upMethods, const ISourceLocation &loc) :
	Super_(s_Kind, FA_Public, s_DefaultFlags, pName, loc),
	m_upMembers(CreateChildList<MemberList>(upMembers, this)),
	m_upMethods(CreateChildList<MethodList>(upMethods, this))
{
}

SnEnumDecl::~SnEnumDecl()
{
}

SnField *SnEnumDecl::EvalDataType() const
{
	return SnBuiltinDataType::InstanceOf(NK_Int32);
}

SnField *SnEnumDecl::FindField(const std::string& sName) const
{
	//Members first, then methods: "Color.Red" is a member lookup while
	//"color.rank()" resolves the method through the same entry point.
	SnField *pMember = m_upMembers->find(sName);
	return pMember ? pMember : m_upMethods->find(sName);
}

void SnEnumDecl::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

std::string SnEnumDecl::ToString() const
{
	return "enum " + Name();
}

//--- SnStructField ---

SnStructField::SnStructField(SnFieldExpr *pType, std::string *pName,
	FieldAccessType access, const ISourceLocation &loc,
	SnExpression *pInitializer) :
	Super_(s_Kind, access, s_DefaultFlags, pName, loc),
	m_pType(pType), m_pInitializer(pInitializer),
	m_upChildren(new ImmutableNodeList())
{
	NLANG_ASSERT(m_pType);
	AddChild(m_pType);
	if (m_pInitializer)
		AddChild(m_pInitializer);
}

SnStructField::~SnStructField()
{
}

SnField *SnStructField::EvalDataType() const
{
	if (m_pType && m_pType->Field())
		return m_pType->Field();
	return nullptr;
}

bool SnStructField::IsArrayType() const
{
	return m_pType && m_pType->IsArrayType();
}

SnField *SnStructField::FindField(const std::string&) const
{
	return nullptr;
}

void SnStructField::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

std::string SnStructField::ToString() const
{
	std::string result;
	if (m_pType && m_pType->Field())
		result = m_pType->Field()->Name();
	else if (m_pType)
		result = m_pType->ToString();
	result += " " + Name();
	if (m_pInitializer)
		result += " = " + m_pInitializer->ToString();
	return result;
}

ImmutableNodeList *SnStructField::ChildrenPtr() const
{
	return m_upChildren.get();
}

bool SnStructField::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
{
	if (m_pType == pOld)
	{
		ResetChild(m_pType, static_cast<SnFieldExpr *>(pNew));
		return true;
	}
	if (m_pInitializer == pOld)
	{
		ResetChild(m_pInitializer, static_cast<SnExpression *>(pNew));
		return true;
	}
	return Super_::ReplaceChildNode(pOld, pNew);
}

//--- SnStructDecl ---

SnStructDecl::SnStructDecl(std::string *pName, UniquePtrList<SnField> upMembers,
	const ISourceLocation &loc) :
	Super_(s_Kind, FA_Public, s_DefaultFlags, pName, loc),
	m_upMembers(CreateChildList<MemberList>(upMembers, this)),
	m_upFields(new FieldList(this)),
	m_upCtors(new CtorList(this))
{
	//The merged MemberList already attached every child once (Node::AddChild
	//takes an unattached node, so a node lives in exactly one child list);
	//the kind views only index names into their own dictionaries.
	for (auto &field : *m_upMembers) {
		if (field.Kind() == NK_StructField)
			m_upFields->index_field(static_cast<SnStructField*>(&field));
		else if (field.Kind() == NK_Function)
			m_upCtors->index_field(static_cast<SnFunction*>(&field));
	}
}

SnStructDecl::~SnStructDecl()
{
}

//v0.13.21: the nominal constraint targets join the children list so the
//tree owns them (the SnClassDecl discipline); the constraint structs'
//pointers stay views.
void SnStructDecl::SetTypeParamConstraints(
	std::vector<SnTypeConstraintList> constraints)
{
	for (auto &list : constraints)
		for (auto &constraint : list)
			if (constraint.pTarget)
				AddChild(constraint.pTarget);
	m_typeParamConstraints = std::move(constraints);
}

SnField *SnStructDecl::EvalDataType() const
{
	return const_cast<SnStructDecl*>(this);
}

SnField *SnStructDecl::FindField(const std::string& sName) const
{
	//Fields first, then constructors (see the class comment): the merged
	//pool rejects a field/constructor name clash, but resolution stays
	//deterministic while that error is being reported.
	SnField *pField = m_upFields->find(sName);
	return pField ? pField : m_upCtors->find(sName);
}

void SnStructDecl::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

std::string SnStructDecl::ToString() const
{
	return "struct " + Name();
}

} //namespace nlang
