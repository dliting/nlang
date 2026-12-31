/*-----------------------------------------------------------------------------
	ncomp/intf/SnExpressions.h
	This file define the interfaces of expression syntax nodes in an nlang AST.
-----------------------------------------------------------------------------*/

#pragma once
#include "SyntaxNode.h"
#include "CastInfo.h"
#include <nlang/runtime/Variant.h>
#include <nlang/runtime/NodeContainers.h>
#include <nlang/runtime/AutoPointers.h>
#include <functional>
#include <map>
#include <memory>
#include <vector>
#include <string>
#include <nlang/runtime/StackDump.h>

#ifdef NLANG_ENABLE_LLVM
namespace llvm
{

class Value;

} //namespace llvm
#endif

namespace nlang
{

//v0.12.7: the element of an Array<E> instantiation of the prelude
//template — the generic spelling of the single array type — or null for
//any other node (the bare face name, another generic, a plain type).
//The shared "is this the array type" test alongside the interned token
//(see SnExpression::IsArrayValued). Defined in SnArrayTypeToken.cpp: it
//needs SnClassDecl's full definition.
SnField *ArrayInstantiationElem(SnField *pType);

//The element row of an array-typed row, either spelling of the one
//array type: the interned token peels via ElemTypeOf(), the Array<E>
//instantiation row via ArrayInstantiationElem(). Null when the row is
//not array-typed. The shared derivation for every "admit through
//IsArrayType(), then key on the element" site — a token-only hand
//peel keyed loop-var slots and store gates on the class row instead.
//Defined in SnArrayTypeToken.cpp next to ArrayInstantiationElem.
SnField *ArrayElementRowOf(const SnField *pType);

//v0.12.7: type identity across the two spellings of the single array
//type — interned token and Array<E> instantiation, either side either
//order, recursing on elements (Array<Array<int>> vs int[][] included).
//Annotated x annotated compares ranks (double[] and double[,] stay
//distinct at every compile-time check); only the generic spelling is
//unannotated, matching any token rank — the boundary rank check is the
//`as` cast's runtime job, not this predicate's. Elements compare by
//node identity only (invariance).
//Defined in SnArrayTypeToken.cpp next to ArrayInstantiationElem.
bool SameArrayType(SnField *pLeft, SnField *pRight);

//Builds an ALREADY-RESOLVED type expression for post-resolution node
//synthesis (capture promotion, 0.13.10) from a resolved type ROW: a
//builtin-kind leaf, an array annotation (element + rank, either array
//spelling), or a named reference with the field bound and NF_Resolved
//set. Ordinary synthesized expressions rely on later resolution passes
//to bind m_pField, which never run after resolution — this factory
//produces nodes that are final at birth. The new node owns its spelling
//string; the referred row remains non-owning.
//Defined in builder/LambdaCaptureAnalysis.cpp next to its only consumer.
class SnExpression;
SnExpression *SynthBornResolvedTypeExpr(SnField *pRow,
	const ISourceLocation &loc);

//v2.37 (0.16.31 design §3): the postcondition result reference of a
//rebuilt contract clause (ContractSummaryExpr.h Rebuild). The source
//shape is an identifier NAMED "result", born-resolved to the owning
//function — ContractChecker::Bind keys the name, the verifier's
//call-site store keys the Field. SynthBornResolvedTypeExpr names the
//identifier after the field itself, so the result row builds here.
//Defined in builder/SynthResolvedTypes.cpp.
SnExpression *SynthBornResolvedResultRef(SnField *pRow,
	const ISourceLocation &loc);

//The abstract expression syntax node.
class BuildEnvironment;
class SnClassDecl;
class SnStructDecl;
class SnIdentifierExpr;
class SnMemberExpr;
//Builder-layer accessor (builder/ExprResolver.h). A friend declaration
//looks the name up instead of declaring it, so GCC needs it visible
//before the BindMemberFuncRefToExpected parameter below; MSVC's laxer
//lookup tolerated the omission.
class ExprResolveAccessor;

class NLANG_COMPILER_API SnExpression: public SyntaxNode
{
	friend class ExprResolveAccessor;
	friend class StatementGenerateAccessor;
	//Phase 13: binds a pending bare function reference to an expected
	//func type — free function shared by the expression and statement
	//resolvers (needs the protected EvalDataType setter).
	friend bool BindFuncRefToExpected(BuildEnvironment &env,
		SnIdentifierExpr &idExpr, SnField *pExpected);
	//Phase 13 Step 2: receiver-bound member form of the binder above.
	//0.13.10 Task 5: the accessor parameter serves the inferred
	//generic-static arm (friend-channel clone rebind).
	friend bool BindMemberFuncRefToExpected(BuildEnvironment &env,
		SnMemberExpr &snMember, SnField *pExpected,
		ExprResolveAccessor *pAccessor);
	typedef SyntaxNode Super_;
public:
	SnExpression(NodeKind);

	SnExpression(NodeKind, const ISourceLocation &);

	//Get the resolved data type of this expression.
	SnField *EvalDataType() const
	{
		return m_pEvalDataType;
	}

	//Array-valued type property (array redesign B): DERIVED — the
	//expression is array-valued when its type is the interned array
	//token (SnArrayTypeToken) or an Array<E> instantiation (v0.12.7:
	//the generic spelling of the same single type, spec §4.1).
	//Dispatch sites still ask this before Kind(). Out-of-line: the
	//instantiation test needs SnClassDecl's full definition.
	bool IsArrayValued() const;

	//llvm::Type *MetaType() const
	//{
	//	return m_pEvalDataType ? m_pEvalDataType->MetaType() : nullptr;
	//}

#ifdef NLANG_ENABLE_LLVM
	//Get the LLVM value that evaluated.
	llvm::Value *MetaValue() const
	{
		return m_pMetaValue;
	}
#endif

	SnField *FindField(const std::string& sName) const override;

	//Is this a data expression?
	//A data expression is a data value.
	virtual bool IsDataExpr() const = 0;
protected:
	//Set the the resolved data type of this expression.
	void EvalDataType(SnField *pType)
	{
		m_pEvalDataType = pType;
	}

	//Return a null child list by default.
	ImmutableNodeList *ChildrenPtr() const override;
private:
	//Builds already-resolved type expressions for post-resolution
	//synthesis (capture promotion); needs the protected type setter.
	friend SnExpression *SynthBornResolvedTypeExpr(SnField *pRow,
		const ISourceLocation &loc);
	//v2.37: the rebuilt contract clause's result reference (same channel,
	//dedicated source shape — see the declaration above).
	friend SnExpression *SynthBornResolvedResultRef(SnField *pRow,
		const ISourceLocation &loc);
	SnField *m_pEvalDataType;
#ifdef NLANG_ENABLE_LLVM
	llvm::Value *m_pMetaValue;
#endif
};

/*
The base class of a ordinary expression composites by other expressions.
\See SnCompoundFieldExpr.
*/
class NLANG_COMPILER_API SnCompoundPlainExpr : public SnExpression
{
	typedef SnExpression Super_;
public:
	explicit SnCompoundPlainExpr(NodeKind);

	SnCompoundPlainExpr(NodeKind, const ISourceLocation &);

