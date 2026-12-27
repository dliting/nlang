/*-----------------------------------------------------------------------------
	ncomp/intf/SnStatements.h
	This file define the interface of statement syntax nodes in an nlang AST.
-----------------------------------------------------------------------------*/

#pragma once
#include "SnExpressions.h"
#include <memory>
#include <vector>
#include <map>
#include <algorithm>

namespace nlang
{

class SnClassDecl;
class SnClassField;

/*
Lightweight local variable descriptor.
Unlike SnFormalParam (which owns its type and init expressions via AddChild),
SnLocalVar only stores a reference to the resolved type field. This avoids
double-parenting: the type expression is already owned by SnLocalDeclStmt,
so we cannot pass it to another node that calls AddChild.
*/
class NLANG_COMPILER_API SnLocalVar : public SnField
{
	typedef SnField Super_;
public:
	//SnLocalVar is not a real AST node — it's a lightweight descriptor
	//used for local variable registration. It uses NK_FormalParam as
	//its kind because it's semantically similar (a named variable slot)
	//but doesn't participate in the Visitor pattern.

	SnLocalVar(const std::string &sName, SnField *pTypeField,
		const ISourceLocation &loc) :
		Super_(NK_FormalParam, FA_Public, NF_NONE,
			new std::string(sName), loc),
		m_pTypeField(pTypeField), m_bIsArray(false)
	{
	}

	SnField *EvalDataType() const override
	{
		return m_pTypeField;
	}

	bool IsArrayType() const override
	{
		return m_bIsArray;
	}

	void SetArrayType(bool b)
	{
		m_bIsArray = b;
	}

	SnField *FindField(const std::string&) const override
	{
		return nullptr;
	}

	//Capture promotion (0.13.10): the display-class field this local was
	//promoted into, or null when the local keeps frame storage.
	SnClassField *DisplayField() const
	{
		return m_pDisplayField;
	}

	void SetDisplayField(SnClassField *pField)
	{
		m_pDisplayField = pField;
	}

	//Frame slot index stamped by the backend when this declarator declares
	//a static local (kInvalidStaticSlot when it does not). The synthetic
	//capture methods have no staticLocalSlots entry, so classification
	//prefers this stamp over the owning function's map.
	static const uint16_t	kInvalidStaticSlot	= 0xFFFF;
	uint16_t StaticSlotIdx() const
	{
		return m_iStaticSlotIdx;
	}

	void SetStaticSlotIdx(uint16_t idx)
	{
		m_iStaticSlotIdx = idx;
	}

	void Accept(ISyntaxNodeVisitor&) override
	{
		//SnLocalVar is a lightweight descriptor, not a real AST node.
	}
	ImmutableNodeList *ChildrenPtr() const override
	{
		return nullptr;
	}

private:
	SnField *m_pTypeField;
	bool m_bIsArray;
	SnClassField *m_pDisplayField = nullptr;
	uint16_t m_iStaticSlotIdx = kInvalidStaticSlot;
};

//The abstract base class of a statement syntax node.
class NLANG_COMPILER_API SnStatement: public SyntaxNode
{
	typedef SyntaxNode Super_;
public:
	SnStatement(NodeKind, const ISourceLocation&);

	~SnStatement() override;
private:
	ImmutableNodeList *ChildrenPtr() const override;
private:
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

typedef MutableChildNodeList<SnStatement> SnStatementList;

/*
A group of sequential statements.
A paragraph would include some local declarations(variables/constants).
*/
class NLANG_COMPILER_API SnParagraph: public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_Paragraph;
	static const NodeBits	s_DefaultFlags	= NF_Statement;
public:
	SnParagraph(UniquePtrList<SnStatement> upStmts, const ISourceLocation &);

	//Get the statements in this paragraph.
	//@{
	const SnStatementList& Statements() const
	{
		return *m_upStatements;
	}

	SnStatementList& Statements()
	{
		return *m_upStatements;
	}
	//@}

	//Register a local variable.
	bool AddLocal(const std::string &sName, SnField *pField);

	//Find a local variable by name.
	SnField *FindLocal(const std::string &sName) const;

	//0.13.10 Task 9 (loop-scoped heads): a loop-head declaration scopes
	//to its statement — it registers into the enclosing map (name lookup
	//walks parent chains, and the loop header expressions are not inside
	//the body paragraph), shadowing any outer binding. The resolver
	//restores the map when the loop's subtree is done: the displaced
	//binding comes back, or the name disappears when there was none.
	SnField *SwapLocal(const std::string &sName, SnField *pField);
	void RestoreLocal(const std::string &sName, SnField *pPrevious);

