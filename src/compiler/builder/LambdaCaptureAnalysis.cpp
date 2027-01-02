/*---
    LambdaCaptureAnalysis.cpp — capture promotion pre-pass, analysis
    half (lambda/closure plan Task 6, spec §7.3). One discovery /
    classification walk over the resolved tree:

      1. Discovery/classification walk. Every resolved lambda records its
         enclosing paragraph chain; every identifier inside a lambda body
         whose Field() names storage outside that body is a capture. The
         declaring paragraph of each captured variable (or, for lambda
         parameters, the capturing lambda's own block-body paragraph)
         becomes a display scope.
      2. Anchor assignment. A lambda anchors at the nearest display scope
         within its own emission frame — the chain bounded by the nest
         boundary (paragraphs inside the innermost enclosing lambda's
         body); a lambda whose bounded range has no display scope promotes
         its immediate paragraph. A zero-capture lambda therefore still
         binds a (field-less) display instance — every lambda's emission
         shape is uniform.

    The read-classification family (identifier/invoke reads down to a
    declaring paragraph) lives in LambdaCaptureClassify.cpp; the
    entry/recording/anchor-assignment half (paragraph and lambda entry
    bookkeeping, the harvest of declaring paragraphs, the
    capture-record writer pair) in LambdaCaptureRecord.cpp; the
    synthesis half (one "$disp_N" class per display scope, one
    "$lambda_M" method per lambda) in LambdaDisplaySynthesis.cpp.

    Captured variables keep their descriptors (name lookups still
    resolve to them); the pass only stamps NF_Captured and the
    display-field pointer. The backend's identifier classification
    redirects every reference through the display instance, so there
    is exactly one storage location per captured variable. A captured
    lambda parameter's storage lives in the owner lambda's synthetic
    frame; Phase 0 below normalizes every expression body to its
    return paragraph BEFORE the walk, so nesting through an owner's
    expression body anchors like block-body nesting always did.
---*/
#include "LambdaCaptureAnalysis.h"
#include "ModuleRegistry.h"
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnStatements.h>
#include <algorithm>

