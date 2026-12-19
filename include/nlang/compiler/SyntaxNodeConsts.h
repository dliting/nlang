/*-----------------------------------------------------------------------------
ncomp/intf/SyntaxNodeConsts.h
This file define the common constants for syntax nodes.
-----------------------------------------------------------------------------*/

#pragma once
#include "TypeDef.h"
#include <nlang/runtime/NodeConsts.h>

namespace nlang
{

//Bits combination of syntax node flags.
typedef NodeBits SyntaxNodeBits;

#define COMPILE_ONLY_NODE_DECL(MACRO_IMPL)							\
	MACRO_IMPL(Using)					/* using directive */				\
	MACRO_IMPL(LiteralExpr)				/* literal constant expression */	\
	MACRO_IMPL(IdentifierExpr)			/* identifier expression  */		\
	MACRO_IMPL(InvokeExpr)				/* invoke expression  */			\
	MACRO_IMPL(NameExpr)				/* name expression  */				\
	MACRO_IMPL(ArrayTypeExpr)			/* array type expression T[] */		\
	MACRO_IMPL(ArrayTypeToken)			/* interned "array of T" type token (0.7.3 B) */	\
	MACRO_IMPL(GenericTypeExpr)			/* generic type expression List<T> (Phase 8e-3) */	\
	MACRO_IMPL(QualifiedTypeExpr)		/* qualified type expression ns.Type (Phase 4b) */	\
	MACRO_IMPL(MemberExpr)				/* member access expression  */		\
	MACRO_IMPL(CastExpr)				/* type cast expression  */			\
	MACRO_IMPL(AsExpr)					/* `expr as T` (Phase 8e-1.5) */		\
	MACRO_IMPL(NamedArgExpr)			/* `name = expr` in call (Phase 9c) */	\
	MACRO_IMPL(OutArgExpr)				/* `out ident` in call (Phase 9e) */	\
	MACRO_IMPL(BinaryExpr)				/* binary/unary operator expression */\
	MACRO_IMPL(EnumDecl)				/* enum type declaration */			\
	MACRO_IMPL(EnumMember)				/* enum member constant */			\
	MACRO_IMPL(StructDecl)				/* struct type declaration */		\
	MACRO_IMPL(StructField)				/* struct field declaration */		\
	MACRO_IMPL(ClassDecl)				/* class type declaration */			\
	MACRO_IMPL(ClassField)				/* class field declaration */			\
	MACRO_IMPL(InterfaceDecl)			/* interface type declaration */		\
	MACRO_IMPL(NewExpr)					/* new expression */				\
	MACRO_IMPL(NewArrayExpr)				/* new T[n] expression */			\
	MACRO_IMPL(InitListExpr)			/* [e1,e2] / {k:v} / new T{} (Phase 8e-6) */	\
	MACRO_IMPL(ThisExpr)					/* this expression */				\
	MACRO_IMPL(TypeNameExpr)				/* typeName(T) expression (v0.13.1 D4) */	\
	MACRO_IMPL(DefaultExpr)			/* default(T) zero-value expression (v0.13.20) */	\
	MACRO_IMPL(LambdaExpr)				/* lambda expression `(p) -> body` (0.13.10) */	\
	MACRO_IMPL(SubscriptExpr)				/* array subscript access */		\
	MACRO_IMPL(SliceItemExpr)			/* slice item h:s:st (v0.12.7 T11) */	\
	MACRO_IMPL(ReturnStmt)				/* return statement */				\
	MACRO_IMPL(InvokeStmt)				/* invoke statement */				\
	MACRO_IMPL(LocalDeclStmt)			/* local variable declaration */		\
	MACRO_IMPL(AssignStmt)				/* assignment statement */			\
	MACRO_IMPL(CompoundAssignStmt)		/* compound assignment (+= etc) Phase 9a */	\
	MACRO_IMPL(AssertStmt)				/* assert(cond) Phase 9a */				\
	MACRO_IMPL(SubscriptAssignStmt)		/* arr[i] = value statement */		\
	MACRO_IMPL(IfStmt)					/* if/else statement */				\
	MACRO_IMPL(WhileStmt)				/* while loop statement */			\
	MACRO_IMPL(DoStmt)					/* do-while loop statement */		\
	MACRO_IMPL(ForStmt)				/* for loop statement */				\
	MACRO_IMPL(ForeachStmt)			/* foreach loop statement (Phase 8e-5) */	\
	MACRO_IMPL(SwitchStmt)			/* switch statement */					\
	MACRO_IMPL(CaseClause)			/* case clause */						\
	MACRO_IMPL(TryStmt)				/* try statement (Phase 9d) */			\
	MACRO_IMPL(CatchClause)			/* catch clause (Phase 9d) */			\
	MACRO_IMPL(ThrowStmt)			/* throw statement (Phase 9d) */		\
	MACRO_IMPL(DeferStmt)				/* defer <call> statement (v0.13.23) */	\
	MACRO_IMPL(SuperCallStmt)		/* super(...) ctor-chain call (Phase 9d-2) */	\
	MACRO_IMPL(BreakStmt)				/* break statement */					\
	MACRO_IMPL(ContinueStmt)			/* continue statement */				\
	MACRO_IMPL(Paragraph)				/* paragraph */

//#define COMPILE_ONLY_NODE_TYPE_DECL(MACRO_IMPL)							\
//	MACRO_IMPL(LiteralExpr)				/* literal constant expression */	\
//	MACRO_IMPL(LocalExpr)				/* local declaration expression */	\
//	MACRO_IMPL(InvokeExpr)				/* invoke expression  */			\
//	MACRO_IMPL(CastExpr)				/* type cast */						\
//	MACRO_IMPL(ThisExpr)				/* "this" expression */				\
//	MACRO_IMPL(CondClause)				/* condition clause */				\
//	MACRO_IMPL(LocalStamt)				/* local declaration statement */	\
//	MACRO_IMPL(ReturnStmt)				/* return statement */				\
//	MACRO_IMPL(InvokeStmt)				/* invoke statement */				\
//	MACRO_IMPL(AssignStmt)				/* assign statement */				\
//	MACRO_IMPL(IfStmt)					/* if statement */					\
//	MACRO_IMPL(WhileStmt)				/* while statement */				\
//	MACRO_IMPL(DoStmt)					/* do statement */					\
//	MACRO_IMPL(ForStmt)					/* for statement */					\
//	MACRO_IMPL(SwitchStmt)				/* switch statement */				\
//	MACRO_IMPL(BreakStmt)				/* break statement */				\
//	MACRO_IMPL(ContinueStmt) 			/* continue statement */			\
//	MACRO_IMPL(Using)					/* using directive */				\
//	MACRO_IMPL(Identifier)				/* identifier */

#define SYNTAX_NODE_DECL(MACRO_IMPL) \
	RUNTIME_NODE_DECL(MACRO_IMPL) \
	COMPILE_ONLY_NODE_DECL(MACRO_IMPL)

//Enumerations of extra syntax node types.
enum CompNodeKind: NodeKind
{
	NK_BEFOR = NK_RT_END,
#define MACRO_IMPL(T) NK_##T,
	COMPILE_ONLY_NODE_DECL(MACRO_IMPL)
	NK_CP_END
#undef MACRO_IMPL
};

static_assert(NK_CP_END < NODE_KIND_LIMIT,
	"Syntax node kind definition error.");

//The name a diagnostic prints for a node kind. The compiler-bug paths of the
//type-classification layers (a kind with no runtime type kind, a kind with no
//type-argument spelling) must say WHICH construct reached them: a bare NK_*
//number sent a developer hunting through the declaration macros. Generated
//from the same macros that declare the kinds, so a new kind needs no edit
//here, and two kinds sharing one value would be a duplicate-case compile
//error — that is what keeps this table exhaustive instead of a hand-written
//list that silently falls behind.
inline const char* NodeKindDebugName(NodeKind k)
{
	switch (k)
	{
#define MACRO_IMPL(T) case NK_##T: return #T;
		SYNTAX_NODE_DECL(MACRO_IMPL)
#undef MACRO_IMPL
	default: return "?";   //NK_BEFOR (the NK_RT_END marker) or an out-of-range kind
	}
}

//Enumerations of extra syntax node flags.
#define COMPILE_ONLY_NODE_FLAG_DECL(MACRO_IMPL)								\
	MACRO_IMPL(Expression,	0, "expression")								\
	MACRO_IMPL(Statement,	1, "statement")									\
	MACRO_IMPL(Imported,	2, "imported")									\
	MACRO_IMPL(Resolving,	3, "resolving")									\
	MACRO_IMPL(Resolved,	4, "resolved")									\
	MACRO_IMPL(Generated,	5, "code generated")							\
	MACRO_IMPL(Override,	6, "override function")							\
	MACRO_IMPL(Invalid,		7, "invalid node")								\
	MACRO_IMPL(NullLiteral,	8, "null literal (Option B)")	\
	MACRO_IMPL(Out,		9, "out parameter (Phase 9e)") \
	MACRO_IMPL(ExplicitVoid, 10, "explicit 'void' return type") \
	MACRO_IMPL(ScriptEntry, 11, "synthesized script entry (D8)") \
	MACRO_IMPL(TensorOp, 12, "lowered to a tensor module call (v0.13.7)") \
	MACRO_IMPL(Ref, 13, "reference & mark (declarator/type-arg, v0.13.9)") \
	MACRO_IMPL(Promoted, 14, "storage promoted to a stable boxed record (v0.13.9)") \
	MACRO_IMPL(Captured, 15, "storage moved into a display field (0.13.10 lambda)") \
	MACRO_IMPL(ModuleVar, 16, "module variable (file-level variable, v0.13.13b D-1)") \
	MACRO_IMPL(ModuleHolder, 17, "hidden module holder class (v0.13.13b D-1)")

enum CompNodeFlag: NodeBits
{
#define MACRO_IMPL(name, offset, desc) NF_##name = (NF_RT_END - 1) << (offset + 1),
	COMPILE_ONLY_NODE_FLAG_DECL(MACRO_IMPL)
#undef MACRO_IMPL
	NF_CP_END
};

//Imported syntax node which needn't to be parsed.
const NodeBits NF_IMPORTED_SYMBOL = NF_Imported | NF_Resolved;

static_assert(NF_CP_END < NODE_FLAG_LIMIT, "Syntax node flag definition error.");

//Extended CanBeFuncParent that includes compile-time node kinds.
inline bool CanBeFuncParentEx(NodeKind k)
{
	return CanBeFuncParent(k) || k == NK_ClassDecl || k == NK_InterfaceDecl;
}

//CompileUnit split (v0.9.1 script mode): which top-level items are unit
//members (functions and type declarations) rather than script statements.
inline bool IsUnitMemberKind(NodeKind kind)
{
	return kind == NK_Function || kind == NK_EnumDecl || kind == NK_StructDecl
		|| kind == NK_ClassDecl || kind == NK_InterfaceDecl;
}

//RnField searching flags.
enum FieldSearchFlag
{
	FS_SearchInParent		= 0x01,
	FS_PrivateAccess		= 0x02,
	FS_ProtectedAccess		= 0x04,
	FS_DontSearchInSuper	= 0x08,
	//Search in using namespaces
	FS_SearchInUsing		= 0x10
};

//Bits combination of field searching flags.
typedef uint8 FieldSearchFlagSet;

static const FieldSearchFlagSet FSS_PublicMember = 0;
static const FieldSearchFlagSet FSS_Everywhere =
	FS_PrivateAccess | FS_SearchInParent | FS_SearchInUsing;

}