	~SnCompoundPlainExpr() override;
protected:
	ImmutableNodeList *ChildrenPtr() const override;
private:
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

class BuildEnvironment;

//The base class of the expression refers to a field.
class NLANG_COMPILER_API SnFieldExpr : public SnExpression
{
	friend class ExprResolveAccessor;
	friend class SyntaxTree;
	friend class ContractChecker;
	//Capture promotion (0.13.10): born-resolved type expressions bind the
	//referred field through this protected channel.
	friend SnExpression *SynthBornResolvedTypeExpr(SnField *pRow,
		const ISourceLocation &loc);
	//v2.37: the rebuilt contract clause's result reference binds the
	//referred function through the same protected channel.
	friend SnExpression *SynthBornResolvedResultRef(SnField *pRow,
		const ISourceLocation &loc);
	typedef SnExpression Super_;
public:
	typedef std::function<bool (SnFieldExpr&, BuildEnvironment&)> FieldChecker;
public:
	explicit SnFieldExpr(NodeKind);

	SnFieldExpr(NodeKind, const ISourceLocation &);

	//Get the source field referred by this name expression.
	SnField *Field() const
	{
		return m_pField;
	}

	//Set the type checker.
	void Checker(FieldChecker *pChecker)
	{
		m_pChecker = pChecker;
	}

	/*
	Verify the referred field after the it is resolved.
	This method is often used to verify the referred field according to the
	parent type of this expression.
	Precondition: Field() != nullptr.
	*/
	bool PostResolveCheck(BuildEnvironment &env)
	{
		NLANG_ASSERT(m_pField);
		if (!m_pChecker)  //Needn't to be checked.
			return true;
		return (*m_pChecker)(*this, env);
	}

	virtual bool IsDataExpr() const override;

	//Is this expression an array type (e.g. int[] or T[])?
	//DERIVED from the resolved row (0.13.10): a type expression is
	//array-typed when the row it binds to is — the interned token or
	//the Array<E> instantiation row, either spelling of the one array
	//type (the v0.12.7 dual-spelling twin, once per-subclass). A
	//NAME leaf bound to an array row (a substituted generic formal's
	//clone, an imported stub's leaf, an array alias) answers through
	//the same channel as a spelled Array<E>; the syntactic bracket
	//spelling keeps its own override for the pre-resolution window.
	//Value expressions never enter this channel — they answer
	//IsArrayValued() below.
	virtual bool IsArrayType() const
	{
		SnField* pResolved = Field();
		return pResolved && pResolved->IsArrayType();
	}

	static SnFieldExpr::FieldChecker& DataTypeChecker();
	//0.13.10 Task 5: the expected-type channel's inferred type arguments
	//of a GENERIC function value reference (the value twin of
	//SnInvokeExpr's slot). Non-owning references to tree/registry-owned
	//type fields, indexed by type-parameter ordinal; empty for ordinary
	//references. The backend spells the handle's descriptor row from
	//these; the strict bind predicates read the stamp as the binding
	//proof (a generic declaration never matches a concrete func type by
	//direct signature comparison).
	const std::vector<SnField*>& InferredTypeArgs() const
	{
		return m_inferredTypeArgs;
	}
	void SetInferredTypeArgs(std::vector<SnField*> args)
	{
		m_inferredTypeArgs = std::move(args);
	}
protected:
	SnField *m_pField;
private:
	FieldChecker *m_pChecker;
	std::vector<SnField*> m_inferredTypeArgs;
};

//The expression composite by other expressions.
class NLANG_COMPILER_API SnCompoundFieldExpr : public SnFieldExpr
{
	typedef SnFieldExpr Super_;
public:
	explicit SnCompoundFieldExpr(NodeKind);

	SnCompoundFieldExpr(NodeKind, const ISourceLocation &);

	~SnCompoundFieldExpr() override;
protected:
	ImmutableNodeList *ChildrenPtr() const override;
private:
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

typedef MutableChildNodeList<SnExpression> SnExpressionList;

//v0.13.13a D-3: the postfix invoke carries its callee as a child node so
//the generic tree walks (capture analysis, serialization, diagnostics)
//reach it, but the callee is not an argument: the Params() view filters
//it out and every argument consumer (arity, binding, codegen staging,
//frame walkers, ToString) sees the true argument list. operator() is
//defined after SnInvokeExpr (it needs CalleeExpr()); the shared-children
//+ filtered-view pattern is SnEnumDecl's (KindFieldFilter members).
struct InvokeParamNodeFilter
{
	bool operator()(const Node *pNode) const;
};

//The argument list view of an SnInvokeExpr.
typedef MutableChildNodeList<SnExpression, InvokeParamNodeFilter>
	SnInvokeParamList;

//0.10.10: one entry in a collection initializer — an optional key
//expression and a value expression. The target shape decides how the
//key is read: a value slot (Dict), a field name (bare identifier on
//struct/class), or absent (array/List). Key form is derived from the
//node kind, never from a parser token category.
//Per-entry source location can be retrieved from pValue->Location()
//when needed for diagnostics.
struct InitEntry
{
	SnExpression    *pKey   = nullptr;
	SnExpression    *pValue = nullptr;
};
//0.10.10: the key form of an initializer entry, derived from the key
//node kind — never from a parser token category. Absent = positional,
//identifier = a struct/class field name, any other expression = a Dict
//key. Shared by the resolver's entry-form gate and the codegen arms.
inline bool KeyIsAbsent(const InitEntry &entry)
{
	return entry.pKey == nullptr;
}
inline bool KeyIsIdentifier(const InitEntry &entry)
{
	return entry.pKey && entry.pKey->Kind() == NK_IdentifierExpr;
}

//0.13.10: one lambda parameter item as written in the source. Three
//shapes arrive from the cover grammar's list: an explicit type (`int x`,
//pType + name), a bare name (`x`, name only — the parser folds the
//identifier), or a raw expression item (`x+y`, pValueExpr — rejected by
//the resolver's parameter gate, kept so the diagnostic can quote it).
struct LambdaParam
{
	std::string     name;
	SnFieldExpr    *pType      = nullptr;
	SnExpression   *pValueExpr = nullptr;
};

//Shape predicates over a parsed parameter item — the shared vocabulary
//of the parser's arrow-confirmed reorganization, the resolver's
//parameter gate and the later display/codegen consumers (KeyIsAbsent
//precedent).
inline bool ParamIsTyped(const LambdaParam &param)
{
	return param.pType != nullptr;
}
inline bool ParamIsBare(const LambdaParam &param)
{
	return param.pType == nullptr && param.pValueExpr == nullptr
		&& !param.name.empty();
}
inline bool ParamIsRawExpression(const LambdaParam &param)
{
	return param.pValueExpr != nullptr;
}

//The syntax node of a literal constant expression.
class NLANG_COMPILER_API SnLiteralExpr: public SnExpression
{
	typedef SnExpression Super_;
public:
	static const NodeKind	s_Kind			= NK_LiteralExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression | NF_Const;
public:
	/*
	Construct a literal constant expression by a given C++ value.
	\param type		The runtime constant value type.
	\param value	The C++ value.
	\param loc		The source location of this expression.
	*/
	template<class RTTI_T>
	SnLiteralExpr(RTTI_T &type, typename RTTI_T::CppType value,
		const ISourceLocation &loc) :
		Super_(s_Kind, loc), m_Value(type, value)
	{
		EvalByRTTI(type);
		AddFlags(NF_Imported);
	}

	template<typename CPP_T>
	SnLiteralExpr(NodeKind valueKind, CPP_T value, const ISourceLocation &loc) :
		Super_(s_Kind, loc), m_Value(valueKind, value)
	{
		NLANG_ASSERT(m_Value.Type());
	}

	SnLiteralExpr(RnDataType &, void *pValue);

	~SnLiteralExpr() override;

	Variant &Value()
	{
		return m_Value;
	}

