/*-----------------------------------------------------------------------------
ncomp/intf/SnMisc.h
This file define the interface of miscellaneous syntax node types.
-----------------------------------------------------------------------------*/

#pragma once
#include "SnExpressions.h"
#include "SnData.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/runtime/RnMisc.h>
#include <algorithm>
#include <memory>

namespace nlang
{

//Forward declaration so SnClassDecl can hold a vector of implements pointers.
class NLANG_COMPILER_API SnInterfaceDecl;
class GenericInstanceRegistry;

//The base class of a field which can be the parent of a function.
class NLANG_COMPILER_API SnFunctionParentField : public SnCompoundField
{
	typedef SnCompoundField Super_;
public:
	typedef ChildFieldList<SnField> MemberList;
public:
	//Create from parsing information.
	SnFunctionParentField(NodeKind k, FieldAccessType, NodeBits flags,
		std::string *pName, UniquePtrList<SnField> upMembers,
		const ISourceLocation&);

	//Create from an existing meta namespace.
	explicit SnFunctionParentField(RnCompoundField &);

	~SnFunctionParentField() override;

	//Get the members of this namespace.
	//@{
	MemberList &Members()
	{
		return *m_upMembers;
	}

	const MemberList &Members() const
	{
		return *m_upMembers;
	}
	//@}

	SnField *FindField(const std::string& sName) const override;
private:
	std::unique_ptr<MemberList> m_upMembers;
};

//The result of TestMemberAdding()
enum MemberAddingKind
{
	MAK_Add,				//Can be added as a member.
	MAK_Merge,				//Should be merged with an existing member.
	MAK_InvalidType,		//Invalid member type.
	MAK_Conflicted			//The field to be added is conflicted with the existing member.
};

class NLANG_COMPILER_API SnNamespace : public SnFunctionParentField
{
	typedef SnFunctionParentField Super_;
public:
	typedef RnNamespace RuntimeType;
public:
	//Create from parsing information.
	SnNamespace(std::string *pName, std::list<SnField *>* pMembers,
		const ISourceLocation&);

	//Create from an existing meta namespace.
	explicit SnNamespace(RnNamespace &);

	SnField *EvalDataType() const override;

	/*
	Merge the given members as the children of this node.
	The source member list will be cleared after merge.
	Full conflict check will not be done during merge, since the field type
	may not be resolved.
	*/
	void MergeFrom(SnNamespace &other, BuildEnvironment&);

	//Accept a visitor using the Visitor design pattern.
	void Accept(ISyntaxNodeVisitor &v) override;
protected:
	virtual bool AllowPublicAccess(const SnField & accessor) const;
private:
	MemberAddingKind TestMemberAdding(const SnField &other,
		SnField *&pExist);
	bool AllowMember(NodeKind) const;
};

class SnNameExpr;

//An enum member constant (e.g. Red = 0 in enum Color { Red, Green, Blue }).
class NLANG_COMPILER_API SnEnumMember : public SnField
{
	typedef SnField Super_;
public:
	static const NodeKind	s_Kind			= NK_EnumMember;
	static const NodeBits	s_DefaultFlags	= NF_Field | NF_Const;
public:
	SnEnumMember(std::string *pName, SnExpression *pValue,
		const ISourceLocation &loc);

	~SnEnumMember() override;

	int32_t Value() const { return m_value; }
	void SetValue(int32_t v) { m_value = v; }
	SnExpression *ValueExpr() const { return m_pValueExpr; }

