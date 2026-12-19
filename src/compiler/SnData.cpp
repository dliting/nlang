#include "SnData.h"
#include "SyntaxNodeVisitor.h"
#include "SnMisc.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <sstream>

#ifdef NLANG_ENABLE_LLVM
#include <llvm/IR/Function.h>
#include <nlang/runtime/StackDump.h>
#endif

namespace nlang
{

SnDataField::SnDataField(NodeKind k, FieldAccessType at, NodeBits flags,
	SnFieldExpr *pType, std::string *pName, SnExpression *pDefault,
	const ISourceLocation &loc):
	Super_(k, at, flags, pName, loc), m_pType(pType), m_pValue(pDefault),
	m_upChildren(new ImmutableNodeList())
{
	Init();
}

SnDataField::SnDataField(RnDataField &rn) :
	Super_(rn), m_pType(new SnNameExpr(rn.Type())), m_pValue(nullptr),
	m_upChildren(new ImmutableNodeList())
{
	if (rn.Value())
		m_pValue = new SnLiteralExpr(rn.Type(), rn.Value());
	Init();
	AddFlags(NF_Resolved);
}

SnDataField::~SnDataField()
{
	// m_upChildren is now unique_ptr - auto-deleted
}

void SnDataField::Init()
{
	NLANG_ASSERT(m_pType);
	m_pType->Checker(&SnFieldExpr::DataTypeChecker());
	AddChild(m_pType);
	if (m_pValue)
		AddChild(m_pValue);
}

SnField *SnDataField::EvalDataType() const
{
	if (!m_pType || !m_pType->Field())
		return nullptr;
	NLANG_ASSERT(m_pType->Field()->IsTypeField());
	return static_cast<SnField *>(m_pType->Field());
}

bool SnDataField::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
{
	if (m_pType == pOld)
	{
		ResetChild(m_pType, static_cast<SnFieldExpr *>(pNew));
		//The type checker is a property of the slot owner, not of the
		//node: a spliced-in clone (alias expansion) arrives without one,
		//so re-install the same checker Init() puts on a parsed type.
		m_pType->Checker(&SnFieldExpr::DataTypeChecker());
		return true;
	}
	return Super_::ReplaceChildNode(pOld, pNew);
}

bool SnDataField::IsArrayType() const
{
	return m_pType && m_pType->IsArrayType();
}

std::string SnDataField::ToString() const
{
	std::stringstream ss;
	ss << (m_pType ? m_pType->ToString() : "!unknown") << " ";
	ss << Name();
	if (m_pValue)
		ss << " = " << m_pValue->ToString();
	return ss.str();
}

ImmutableNodeList * SnDataField::ChildrenPtr() const
{
	return m_upChildren.get();
}

SnField * SnDataField::FindField(const std::string& sName) const
{
	return nullptr;
}

SnFormalParam::SnFormalParam(NodeBits flags, SnFieldExpr *pType,
	std::string *pName, SnExpression *pDefault, const ISourceLocation &loc) :
	Super_(RuntimeType::s_Kind, FA_Public, flags | RuntimeType::s_DefaultFlags,
		pType, pName, pDefault, loc)
{
	//v0.13.9: & is syntactic — stamp the mark onto the descriptor at
	//construction, the same timing as NF_Out in the grammar and the
	//import-stub rebuild from the wire. Members resolve in declaration
	//order, so a call-site judgment (promotion marking, func-type
	//comparison) reading a forward-declared callee's formals must not
	//wait for the callee's declaration pass to mirror the flag.
	if (pType && pType->ContainFlags(NF_Ref))
		AddFlags(NF_Ref);
}

SnFormalParam::SnFormalParam(RnFormalParam &rn) : Super_(rn)
{
}

void SnFormalParam::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

SnFunction::SnFunction(FieldAccessType at, NodeBits flags,
	SnFieldExpr *pReturnType, std::string *pName,
	UniquePtrList<SnFormalParam> upParams, const ISourceLocation &loc) :
	Super_(RuntimeType::s_Kind, at, flags | RuntimeType::s_DefaultFlags,
		pName, loc),
	m_pReturnType(pReturnType),
	m_upParams(CreateChildFields(upParams, this)), m_pBody(nullptr)
{
	Init();
	if (m_pReturnType)
		m_pReturnType->Checker(&SnFieldExpr::DataTypeChecker());
}

SnFunction::SnFunction(RnFunction &rn):
	Super_(rn), m_pReturnType(nullptr), m_upParams(new ParamList(this)),
	m_pBody(nullptr)
{
	if (rn.ReturnType())
	{
		NLANG_ASSERT(rn.ReturnType());
		m_pReturnType = new SnNameExpr(*rn.ReturnType());
		AddChild(m_pReturnType);
	}
	Init();
}

void SnFunction::Init()
{
	if (m_pReturnType)
		AddChild(m_pReturnType);
}

//v0.13.19 (D-1): the nominal constraint targets join the children list
//so the tree owns them (the AddImplementsName discipline); the
//constraint structs' pointers stay views. Out-of-line for the same
//layout-bearing reason as the other setters.
void SnFunction::SetTypeParamConstraints(
	std::vector<SnTypeConstraintList> constraints)
{
	for (auto &list : constraints)
		for (auto &constraint : list)
			if (constraint.pTarget)
				AddChild(constraint.pTarget);
	m_typeParamConstraints = std::move(constraints);
}

void SnFunction::Accept(ISyntaxNodeVisitor &v)
{
	v.Visit(*this);
}

std::string SnFunction::ToString() const
{
	std::stringstream ss;
	if (m_pReturnType)
		ss << (m_pReturnType ? m_pReturnType->ToString() : "void") << " ";
	ss << Name();

	ss << "(";
	size_t i = 0;
	for (auto &param : Params())
	{
		if (i != 0)
			ss << ", ";
		ss << param.ToString();
		i++;
	}
	ss << ")";
	return ss.str();
}

bool SnFunction::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
{
	if (m_pReturnType == pOld)
	{
		ResetChild(m_pReturnType, static_cast<SnFieldExpr *>(pNew));
		//The type checker is a property of the slot owner, not of the
		//node: a spliced-in clone (alias expansion) arrives without one,
		//so re-install the same checker the constructor puts on a
		//parsed return type.
		m_pReturnType->Checker(&SnFieldExpr::DataTypeChecker());
		return true;
	}
	//The nominal constraint targets are cached views beside the children
	//list (the class side's splice contract): keep them in sync.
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

//Lockstep parameter-signature comparison for ConflictedWith: false as
//soon as a position differs (different signatures = legal overloads),
//true when every position matches. Types compare through the
//registry's row identity relation on the canonical resolved rows
//(v0.13.20 Task 8 review fix: same-shape generic declarations intern
//DISTINCT placeholder/shell rows, so the pre-fix pointer comparison
//read identical signatures as legal overloads and every call site of
//the family died "ambiguous call"). Unresolved on either side: can't
//determine type equality, so the position counts as matching and the
//length walk decides (matters only if called before ResolveDataTypes,
//e.g. from MergeFrom, which intentionally lets same-count functions
//through for DuplicateFieldChecker to catch).
static bool ParamListsConflict(const GenericInstanceRegistry &generics,
	const SnFunction &funcA, const SnFunction &funcB)
{
	auto iA		= funcA.Params().begin();
	auto iAEnd	= funcA.Params().end();
	auto iB		= funcB.Params().begin();
	auto iBEnd	= funcB.Params().end();
	while (true)
	{
		auto *pParamA = (iA == iAEnd ? nullptr : &(*iA));
		auto *pParamB = (iB == iBEnd ? nullptr : &(*iB));

		//Length mismatch (either side) — distinct signatures.
		if (!pParamA || !pParamB)
			return pParamA == pParamB;

		auto *pTypeA = pParamA->EvalDataType();
		auto *pTypeB = pParamB->EvalDataType();
		if (pTypeA && pTypeB
			&& !generics.TypeRowsIdentical(pTypeA, pTypeB))
			return false;

		++iA;
		++iB;
	}
}

bool SnFunction::ConflictedWith(const SnField &other,
	const GenericInstanceRegistry &generics) const
{
	const bool bSameName = other.Name() == Name();
	if (other.Kind() != NK_Function)
		return bSameName;
	auto &otherFunc = static_cast<const SnFunction &>(other);

	//The full signature identity is the value surface plus the own
	//type-parameter table (spec D-6): same value face with a different
	//own count is a legal overload family — the higher-arity member
	//declines inference unless every parameter is spelled, so call
	//sites stay unambiguous (re-review ruling: restores the pre-fix
	//behavior the pointer comparison gave this pair by accident).
	if (generics.OwnTypeParamCountOf(*this)
		!= generics.OwnTypeParamCountOf(otherFunc))
		return false;

	//Two functions conflict only if they have the exact same parameter
	//types (including count). Overloads with different signatures are
	//allowed to coexist; ambiguity is detected at the call site.
	return ParamListsConflict(generics, *this, otherFunc);
}

SnField *SnFunction::FindField(const std::string& sName) const
{
	//Search in parameters first
	SnField *pParam = m_upParams->find(sName);
	if (pParam)
		return pParam;
	//Search in body locals
	if (m_pBody) {
		return m_pBody->FindLocal(sName);
	}
	return nullptr;
}

//v0.12.3 dictionary model (see SnData.h): a generic instantiation's
//member is a signature copy — its implementation lives on the template
//row, so the copy counts as implemented for candidate collection.
bool SnFunction::HasImplementation() const
{
	if (IsImported() || Body() || ContainFlags(NF_Native))
		return true;
	const SyntaxNode* pParent = Parent();
	//v0.13.21: struct shells join the class shell — a struct
	//instantiation's ctor copy carries no body (the implementation stays
	//on the template row), and the struct ctor candidate collection
	//(EmitCtorCall's RegisteredCtor) must accept it or every spelled
	//construction of a ctor-bearing generic struct degrades to a bare
	//allocation.
	if (pParent && pParent->Kind() == NK_ClassDecl
		&& static_cast<const SnClassDecl*>(pParent)->IsGenericInstantiation())
		return true;
	return pParent && pParent->Kind() == NK_StructDecl
		&& static_cast<const SnStructDecl*>(pParent)
			->IsGenericInstantiation();
}

SnField *SnFunction::EvalDataType() const
{
	return m_pReturnType ?
		static_cast<SnField *>(m_pReturnType->Field()) : nullptr;
}

#ifdef NLANG_ENABLE_LLVM
llvm::Function * SnFunction::MetaFunc() const
{
	NLANG_ASSERT(!MetaValue() || llvm::isa<llvm::Function>(MetaValue()));
	return static_cast<llvm::Function *>(MetaValue());
}
#endif

} //namespace nlang
