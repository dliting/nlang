/*-----------------------------------------------------------------------------
	SnClassDecls.cpp
	Class and interface declaration syntax nodes: class fields and decls,
	interface decls. Split from SnTypeDecls.cpp (2026-12-08 generic-
	constraints Task 1, size-guard split, zero behavior change), which
	itself split from SnMisc.cpp (2026-09-27).
-----------------------------------------------------------------------------*/

#include "SnMisc.h"
#include "SyntaxNodeVisitor.h"
#include "BuildEnvironment.h"
#include <nlang/compiler/SnTypes.h>
#include <nlang/compiler/GenericInstanceRegistry.h>
#include "ModuleBuilderChecks.h"
#include <nlang/runtime/StackDump.h>
#include <set>
#include <vector>

namespace nlang
{
//--- SnClassField ---

SnClassField::SnClassField(SnFieldExpr *pType, std::string *pName,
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

SnClassField::~SnClassField()
{
}

SnField *SnClassField::EvalDataType() const
{
	if (m_pType && m_pType->Field())
		return m_pType->Field();
	return nullptr;
}

//Out-of-line to keep the class body free of layout-bearing inline
//definitions (see the SnField::DeclaredTypeExpr discipline note).
SnFieldExpr *SnClassField::DeclaredTypeExpr() const
{
	return m_pType;
}

bool SnClassField::IsArrayType() const
{
	return m_pType && m_pType->IsArrayType();
}

SnField *SnClassField::FindField(const std::string&) const
{
	return nullptr;
}

void SnClassField::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

std::string SnClassField::ToString() const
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

ImmutableNodeList *SnClassField::ChildrenPtr() const
{
	return m_upChildren.get();
}

bool SnClassField::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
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

//--- SnClassDecl ---

SnClassDecl::SnClassDecl(std::string *pName, SnFieldExpr *pSuper,
	PtrList<SnField> *pMembers, const ISourceLocation &loc) :
	Super_(s_Kind, FA_Public, s_DefaultFlags, pName, pMembers, loc),
	m_pSuper(pSuper), m_pSuperClass(nullptr)
{
	if (m_pSuper)
		AddChild(m_pSuper);
}

SnClassDecl::~SnClassDecl()
{
}

void SnClassDecl::AddImplementsName(SnFieldExpr *pName)
{
	m_implementsNames.push_back(pName);
	if (pName)
		AddChild(pName);
}

//v0.13.19 (D-1): the nominal constraint targets join the children list
//so the tree owns them (the AddImplementsName discipline above); the
//constraint structs' pointers stay views.
void SnClassDecl::SetTypeParamConstraints(
	std::vector<SnTypeConstraintList> constraints)
{
	for (auto &list : constraints)
		for (auto &constraint : list)
			if (constraint.pTarget)
				AddChild(constraint.pTarget);
	m_typeParamConstraints = std::move(constraints);
}

//The stub rebuild's post-construction base splice (v2.27): keep the
//typed slot and the children list in step, the same contract
//ReplaceChildNode upholds for the parser's splices.
void SnClassDecl::SuperName(SnFieldExpr *pSuper)
{
	if (m_pSuper)
		ResetChild(m_pSuper, pSuper);
	else if (pSuper)
		AddChild(pSuper);
	m_pSuper = pSuper;
}

bool SnClassDecl::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
{
	//The super-class name and the implements names are both cached in
	//typed slots beside the children list; keep them in sync on splice.
	if (m_pSuper == pOld)
	{
		ResetChild(m_pSuper, static_cast<SnFieldExpr *>(pNew));
		return true;
	}
	for (auto &pName : m_implementsNames)
	{
		if (pName == pOld)
		{
			ResetChild(pName, static_cast<SnFieldExpr *>(pNew));
			return true;
		}
	}
	//The nominal constraint targets are the same kind of cached view.
	for (auto &list : m_typeParamConstraints)
		for (auto &constraint : list)
		{
			if (constraint.pTarget == pOld)
			{
				ResetChild(constraint.pTarget,
					static_cast<SnFieldExpr *>(pNew));
				//A fresh target expression starts its bind life over.
				constraint.bBindAttempted = false;
				return true;
			}
		}
	return Super_::ReplaceChildNode(pOld, pNew);
}

size_t SnClassDecl::FieldCount() const
{
	size_t count = 0;
	for (auto &member : Members())
	{
		if (member.Kind() == NK_ClassField)
			++count;
	}
	return count;
}

SnField *SnClassDecl::EvalDataType() const
{
	return const_cast<SnClassDecl*>(this);
}

SnField *SnClassDecl::FindField(const std::string& sName) const
{
	if (auto pField = SnFunctionParentField::FindField(sName))
		return pField;
	if (m_pSuperClass)
		return m_pSuperClass->FindField(sName);
	return nullptr;
}

//First same-name non-static method in dispatch order (see SnMisc.h).
const SnFunction *SnClassDecl::FindDispatchWinner(
	const std::string &name) const
{
	std::set<const SnClassDecl*> seen;
	for (auto *pChain = this; pChain && !seen.count(pChain);
		pChain = pChain->SuperClass())
	{
		seen.insert(pChain);
		if (pChain->IsBuiltinClass())
			break;
		for (auto &member : pChain->Members())
			if (member.Kind() == NK_Function && member.Name() == name
				&& !member.ContainFlags(NF_Static))
				return static_cast<const SnFunction*>(&member);
	}
	return nullptr;
}

const SnFunction *SnClassDecl::FindSignatureWinner(
	const SnFunction &required, const GenericInstanceRegistry &generics) const
{
	std::set<const SnClassDecl*> seen;
	for (auto *pChain = this; pChain && !seen.count(pChain);
		pChain = pChain->SuperClass())
	{
		seen.insert(pChain);
		if (pChain->IsBuiltinClass())
			break;
		for (auto &member : pChain->Members())
			if (member.Kind() == NK_Function
				&& !member.ContainFlags(NF_Static)
				&& member.Name() == required.Name())
			{
				const auto &candidate =
					static_cast<const SnFunction&>(member);
				if (SignaturesIdentical(generics, candidate, required))
					return &candidate;
			}
	}
	return nullptr;
}

//Abstract obligations of the whole chain, outermost ancestor first (the
//order the instantiation gate reports). NF_Static | NF_Native members
//never carry the obligation pair (the grammar exempts natives; the
//static conflict is a declaration error), so the skip here is a shape
//guard, not the primary defense.
void SnClassDecl::CollectAbstractObligations(
	std::vector<const SnFunction*> &out,
	const GenericInstanceRegistry *generics) const
{
	std::vector<const SnClassDecl*> chain;
	std::set<const SnClassDecl*> seen;
	for (auto *pChain = this; pChain && !seen.count(pChain);
		pChain = pChain->SuperClass())
	{
		seen.insert(pChain);
		if (pChain->IsBuiltinClass())
			break;
		chain.push_back(pChain);
	}
	for (auto pIt = chain.rbegin(); pIt != chain.rend(); ++pIt)
		for (auto &member : (*pIt)->Members())
		{
			if (member.Kind() != NK_Function
				|| !member.ContainFlags(NF_Abstract)
				|| member.IntersectFlags(NF_Static | NF_Native))
				continue;
			//Winner-still-abstract rule: a concrete override anywhere in
			//dispatch order satisfies the obligation; an abstract winner
			//(own re-declaration, re-abstraction) keeps it open.
			const SnFunction *pWinner = generics
				? FindSignatureWinner(
					static_cast<const SnFunction&>(member), *generics)
				: FindDispatchWinner(member.Name());
			if (pWinner && !pWinner->ContainFlags(NF_Abstract))
				continue;
			out.push_back(static_cast<const SnFunction*>(&member));
		}
}

bool SnClassDecl::IsAbstractClass() const
{
	std::vector<const SnFunction*> obligations;
	CollectAbstractObligations(obligations);
	return !obligations.empty();
}

//v0.13.7: the row-level twin of SnExpression::IsArrayValued — an
//Array<E> instantiation IS the array type (the generic spelling of
//`T[]`); every other class row is not.
bool SnClassDecl::IsArrayType() const
{
	return ArrayInstantiationElem(
		const_cast<SnClassDecl *>(this)) != nullptr;
}

void SnClassDecl::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

std::string SnClassDecl::ToString() const
{
	return "class " + Name();
}

//--- SnInterfaceDecl ---

SnInterfaceDecl::SnInterfaceDecl(std::string *pName, PtrList<SnField> *pMembers,
	const ISourceLocation &loc) :
	Super_(s_Kind, FA_Public, s_DefaultFlags, pName, pMembers, loc)
{
}

SnInterfaceDecl::~SnInterfaceDecl()
{
}

//v0.13.19 (D-1): mirror of SnClassDecl::SetTypeParamConstraints — the
//nominal constraint targets join the children list so the tree owns
//them; the constraint structs' pointers stay views.
void SnInterfaceDecl::SetTypeParamConstraints(
	std::vector<SnTypeConstraintList> constraints)
{
	for (auto &list : constraints)
		for (auto &constraint : list)
			if (constraint.pTarget)
				AddChild(constraint.pTarget);
	m_typeParamConstraints = std::move(constraints);
}

SnField *SnInterfaceDecl::EvalDataType() const
{
	return const_cast<SnInterfaceDecl*>(this);
}

//The nominal constraint targets are cached views beside the children
//list (the class side's splice contract): keep them in sync on splice.
bool SnInterfaceDecl::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
{
	for (auto &list : m_typeParamConstraints)
		for (auto &constraint : list)
		{
			if (constraint.pTarget == pOld)
			{
				ResetChild(constraint.pTarget,
					static_cast<SnFieldExpr *>(pNew));
				//A fresh target expression starts its bind life over.
				constraint.bBindAttempted = false;
				return true;
			}
		}
	return Super_::ReplaceChildNode(pOld, pNew);
}

SnField *SnInterfaceDecl::FindField(const std::string& sName) const
{
	return SnFunctionParentField::FindField(sName);
}

void SnInterfaceDecl::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

std::string SnInterfaceDecl::ToString() const
{
	return "interface " + Name();
}

} //namespace nlang