	//Capture promotion (0.13.10): the synthesized display class holding
	//this paragraph's captured locals (and the lambdas anchored here),
	//or null when nothing in this paragraph is captured.
	SnClassDecl *DisplayClass() const
	{
		return m_pDisplayClass;
	}

	void SetDisplayClass(SnClassDecl *pClass)
	{
		m_pDisplayClass = pClass;
	}

	//0.13.10 Task 9: this paragraph is activated once per loop
	//iteration. The owner is the loop body paragraph itself for the
	//nearest enclosing loop; nested paragraphs inherit that owner until
	//an inner loop supplies a new one.
	SnParagraph *LoopActivationOwner() const
	{
		return m_pLoopActivationOwner;
	}

	void SetLoopActivationOwner(SnParagraph *pOwner)
	{
		m_pLoopActivationOwner = pOwner;
	}

	void AddLoopHeadLocal(SnField *pLocal)
	{
		if (std::find(m_loopHeadLocals.begin(), m_loopHeadLocals.end(),
			pLocal) == m_loopHeadLocals.end())
			m_loopHeadLocals.push_back(pLocal);
	}

	const std::vector<SnField *> &LoopHeadLocals() const
	{
		return m_loopHeadLocals;
	}

	//0.13.10 Task 9: the loop-head locals this body actually hosts in
	//its per-iteration display — the subset stamped NF_Captured by the
	//capture synthesis (registration in the analysis walk records every
	//head, captured or not, because the stamps land after the walk).
	//Uncaptured heads keep plain declaration slots: no display field
	//exists for them, so the carry/copy emitters must never reach them.
	std::vector<SnField *> CapturedLoopHeads() const
	{
		std::vector<SnField *> captured;
		for (auto *pHead : m_loopHeadLocals)
			if (pHead->ContainFlags(NF_Captured))
				captured.push_back(pHead);
		return captured;
	}

	//0.13.10 Task 9: this loop body hosts captured loop-head locals in
	//its per-iteration display. The single predicate behind the for
	//back-edge value carry-over, the foreach raw-slot copy, and the
	//walker's eval-area claim mirror — one definition keeps the sites
	//from drifting apart. (Loop-body display activation itself needs no
	//predicate: the emitter's owner-filtered walk answers it.)
	bool HasCapturedLoopHeads() const
	{
		return LoopActivationOwner() == this
			&& !CapturedLoopHeads().empty();
	}

	std::string ToString() const override;

	SnField *FindField(const std::string& sName) const override;

	void Accept(nlang::ISyntaxNodeVisitor&) override;

	~SnParagraph() override;
private:
	std::unique_ptr<SnStatementList> m_upStatements;
	std::map<std::string, SnField*> m_Locals;
	SnClassDecl *m_pDisplayClass = nullptr;
	SnParagraph *m_pLoopActivationOwner = nullptr;
	std::vector<SnField *> m_loopHeadLocals;
};

//The syntax node represent a "return" statement.
class NLANG_COMPILER_API SnReturnStmt: public SnStatement
{
	friend class StatementResolveAccessor;
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_ReturnStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;
public:
	/*
	Constructor.
	The result expression will be owned by this statement.
	*/
	explicit SnReturnStmt(SnExpression* pResult, const ISourceLocation&);

	//Get the result.
	SnExpression* Result() const
	{
		return m_pResult;
	}

	std::string ToString() const override;

	SnField *FindField(const std::string& sName) const override;

	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnExpression *m_pResult;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnReturnStmt.m_pResult
};

class NLANG_COMPILER_API SnInvokeStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_InvokeStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;
public:
	SnInvokeStmt(SnMemberExpr *, const ISourceLocation&);

	SnInvokeStmt(SnInvokeExpr *, const ISourceLocation&);

	//v0.13.14 (T6): the generic-receiver statement arm —
	//`wide<int>(7);` parses as the constructor shape (an SnNewExpr
	//carrying the explicit type-argument head); the resolver's
	//generic-call rewrite turns it into the invoke the user wrote, and
	//a declined rewrite resolves as a discarded construction.
	SnInvokeStmt(SnNewExpr *, const ISourceLocation&);

