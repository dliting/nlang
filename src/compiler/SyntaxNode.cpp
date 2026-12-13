/*-----------------------------------------------------------------------------
	ncomp/intf/SyntaxNode.h
	This file includes the definition of common constants and common syntax 
node types in an nlang AST.
-----------------------------------------------------------------------------*/

#include "SyntaxNode.h"
#include "SnStatements.h"
#include "SnExpressions.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "SyntaxTree.h"
#include "TranslationUnit.h"
#include "SyntaxNodeVisitor.h"
#include <nlang/runtime/Utils.h>

#ifdef NLANG_ENABLE_LLVM
#include <llvm/IR/Type.h>
#include <llvm/IR/Value.h>
#endif
#include <sstream>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//Get compile only syntax node traits.
const NodeTraits &GetCompileTraits_(NodeKind k)
{
	static const NodeTraits s_CompileTraitsTable[] = 
	{
#define MACRO_IMPL(T) 														\
		{																	\
			/* kind */														\
			NK_##T,															\
			/* default flags */												\
			Sn##T::s_DefaultFlags,											\
			/* description */												\
			#T																\
		},

		COMPILE_ONLY_NODE_DECL(MACRO_IMPL)
#undef MACRO_IMPL

		{NK_CP_END, NF_CP_END}
	};
	return s_CompileTraitsTable[k];
}

SyntaxNode::SyntaxNode(NodeKind k, FieldAccessType at, NodeBits flags) :
	Super_(k, at, flags)
{
}

SyntaxNode::SyntaxNode(NodeKind k, FieldAccessType at, NodeBits flags,
	const ISourceLocation &loc) :
	Super_(k, at, flags), m_upLocation(loc.Clone())
{
}

SyntaxNode::SyntaxNode(RuntimeNode &rn) :
	Super_(rn.Kind(), rn.AccessType(), rn.Flags())
{
	AddFlags(NF_IMPORTED_SYMBOL);
}

SyntaxNode::~SyntaxNode()
{
	// m_upLocation is now unique_ptr - auto-deleted
}

const NodeTraits &SyntaxNode::TraitsOf(NodeKind k)
{
	NLANG_ASSERT(k < NK_CP_END);
	return k < NK_RT_END ? RuntimeNode::TraitsOf(k) : GetCompileTraits_(k);
}

const UsingList *SyntaxNode::Usings() const
{
	auto pTransUnit = Location()->TransUnit();
	return pTransUnit ? pTransUnit->Usings() : nullptr;
}

bool SyntaxNode::ReplaceChildNode(SyntaxNode *pOld, SyntaxNode *pNew)
{
	NLANG_ASSERT(pOld && pOld->Parent() == this);
	NLANG_ASSERT(!pNew || !pNew->Parent());

	auto &children = Children();
	auto iRemove = children.find(pOld);
	if (iRemove == children.end())
		return false;
	//In-place cell replacement (v0.13.7): the list cell keeps its
	//position, so traversals of this child list stay valid across the
	//replacement — the array-operator lowering swaps children while
	//their holders are mid-traversal. The old node is destroyed here
	//(the protocol owns the destruction; callers must not delete).
	ReplaceChildCell(iRemove, pNew);
	delete pOld;
	return true;
}

SyntaxNode *SyntaxNode::DetachChild(SyntaxNode *pChild)
{
	if (!pChild)
		return nullptr;
	//Wrong owner is a caller bug, not a tolerated miss: the caller would
	//re-parent a node another tree still owns. Same discipline as
	//ReplaceChildNode.
	NLANG_ASSERT(pChild->Parent() == this);
	RemoveChild(pChild);
	return pChild;
}

void SyntaxNode::Dump(std::ostream &os) const
{
	SyntaxNode &root = const_cast<SyntaxNode&>(*this);
	NodeDumpAccessor accessor(os, root);
	SyntaxNodeVisitor<NodeDumpAccessor> visitor(accessor);
	root.Accept(visitor);
}