	//Phase 5 D10: rewrite the string payload in place. Sole use: turn a
	//compile-time-resolved stream type-name literal into its declaration's
	//qualified table key (VmBackend::KeyOf spells the same string). Only
	//the RnString data changes — the node kind and type are untouched.
	void RewriteStringValue(const std::string& s)
	{
		*Value().Data().m_String = s;
	}

	virtual bool IsDataExpr() const override;

	void Accept(nlang::ISyntaxNodeVisitor&) override;

	std::string ToString() const override;
private:
	void EvalByRTTI(RnDataType &rtti);
	Variant m_Value;
};

//Phase 9b: interpolated string expression "hello ${expr} world".
//Implemented as OP_Add binary tree — see BuildStringExpr in nlang.y.
//No dedicated AST node required.

/*
The reference to a single identifier.
It can be one of the following forms:
1) A primitive type such as "int", "string", etc.
2) A single field non-primitive type, such as "Object", "MyClass", etc.
3) A named value such as "i", "value", etc.
*/
class NLANG_COMPILER_API SnIdentifierExpr : public SnFieldExpr
{
	typedef SnFieldExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_IdentifierExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnIdentifierExpr(NodeKind builtinKind, const ISourceLocation &loc);

	SnIdentifierExpr(std::string *pName, const ISourceLocation &loc);

	~SnIdentifierExpr() override;

	std::string Name() const
	{
		NLANG_ASSERT(m_upName || Field());
		return m_upName ? *m_upName : Field()->Name();
	}

	const std::string &MetaName() const
	{
		return Field() ? Field()->MetaName() : EmptyMetaName();
	}

	void Accept(ISyntaxNodeVisitor &) override;

	std::string ToString() const override;
private:
	std::unique_ptr<std::string> m_upName;
};

class SnFunction;
class SnFormalParam;  //forward decl (defined in SnData.h); needed for FormalBinding

//Phase 9c: result of binding a call-site argument list to a callee's
//formal parameter list. Each entry describes how formal[i] is satisfied.
//Produced by ExprResolveAccessor::FindFuncByInvoke; consumed by VmBackend
//EmitCallArgs to drive per-formal evaluation (including defaults).
struct FormalBinding
{
	enum Kind
	{
		B_Positional,  //caller provided this formal via positional arg
		B_Named,       //caller provided this formal via name = expr
		B_Default      //caller omitted; use formal's default expression
	};
	Kind            kind;
	SnExpression   *pCallerExpr;  //non-null for B_Positional / B_Named
	SnFormalParam  *pFormal;      //always non-null
};

class SnGenericTypeExpr;

//The syntax node of a function call.
class NLANG_COMPILER_API SnInvokeExpr : public SnCompoundFieldExpr
{
	typedef SnCompoundFieldExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_InvokeExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	/*
	Construct a invoke expression by a given value.
	\param pCalleeName	The function name.
	\param pParams		The concrete parameters.
	\param loc			The source location of this expression.
	*/
	SnInvokeExpr(std::string *pCalleeName,
		UniquePtrList<SnExpression> upParams, const ISourceLocation &loc);

	//v0.13.13a D-3: the postfix call on a general callee expression —
	//`fns[0](1)`, `(cb)(1)`, `mk(1)(2)`. The callee rides as a child
	//expression instead of a name: the value-call resolver channel
	//requires its resolved type to be a func<...> instantiation and the
	//backend materializes it into the delegate slot from the expression.
	//The callee name stays empty for this shape.
	SnInvokeExpr(SnExpression *pCallee,
		UniquePtrList<SnExpression> upParams, const ISourceLocation &loc);

	~SnInvokeExpr() override;

	//Get the param expressions (the postfix callee child, if any, is
	//filtered out of this view — see InvokeParamNodeFilter).
	SnInvokeParamList &Params() const
	{
		return *m_upParams;
	}

	//Get the function name been called.
	const std::string &CalleeName() const
	{
		return *m_upCalleeName;
	}

	//v0.13.13a D-3: the callee expression of a value-call invoke (the
	//postfix-arm shape), nullptr for every name-carrying invoke. The
	//backend's delegate predicate and both frame walkers dispatch on it
	//exactly like the null-callee delegate shape.
	SnExpression *CalleeExpr() const
	{
		return m_pCalleeExpr;
	}

	SnFunction *Callee() const
	{
		//Phase 13: a delegate invoke binds Field() to the func-typed
		//value declaration, not an SnFunction — miscasting it made
		//Release builds read garbage through Params(). Null-safe on
		//purpose: callers (codegen + both frame walkers) dispatch on a
		//null callee for the delegate shape.
		return (Field() && Field()->Kind() == NK_Function)
			? (SnFunction *)(Field()) : nullptr;
	}

	void Accept(nlang::ISyntaxNodeVisitor&) override;

	std::string ToString() const override;

	//Phase 9c: per-formal binding decisions. Empty for invokes that did not
	//go through Phase 9c resolver path (codegen treats empty as "all positional"
	//for backward compatibility).
	const std::vector<FormalBinding>& Bindings() const { return m_Bindings; }
	void SetBindings(std::vector<FormalBinding>&& v) { m_Bindings = std::move(v); }
	bool HasBindings() const { return !m_Bindings.empty(); }