	//Get the invoke expression.
	SnExpression *Expr() const
	{
		return m_pExpr;
	}

	std::string ToString() const override;

	SnField *FindField(const std::string& sName) const override;

	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	//Holds any of the three ctor shapes; every consumer reads it
	//through Expr() and dispatches on the node kind.
	SnExpression *m_pExpr;
public:
	//The dual-storage sync contract (SyntaxNode.h): the generic-call
	//pre-pass swaps the constructor-shape child for the rewritten
	//invoke, so the cached pointer must follow the swap.
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnInvokeStmt.m_pExpr
};

/*
Local variable declaration statement.
*/
class NLANG_COMPILER_API SnLocalDeclStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_LocalDeclStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	//A single variable declaration.
	struct LocalDecl
	{
		std::string name;
		SnExpression *pInitExpr;  //may be nullptr
		//0.9.0 declarator payload (grammar-allocated; the ctor-arg
		//expressions are regular children of the statement — dual
		//storage like pInitExpr — and the resolver detaches them into
		//a synthesized SnNewExpr, then deletes the emptied container;
		//null on every path that reaches codegen).
		PtrList<SnExpression> *pCtorArgs = nullptr;  //`T name(args);`
		//0.9.0: size expression of `T name[n];` — dual storage like
		//pInitExpr; the resolver detaches it into a synthesized
		//SnNewArrayExpr (an owning child, never deleted by hand).
		SnExpression *pArraySize = nullptr;
		//0.10.7 D2: set by the resolver when this declarator's slot is
		//an array handle (size payload present). Codegen keys the slot
		//kind on it: the statement type stays the head type for every
		//declarator, and the pArraySize payload is consumed during
		//resolution, so this flag is the only array-ness signal that
		//reaches codegen for a sized declarator.
		bool bArrayType = false;
		//v0.13.9 phase 3 Task 4: the declarator's SnLocalVar descriptor,
		//set by CreateDeclaratorLocal. Codegen reads its NF_Promoted
		//flag to compile the slot as a stable boxed record instead of a
		//bare value slot. The declarator owns the descriptor: the
		//resolver hands it over once, and SnParagraph::m_Locals only
		//borrows it for name lookup, so the descriptor lives exactly
		//as long as its declaring statement.
		std::unique_ptr<SnLocalVar> pNode;
	};

	SnLocalDeclStmt(SnFieldExpr *pType,
		std::vector<LocalDecl> *pDecls, const ISourceLocation &loc);

	//Phase 9a: const local variant. isConst=true marks all declared
	//locals as NF_Const (assignment after declaration = compile error,
	//declaration must include an initializer).
	SnLocalDeclStmt(SnFieldExpr *pType,
		std::vector<LocalDecl> *pDecls, bool isConst,
		const ISourceLocation &loc);

	//v0.12.6: flagged variant — NF_Static (static local) and NF_Const
	//(const local) ride one flags word; the two ctors above delegate
	//here. NF_Static declarations are validated by the resolver and
	//gain slot-backed storage in later tasks.
	SnLocalDeclStmt(SnFieldExpr *pType,
		std::vector<LocalDecl> *pDecls, NodeBits nodeFlags,
		const ISourceLocation &loc);

	//v0.16.27: the declarator-payload shells (LocalDecl::pCtorArgs) are
	//grammar-allocated lists; the resolver deletes them on every path
	//that reaches it and nulls the slot. This sweep closes the remaining
	//paths — a parse-abort discard or a teardown before resolution — so
	//the shells die with the statement exactly once either way.
	~SnLocalDeclStmt();

	//Get the type name expression.
	SnFieldExpr *Type() const { return m_pType; }

	//Phase 9a: const-ness flag.
	bool IsConst() const { return (m_nodeFlags & NF_Const) != 0; }

	//v0.12.6: declaration flags (NF_Static / NF_Const bits).
	NodeBits NodeFlags() const { return m_nodeFlags; }

	//Get the declarations.
	const std::vector<LocalDecl> &Decls() const { return *m_upDecls; }
	std::vector<LocalDecl> &Decls() { return *m_upDecls; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnFieldExpr *m_pType;
	std::unique_ptr<std::vector<LocalDecl>> m_upDecls;
	NodeBits m_nodeFlags = NF_NONE;
};