	SnField *EvalDataType() const override;
	SnField *FindField(const std::string&) const override;
	void Accept(ISyntaxNodeVisitor&) override;
	std::string ToString() const override;
private:
	ImmutableNodeList *ChildrenPtr() const override;
	SnExpression *m_pValueExpr;	 //explicit value expression (may be nullptr)
	int32_t m_value;			 //resolved value
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

//An enum type declaration.
//Inherits SnCompoundField to hold SnEnumMember children and support FindField.
class NLANG_COMPILER_API SnEnumDecl : public SnCompoundField
{
	typedef SnCompoundField Super_;
public:
	static const NodeKind	s_Kind			= NK_EnumDecl;
	static const NodeBits	s_DefaultFlags	= NF_Type | NF_Field | NF_Plain;
	/*
	Members and methods share one child node list, so both views are kind
	filtered: DefaultFieldFilter tests the IsField() flag, and every
	SnFunction carries NF_Field — a flag-based MemberList would iterate
	method nodes and cast them to SnEnumMember.
	*/
	typedef ChildFieldList<SnEnumMember, KindFieldFilter<NK_EnumMember>> MemberList;
	typedef ChildFieldList<SnFunction, KindFieldFilter<NK_Function>> MethodList;
public:
	SnEnumDecl(std::string *pName, UniquePtrList<SnEnumMember> upMembers,
		UniquePtrList<SnFunction> upMethods, const ISourceLocation &loc);

	~SnEnumDecl() override;

	MemberList &Members() { return *m_upMembers; }
	const MemberList &Members() const { return *m_upMembers; }

	MethodList &Methods() { return *m_upMethods; }
	const MethodList &Methods() const { return *m_upMethods; }

	//enum values are int32 at runtime.
	SnField *EvalDataType() const override;
	SnField *FindField(const std::string&) const override;
	void Accept(ISyntaxNodeVisitor&) override;
	std::string ToString() const override;
private:
	std::unique_ptr<MemberList> m_upMembers;
	std::unique_ptr<MethodList> m_upMethods;
};

//A struct field declaration (e.g. "int x" in struct Point { int x; int y; }).
//Inherits SnField like SnEnumMember.
class NLANG_COMPILER_API SnStructField : public SnField
{
	typedef SnField Super_;
public:
	static const NodeKind	s_Kind			= NK_StructField;
	static const NodeBits	s_DefaultFlags	= NF_Field | NF_Data;
public:
	//pInitializer is non-null for a field initializer (0.9.11 D4); plain
	//declarations keep the initializer-less form. The initializer is a
	//compile-time default applied at every struct allocation; it carries
	//no layout semantics. Children() includes it so tree walks see the
	//subtree (same shape as SnClassField). access carries the spelled-out
	//modifier (0.9.12 D7); the bare arm passes FA_Default and
	//OnAddedToParent promotes it to public like every other struct member.
	SnStructField(SnFieldExpr *pType, std::string *pName,
		FieldAccessType access, const ISourceLocation &loc,
		SnExpression *pInitializer = nullptr);

	~SnStructField() override;

	SnFieldExpr *Type() const { return m_pType; }
	SnExpression *Initializer() const { return m_pInitializer; }

	SnField *EvalDataType() const override;
	bool IsArrayType() const override;
	SnField *FindField(const std::string&) const override;
	void Accept(ISyntaxNodeVisitor&) override;
	std::string ToString() const override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
	//SnField: the declared type expression (the Type() slot).
	SnFieldExpr *DeclaredTypeExpr() const override
	{
		return m_pType;
	}
private:
	ImmutableNodeList *ChildrenPtr() const override;
	SnFieldExpr *m_pType;
	SnExpression *m_pInitializer;
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

//A struct type declaration (e.g. struct Point { int x; int y; }).
//Inherits SnCompoundField to hold field/constructor children and support FindField.
class NLANG_COMPILER_API SnStructDecl : public SnCompoundField
{
	typedef SnCompoundField Super_;
public:
	static const NodeKind	s_Kind			= NK_StructDecl;
	static const NodeBits	s_DefaultFlags	= NF_Type | NF_Field | NF_Plain;
	/*
	0.9.11 D2: fields and constructors share one child node list (the same
	shape as SnEnumDecl). The merged MemberList owns the child-list
	insertion and the full name dictionary — DuplicateFieldChecker checks
	field and constructor names in one pool through NameDict() — while the
	kind-filtered FieldList/CtorList views attach nothing and only index
	names, so iteration and find() see exactly fields or exactly
	constructors.
	*/
	typedef ChildFieldList<SnField> MemberList;
	typedef ChildFieldList<SnStructField, KindFieldFilter<NK_StructField>> FieldList;
	typedef ChildFieldList<SnFunction, KindFieldFilter<NK_Function>> CtorList;
public:
	SnStructDecl(std::string *pName, UniquePtrList<SnField> upMembers,
		const ISourceLocation &loc);