namespace nlang
{

CaptureFlavor FlavorOf(const SnField &decl)
{
	if (decl.ContainFlags(NF_Ref))
		return CaptureFlavor::Ref;
	if (decl.ContainFlags(NF_Promoted))
		return CaptureFlavor::Promoted;
	return CaptureFlavor::Value;
}

//Phase 0: every lambda's expression body is normalized to a return
//paragraph at the lambda's own site, before any capture fact exists.
//The walk, anchor assignment, and synthesis then see exactly one body
//shape — a paragraph — so a lambda nested in an EXPRESSION body
//anchors inside the owner's synthetic frame like block-body nesting
//(currying). Done here, not at synthesis time: the paragraph must
//exist when the nested lambda's chain is recorded.
static void NormalizeLambdaExprBodies(Node &node)
{
	if (node.Kind() == NK_LambdaExpr)
	{
		auto &lambda = static_cast<SnLambdaExpr &>(node);
		if (lambda.ExprBody())
		{
			SnExpression *pExpr = lambda.DetachExprBody();
			UniquePtrList<SnStatement> upStmts;
			upStmts.Add(new SnReturnStmt(pExpr, *pExpr->Location()));
			lambda.AdoptBlockBody(new SnParagraph(std::move(upStmts),
				*pExpr->Location()));
		}
	}
	for (auto &child : node.Children())
		NormalizeLambdaExprBodies(child);
}

void CapturePass::Run(SnNamespace &root, ModuleRegistry &registry)
{
	NormalizeLambdaExprBodies(root);
	Walk(root);
	AssignAnchors();
	BuildDisplaysAndMethods(root, registry);
}

void RunLambdaCaptureAnalysis(SnNamespace &root, ModuleRegistry &registry)
{
	CapturePass pass;
	pass.Run(root, registry);
}

void CapturePass::MarkDisplayPara(SnParagraph *pPara)
{
	if (!DisplayParaOf(pPara))
		m_displayParas.push_back(pPara);
}

SnParagraph *CapturePass::DisplayParaOf(SnParagraph *pPara) const
{
	return std::find(m_displayParas.begin(), m_displayParas.end(), pPara)
		!= m_displayParas.end() ? pPara : nullptr;
}

//The four detached tensor-sugar plan slots (v0.13.7 binary call plan,
//v0.14.21 subscript read plan, v0.14.2/0.14.8 store body, v0.14.17
//compound read view): a lowered node is childless — or has detached
//part of itself — by design, so the children walk below harvests
//nothing from the detached part; the caller walks the plan instead,
//or identifiers inside it are never classified and the promoted
//capture reaches codegen without a binding (the peak-depth and
//MaxArgs walkers carry the same twins). Answers null exactly on the
//unlowered shapes, which keep the plain children walk.
static Node *LoweredTensorPlanOf(Node &node)
{
	switch (node.Kind())
	{
	case NK_BinaryExpr:
		return static_cast<SnBinaryExpr &>(node).TensorCallPlan();
	case NK_SubscriptExpr:
		return static_cast<SnSubscriptExpr &>(node).TensorCallPlan();
	case NK_SubscriptAssignStmt:
		return static_cast<SnSubscriptAssignStmt &>(node).TensorBody();
	case NK_CompoundAssignStmt:
	{
		auto &pRead = static_cast<SnCompoundAssignStmt &>(node).TensorRead();
		return pRead ? &*pRead : nullptr;
	}
	default:
		return nullptr;
	}
}

void CapturePass::Walk(Node &node)
{
	switch (node.Kind())
	{
	case NK_Paragraph:
		EnterParagraph(static_cast<SnParagraph &>(node));
		return;
	case NK_Function:
		EnterFunction(static_cast<SnFunction &>(node));
		return;
	case NK_LambdaExpr:
		EnterLambda(static_cast<SnLambdaExpr &>(node));
		return;
	case NK_ForStmt:
		WalkFor(static_cast<SnForStmt &>(node));
		return;
	case NK_ForeachStmt:
		WalkForeach(static_cast<SnForeachStmt &>(node));
		return;
	case NK_WhileStmt:
		WalkWhile(static_cast<SnWhileStmt &>(node));
		return;
	case NK_DoStmt:
		WalkDo(static_cast<SnDoStmt &>(node));
		return;
	case NK_ClassDecl:
	case NK_StructDecl:
		WalkTypeDecl(node);
		return;
	case NK_CatchClause:
		//Harvest the catch variable's declaring paragraph (I2): the
		//children walk below runs the handler body paragraph.
		HarvestCatchVar(static_cast<SnCatchClause &>(node));
		break;
	case NK_BinaryExpr:
	case NK_SubscriptExpr:
	case NK_SubscriptAssignStmt:
	case NK_CompoundAssignStmt:
		//The lowered tensor-sugar shapes, all four channels since
		//v0.13.7: walk the detached plan — LoweredTensorPlanOf.
		if (auto *pPlan = LoweredTensorPlanOf(node))
			Walk(*pPlan);
		break;
	default:
		ClassifyExprRead(node);
		break;
	}
	for (auto &child : node.Children())
		Walk(child);
}

//The expression arms of Walk's dispatch: receiver and storage reads are
//classified only inside a lambda body (the site stack is empty
//elsewhere). Non-matching kinds fall through untouched; the children
//walk stays with the caller either way.
void CapturePass::ClassifyExprRead(Node &node)
{
	switch (node.Kind())
	{
	case NK_ThisExpr:
		//`this` inside a lambda body captures the receiver.
		if (!m_lambdaStack.empty())
			m_lambdaStack.back().bReceiverCapture = true;
		return;
	case NK_InvokeExpr:
	{
		//Delegate invoke only — a free-function/method invoke binds an
		//SnFunction, so Callee() answers null exactly on the delegate
		//shape (the backend's IsDelegateInvoke predicate). The callee
		//identifier is detached at resolution, but the arguments keep
		//their own identifier children and are classified by the
		//recursion below.
		auto &inv = static_cast<SnInvokeExpr &>(node);
		if (inv.Field() && !inv.Callee() && !m_lambdaStack.empty())
			ClassifyFieldRead(inv.Field(), m_lambdaStack.back());
		break;
	}
	case NK_IdentifierExpr:
	{
		auto &id = static_cast<SnIdentifierExpr &>(node);
		if (id.Field() && !m_lambdaStack.empty())
			ClassifyIdentifier(id, m_lambdaStack.back());
		break;
	}
	default:
		break;
	}
}

void CapturePass::WalkFor(SnForStmt &stmt)
{
	//The body is a paragraph by grammar construction (WrapLoopBody) —
	//the assert-bearing read replaces the old silent skip of
	//single-statement bodies.
	SnParagraph *pBody = stmt.BodyParagraph();
	pBody->SetLoopActivationOwner(pBody);
	//The for-init declarators publish their descriptors through
	//d.pNode (CreateDeclaratorLocal); a non-decl init (an assign to
	//an outer variable) declares nothing and registers no head.
	if (auto *pDecl = dynamic_cast<SnLocalDeclStmt *>(stmt.Init())) {
		for (const auto &decl : pDecl->Decls()) {
			if (decl.pNode) {
				pBody->AddLoopHeadLocal(decl.pNode.get());
				m_loopHeadParaOf[decl.pNode.get()] = pBody;
			}
		}
	}
	WalkLoopChildren(stmt, pBody);
}

void CapturePass::WalkForeach(SnForeachStmt &stmt)
{
	SnParagraph *pBody = stmt.BodyParagraph();
	pBody->SetLoopActivationOwner(pBody);
	//The foreach variable's descriptor is published on the statement
	//(RegisterForeachLoopVar): the resolver's swap/restore of the
	//paragraph map means this analysis — which runs after resolution
	//finished — cannot recover it by name lookup.
	if (auto *pLocal = stmt.VarLocal()) {
		pBody->AddLoopHeadLocal(pLocal);
		m_loopHeadParaOf[pLocal] = pBody;
	}
	WalkLoopChildren(stmt, pBody);
}

//While/do bodies own an activation boundary like every loop body
//(spec §4.1) but declare no head locals: only the owner is stamped.
void CapturePass::WalkWhile(SnWhileStmt &stmt)
{
	SnParagraph *pBody = stmt.BodyParagraph();
	pBody->SetLoopActivationOwner(pBody);
	WalkLoopChildren(stmt, pBody);
}

void CapturePass::WalkDo(SnDoStmt &stmt)
{
	SnParagraph *pBody = stmt.BodyParagraph();
	pBody->SetLoopActivationOwner(pBody);
	WalkLoopChildren(stmt, pBody);
}

//Shared loop-statement walk: the body paragraph becomes the activation
//owner for every display inside it; the stack propagates that owner to
//nested paragraphs until an inner loop replaces it with its own body.
//WalkFor/WalkForeach set the owner before this runs, so the inheritance
//for inner paragraphs always starts from the body itself.
void CapturePass::WalkLoopChildren(Node &stmt, SnParagraph *pBody)
{
	for (auto &child : stmt.Children()) {
		const bool bEnterBody = pBody && &child == pBody;
		if (bEnterBody)
			m_loopBodyStack.push_back(pBody);
		Walk(child);
		if (bEnterBody)
			m_loopBodyStack.pop_back();
	}
}

void CapturePass::WalkTypeDecl(Node &node)
{
	auto *pClass = static_cast<SnClassDecl *>(&node);
	if (node.Kind() == NK_ClassDecl
		&& (pClass->IsFuncType() || pClass->IsArrayType()))
	{
		for (auto &child : node.Children())
			Walk(child);
		return;
	}
	m_ownerStack.push_back(pClass);
	for (auto &child : node.Children())
		Walk(child);
	m_ownerStack.pop_back();
}

//The entry/recording/anchor-assignment half (EnterParagraph,
//EnterFunction, HarvestCatchVar, EnterLambda, RecordCapture,
//RecordSnapshotCapture, AssignAnchors) lives in
//LambdaCaptureRecord.cpp — the 500-line source-size-guard split.

} //namespace nlang