	//0.9.0: set when the invoked name resolves to a class constructor
	//(Foo(args) without new; also the module-qualified shapes.Point(args)
	//form). Null for ordinary calls. Codegen routes to the shared
	//new-object emission; the frame walkers mirror the NewExpr arm.
	//0.9.11 D2: CtorFunction() records the constructor the resolver
	//selected (first declaration-order overload until T6); codegen and
	//the frame walkers must use it instead of re-scanning the owner for
	//the first same-name member.
	SnClassDecl *CtorClass() const { return m_pCtorClass; }
	void CtorClass(SnClassDecl *pCtorClass) { m_pCtorClass = pCtorClass; }
	//0.9.11 D2: the struct twin of CtorClass() — set for `S(args)` and
	//`m.S(args)` constructor invokes on a user struct. Exactly one of
	//CtorClass()/CtorStruct() is non-null on a constructor invoke.
	SnStructDecl *CtorStruct() const { return m_pCtorStruct; }
	void CtorStruct(SnStructDecl *pCtorStruct) { m_pCtorStruct = pCtorStruct; }
	SnFunction *CtorFunction() const { return m_pCtorFunction; }
	void CtorFunction(SnFunction *pCtorFunction) { m_pCtorFunction = pCtorFunction; }
	//v0.12.7: the Array face's dynamic-rank constructor — `Array(dims)`
	//with the instance from the assign-published target. The Array<E>
	//record is not a class object, so codegen routes to the array-alloc
	//emission (OP_AllocArrayDyn), never the shared new-object path.
	SnClassDecl *ArrayDynCtor() const { return m_pArrayDynCtor; }
	void ArrayDynCtor(SnClassDecl *pInstance) { m_pArrayDynCtor = pInstance; }
	//0.13.1a Task 4: the call-site inferred type arguments of a generic
	//callee (D4: signature-boundary substitution, no clone). v0.13.20
	//Task 3: the slot carries a generic METHOD's own arguments too —
	//the callee stays the instance clone the caller addressed; these
	//are the method-own ordinals of its template row (owner-class
	//parameters stay baked into the receiver's instantiation surface).
	//Non-owning references to tree/registry-owned type fields, indexed
	//by type-parameter ordinal; empty for ordinary calls. The
	//backend spells the call's descriptor row from these; the resolver's
	//return-type substitution consumes them at binding time.
	const std::vector<SnField*>& InferredTypeArgs() const
	{
		return m_inferredTypeArgs;
	}
	void SetInferredTypeArgs(std::vector<SnField*> args)
	{
		m_inferredTypeArgs = std::move(args);
	}
	//v0.13.14 (T6): the explicit type-argument head of a rewritten
	//generic-receiver call (`wide<int>(7)`) — the pre-pass detached the
	//whole SnGenericTypeExpr from the misread SnNewExpr and parked it
	//here; MatchInvokeAgainst resolves its arguments into the accessor's
	//seed. The head is a self-contained subtree (base + argument
	//children) owned by this node, out of the child list — the same
	//detached-emission ownership the tensor plan call uses. Null for
	//ordinary invokes.
	SnGenericTypeExpr *ExplicitTypeArgHead() const
	{
		return m_upExplicitTypeArgHead.get();
	}
	void SetExplicitTypeArgHead(SnGenericTypeExpr *pHead)
	{
		m_upExplicitTypeArgHead.reset(pHead);
	}
private:
	std::unique_ptr<std::string> m_upCalleeName;
	std::unique_ptr<SnInvokeParamList> m_upParams;
	//v0.13.13a D-3: the callee child of the postfix-call shape (null for
	//name-carrying invokes); owned through the Children() wiring.
	SnExpression *m_pCalleeExpr = nullptr;
	std::vector<FormalBinding> m_Bindings;
	SnClassDecl *m_pCtorClass = nullptr;
	SnStructDecl *m_pCtorStruct = nullptr;
	SnFunction *m_pCtorFunction = nullptr;
	SnClassDecl *m_pArrayDynCtor = nullptr;
	std::vector<SnField*> m_inferredTypeArgs;
	std::unique_ptr<SnGenericTypeExpr> m_upExplicitTypeArgHead;
};

//The postfix callee child is excluded from the Params() view; an
//unwired node (Parent() null — the list pushes arguments up before
//AddChildTo wires them) is an argument and passes.
inline bool InvokeParamNodeFilter::operator()(const Node *pNode) const
{
	auto pOwner = pNode->Parent();
	if (!pOwner || pOwner->Kind() != NK_InvokeExpr)
		return true;
	return static_cast<const SnInvokeExpr *>(pOwner)->CalleeExpr()
		!= static_cast<const Node *>(pNode);
}

/*
Member field access expression.
For example, "Foo.Bar", "MyNamespace.MyClass", etc.
Every member access express has two components: a context expression and a
member expression. The value of context expression is the parent node of the
member expression.
*/

class NLANG_COMPILER_API SnMemberExpr : public SnCompoundFieldExpr
{
	friend class NameResolver;
	typedef SnCompoundFieldExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_MemberExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnMemberExpr(SnExpression *pOuter, SnIdentifierExpr *pInner,
		const ISourceLocation &loc);

	SnMemberExpr(SnExpression *pOuter, SnInvokeExpr *pInner,
		const ISourceLocation &loc);

	//Get the context expression.
	SnExpression *Outer() const
	{
		return m_pOuter;
	}

	//Get the member expression of the outer.
	SnFieldExpr *Inner() const
	{
		return m_pInner;
	}

	void Accept(nlang::ISyntaxNodeVisitor&) override;

	std::string ToString() const override;

	/*
	Is the expression a name expression?
	In text source code, a name expression is ether an identifier or an
	identifier list concatenated by dots('.'). For example, "foo", "foo.bar",
	"MyClass.myProp.value", etc.
	*/
	bool IsNameExpr() const;

	static FieldChecker& NameExprChecker();

	static FieldChecker & InvokeExprChecker();
private:
	void Init();
	SnExpression *m_pOuter;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
	SnFieldExpr *m_pInner;
};

class BuildEnvironment;

/*
Type name expression.
A type name expression construct from a field name expression.
*/
class NLANG_COMPILER_API SnNameExpr : public SnCompoundFieldExpr
{
	friend class NameResolver;
	typedef SnCompoundFieldExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_NameExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	static SnNameExpr s_Invalid;
public:
	explicit SnNameExpr(RnField &);

	SnNameExpr(SnIdentifierExpr *pExpr, const ISourceLocation &);

	//Construct from a member expression.
	//The expression must be a name expression. \see SnMemberExpr::IsNameExpr().
	SnNameExpr(SnMemberExpr *pExpr, const ISourceLocation &);

	//Get the source codes expression for this type name.
	SnFieldExpr *Expr() const
	{
		return m_pExpr;
	}

	//Get the runtime field from importing.
	RnField *ImportedField() const
	{
		return m_pImportedField;
	}

	const std::string &MetaName() const
	{
		static const std::string empty;
		if (!m_pExpr || !m_pExpr->Field())
			return empty;
		return m_pExpr->Field()->MetaName();
	}

	void Accept(nlang::ISyntaxNodeVisitor &) override;

	std::string ToString() const override;
private:
	SnFieldExpr *m_pExpr;
	RnField *m_pImportedField;
};

//Array type expression (e.g. "int[]").
//Constructed from an element type expression. The element type may itself
//be an array type, naturally supporting multi-dimensional arrays.
class NLANG_COMPILER_API SnArrayTypeExpr : public SnCompoundFieldExpr
{
	typedef SnCompoundFieldExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_ArrayTypeExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnArrayTypeExpr(SnFieldExpr *pElemType, const ISourceLocation &loc,
		uint8_t rank = 1);

	SnFieldExpr *ElementType() const
	{
		return m_pElementType;
	}

	//Comma count + 1: T[] is rank 1, T[,] is rank 2. The jagged gate
	//walks NESTED nodes and never reads this.
	uint8_t Rank() const
	{
		return m_Rank;
	}

	//The bracket spelling IS array syntax — true even before Field()
	//binds (the derived base predicate answers false in that window;
	//declaration-side gates may ask before resolution completes).
	bool IsArrayType() const override
	{
		return true;
	}

	void Accept(ISyntaxNodeVisitor &) override;

	std::string ToString() const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnFieldExpr *m_pElementType;
	uint8_t m_Rank;
};

//Phase 8e-3: Generic type expression (e.g. "List<int>", "Dict<K,V>").
//Constructed from a base type name and a list of type arguments. The base
//must resolve to a built-in generic class; user-defined generics are not
//supported. ExprResolver creates a per-instantiation synthetic SnClassDecl
//(e.g. "List<int>") that carries substituted method signatures while
//sharing a single backing CompiledClass at runtime (erasure model).
class NLANG_COMPILER_API SnGenericTypeExpr : public SnCompoundFieldExpr
{
	typedef SnCompoundFieldExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_GenericTypeExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnGenericTypeExpr(SnFieldExpr *pBase,
		std::vector<SnFieldExpr*> *pTypeArgs,
		const ISourceLocation &loc);

	//The base type name expression (e.g. "List").
	SnFieldExpr *Base() const { return m_pBase; }

	//The type arguments (e.g. [int] or [Point]).
	const std::vector<SnFieldExpr*> &TypeArgs() const
	{
		return *m_upTypeArgs;
	}

	//v0.12.7: Array<E> is the array type's generic spelling — its
	//array-ness derives from the resolved row through the base-class
	//predicate (once a per-class override here; folded 0.13.10 so every
	//leaf shape answers through the one channel).

	void Accept(ISyntaxNodeVisitor &) override;