/*
Assignment statement.
*/
class NLANG_COMPILER_API SnAssignStmt : public SnStatement
{
	friend class StatementResolveAccessor;
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_AssignStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnAssignStmt(SnExpression *pLeft, SnExpression *pRight,
		const ISourceLocation &loc);

	SnExpression *Left() const { return m_pLeft; }
	SnExpression *Right() const { return m_pRight; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnExpression *m_pLeft;
	SnExpression *m_pRight;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnAssignStmt.m_pRight
};

//Compound assignment statement (e.g. x += 1, arr[i] *= 2).
//Phase 9a: left-value is evaluated only once (read-modify-write).
class NLANG_COMPILER_API SnCompoundAssignStmt : public SnStatement
{
	friend class StatementResolveAccessor;
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_CompoundAssignStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	//op: the underlying binary operator (OP_Add, OP_Sub, OP_Mul, OP_Div, OP_Mod)
	SnCompoundAssignStmt(SnBinaryExpr::Operator op,
		SnExpression *pLeft, SnExpression *pRight,
		const ISourceLocation &loc);

	SnBinaryExpr::Operator Op() const { return m_op; }
	SnExpression *Left() const { return m_pLeft; }
	SnExpression *Right() const { return m_pRight; }

	//v0.14.17: the tensor compound lowering (slice-lvalue op= over a
	//numeric tensor array). The read view detaches from the statement
	//into m_upTensorRead; the emitter parks it in a claim slot,
	//dispatches the elementwise op against the value, then assignInto
	//— all slots are array handles, so base and items evaluate exactly
	//once (the 0.8.4 claim discipline). Null op fn = the plain
	//compound paths.
	std::unique_ptr<SnExpression>& TensorRead() { return m_upTensorRead; }
	std::unique_ptr<std::string>& TensorOpFn() { return m_upTensorOpFn; }
	std::unique_ptr<std::string>& TensorWriteFn() { return m_upTensorWriteFn; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnBinaryExpr::Operator m_op;
	SnExpression *m_pLeft;
	SnExpression *m_pRight;
	std::unique_ptr<SnExpression> m_upTensorRead;
	std::unique_ptr<std::string> m_upTensorOpFn;
	std::unique_ptr<std::string> m_upTensorWriteFn;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnCompoundAssignStmt.m_pRight
};

//Assert statement: assert(cond); - exit(1) on failure.
//Phase 9a: simple runtime check, prints source location + "assertion failed".
class NLANG_COMPILER_API SnAssertStmt : public SnStatement
{
	friend class StatementResolveAccessor;
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_AssertStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	enum class Mode { Runtime, Requires, Ensures, Verify, Invariant, Decreases };
	SnAssertStmt(SnExpression *pCond, const ISourceLocation &loc,
		Mode mode = Mode::Runtime);
	Mode AssertionMode() const { return m_mode; }
	bool IsVerification() const { return m_mode != Mode::Runtime; }

	SnExpression *Cond() const { return m_pCond; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	Mode m_mode;
	SnExpression *m_pCond;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnAssertStmt.m_pCond
};

//Array subscript assignment statement (e.g. arr[i] = value).
class NLANG_COMPILER_API SnSubscriptAssignStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_SubscriptAssignStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnSubscriptAssignStmt(SnExpression *pArray, SnExpression *pIndex,
		SnExpression *pValue, const ISourceLocation &loc);
	//Stage-2: comma index lists — a[i, j] = v. Takes ownership.
	SnSubscriptAssignStmt(SnExpression *pArray,
		UniquePtrList<SnExpression> upIndices, SnExpression *pValue,
		const ISourceLocation &loc);

	SnExpression *Array() const { return m_pArray; }
	//First index, or null (rank-1/dict paths read this convenience).
	SnExpression *Index() const
	{
		return m_pIndices.empty() ? nullptr : m_pIndices.front();
	}
	const std::vector<SnExpression *> &Indices() const { return m_pIndices; }
	SnExpression *Value() const { return m_pValue; }
	//v0.14.2: the fancy-index assignment's lowering body — a resolved
	//tensor._scatterInto invoke owning the detached operands (the
	//binary-lowering pattern transplanted to the statement). Null on
	//every plain store path.
	SnInvokeExpr *TensorBody() const { return m_upTensorBody.get(); }
	void TensorBody(std::unique_ptr<SnInvokeExpr> pBody)
	{
		m_upTensorBody = std::move(pBody);
	}

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	friend class StatementResolveAccessor;
	SnExpression *m_pArray;
	std::vector<SnExpression *> m_pIndices;
	SnExpression *m_pValue;
	std::unique_ptr<SnInvokeExpr> m_upTensorBody;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnSubscriptAssignStmt.m_pValue
};

/*
If/else statement.
*/
class NLANG_COMPILER_API SnIfStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_IfStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnIfStmt(SnExpression *pCond, SnStatement *pThen,
		SnStatement *pElse, const ISourceLocation &loc);