	~SnStructDecl() override;

	MemberList &Members() { return *m_upMembers; }
	const MemberList &Members() const { return *m_upMembers; }

	FieldList &Fields() { return *m_upFields; }
	const FieldList &Fields() const { return *m_upFields; }

	CtorList &Ctors() { return *m_upCtors; }
	const CtorList &Ctors() const { return *m_upCtors; }

	//v0.13.21: one instantiation member joins the shell after
	//construction (the mint's fill window pushes its clone). The kind
	//views index at construction only, so the adopt re-runs their
	//index loop for the one member — the same shape the constructor's
	//own loop runs. Precondition: pMember is unattached.
	void AdoptInstantiationMember(SnField *pMember)
	{
		Members().push_back(pMember);
		if (pMember->Kind() == NK_StructField)
			m_upFields->index_field(static_cast<SnStructField*>(pMember));
		else if (pMember->Kind() == NK_Function)
			m_upCtors->index_field(static_cast<SnFunction*>(pMember));
	}

	size_t FieldCount() const { return m_upFields->size(); }

	//v0.12.4 D1: const-aggregate marker ("const struct"). Structs have
	//no inheritance, so the query reads the own bit only.
	bool IsConstAggregate() const { return m_bIsConstAggregate; }
	void SetConstAggregate() { m_bIsConstAggregate = true; }

	//v0.13.21: generic-struct declaration surface, mirror of the class
	//side. The names are the type parameters written on the declaration
	//(`struct Pair<K, V>`); template rows carry RTK_TypeParam placeholder
	//fields until instantiation mints a shell (the create task).
	bool IsGenericDeclaration() const { return !m_typeParamNames.empty(); }
	const std::vector<std::string>& TypeParamNames() const
	{ return m_typeParamNames; }
	void SetTypeParamNames(std::vector<std::string> names)
	{ m_typeParamNames = std::move(names); }
	//Index-aligned with TypeParamNames() (names[i] <-> constraints[i]);
	//constraints[i] is the parameter's '&' conjunction (D-5), mirror of
	//the class side. Carried from the grammar; resolution binds
	//the nominal targets' pTargetDecl views in place
	//(ResolveTypeParamConstraintTargets).
	const std::vector<SnTypeConstraintList>& TypeParamConstraints() const
	{ return m_typeParamConstraints; }
	std::vector<SnTypeConstraintList>& TypeParamConstraints()
	{ return m_typeParamConstraints; }
	void SetTypeParamConstraints(
		std::vector<SnTypeConstraintList> constraints);

	//v0.13.21: generic-struct instantiation surface, mirror of the class
	//side. A shell minted at an instantiation point carries the resolved
	//type arguments, the base name (the template's name, without <...>)
	//and the backlink to the template row the shell was minted from.
	bool IsGenericInstantiation() const { return m_bIsGenericInst; }
	void SetGenericInstantiation() { m_bIsGenericInst = true; }
	const std::vector<SnField*>& GenericTypeArgs() const
	{ return m_genericTypeArgs; }
	void SetGenericTypeArgs(std::vector<SnField*> args)
	{ m_genericTypeArgs = std::move(args); }
	const std::string& BaseName() const
	{ return m_bIsGenericInst ? m_baseName : Name(); }
	void SetBaseName(const std::string& name) { m_baseName = name; }
	SnStructDecl *InstantiatedFrom() const { return m_pInstantiatedFrom; }
	void InstantiatedFrom(SnStructDecl *pTemplate)
	{ m_pInstantiatedFrom = pTemplate; }