	std::string ToString() const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnFieldExpr							*m_pBase;
	std::unique_ptr<std::vector<SnFieldExpr*>>	m_upTypeArgs;
};

//Qualified type expression (e.g. "shapes.Point", "pkg.mod.Type").
//A type position naming a type inside another (imported) namespace. The
//last segment is the type name; the preceding segments name its
//namespace/module, mirroring the ns.member expression style. ExprResolver
//looks the type declaration up in that module and binds it. A RESOLVED
//node never reaches codegen as a value (VmBackend::Access(SnQualifiedTypeExpr&)
//raises an internal error if it would); an unresolved one (including a
//malformed chain) is stopped by the failed build after the diagnostic.
class NLANG_COMPILER_API SnQualifiedTypeExpr : public SnCompoundFieldExpr
{
	typedef SnCompoundFieldExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_QualifiedTypeExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnQualifiedTypeExpr(const std::string &first,
		const std::string &second, const ISourceLocation &loc);

	//Append one more segment to the dotted chain (a.b -> a.b.c).
	void AppendSegment(const std::string &seg);

	//Phase 5: a qualified type head whose chain is not made of identifiers
	//(`a.b() v;`) is syntactically reachable but semantically meaningless —
	//the flattener refuses it and the resolver reports it. The node stays
	//unresolved; codegen never sees a resolved malformed chain.
	void MarkMalformed() { m_malformed = true; }
	bool IsMalformed() const { return m_malformed; }

	const std::vector<std::string> &Segments() const
	{
		return m_segments;
	}

	//Namespace path (all but the last segment), joined by dots.
	std::string NamespacePath() const;
	//Type name (the last segment).
	const std::string &TypeName() const;

	void Accept(ISyntaxNodeVisitor &) override;

	std::string ToString() const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	std::vector<std::string> m_segments;
	bool m_malformed = false;
};

//Type cast expression syntax node.
class NLANG_COMPILER_API SnCastExpr : public SnCompoundPlainExpr
{
	friend class NameResolver;
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_CastExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnCastExpr(SnExpression *pSource, TypeCastInfo &, const ISourceLocation &);

	//Get the expression to be cast from.
	SnExpression *Source() const
	{
		return m_pSource;
	}

	//Get the target type to cast to.
	SnField *Target() const
	{
		return m_pTarget;
	}

	//Get the name expression of the target type.
	SnNameExpr *TargetName() const
	{
		return m_pTargetName;
	}

	TypeCastKind CastKind() const
	{
		return m_CastKind;
	}

	//The dual-storage sync contract: m_pSource is a cached typed child
	//(the only one — the target row is a non-child pointer), so a child
	//splice must keep it in step. A tensor-lowered binary can sit here
	//(an implicit-conversion cast wrapping array arithmetic).
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;

	virtual bool IsDataExpr() const override;

	void Accept(nlang::ISyntaxNodeVisitor &) override;

	std::string ToString() const override;
private:
	SnExpression *m_pSource;
	SnField *m_pTarget;
	SnNameExpr *m_pTargetName;
	TypeCastKind m_CastKind;
};

//Phase 8e-1.5: `expr as T` runtime-checked cast expression.
//Created by the parser. ExprResolver fills m_pResolvedTarget and m_CastKind.
//VmBackend emits OP_Unbox (primitive unbox) or OP_CheckCast (class downcast)
//based on the resolved CastKind.
//Deviation from the original (T)expr plan: LALR(1) could not distinguish
//(TypeName)expr from (expr) at parse time without a symbol-table lexer hack.
//The `as` keyword is unambiguous and matches C#/TypeScript/Kotlin syntax.
class NLANG_COMPILER_API SnAsExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_AsExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	//v0.14.31: `expr is Type` reuses this node's operand/target slots under
	//the type-test flag (the two forms share the target grammar and the
	//resolver's target gate; only the emission differs — the test yields
	//bool and never converts).
	SnAsExpr(SnExpression *pOperand, SnFieldExpr *pTargetType,
		const ISourceLocation &loc, bool bTypeTest = false)
		: Super_(s_Kind, loc), m_pOperand(pOperand), m_pTargetType(pTargetType),
		  m_pResolvedTarget(nullptr), m_CastKind(TCK_None),
		  m_bTypeTest(bTypeTest)
	{
		NLANG_ASSERT(pOperand);
		NLANG_ASSERT(pTargetType);
		AddChild(m_pOperand);
		AddChild(m_pTargetType);
	}

	SnExpression *Operand() const { return m_pOperand; }
	//The as-target type slot. Widened from SnNameExpr* in Phase 13 so the
	//alias pre-pass can splice a cloned generic/array alias RHS in place of
	//the parsed name; resolution goes through the generic Accept dispatch.
	SnFieldExpr *TargetType() const { return m_pTargetType; }

	//Filled by ExprResolver.Access(SnAsExpr&).
	SnField *ResolvedTarget() const { return m_pResolvedTarget; }
	TypeCastKind CastKind() const { return m_CastKind; }
	bool IsTypeTest() const { return m_bTypeTest; }
	void SetResolved(SnField *pTarget, TypeCastKind kind)
	{
		m_pResolvedTarget = pTarget;
		m_CastKind = kind;
		AddFlags(NF_Resolved);
	}

	virtual bool IsDataExpr() const override;
	void Accept(nlang::ISyntaxNodeVisitor &) override;
	std::string ToString() const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnExpression *m_pOperand;
	SnFieldExpr	*m_pTargetType;
	SnField		*m_pResolvedTarget;
	TypeCastKind m_CastKind;
	bool m_bTypeTest;
};

//Binary/unary operator expression.
class NLANG_COMPILER_API SnBinaryExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	enum Operator
	{
		OP_Add, OP_Sub, OP_Mul, OP_Div, OP_Mod,
		OP_Less, OP_LessEqual, OP_Greater, OP_GreaterEqual,
		OP_Equal, OP_NotEqual,
		OP_LogicalAnd, OP_LogicalOr,
		OP_Neg, OP_LogicalNot,
		OP_Shl, OP_Shr,
		OP_BitAnd, OP_BitOr, OP_BitXor, OP_BitNot,
	};

	static const NodeKind	s_Kind			= NK_BinaryExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	//Binary operator: left op right
	SnBinaryExpr(Operator op, SnExpression *pLeft, SnExpression *pRight,
		const ISourceLocation &loc);

	//Unary operator: op left
	SnBinaryExpr(Operator op, SnExpression *pLeft,
		const ISourceLocation &loc);

	Operator Op() const { return m_op; }
	//Diagnostic spelling of an operator ("+", "<<", "==", ...) from the
	//single positional table ToString renders through.
	static const char* OperatorSymbol(Operator op);
	SnExpression *Left() const { return m_pLeft; }
	SnExpression *Right() const { return m_pRight; }

	//v0.13.7 array-operator lowering: a numeric-array binary resolves
	//AS a tensor call — resolution binds the selected callee overload
	//and an emission-plan invoke whose params are this node's own
	//operands (unowned references; the operands stay list-owned here
	//until the plan adopts them at bind time, after which the node is
	//childless by design and codegen reads the plan). The emitter
	//lowers flagged nodes through the standard invoke path — the
	//bytecode is identical to a hand-written tensor.* call.
	SnFunction *TensorCallee() const { return m_pTensorCallee; }
	void TensorCallee(SnFunction *pFn) { m_pTensorCallee = pFn; }
	SnInvokeExpr *TensorCallPlan() const { return m_upTensorCall.get(); }
	void TensorCallPlan(std::unique_ptr<SnInvokeExpr> pPlan)
	{
		m_upTensorCall = std::move(pPlan);
	}
	//v0.13.7 failure unwind: a plan whose resolution/match failed hands
	//the operands back before it dies. Re-attach both slots to the child
	//list in the original left-then-right order — the shape the node
	//never would have left — so the slot pointers stay live for the
	//diagnostic that names the expression. The public wrapper over the
	//protected Node::AddChild, per the subclass-wrapper contract.
	void ReattachOperands();