SyntaxNode *SyntaxNode::DoResetChild(SyntaxNode *pOld, SyntaxNode *pNew)
{
	NLANG_ASSERT(!pOld || pOld->Parent() == this);
	NLANG_ASSERT(!pNew || !pNew->Parent());

	if (pOld)
	{
		auto iRemove = Children().find(pOld);
		NLANG_ASSERT(iRemove != Children().end());
		//In-place cell replacement (see ReplaceChildNode).
		ReplaceChildCell(iRemove, pNew);
		delete pOld;
	}
	else
	{
		if (pNew)
			AddChild(pNew);
	}
	return pNew;
}

SnField::SnField(NodeKind k, FieldAccessType at, NodeBits flags,
	std::string *pName, const ISourceLocation &loc) :
	Super_(k, at, flags, loc), m_upName(pName), m_pImportInfo(nullptr),
	m_upMetaName(std::make_unique<std::string>())
#ifdef NLANG_ENABLE_LLVM
	, m_pMetaType(nullptr), m_pMetaValue(nullptr)
#endif
{
	NLANG_ASSERT(pName);
}

SnField::SnField(RnField &rn) :
	Super_(rn), m_upName(nullptr), m_pImportInfo(&rn),
	m_upMetaName(std::make_unique<std::string>())
#ifdef NLANG_ENABLE_LLVM
	, m_pMetaType(nullptr), m_pMetaValue(nullptr)
#endif
{
	AccessType(rn.AccessType());
	Flags(rn.Flags());
}

SnField::~SnField()
{
	// m_upName and m_upMetaName are now unique_ptr - auto-deleted
}

std::string SnField::TypedName() const
{
	std::stringstream ss;
	ss << TraitsOf(Kind()).m_szDesc << " " << Name();
	return ss.str();
}

std::string SnField::ToString() const
{
	if (MetaName().empty())
		return Name();
	std::stringstream ss;
	ss << Name() << "\t//" << MetaName();
	return ss.str();
}

namespace {
//Fold an instantiation shell to the template record that declared its
//members. A declared generic instantiates as a synthetic record whose
//members are signature deep-copies (dictionary model, see
//GenericInstanceRegistry), while the compiled member bodies stay with the
//template row — so a qualified access finds the member on the shell while
//the accessor is a template-row member, and the visibility rules below
//would compare two different nodes for one source declaration. Each
//record candidate folds through its InstantiatedFrom backlink before
//identity compares: one hop, never chained (adopted shells are adopted
//from template rows), and every record without the backlink — ordinary
//classes, builtin generic instances, func<> shells, type-parameter
//placeholders — folds to itself.
const SyntaxNode *AccessOrigin(const SyntaxNode *pRecord)
{
	if (!pRecord)
		return nullptr;
	if (pRecord->Kind() == NK_ClassDecl)
		if (auto pOrigin = static_cast<const SnClassDecl *>(pRecord)->InstantiatedFrom())
			return pOrigin;
	if (pRecord->Kind() == NK_InterfaceDecl)
		if (auto pOrigin = static_cast<const SnInterfaceDecl *>(pRecord)->InstantiatedFrom())
			return pOrigin;
	return pRecord;
}
} //namespace

bool SnField::AllowAccess(const SnField &accessor) const
{
	switch (AccessType())
	{
	case FA_Public:
		return AllowPublicAccess(accessor);
	case FA_Protected:
		return AllowProtectedAccess(accessor);
	default:
		NLANG_ASSERT(AccessType() == FA_Private);
		return AllowPrivateAccess(accessor);
	}
}

bool SnField::AllowPublicAccess(const SnField &accessor) const
{
	if (AllowProtectedAccess(accessor))
		return true;

	auto pParent = Parent();
	if (!pParent || !pParent->IsField())
		return true;  //Parent is a paragraph or namespace, allow access
	auto pParentField = static_cast<const SnField *>(pParent);
	return pParentField->AllowAccess(accessor);
}