	SnExpression *Cond() const { return m_pCond; }
	SnStatement *ThenStmt() const { return m_pThen; }
	SnStatement *ElseStmt() const { return m_pElse; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnExpression *m_pCond;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnIfStmt.m_pCond
	SnStatement *m_pThen;
	SnStatement *m_pElse;
};

/*
While loop statement.
*/
class NLANG_COMPILER_API SnWhileStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_WhileStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnWhileStmt(SnExpression *pCond, SnStatement *pBody,
		const ISourceLocation &loc);

	SnExpression *Cond() const { return m_pCond; }
	SnStatement *Body() const { return m_pBody; }

	//The grammar normalizes every loop body to a paragraph (the
	//WrapLoopBody single production point in nlang.y). Shape
	//consumers — capture analysis, display activation — read the
	//body through this assert-bearing accessor so a production
	//that bypasses the wrap fails loudly here instead of silently
	//skipping capture machinery.
	SnParagraph *BodyParagraph() const;

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnExpression *m_pCond;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnWhileStmt.m_pCond
	SnStatement *m_pBody;
};

/*
Do-while loop statement.
*/
class NLANG_COMPILER_API SnDoStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_DoStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnDoStmt(SnExpression *pCond, SnStatement *pBody,
		const ISourceLocation &loc);

	SnExpression *Cond() const { return m_pCond; }
	SnStatement *Body() const { return m_pBody; }

	//Loop bodies are paragraphs by grammar construction — see
	//SnWhileStmt::BodyParagraph.
	SnParagraph *BodyParagraph() const;

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnExpression *m_pCond;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnDoStmt.m_pCond
	SnStatement *m_pBody;
};

/*
For loop statement.
*/
class NLANG_COMPILER_API SnForStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_ForStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnForStmt(SnStatement *pInit, SnExpression *pCond,
		SnStatement *pFini, SnStatement *pBody,
		const ISourceLocation &loc);

	~SnForStmt() override;

	SnStatement *Init() const { return m_pInit; }
	SnExpression *Cond() const { return m_pCond; }
	SnStatement *Fini() const { return m_pFini; }
	SnStatement *Body() const { return m_pBody; }

	//Loop bodies are paragraphs by grammar construction — see
	//SnWhileStmt::BodyParagraph.
	SnParagraph *BodyParagraph() const;

	//Decomposition extras: AssignStmts from init LocalDeclStmt decomposition.
	//The child list contains the decomposed AssignStmts.
	std::vector<std::unique_ptr<SnAssignStmt>> &InitExtras() { return m_initExtras; }
	const std::vector<std::unique_ptr<SnAssignStmt>> &InitExtras() const { return m_initExtras; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnStatement *m_pInit;
	SnExpression *m_pCond;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnForStmt.m_pCond
	SnStatement *m_pFini;
	SnStatement *m_pBody;
	std::vector<std::unique_ptr<SnAssignStmt>> m_initExtras;
};

/*
Foreach loop statement.
Reference: NLang Phase 8e-5 — iterates Array / List<T> / Dict<K,V> (keys).
*/
class NLANG_COMPILER_API SnForeachStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_ForeachStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnForeachStmt(SnFieldExpr *pVarType, const std::string& varName,
		SnExpression *pIterable, SnStatement *pBody,
		const ISourceLocation &loc);

	~SnForeachStmt() override;

	SnFieldExpr *VarType() const { return m_pVarType; }
	const std::string& VarName() const { return m_varName; }
	SnExpression *Iterable() const { return m_pIterable; }
	SnStatement *Body() const { return m_pBody; }

	//Loop bodies are paragraphs by grammar construction — see
	//SnWhileStmt::BodyParagraph.
	SnParagraph *BodyParagraph() const;

	//0.13.10 Task 9 (loop-scoped heads): the loop variable's descriptor.
	//The resolver publishes it here — the swap/restore of the paragraph
	//map means the capture analysis cannot recover it by name lookup
	//after resolution finishes.
	SnLocalVar *VarLocal() const { return m_pVarLocal.get(); }
	void SetVarLocal(SnLocalVar *pLocal) { m_pVarLocal.reset(pLocal); }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	SnFieldExpr  *m_pVarType;
	std::string   m_varName;
	SnExpression *m_pIterable;
	SnStatement  *m_pBody;
	std::unique_ptr<SnLocalVar> m_pVarLocal;
};