	//Struct type IS the type — returns itself.
	SnField *EvalDataType() const override;
	//Fields first, then constructors: a field/constructor name clash is a
	//duplicate-member error, but lookup must stay deterministic while the
	//error is being reported (same order discipline as SnEnumDecl).
	SnField *FindField(const std::string&) const override;
	void Accept(ISyntaxNodeVisitor&) override;
	std::string ToString() const override;
private:
	std::unique_ptr<MemberList> m_upMembers;
	std::unique_ptr<FieldList> m_upFields;
	std::unique_ptr<CtorList> m_upCtors;
	bool m_bIsConstAggregate = false;
	bool m_bIsGenericInst = false;
	std::vector<SnField*> m_genericTypeArgs;
	std::string m_baseName;  //template name (without <...>) for instances
	SnStructDecl *m_pInstantiatedFrom = nullptr;  //template row of a shell
	std::vector<std::string> m_typeParamNames;  //declaration-side template parameters
	std::vector<SnTypeConstraintList> m_typeParamConstraints;
};

//A class field declaration (e.g. "int x" in class Point { int x; int y; }).
//Similar to SnStructField but with access control (public/private/protected).
class NLANG_COMPILER_API SnClassField : public SnField
{
	typedef SnField Super_;
public:
	static const NodeKind	s_Kind			= NK_ClassField;
	static const NodeBits	s_DefaultFlags	= NF_Field | NF_Data;
public:
	//pInitializer is non-null for an interface constant (0.9.10 D3);
	//plain class fields keep the declaration-only form. The initializer
	//carries no layout or storage semantics: it is folded at the use
	//site. Children() includes it so tree walks see the subtree.
	SnClassField(SnFieldExpr *pType, std::string *pName, FieldAccessType access,
		const ISourceLocation &loc, SnExpression *pInitializer = nullptr);

	~SnClassField() override;

	SnFieldExpr *Type() const { return m_pType; }
	SnExpression *Initializer() const { return m_pInitializer; }
	//Access control lives in the Node base's m_AccessType bitfield —
	//read it via AccessType(). SnClassField once redeclared a private
	//m_access that no constructor initialized, so serialized fieldAccess
	//bytes carried heap garbage (caught by the .ncu determinism guard).

	SnField *EvalDataType() const override;
	bool IsArrayType() const override;
	SnField *FindField(const std::string&) const override;
	void Accept(ISyntaxNodeVisitor&) override;
	std::string ToString() const override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
	//SnField: the declared type expression (the Type() slot).
	SnFieldExpr *DeclaredTypeExpr() const override;
	//v0.12.6 Task 8: for an imported stub field backed by a runtime
	//static slot, the slot's row index in the PRODUCER's own
	//staticSlots table (mirrors SnFunction::m_iProducerFuncIdx) — it
	//rides the stub into the consumer's placeholder import record
	//(ownerOrdinal) so nlink single-selects the producer's row.
	//0xFFFF = own declaration or a folded constant (no producer row).
	uint16_t m_iProducerSlotIdx = 0xFFFF;
	//v0.13.13a D-1 (web-framework lang gaps Task 2): a display field
	//that snapshots a call-site declaration — the display a lambda
	//inside a formal's default value carries, filled where the free
	//variables live and delivered as local 0 of the lambda's synthetic
	//method frame — names that declaration here. The backend's
	//CaptureSource arm (ResolveBareIdentifier) finds the snapshot from
	//the declaration side inside the synthetic frame; ordinary display
	//fields and the "$this"/"$outer" slots keep it null.
	SnField *CaptureSource() const { return m_pCaptureSource; }
	void SetCaptureSource(SnField *pField) { m_pCaptureSource = pField; }
private:
	ImmutableNodeList *ChildrenPtr() const override;
	SnFieldExpr *m_pType;
	SnExpression *m_pInitializer;
	SnField *m_pCaptureSource = nullptr;
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

//A class type declaration (e.g. class Point { int x; int y; int sum() { ... } }).
//Inherits SnFunctionParentField to hold both SnClassField and SnFunction members.
class NLANG_COMPILER_API SnClassDecl : public SnFunctionParentField
{
	typedef SnFunctionParentField Super_;
public:
	static const NodeKind	s_Kind			= NK_ClassDecl;
	static const NodeBits	s_DefaultFlags	= NF_Type | NF_Field | NF_Plain;
public:
	SnClassDecl(std::string *pName, SnFieldExpr *pSuper,
		PtrList<SnField> *pMembers, const ISourceLocation &loc);

    ~SnClassDecl() override;
    SnFunction::ContractList& Invariants() { return m_invariants; }
    const SnFunction::ContractList& Invariants() const { return m_invariants; }
private:
    SnFunction::ContractList m_invariants;
public:

