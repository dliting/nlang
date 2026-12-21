/*---
    StatementResolver.cpp — 语句解析入口与轻量访问器：构造、表达式/段落等小型 Access 重载、StatementResolver 驱动。
    从 StatementResolver.hpp 抽取（2026-09-26 后续轮次重构，零行为变化）。
---*/
#include "StatementResolver.h"
#include <nlang/runtime/StackDump.h>

namespace nlang
{

StatementResolveAccessor::StatementResolveAccessor(BuildEnvironment &env) :
	m_Env(env), m_pCurrType(nullptr), m_pVisitor(nullptr),
	m_ExprResolver(m_Env)
{
	//0.13.10: the lambda typing arm reaches the statement machinery
	//(locals, returns) only through this back-channel.
	m_ExprResolver.SetLambdaBodyResolver(*this);
}

void StatementResolveAccessor::Visitor(ISyntaxNodeVisitor *pVisitor)
{
	m_pVisitor = pVisitor;
}

void StatementResolveAccessor::Access(SnNamespace &sn)
{
	NLANG_ASSERT(m_pVisitor);
	for (auto& field : sn.Members())
	{
		if (CanBeFuncParentEx(field.Kind()) || field.Kind() == NK_Function || field.Kind() == NK_EnumDecl || field.Kind() == NK_StructDecl || field.Kind() == NK_ClassDecl)
			field.Accept(*m_pVisitor);
	}
}

void StatementResolveAccessor::Access(SnField &sn)
{
	m_pCurrType = nullptr;
}

void StatementResolveAccessor::Access(SnExpression &sn)
{
	if (sn.IsResolved())
		return;
	NLANG_ASSERT(m_pCurrType);
	NLANG_ASSERT(sn.Parent());
	m_ExprResolver.Resolve(sn, *sn.Parent(), *m_pCurrType, ERF_None);
}

void StatementResolveAccessor::Access(SnParagraph &sn)
{
	NLANG_ASSERT(m_pVisitor);
	for (auto &stmt : sn.Statements())
	{
		stmt.Accept(*m_pVisitor);
	}
}

//0.13.10: the lambda block body's walk — statements resolve like any
//paragraph body. The lambda rides as the current return context, so a
//return statement checks against the lambda's stamped return type; the
//save/restore stacks nested lambdas correctly. m_pCurrType stays the
//ENCLOSING function (the body inherits the enclosing member's this/
//static semantics — spec §3.3).
void StatementResolveAccessor::ResolveLambdaBlockBody(SnLambdaExpr &lambda)
{
	NLANG_ASSERT(m_pVisitor);
	NLANG_ASSERT(lambda.BlockBody());
	auto *pSaved = m_pCurrLambda;
	m_pCurrLambda = &lambda;
	for (auto &stmt : lambda.BlockBody()->Statements())
		stmt.Accept(*m_pVisitor);
	m_pCurrLambda = pSaved;
}

void StatementResolveAccessor::Access(SnNewExpr &sn)
{
	m_ExprResolver.Resolve(sn, *sn.Parent(), *m_pCurrType, ERF_None);
}

void StatementResolveAccessor::Access(SnInvokeStmt &sn)
{
	NLANG_ASSERT(m_pVisitor);
	sn.Expr()->Accept(*m_pVisitor);
}

void StatementResolveAccessor::Access(SnAssertStmt &sn)
{
	if (sn.IsResolved())
		return;
	NLANG_ASSERT(m_pVisitor);
	if (sn.IsVerification()) {
		CheckContract(sn);
		return;
	}
	sn.Cond()->Accept(*m_pVisitor);
	CheckBoolCondition(*sn.Cond(), "assert");
	sn.AddFlags(NF_Resolved);
}

void StatementResolveAccessor::Access(SnThisExpr &sn)
{
	m_ExprResolver.Resolve(sn, *sn.Parent(), *m_pCurrType, ERF_None);
}

void StatementResolveAccessor::Access(SnArrayTypeExpr &)
{
	//Type expressions are resolved via ExprResolver when used in
	//declarations; nothing to do at statement level.
}

void StatementResolveAccessor::Access(SyntaxNode &sn)
{
}

StatementResolver::StatementResolver(BuildEnvironment &env) :	m_Accessor(env)
{
}

//Pre-pass for Resolve: run Access(SnEnumDecl) on every enum decl in
//the tree before normal document-order traversal. The ResolveDataTypes
//pass flags enum decls NF_Resolved WITHOUT assigning member values, so
//a forward-referenced enum (a function above the decl using
//`case Color.Red`) would otherwise read stale 0s — e.g. false
//"duplicate case label" errors. Value assignment is pure literal work,
//so pre-pass + in-order Access is idempotent.
void StatementResolver::PreAssignEnumMemberValues(Node& node,
	StatementResolveAccessor& accessor)
{
	if (node.Kind() == NK_EnumDecl)
		accessor.AssignEnumMemberValues(static_cast<SnEnumDecl&>(node));
	for (auto& child : node.Children())
		PreAssignEnumMemberValues(child, accessor);
}

//Pre-pass for Resolve: resolve every class declaration's extends/implements
//before the document-order traversal visits any function body. The user TU
//is merged before an imported library TU, so a consumer's upcast
//(`Base b = derived;`) is otherwise visited before the library class's
//SuperClass chain exists and is wrongly rejected. Same forward-reference
//discipline as PreAssignEnumMemberValues; the in-order Access re-runs
//ResolveClassBases, which is idempotent on already-resolved bases.
void StatementResolver::PreResolveClassBases(Node& node,
	StatementResolveAccessor& accessor)
{
	if (node.Kind() == NK_ClassDecl)
		accessor.ResolveClassBaseNow(static_cast<SnClassDecl&>(node));
	for (auto& child : node.Children())
		PreResolveClassBases(child, accessor);
}

//Pre-pass for Resolve: inject every class's field-initializer assignments
//and synthesize its zero-arg constructor (when the class has none) before
//the document-order traversal visits any function body. A constructor call
//site written before the class declaration would otherwise resolve against
//a class whose synthesized constructor does not exist yet. Same forward-
//reference discipline as PreResolveClassBases; the class's own constructor
//bodies are still resolved by the in-order function loop, which sees the
//injected statements as ordinary assignments.
void StatementResolver::PreInjectClassFieldInitializers(Node& node,
	StatementResolveAccessor& accessor)
{
	if (node.Kind() == NK_ClassDecl)
		accessor.InjectClassFieldInitializers(static_cast<SnClassDecl&>(node));
	for (auto& child : node.Children())
		PreInjectClassFieldInitializers(child, accessor);
}

//Pre-pass for Resolve (v0.13.13b D-3): rewrite foldable member refs
//(enum members, self-folding static consts) in class and struct field
//initializers into plain literals, before PreInjectClassFieldInitializers
//clones the initializers into constructor bodies. The fold engine itself
//is idempotent: a rewritten initializer is a literal, and literals never
//pass the member-ref shape test. Interface constants stay out — the
//walker's arms only match class and struct decls, so the interface
//runtime-const channel (StatementResolverInterface) keeps its shape.
void StatementResolver::PreFoldMemberRefInitializers(Node& node,
	StatementResolveAccessor& accessor)
{
	switch (node.Kind())
	{
	case NK_ClassDecl:
		accessor.FoldMemberRefInitializers(static_cast<SnClassDecl&>(node));
		break;
	case NK_StructDecl:
		accessor.FoldMemberRefInitializers(static_cast<SnStructDecl&>(node));
		break;
	}
	for (auto& child : node.Children())
		PreFoldMemberRefInitializers(child, accessor);
}

//Pre-pass for Resolve: rewrite every misread generic-receiver call into
//the invoke the user wrote (v0.13.14 T6 — see the header note for the
//post-order discipline: children first, so nested misreads inside an
//argument are already rewritten when the outer rewrite detaches and
//re-homes them; ReplaceChildNode's in-place cell replacement keeps this
//list traversal valid while a child's rewrite swaps its cell).
void StatementResolver::PreRewriteGenericFunctionCalls(Node& node,
	StatementResolveAccessor& accessor)
{
	for (auto& child : node.Children())
		PreRewriteGenericFunctionCalls(child, accessor);
	if (node.Kind() == NK_NewExpr)
		accessor.RewriteGenericFunctionCallNow(
			static_cast<SnNewExpr&>(node));
}

void StatementResolver::Resolve(SnNamespace &root)
{
	SyntaxNodeVisitor<StatementResolveAccessor>
		visitor(m_Accessor, NVK_CustomTraverse);
	m_Accessor.Visitor(&visitor);
	PreAssignEnumMemberValues(root, m_Accessor);
	PreResolveClassBases(root, m_Accessor);
	PreSynthesizeStaticInitializers(root, m_Accessor);
	PreFoldMemberRefInitializers(root, m_Accessor);
	PreInjectClassFieldInitializers(root, m_Accessor);
	PreRewriteGenericFunctionCalls(root, m_Accessor);
	//0.13.13a Task 9: pin the program/library identity before the walk
	//reaches any formal default (RegisterUnits ran earlier in the
	//pipeline, so the registry already owns every root-level main).
	m_Accessor.MarkEntryPresence(root);
	root.Accept(visitor);
}

} //namespace nlang