/*
Break statement.
*/
class NLANG_COMPILER_API SnBreakStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_BreakStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	explicit SnBreakStmt(const ISourceLocation &loc);

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
};

/*
Continue statement.
*/
class NLANG_COMPILER_API SnContinueStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_ContinueStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	explicit SnContinueStmt(const ISourceLocation &loc);

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
};

/*
Case clause in a switch statement.
Phase 12: holds a comma-separated label list — `case 1, 2:` enters the
body when ANY label matches. Cond() was replaced by Labels() so every
consumer had to move to the list (no silent single-label assumption).
*/
class NLANG_COMPILER_API SnCaseClause : public SyntaxNode
{
	typedef SyntaxNode Super_;
public:
	static const NodeKind	s_Kind			= NK_CaseClause;
	static const NodeBits	s_DefaultFlags	= NF_NONE;

	SnCaseClause(PtrList<SnExpression> *pLabels, PtrList<SnStatement> *pStmts,
		const ISourceLocation &loc);

	const std::vector<SnExpression*> &Labels() const { return *m_upLabels; }
	SnParagraph *Body() const { return m_pBody; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	ImmutableNodeList *ChildrenPtr() const override;
	std::unique_ptr<std::vector<SnExpression*>> m_upLabels;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnCaseClause.m_upLabels
	SnParagraph *m_pBody;
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

/*
Switch statement.
*/
class NLANG_COMPILER_API SnSwitchStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_SwitchStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnSwitchStmt(SnExpression *pCond,
		std::vector<SnCaseClause*> *pCases,
		SnParagraph *pDefault,
		const ISourceLocation &loc);

	~SnSwitchStmt() override;

	SnExpression *Cond() const { return m_pCond; }
	std::vector<SnCaseClause*> &Cases() { return *m_upCases; }
	const std::vector<SnCaseClause*> &Cases() const { return *m_upCases; }
	SnParagraph *Default() const { return m_pDefault; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnExpression *m_pCond;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnSwitchStmt.m_pCond
	std::unique_ptr<std::vector<SnCaseClause*>> m_upCases;
	SnParagraph *m_pDefault;
};

/*
Phase 9d: catch (Type name) body clause in a try statement.
v0.13.23 widens the single type to an alternative list (`catch (A | B e)`
— the types are Exception or subclasses, declaration order preserved)
and adds the optional `when` filter (FilterExpr, nullptr when absent).
VarName is the bound exception variable visible inside Body.
*/
class NLANG_COMPILER_API SnCatchClause : public SyntaxNode
{
	typedef SyntaxNode Super_;
public:
	static const NodeKind	s_Kind			= NK_CatchClause;
	static const NodeBits	s_DefaultFlags	= NF_NONE;

	SnCatchClause(std::vector<SnFieldExpr*> types, const std::string& varName,
		SnStatement *pBody, SnExpression *pFilter, const ISourceLocation &loc);

	//The declared exception types in alternative order (one or more).
	const std::vector<SnFieldExpr*> &AlternativeTypeNodes() const
	{
		return m_types;
	}

	//The first declared alternative — the spelling the single-type
	//consumers (resolver type check, try-block emission) read until the
	//v0.13.23 tasks widen them to the full list.
	SnFieldExpr *CatchType() const
	{
		return m_types.empty() ? nullptr : m_types[0];
	}

	//The `when (expr)` filter, nullptr when the clause has none.
	SnExpression *FilterExpr() const { return m_pFilter; }

	const std::string& VarName() const { return m_sVarName; }
	SnStatement *Body() const { return m_pBody; }

	//0.13.10 Task 9 (declaration-keyed storage): the catch variable's
	//descriptor. The resolver publishes it here — the clause registers
	//the name into the catch body's own paragraph, so the backend cannot
	//recover the binding by name lookup after resolution finishes.
	SnLocalVar *VarLocal() const { return m_pVarLocal.get(); }
	void SetVarLocal(SnLocalVar *pLocal) { m_pVarLocal.reset(pLocal); }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
private:
	ImmutableNodeList *ChildrenPtr() const override;
	std::vector<SnFieldExpr*> m_types;
	std::string m_sVarName;
	SnStatement *m_pBody;
	SnExpression *m_pFilter;
	std::unique_ptr<SnLocalVar> m_pVarLocal;
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

/*
Phase 9d: try { ... } catch(...) { ... } statement. Phase 9d-2 adds the
optional finally clause (FinallyBody, nullptr when absent).
TryBody is the protected statement (typically a Paragraph). Catches is the
list of catch clauses (empty is meaningful only with a finally body —
resolver rejects try with neither).
*/
class NLANG_COMPILER_API SnTryStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_TryStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnTryStmt(SnStatement *pTryBody,
		std::vector<SnCatchClause*> *pCatches,
		SnStatement *pFinallyBody,
		const ISourceLocation &loc);

	~SnTryStmt() override;

	SnStatement *TryBody() const { return m_pTryBody; }
	std::vector<SnCatchClause*> &Catches() { return *m_upCatches; }
	const std::vector<SnCatchClause*> &Catches() const { return *m_upCatches; }
	SnStatement *FinallyBody() const { return m_pFinallyBody; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnStatement *m_pTryBody;
	std::unique_ptr<std::vector<SnCatchClause*>> m_upCatches;
	SnStatement *m_pFinallyBody;
};

/*
Phase 9d: throw <expr>; or throw; (rethrow) statement.
Expr() returns nullptr for the rethrow form (legal only inside a catch).
*/
class NLANG_COMPILER_API SnThrowStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_ThrowStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnThrowStmt(SnExpression *pExpr, const ISourceLocation &loc);

	SnExpression *Expr() const { return m_pExpr; }
	bool IsRethrow() const { return m_pExpr == nullptr; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	SnExpression *m_pExpr;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnThrowStmt.m_pExpr
};

/*
v0.13.23: `defer <call>;` statement. The grammar gates Call() to the
D-2 call spellings (see IsDeferrableCall in nlang.y); the registration
and the LIFO execution at function exit are emitted in the following
tasks.
*/
class NLANG_COMPILER_API SnDeferStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_DeferStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnDeferStmt(SnExpression *pCall, const ISourceLocation &loc);

	SnExpression *Call() const { return m_pCall; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override; //SnDeferStmt.m_pCall
private:
	SnExpression *m_pCall;
};

/*
Phase 9d-2: super(args); statement — forwards constructor arguments to the
direct parent class constructor. Legal anywhere inside a user constructor
(the resolver enforces this). Args are positional only. 0.9.11 T6 (D10):
CtorFunction() records the parent ctor the resolver selected by overload
matching (null = builtin parent or no selection); codegen and the frame
walkers use it instead of scanning for the first parent ctor. 0.13.11:
Args() is the live child-list view (the SnNewExpr::Args() shape) rather
than a second copy of the argument pointers — the resolver's call-site
conversion splices an SnCastExpr over a widened argument, and a cached
list would keep handing codegen the unconverted node.
*/
class NLANG_COMPILER_API SnSuperCallStmt : public SnStatement
{
	typedef SnStatement Super_;
public:
	static const NodeKind	s_Kind			= NK_SuperCallStmt;
	static const NodeBits	s_DefaultFlags	= NF_Statement;

	SnSuperCallStmt(const PtrList<SnExpression>& args,
		const ISourceLocation &loc);

	//A view over the statement's children: every child is an argument
	//(the view type has no size(); ArgCount() answers the count).
	SnExpressionList &Args() const { return *m_upArgs; }
	size_t ArgCount() const { return Children().size(); }

	//Non-owning: the ctor member belongs to the parent class declaration.
	SnFunction *CtorFunction() const { return m_pCtorFunction; }
	void CtorFunction(SnFunction *pCtorFunction)
	{ m_pCtorFunction = pCtorFunction; }

	std::string ToString() const override;
	SnField *FindField(const std::string& sName) const override;
	void Accept(nlang::ISyntaxNodeVisitor&) override;
private:
	//The view object is owned by the statement and dies with it; the
	//view itself never owns the argument nodes (the child list does).
	std::unique_ptr<SnExpressionList> m_upArgs;
	SnFunction *m_pCtorFunction = nullptr;
};

} //namespace nlang