bool SnField::AllowProtectedAccess(const SnField &accessor) const
{
	if (AllowPrivateAccess(accessor))
		return true;
	//Protected members are reachable from the declaring class and from any
	//subclass along its SuperClass chain (JVM/.NET semantics). The accessor
	//is either a member (its owner is its parent) or a type declaration
	//used directly as the accessor.
	auto pOwner = accessor.Kind() == NK_ClassDecl || accessor.Kind() == NK_StructDecl ||
		accessor.Kind() == NK_EnumDecl || accessor.Kind() == NK_InterfaceDecl ||
		accessor.Kind() == NK_Namespace
		? static_cast<const SyntaxNode *>(&accessor)
		: accessor.Parent();
	if (!pOwner)
		return false;
	auto pDeclaring = Parent();
	if (!pDeclaring || pDeclaring->Kind() != NK_ClassDecl)
		return false;
	//Only classes have a superclass chain; struct, enum, interface and
	//namespace owners reach protected class members nowhere beyond the
	//private rule above. The chain runs on template-row SuperClass links,
	//so both the declaring side and each visited candidate fold through
	//AccessOrigin first — a member found on an instantiation shell
	//declares itself on the template row the chain walks.
	for (auto pClass = pOwner->Kind() == NK_ClassDecl ?
			static_cast<const SnClassDecl *>(pOwner) : nullptr;
		pClass; pClass = pClass->SuperClass())
		if (AccessOrigin(pClass) == AccessOrigin(pDeclaring))
			return true;
	return false;
}

bool SnField::AllowPrivateAccess(const SnField &accessor) const
{
	if (&accessor == this)
		return true;
	//Record-identity compares fold through AccessOrigin first: under the
	//dictionary model the target may be a clone found on an instantiation
	//shell while the accessor body compiles on the template row, and the
	//two record sides are then different nodes for one source
	//declaration.
	auto pDeclaring = AccessOrigin(Parent());
	if (AccessOrigin(&accessor) == pDeclaring)
		return true;  //accessor is the (folded) declaring record itself
	if (AccessOrigin(accessor.Parent()) == pDeclaring)
		return true;  //sibling members of the same (folded) declaring record
	return accessor.IsDecedentOf(*this);
}

void SnField::OnAddedToParent(Node& parent)
{
	if (AccessType() != FA_Default)
		return;
	//Interface members, like namespace members, default to public: an
	//interface member is a contract signature with no private calling
	//context to hide it from. Struct members and enum methods also
	//default to public: a struct is a public data record and an enum
	//method is part of the enum's value surface. Class members and
	//paragraph-level members keep the private default.
	if (parent.Kind() == NK_Namespace || parent.Kind() == NK_InterfaceDecl ||
		parent.Kind() == NK_StructDecl || parent.Kind() == NK_EnumDecl)
		AccessType(FA_Public);
	else
		AccessType(FA_Private);
}

bool SnField::ConflictedWith(const SnField &other,
	const GenericInstanceRegistry &) const
{
	//Non-function kinds compare by name only; the registry is a
	//function-signature concern and stays unused here.
	NLANG_ASSERT(&other != this);
	return other.Name() == Name();
}

SnCompoundField::SnCompoundField(NodeKind k, FieldAccessType at,
	NodeBits flags, std::string *pName, const ISourceLocation &loc) :
	Super_(k, at, flags, pName, loc), m_upChildren(new ImmutableNodeList())
{
}

SnCompoundField::SnCompoundField(RnCompoundField &rn) :
	Super_(rn), m_upChildren(new ImmutableNodeList())
{
}

SnCompoundField::~SnCompoundField()
{
	// m_upChildren is now unique_ptr - auto-deleted
}

ImmutableNodeList *SnCompoundField::ChildrenPtr() const
{
	return m_upChildren.get();
}

} //namespace nlang