	bool IsDataExpr() const override;
	void Accept(nlang::ISyntaxNodeVisitor &) override;
	std::string ToString() const override;
private:
	Operator m_op;
	SnExpression *m_pLeft;
	SnExpression *m_pRight;
	//v0.13.7 array-operator lowering binding (see the accessors above).
	//The plan invoke is a detached emission node: it adopts the operands
	//out of this node's child list at bind time, so it is the sole
	//owner from then on.
	SnFunction *m_pTensorCallee = nullptr;
	std::unique_ptr<SnInvokeExpr> m_upTensorCall;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
};

class SnClassDecl;

//The "new" expression for object instantiation.
class NLANG_COMPILER_API SnNewExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_NewExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnNewExpr(SnFieldExpr *pClassName, UniquePtrList<SnExpression> upArgs,
		const ISourceLocation &loc);

	~SnNewExpr() override;

	SnFieldExpr *ClassName() const { return m_pClassName; }
	//NOTE: Args() is a view over ALL child nodes. The ctor AddChild's the
	//class-name expression AFTER the ctor args, so the view's LAST element
	//is the class name (a NameExpr for `new Foo`, a GenericTypeExpr for
	//`new List<int>`). Consumers must skip it by identity:
	//`if (&param == ClassName()) continue;`
	SnExpressionList &Args() const { return *m_upArgs; }
	//0.9.11 D2: exactly one of ClassDecl()/StructDecl() is bound on a
	//resolved new-expression (the direct-init `T name(args);` spelling
	//decomposes into one of these). CtorFunction() records the selected
	//constructor (first declaration-order overload until T6); codegen
	//and the frame walkers must use it, never a re-scan of the owner.
	SnClassDecl *ClassDecl() const { return m_pClassDecl; }
	void ClassDecl(SnClassDecl *pClass) { m_pClassDecl = pClass; }
	SnStructDecl *StructDecl() const { return m_pStructDecl; }
	void StructDecl(SnStructDecl *pStruct) { m_pStructDecl = pStruct; }
	SnFunction *CtorFunction() const { return m_pCtorFunction; }
	void CtorFunction(SnFunction *pCtorFunction) { m_pCtorFunction = pCtorFunction; }

	//0.13.1c identity rescue: the verbatim source bytes of the whole
	//`a<b, c>(d)` spelling, captured at reduce time. Non-empty only for
	//the QualifiedGenericReceiver constructor arm — when that spelling
	//turns out to be a misread comparison shape, the rescue re-parses
	//exactly what was written (an AST re-render would compress
	//whitespace and break the column correspondence). Everything else
	//leaves it empty.
	const std::string &SpanText() const { return m_sSpanText; }
	void SpanText(std::string sSpan) { m_sSpanText = std::move(sSpan); }

	bool IsDataExpr() const override;
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnFieldExpr *m_pClassName;
	//The view object is owned by the node and dies with it; the view
	//itself never owns the argument nodes (the child list does).
	std::unique_ptr<SnExpressionList> m_upArgs;
	SnClassDecl *m_pClassDecl;
	SnStructDecl *m_pStructDecl = nullptr;
	SnFunction *m_pCtorFunction = nullptr;
	std::string m_sSpanText;
};

//The "this" expression — refers to the current object in a method.
class NLANG_COMPILER_API SnThisExpr : public SnFieldExpr
{
	typedef SnFieldExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_ThisExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	explicit SnThisExpr(const ISourceLocation &loc);

	bool IsDataExpr() const override;
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;
};

//The "typeName(Type)" expression (v0.13.1 D4): the canonical name
//of a type as a string. The resolver folds concrete types to a
//constant spelling; a bare type parameter (or an instantiation whose
//arguments contain one) reads the receiver's own instantiation at run
//time — a static member has no receiver, so those are rejected there.
//A plain composite (SnCompoundPlainExpr): the node carries a child (the
//type subtree) but refers to no field itself — Field() stays null.
class NLANG_COMPILER_API SnTypeNameExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_TypeNameExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnTypeNameExpr(SnFieldExpr *pType, const ISourceLocation &loc);

	//The type subtree; resolved in place by the resolver.
	SnFieldExpr *TypeRef() const { return m_pType; }

	//Non-empty when the resolver folded the operand to a constant
	//spelling (concrete types only — emission emits the string).
	const std::string &FoldedSpelling() const { return m_foldedSpelling; }
	void SetFoldedSpelling(std::string spelling)
		{ m_foldedSpelling = std::move(spelling); }

	//The receiver's type-argument ordinal when the operand is a bare
	//type parameter (kNoTypeParamOrdinal otherwise); emission reads it
	//for OP_TypeNameArg.
	uint8_t TypeParamOrdinal() const { return m_typeParamOrdinal; }
	void SetTypeParamOrdinal(uint8_t ordinal) { m_typeParamOrdinal = ordinal; }
	static constexpr uint8_t kNoTypeParamOrdinal = 0xFF;

	bool IsDataExpr() const override;
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;
private:
	SnFieldExpr *m_pType;
	std::string m_foldedSpelling;
	uint8_t m_typeParamOrdinal = kNoTypeParamOrdinal;
};

//The "default(T)" expression (v0.13.20, spec D-9): the documented
//zero of the named type. The resolver classifies the resolved operand:
//a BARE type parameter takes the runtime arm (the routed ordinal reads
//the executing frame's descriptor cell and the VM materializes the
//zero of the instantiated kind); every concrete kind folds to the
//compile-time zero, lowered by kind at emission. An instantiation
//over an open parameter (`default(Box<T>)` in a generic body) is a
//reference type — it folds to null like any class kind; only the
//bare parameter needs the runtime arm. A plain composite
//(SnCompoundPlainExpr): the node carries a child (the type subtree)
//but refers to no field itself — Field() stays null.
class NLANG_COMPILER_API SnDefaultExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_DefaultExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnDefaultExpr(SnFieldExpr *pType, const ISourceLocation &loc);

	//The type subtree; resolved in place by the resolver.
	SnFieldExpr *TypeRef() const { return m_pType; }

	//The resolved target row, set on the concrete arm (the emitter's
	//kind dispatch reads it).
	SnField *ResolvedTarget() const { return m_pResolved; }
	void SetResolved(SnField *pTarget);

	//The receiver's type-argument ordinal when the operand is a bare
	//type parameter (kNoTypeParamOrdinal otherwise); emission reads it
	//for OP_Default_T.
	uint8_t TypeParamOrdinal() const { return m_typeParamOrdinal; }
	void SetTypeParamOrdinal(uint8_t ordinal) { m_typeParamOrdinal = ordinal; }
	static constexpr uint8_t kNoTypeParamOrdinal = 0xFF;

	bool IsDataExpr() const override;
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;
private:
	SnFieldExpr *m_pType;
	SnField *m_pResolved = nullptr;
	uint8_t m_typeParamOrdinal = kNoTypeParamOrdinal;
};