	//Super class (parent) access.
	SnFieldExpr *SuperName() const { return m_pSuper; }
	//Set the base-name expression after construction (the import
	//stub rebuild): maintains the children list the same way the
	//constructor and the implements-name splice do.
	void SuperName(SnFieldExpr *pSuper);
	SnClassDecl *SuperClass() const { return m_pSuperClass; }
	void SuperClass(SnClassDecl *pSuper) { m_pSuperClass = pSuper; }

	//Template-row backlink for instantiation shells. A declared generic
	//instantiates as a synthetic record whose members are signature
	//deep-copies (dictionary model, see GenericInstanceRegistry), while
	//the compiled member bodies stay with the template row — so a
	//qualified access finds the member on the shell and the accessor
	//lives on the template row, and visibility checks comparing record
	//identity need the shell to name the row that declared it. Set once
	//by GenericInstanceRegistry::AdoptInstance (the shell's owner); null
	//for ordinary classes, builtin generic instances, func<> shells and
	//type-parameter placeholders, which fold to themselves.
	SnClassDecl *InstantiatedFrom() const { return m_pInstantiatedFrom; }
	void InstantiatedFrom(SnClassDecl *pTemplate) { m_pInstantiatedFrom = pTemplate; }

	//Interfaces declared via "implements I1, I2" in the class header.
	//Returns the raw name expressions from the grammar; resolved pointers
	//are populated via AddImplements during semantic analysis.
	const std::vector<SnFieldExpr*> &ImplementsNames() const { return m_implementsNames; }
	void AddImplementsName(SnFieldExpr *pName);
	const std::vector<SnInterfaceDecl*> &ImplementsList() const { return m_implements; }
	//Idempotent by pointer: ResolveClassBases runs twice per class
	//(pre-pass + document order) and re-appends every resolved name —
	//the duplicate entries made each interface diagnostic fire twice.
	void AddImplements(SnInterfaceDecl *pInterface)
	{
		if (std::find(m_implements.begin(), m_implements.end(), pInterface)
			== m_implements.end())
			m_implements.push_back(pInterface);
	}

	//Count data fields (ClassField only, not Function members).
	size_t FieldCount() const;

	//Class type IS the type — returns itself.
	SnField *EvalDataType() const override;
	SnField *FindField(const std::string&) const override;
	void Accept(ISyntaxNodeVisitor&) override;
	std::string ToString() const override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;

	//Built-in class marker (ByteStream, FileStream, etc.).
	//Set by the resolver when it synthesizes a SnClassDecl for
	//a built-in name that doesn't exist in user code.
	bool IsBuiltinClass() const { return m_bIsBuiltinClass; }
	void SetBuiltinClass() { m_bIsBuiltinClass = true; }

	//v0.12.4 D1: const-aggregate marker ("const class"). The query
	//walks the SuperClass() chain — inheritance propagates the seal,
	//so a subclass of a const class is sealed too. ResolveClassBases
	//links the chain before any consumer query (field surface checks,
	//store gates) runs.
	bool IsConstAggregate() const
	{
		for (const SnClassDecl* p = this; p; p = p->SuperClass())
			if (p->m_bIsConstAggregate)
				return true;
		return false;
	}
	void SetConstAggregate() { m_bIsConstAggregate = true; }
	//Own declaration marker, without the inheritance walk (user ruling
	//2026-10-31): the subclass-must-be-const declaration check compares
	//it against the base's effective seal.
	bool IsDeclaredConstAggregate() const { return m_bIsConstAggregate; }