//Array subscript access expression (e.g. arr[i]).
//0.9.0: the node doubles as a sized array creation (`int[n]` / `Foo[n]`)
//when the base identifier resolves as a TYPE — see NewArrayElem().
class NLANG_COMPILER_API SnSubscriptExpr : public SnCompoundFieldExpr
{
	typedef SnCompoundFieldExpr Super_;
	friend class ExprResolveAccessor;
	//v0.14.8: the slice-assign rollback transfers the read's children
	//through the statement's accessor (the Node::AddChild/RemoveChild
	//pair is protected; the friendship lets the lowering's rollback
	//reach the view's child list).
	friend class StatementResolveAccessor;
public:
	static const NodeKind	s_Kind			= NK_SubscriptExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnSubscriptExpr(SnExpression *pArray, SnExpression *pIndex,
		const ISourceLocation &loc);
	//Stage-2: comma index lists — a[i, j, k] (and the creation twin
	//T[2, 3]). Takes ownership of the adopted pointers.
	SnSubscriptExpr(SnExpression *pArray,
		UniquePtrList<SnExpression> upIndices, const ISourceLocation &loc);

	SnExpression *Array() const { return m_pArray; }
	//All indices in source order: rank-1 subscripts hold exactly one,
	//rank-N rectangular subscripts hold exactly N (the creation twin
	//holds the N dimensions).
	const std::vector<SnExpression *> &Indices() const { return m_pIndices; }
	//First index, or null (dict/string/container paths are inherently
	//single-index and read this convenience).
	SnExpression *Index() const
	{
		return m_pIndices.empty() ? nullptr : m_pIndices.front();
	}

	//0.9.0: set when the base identifier resolves as a TYPE rather than a
	//value (`int[n]` / `Foo[n]` creation). Non-owning element type field;
	//the index child doubles as the size expression.
	SnField *NewArrayElem() const { return m_pNewArrayElem; }
	void NewArrayElem(SnField *p) { m_pNewArrayElem = p; }

	//v0.14.21 fancy-read lowering: an int32-array subscript item `a[idx]`
	//resolves AS a tensor.index.gather1d call — resolution binds the selected
	//callee overload and an emission-plan invoke whose params are the
	//base and the index item (the v0.13.7 binary lowering channel
	//relocated; the node is childless by design between bind and emit,
	//and the emitter lowers the plan through the standard invoke path —
	//the bytecode is identical to a hand-written tensor.index.gather1d call).
	SnFunction *TensorCallee() const { return m_pTensorCallee; }
	void TensorCallee(SnFunction *pFn) { m_pTensorCallee = pFn; }
	SnInvokeExpr *TensorCallPlan() const { return m_upTensorCall.get(); }
	void TensorCallPlan(std::unique_ptr<SnInvokeExpr> pPlan)
	{
		m_upTensorCall = std::move(pPlan);
	}
	//v0.14.21 failure unwind: a plan whose param resolution or match
	//failed hands the items back before it dies. Re-attach the base
	//then the index items in the ctor's original order, so the slot
	//pointers stay live for the diagnostic that names the expression.
	void ReattachItems();

	bool IsDataExpr() const override { return true; }
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnExpression *m_pArray;
	std::vector<SnExpression *> m_pIndices;
	SnField *m_pNewArrayElem = nullptr;
	//v0.14.21 fancy-read lowering binding (see the accessors above). The
	//plan invoke is a detached emission node: it adopts the base and the
	//index item out of this node's child list at bind time, so it is the
	//sole owner from then on.
	SnFunction *m_pTensorCallee = nullptr;
	std::unique_ptr<SnInvokeExpr> m_upTensorCall;
};

//v0.12.7 Task 11: one slice item of a subscript list — `head:stop:step`
//with every part optional (a[:], a[1:], a[:3], a[::2], a[::-1]). The
//item rides SnSubscriptExpr's index vector; a subscript holding at
//least one of these resolves to a depth-one view, an all-scalar
//subscript stays an element read. Null parts are absent children —
//their presence is what the emitter folds into the existence bitmask.
class NLANG_COMPILER_API SnSliceItemExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_SliceItemExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnSliceItemExpr(SnExpression *pHead, SnExpression *pStop,
		SnExpression *pStep, const ISourceLocation &loc);

	SnExpression *Head() const { return m_pHead; }
	SnExpression *Stop() const { return m_pStop; }
	SnExpression *Step() const { return m_pStep; }

	bool IsDataExpr() const override { return true; }
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnExpression *m_pHead;
	SnExpression *m_pStop;
	SnExpression *m_pStep;
};

//Array allocation expression (e.g. new int[10]).
class NLANG_COMPILER_API SnNewArrayExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_NewArrayExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnNewArrayExpr(SnFieldExpr *pElemType, SnExpression *pSize,
		const ISourceLocation &loc);

	~SnNewArrayExpr() override;

	SnFieldExpr *ElementType() const { return m_pElemType; }
	SnExpression *Size() const { return m_pSize; }

	bool IsDataExpr() const override;
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnFieldExpr *m_pElemType;
	SnExpression *m_pSize;
};

//Phase 8e-6: Collection initializer literal.
//  - Bare array/list form:    [e1, e2, ...]            (LHS-inferred)
//  - Explicit dict/struct:    new Type{ k: v, ... }     (Type mandatory)
//Bare `{...}` form was dropped (LALR(1) conflict with Paragraph block).
//Resolver dispatches on resolved target type. Codegen lowers via
//existing alloc/new/method-call/field-store opcodes (no new opcode).
class NLANG_COMPILER_API SnInitListExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_InitListExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	//pExplicitType is nullptr for the bare form. For `new Type{...}`,
	//pExplicitType carries the Type expression (NameExpr/GenericTypeExpr).
	//isArrayForm distinguishes `[...]` (true) from `{...}` (false).
	//Both forms share the unified entry list; array/List entries carry
	//no key expression, Dict entries always do.
	SnInitListExpr(SnFieldExpr *pExplicitType,
		std::vector<InitEntry> entries, bool isArrayForm,
		const ISourceLocation &loc);

	~SnInitListExpr() override;

	SnFieldExpr *ExplicitType() const { return m_pExplicitType; }
	const std::vector<InitEntry> &Entries() const { return m_entries; }
	bool IsArrayForm() const { return m_isArrayForm; }

	//One row predicate for bracket-form array literals, shared by the
	//resolver shape gate, the ND emitter walk and the frame walkers:
	//a row is a bracket-form init list; brace forms (List/Dict/struct/
	//class literals) are leaf values. Every consumer calls this single
	//function, so the gate and the emitter cannot drift apart.
	static bool IsBracketForm(const SnExpression *pExpr)
	{
		return pExpr && pExpr->Kind() == NK_InitListExpr
			&& static_cast<const SnInitListExpr*>(pExpr)->IsArrayForm();
	}

	//For the bare `[...]` form, the parent context (AssignStmt resolver)
	//sets the inferred target field from the LHS before this node resolves.
	//Nullptr until the parent populates it. The resolver uses this only
	//when ExplicitType is null.
	SnField *InferredTarget() const { return m_pInferredTarget; }
	void InferredTarget(SnField *pT) { m_pInferredTarget = pT; }

	//Resolver write-back for the array-form element-type gate: after a
	//FixupExprType wrap replaces an entry's child expression, the
	//typed-slot mirror must point at the new SnCastExpr (Children() is
	//already updated by the fixup itself).
	void SetEntryValue(size_t nIdx, SnExpression *pValue)
	{
		m_entries[nIdx].pValue = pValue;
	}

	//Resolver write-back for the Dict key-slot cast (mirrors
	//SetEntryValue for the value slot).
	void SetEntryKey(size_t nIdx, SnExpression *pKey)
	{
		m_entries[nIdx].pKey = pKey;
	}

	//0.9.11 T6 (D10): the zero-formal constructor the resolver selected
	//for a class-shaped init list (CheckClassInitListForm); codegen and
	//the frame walkers call through it instead of scanning for the first
	//same-name member. Null = no selection (array/List/Dict/struct forms
	//and the table path). Non-owning: the ctor member belongs to the
	//class declaration.
	SnFunction *CtorFunction() const { return m_pCtorFunction; }
	void CtorFunction(SnFunction *pCtorFunction)
	{ m_pCtorFunction = pCtorFunction; }

	bool IsDataExpr() const override;
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnFieldExpr                 *m_pExplicitType;        //nullptr for bare form
	std::vector<InitEntry>       m_entries;              //empty allowed
	bool                         m_isArrayForm;
	SnField                     *m_pInferredTarget = nullptr;  //parent-set, bare form
	SnFunction                  *m_pCtorFunction = nullptr;    //resolver-set, class form
};

class SnParagraph;
class SnLocalVar;

//The lambda expression `(params) -> body` (0.13.10). Parse-layer only in
//this task: the resolver/codegen arms land with the typing tasks, so a
//lambda reaching resolution asserts through the accessor catch-alls.
//Exactly one of ExprBody()/BlockBody() is non-null. Params() items are
//typed, bare or raw-expression (see LambdaParam).
class NLANG_COMPILER_API SnClassDecl;
class NLANG_COMPILER_API SnFunction;

class NLANG_COMPILER_API SnLambdaExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
	//The typing arm rewrites m_pExprBody after the cast fixup splice
	//(the FixupExprType caller duty — the list node is replaced, the
	//dual-storage mirror follows here).
	friend class ExprResolveAccessor;
public:
	static const NodeKind	s_Kind			= NK_LambdaExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	//Takes ownership of every node carried by the params and of both
	//body slots. Children() order: each param's type then raw item, then
	//the body (dual-storage contract — typed mirrors beside the list).
	SnLambdaExpr(std::vector<LambdaParam> params,
		SnExpression *pExprBody, SnParagraph *pBlockBody,
		const ISourceLocation &loc);

	~SnLambdaExpr() override;

	const std::vector<LambdaParam> &Params() const { return m_params; }
	SnExpression *ExprBody() const { return m_pExprBody; }
	SnParagraph *BlockBody() const { return m_pBlockBody; }

	//The parent-set expected function type (the SnInitListExpr
	//InferredTarget channel): nullptr until the parent populates it.
	SnField *InferredTarget() const { return m_pInferredTarget; }
	void InferredTarget(SnField *pT) { m_pInferredTarget = pT; }

	bool IsDataExpr() const override;
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;

	//0.13.10: the parameter descriptors — one SnLocalVar per parameter,
	//created by the resolver's typing arm (a typed param mirrors its
	//written token's resolved field; a bare param takes the expected
	//type's positional argument). Lightweight descriptors like the
	//paragraph locals: never child nodes, but owned here. The name map
	//backs the body's name lookup (FindField answers them before the
	//parent chain, so a parameter shadows outer scopes).
	const std::vector<std::unique_ptr<SnLocalVar>> &ParamLocals() const
	{
		return m_upParamLocals;
	}
	SnLocalVar *AddParamLocal(const std::string &sName,
		SnField *pTypeField, const ISourceLocation &loc);
	SnField *FindParamLocal(const std::string &sName) const;
	SnField *FindField(const std::string &sName) const override;

	//0.13.10: return bookkeeping for the 「块体无return即void」 check —
	//the statement resolver marks every value return it resolves inside
	//the block; the typing arm reads the mark after the walk.
	void SetBlockHasValueReturn() { m_bBlockHasValueReturn = true; }
	bool HasBlockValueReturn() const { return m_bBlockHasValueReturn; }

	//0.13.10 Task 6: the capture lowering write-back — the synthesized
	//display class hosting the captured storage and the synthetic
	//method the body compiles into (both owned by the environment's
	//class/function registries, non-owning here). Null until the
	//capture pass runs (a null pair past resolution means the lambda
	//was typed but the capture pass never saw it — internal error).
	const SnClassDecl *DisplayClass() const { return m_pDisplayClass; }
	SnClassDecl *DisplayClass() { return m_pDisplayClass; }
	void DisplayClass(SnClassDecl *pClass) { m_pDisplayClass = pClass; }
	SnFunction *SyntheticMethod() const { return m_pSyntheticMethod; }
	void SyntheticMethod(SnFunction *pMethod)
	{
		m_pSyntheticMethod = pMethod;
	}

	//0.13.10 Task 6: moves the body out of the lambda into the synthetic
	//method's paragraph (capture lowering). Detaching the child from the
	//ownership list AND nulling the dual-storage mirror — a dangling
	//mirror behind ExprBody()/BlockBody() would be a landmine for any
	//later ToString/walk.
	SnExpression *DetachExprBody();
	SnParagraph *DetachBlockBody();
	//The capture walk's Phase 0 hands an expression body its return
	//paragraph BEFORE the walk (expression-body nesting must anchor like
	//block-body nesting); this adopts that paragraph under the same
	//dual-storage contract as the constructor's block-body arm.
	void AdoptBlockBody(SnParagraph *pBody);
private:
	std::vector<LambdaParam>     m_params;
	SnExpression                *m_pExprBody  = nullptr;
	SnParagraph                 *m_pBlockBody = nullptr;
	SnField                     *m_pInferredTarget = nullptr;
	bool                         m_bBlockHasValueReturn = false;
	std::vector<std::unique_ptr<SnLocalVar>> m_upParamLocals;
	std::map<std::string, SnLocalVar *>        m_paramLookup;
	SnClassDecl                 *m_pDisplayClass = nullptr;
	SnFunction                  *m_pSyntheticMethod = nullptr;
};

//Phase 9c: named argument expression `name = expr` at call sites.
//Wraps an inner expression with a parameter name. ExprResolver extracts the
//name and binds to the matching formal parameter; codegen treats the node
//as transparent (uses Inner() directly via the resolved BindingMap).
class NLANG_COMPILER_API SnNamedArgExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_NamedArgExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnNamedArgExpr(std::string *pName, SnExpression *pInner,
		const ISourceLocation &loc)
		: Super_(s_Kind, loc), m_pInner(pInner)
	{
		NLANG_ASSERT(pName);
		NLANG_ASSERT(pInner);
		m_upName.reset(pName);
		AddChild(m_pInner);
	}

	const std::string &Name() const { return *m_upName; }
	SnExpression *Inner() const { return m_pInner; }

	bool IsDataExpr() const override;
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;
private:
	std::unique_ptr<std::string> m_upName;
	SnExpression                 *m_pInner;
};

//Phase 9e: out argument expression `out ident` at call sites.
//Wraps the inner identifier of the retired `out ident` argument spelling.
//v0.13.9 phase 4: the grammar arm stays as a diagnostic anchor only —
//resolution logs the migration diagnostic and leaves the node
//unresolved; no binding or codegen path consumes it anymore.
class NLANG_COMPILER_API SnOutArgExpr : public SnCompoundPlainExpr
{
	typedef SnCompoundPlainExpr Super_;
public:
	static const NodeKind	s_Kind			= NK_OutArgExpr;
	static const NodeBits	s_DefaultFlags	= NF_Expression;
public:
	SnOutArgExpr(SnExpression *pInner, const ISourceLocation &loc)
		: Super_(s_Kind, loc), m_pInner(pInner)
	{
		NLANG_ASSERT(pInner);
		AddChild(m_pInner);
	}

	SnExpression *Inner() const { return m_pInner; }

	bool IsDataExpr() const override;
	void Accept(ISyntaxNodeVisitor &) override;
	std::string ToString() const override;
private:
	SnExpression                 *m_pInner;
};

} //namespace nlang