	//0.13.1c: abstract-class queries. A bodyless non-native method is an
	//abstract method (grammar-created NF_Abstract | NF_Virtual); an
	//abstract obligation is one whose dispatch winner is still abstract
	//(own re-declaration, or a re-abstraction between here and the
	//concrete ancestor). The walk is on demand — no builder-phase
	//recording — because the per-name contract checks already reject
	//signature mismatches and missing interface methods, leaving exactly
	//"winner still abstract" as the unreported condition.
	void CollectAbstractObligations(std::vector<const SnFunction*> &out,
		const GenericInstanceRegistry *generics = nullptr) const;
	bool IsAbstractClass() const;
	//First same-name non-static method in dispatch order: own members in
	//declaration order, then up the superclass chain (FindMethodByName's
	//order — VmExecutorOpsCalls). Shared by the interface-completeness
	//check and the obligation walk; chain walks stop at synthesized
	//builtin classes and are cycle-guarded like the other walks.
	const SnFunction *FindDispatchWinner(const std::string &name) const;
	//v0.14.32: nearest method whose signature equals `required` (name +
	//parameters + own type-parameter count); nullptr when the chain has
	//no such implementation. Used by interface completeness and abstract
	//obligation resolution now that a name can carry overloads.
	const SnFunction *FindSignatureWinner(const SnFunction &required,
		const GenericInstanceRegistry &generics) const;

	//Phase 8e-3: built-in generic instantiation marker (e.g. List<int>).
	//Set by ExprResolver when creating a synthetic SnClassDecl for a
	//built-in generic type. m_genericTypeArgs carries the resolved type
	//arguments (e.g. {SnInt32} for List<int>); VmBackend reads these to
	//emit OP_Box/OP_Unbox around primitive-T method args/returns.
	bool IsGenericInstantiation() const { return m_bIsGenericInst; }
	void SetGenericInstantiation() { m_bIsGenericInst = true; }
	const std::vector<SnField*>& GenericTypeArgs() const { return m_genericTypeArgs; }
	void SetGenericTypeArgs(std::vector<SnField*> args) { m_genericTypeArgs = std::move(args); }
	//v0.13.9 phase 3: parallel reference marks of the type arguments
	//(NF_Ref read off each argument expression). Only func<...>
	//instantiations carry non-empty marks today; declared templates
	//keep their &-ness on the cloned member signatures instead. On the
	//node — not a side table — so context-free predicates
	//(IsUnboundFuncRef) read a func's signature with no registry handle.
	const std::vector<uint8_t>& GenericRefFlags() const { return m_genericRefFlags; }
	void SetGenericRefFlags(std::vector<uint8_t> flags) { m_genericRefFlags = std::move(flags); }
	//Base name without <...> suffix. For generic instantiations only;
	//Equals Name() for ordinary classes. Used by VmBackend to look up the
	//shared backing CompiledClass (e.g. "List" for List<int>).
	const std::string& BaseName() const
	{ return m_bIsGenericInst ? m_baseName : Name(); }
	void SetBaseName(const std::string& name) { m_baseName = name; }

	//Phase 13: true for synthetic func<...> instantiations (first-class
	//function values). Shared by CastInfo (function handles do not
	//participate in class upcasting), the resolver (delegate binding)
	//and the VM backend (RTK_Func dispatch).
	bool IsFuncType() const
	{ return m_bIsGenericInst && m_baseName == kBuiltinFuncTypeName; }

	//v0.13.7: the Array<E> instantiation row IS the array type (the
	//generic spelling of `T[]` — rank-generic tensor primitives declare
	//their returns this way), so the canonical array-ness predicate
	//covers both spellings at the row level too, the twin of
	//SnExpression::IsArrayValued. Every other class row stays false.
	bool IsArrayType() const override;

	//v0.12.3: true for the interned placeholder node a declared
	//template's type parameter resolves to (created by
	//GenericInstanceRegistry::PlaceholderFor). On the node — not the
	//registry — for the same reason as IsFuncType: the backend's static
	//kind classification (RuntimeTypeKind) reads it with no registry
	//handle and emits RTK_TypeParam for T-typed slots.
	bool IsTypeParamPlaceholder() const { return m_bIsTypeParamPlaceholder; }
	void SetTypeParamPlaceholder() { m_bIsTypeParamPlaceholder = true; }

	//Generic class declaration: the type parameter names written on the
	//declaration (`class Box<T, U>`). Empty for ordinary classes. A
	//declared generic carries signature surfaces only (all members
	//native); the names scope the class body and drive signature
	//substitution at instantiation.
	bool IsGenericDeclaration() const { return !m_typeParamNames.empty(); }
	const std::vector<std::string>& TypeParamNames() const
	{ return m_typeParamNames; }
	void SetTypeParamNames(std::vector<std::string> names)
	{ m_typeParamNames = std::move(names); }

	//v0.13.19 (D-1), v0.13.21 conjunction (D-5): the constraints of the
	//type parameters, index-aligned with TypeParamNames() (names[i] <->
	//constraints[i]); constraints[i] is the parameter's '&' list, each
	//entry checking independently at the instantiation point. Carried
	//from the grammar; the family constraints are
	//read at the instantiation creation throat
	//(TypeParamConstraintChecks.cpp, Task 2).
	const std::vector<SnTypeConstraintList>& TypeParamConstraints() const
	{ return m_typeParamConstraints; }
	//The resolution side binds the nominal targets' pTargetDecl views
	//in place (ResolveTypeParamConstraintTargets).
	std::vector<SnTypeConstraintList>& TypeParamConstraints()
	{ return m_typeParamConstraints; }
	void SetTypeParamConstraints(
		std::vector<SnTypeConstraintList> constraints);

private:
	SnFieldExpr *m_pSuper;
	SnClassDecl *m_pSuperClass;
	SnClassDecl *m_pInstantiatedFrom = nullptr;  //template row of a shell
	std::vector<SnFieldExpr*> m_implementsNames;
	std::vector<SnInterfaceDecl*> m_implements;
	bool m_bIsBuiltinClass = false;
	bool m_bIsConstAggregate = false;
	bool m_bIsGenericInst = false;
	bool m_bIsTypeParamPlaceholder = false;
	std::vector<SnField*> m_genericTypeArgs;
	std::vector<uint8_t> m_genericRefFlags;  //func<...> & marks
	std::string m_baseName;  //e.g. "List" (without <T>) for generic instances
	std::vector<std::string> m_typeParamNames;  //declaration-side template parameters
	std::vector<SnTypeConstraintList> m_typeParamConstraints;
};

//An interface type declaration (e.g. interface IPrintable { void Print(); }).
//Members are method signatures only (no fields, no bodies). An interface is
//"implemented" by a class via the implements clause; the class must declare
//matching methods. Interfaces support multiple implementation (one class may
//implement several), but interfaces themselves cannot extend one another
//in this phase.
class NLANG_COMPILER_API SnInterfaceDecl : public SnFunctionParentField
{
	typedef SnFunctionParentField Super_;
public:
	static const NodeKind	s_Kind			= NK_InterfaceDecl;
	static const NodeBits	s_DefaultFlags	= NF_Type | NF_Field | NF_Plain;
public:
	SnInterfaceDecl(std::string *pName, PtrList<SnField> *pMembers,
		const ISourceLocation &loc);

	~SnInterfaceDecl() override;

	//Interface type IS the type — returns itself.
	SnField *EvalDataType() const override;
	SnField *FindField(const std::string&) const override;
	void Accept(ISyntaxNodeVisitor&) override;
	std::string ToString() const override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;

	//0.13.1c: generic-declaration surface, mirror of the class side.
	//The names are the type parameters written on the declaration
	//(`interface I<T, U>`); they scope the member signatures and drive
	//the substitution at instantiation.
	bool IsGenericDeclaration() const { return !m_typeParamNames.empty(); }
	const std::vector<std::string>& TypeParamNames() const
	{ return m_typeParamNames; }
	void SetTypeParamNames(std::vector<std::string> names)
	{ m_typeParamNames = std::move(names); }
	//v0.13.19 (D-1), v0.13.21 conjunction (D-5): the type parameters'
	//constraints, index-aligned with TypeParamNames() (names[i] ->
	//constraints[i]); constraints[i] is the parameter's '&' list, each
	//entry checking independently at the instantiation point, mirror of
	//the class side. Carried from the grammar; the family constraints
	//are read at the instantiation creation throat
	//(TypeParamConstraintChecks.cpp, Task 2).
	const std::vector<SnTypeConstraintList>& TypeParamConstraints() const
	{ return m_typeParamConstraints; }
	//The resolution side binds the nominal targets' pTargetDecl views
	//in place (ResolveTypeParamConstraintTargets).
	std::vector<SnTypeConstraintList>& TypeParamConstraints()
	{ return m_typeParamConstraints; }
	void SetTypeParamConstraints(
		std::vector<SnTypeConstraintList> constraints);
	//Instantiated-shell markers, mirror of the class side: set by the
	//interface create; GenericTypeArgs carries the resolved arguments and
	//BaseName the erasure identity (the shell shares the template's
	//unqualified name, the same way every List<T> shares "List").
	bool IsGenericInstantiation() const { return m_bIsGenericInst; }
	void SetGenericInstantiation() { m_bIsGenericInst = true; }
	const std::vector<SnField*>& GenericTypeArgs() const
	{ return m_genericTypeArgs; }
	void SetGenericTypeArgs(std::vector<SnField*> args)
	{ m_genericTypeArgs = std::move(args); }
	const std::string& BaseName() const
	{ return m_bIsGenericInst ? m_baseName : Name(); }
	void SetBaseName(const std::string& name) { m_baseName = name; }

	//Template-row backlink, mirror of the class side: set once by
	//GenericInstanceRegistry::AdoptInterfaceInstance (the shell's owner),
	//read by the visibility folds in SyntaxNode.cpp.
	SnInterfaceDecl *InstantiatedFrom() const { return m_pInstantiatedFrom; }
	void InstantiatedFrom(SnInterfaceDecl *pTemplate) { m_pInstantiatedFrom = pTemplate; }

private:
	std::vector<std::string> m_typeParamNames;  //declaration-side template parameters
	std::vector<SnTypeConstraintList> m_typeParamConstraints;
	bool m_bIsGenericInst = false;
	std::vector<SnField*> m_genericTypeArgs;
	std::string m_baseName;
	SnInterfaceDecl *m_pInstantiatedFrom = nullptr;  //template row of a shell
};

//0.9.10 D3: an interface `static const` member. Only the declaration
//contract, the resolver and the backend consult this shape; interface
//fields carry no storage or layout.
inline bool IsInterfaceConstantField(const SnField &field)
{
	if (field.Kind() != NK_ClassField
		|| !field.ContainFlags(NF_Static)
		|| !field.ContainFlags(NF_Const))
		return false;
	auto *pParent = field.Parent();
	return pParent && pParent->Kind() == NK_InterfaceDecl;
}

//The "using" directive in nlang.
//Phase 13 adds the type alias form: "using Name = Type;". The namespace
//form ("using NameSpace;") is unchanged; the two are distinguished by
//the presence of the alias target node.
class NLANG_COMPILER_API SnUsing : public SyntaxNode
{
	friend class ModuleBuilder;
	typedef SyntaxNode Super_;
public:
	static const NodeKind	s_Kind			= NK_Using;
	static const NodeBits	s_DefaultFlags  = NF_NONE;
public:
	//Namespace form: pPath is the namespace path to resolve.
	SnUsing(SnFieldExpr *pPath, const ISourceLocation &loc);

	//Type alias form: pPath is the alias name (a plain name expression),
	//pAliasType is the aliased target type expression.
	SnUsing(SnFieldExpr *pPath, SnFieldExpr *pAliasType,
		const ISourceLocation &loc);

	~SnUsing() override;

	//Is this the type alias form?
	bool IsAlias() const
	{
		return m_pAliasType != nullptr;
	}

	//Get the aliased target type expression (alias form only).
	SnFieldExpr *AliasType() const
	{
		return m_pAliasType;
	}

	//Get the alias name (alias form only; the identifier of the path
	//name expression). Returned by value — SnIdentifierExpr::Name()
	//materializes the string.
	std::string AliasName() const;

	//Get the namespace which is used (namespace form only).
	SnNamespace *Namespace() const
	{
		return m_pNamespace;
	}

	SnFieldExpr *Path() const
	{
		return m_pPath;
	}

	std::string ToString() const override;

	SnField *FindField(const std::string& sName) const override;

	void Accept(ISyntaxNodeVisitor&) override;
protected:
	ImmutableNodeList *ChildrenPtr() const override;
private:
	//The unresolved namespace path / the alias name.
	SnFieldExpr *m_pPath;
	//The aliased target type (null for the namespace form).
	SnFieldExpr *m_pAliasType;
	SnNamespace *m_pNamespace;
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

} //namespace nlang