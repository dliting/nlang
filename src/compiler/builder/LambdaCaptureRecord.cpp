/*---
    LambdaCaptureAnalysis.cpp split — capture promotion pre-pass,
    recording half: the paragraph/function/lambda entry bookkeeping,
    the harvest of declaring paragraphs, the capture-record writer
    pair and the anchor assignment. Split from
    LambdaCaptureAnalysis.cpp at the 500-line source-size guard, the
    same shape as the existing LambdaCaptureClassify.cpp (read
    classification) and LambdaDisplaySynthesis.cpp (synthesis) split;
    the CapturePass class and its frame stacks live in
    LambdaCaptureAnalysis.h, and the discovery walk driving these
    entries stays in the analysis TU.
---*/
#include "LambdaCaptureAnalysis.h"
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnStatements.h>
#include <algorithm>
#include <memory>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

void CapturePass::EnterParagraph(SnParagraph &para)
{
	//Record the frame context before pushing: the enclosing chain, the
	//nest boundary, the innermost enclosing lambda (the frame-boundary
	//parent for displays inside lambda bodies), and the owner type.
	m_paraChainOf[&para] = m_paraStack;
	m_paraBoundaryOf[&para] = m_lambdaStack.empty()
		? 0 : m_lambdaStack.back().visitDepth;
	m_paraEnclosingLambdaOf[&para] = m_lambdaStack.empty()
		? nullptr : m_lambdaStack.back().pLambda;
	m_declOwnerOfPara[&para] = m_ownerStack.empty()
		? nullptr : m_ownerStack.back();
	if (!m_loopBodyStack.empty())
		para.SetLoopActivationOwner(m_loopBodyStack.back());
	m_paraStack.push_back(&para);
	//Harvest this paragraph's local descriptors (lightweight nodes
	//outside the child lists).
	for (auto &stmt : para.Statements())
	{
		if (stmt.Kind() != NK_LocalDeclStmt)
			continue;
		auto &decl = static_cast<SnLocalDeclStmt &>(stmt);
		for (auto &local : decl.Decls())
			if (local.pNode)
				m_declParaOfLocal[local.pNode] = &para;
	}
	for (auto &child : para.Children())
		Walk(child);
	m_paraStack.pop_back();
}

void CapturePass::EnterFunction(SnFunction &func)
{
	//Imported stubs and body-less members carry no captures.
	if (func.ContainFlags(NF_Imported) || !func.Body())
		return;
	m_paraStack.clear();  //defensive: a function body never nests
	m_lambdaStack.clear();
	m_loopBodyStack.clear();
	//A formal's declaring scope is its function's body paragraph — the
	//display hosting a captured formal's storage (and running the
	//prologue copy from the formal's frame slot).
	for (auto &param : func.Params())
		m_declParaOfFormal[&param] = func.Body();
	Walk(*func.Body());
	//D-1 (0.13.13a): a formal's default value evaluates at the CALL
	//site but scopes lexically around the formal. Walking the defaults
	//with the stacks cleared records that shape: a lambda at a
	//default's root arrives with an empty paragraph chain, marking the
	//call-site display (EnterLambda), and a host formal's declaring
	//paragraph is then off the walk path — RecordCapture snapshots it.
	for (auto &param : func.Params())
		if (auto *pValue = param.Value())
			Walk(*pValue);
	m_paraStack.clear();
	m_lambdaStack.clear();
	m_loopBodyStack.clear();
}

//The catch variable's declaring paragraph, mirroring the resolver's
//scoping decision: a braced handler owns its paragraph, a bare-
//statement handler keeps the enclosing paragraph hosting the try. The
//runtime lands the exception in the clause's frame slot; the handler-
//entry copy (EmitStmtTry) bridges it into the display field once a
//lambda captures it.
void CapturePass::HarvestCatchVar(SnCatchClause &clause)
{
	auto *pVar = clause.VarLocal();
	if (!pVar || m_paraStack.empty())
		return;  //unresolved catch type or outside any paragraph (defensive)
	SnParagraph *pDeclPara = (clause.Body()
		&& clause.Body()->Kind() == NK_Paragraph)
		? static_cast<SnParagraph *>(clause.Body())
		: m_paraStack.back();
	m_declParaOfLocal[pVar] = pDeclPara;
}

void CapturePass::EnterLambda(SnLambdaExpr &lambda)
{
	NLANG_ASSERT(lambda.EvalDataType());  //typed before this pass runs
	LambdaSite site;
	site.pLambda = &lambda;
	site.paraChain = m_paraStack;
	site.visitDepth = m_paraStack.size();
	site.boundaryDepth = m_lambdaStack.empty()
		? 0 : m_lambdaStack.back().visitDepth;
	//D-1 (0.13.13a): the empty paragraph chain says the lambda was
	//reached through a formal's default value (EnterFunction walks the
	//defaults after clearing the stacks) — its anchor is its own block
	//body and its free variables take snapshot storage (RecordCapture).
	site.bCallSiteDisplay = m_paraStack.empty();
	for (auto &up : lambda.ParamLocals())
		m_paramOwnerOf[up.get()] = &lambda;
	m_lambdaStack.push_back(site);
	//A lambda body is a fresh emission frame: paragraphs inside it take
	//no loop-activation owner from the enclosing frame's loops. Move
	//the stack aside rather than clearing it — WalkLoopChildren's
	//push/pop pairing must stay balanced across this descent.
	auto savedLoopBodies = std::move(m_loopBodyStack);
	m_loopBodyStack.clear();
	for (auto &child : lambda.Children())
		Walk(child);
	m_loopBodyStack = std::move(savedLoopBodies);
	//Classification marked the stack entry (a copy of the local site) —
	//sync it back before dropping the entry.
	site.bReceiverCapture = m_lambdaStack.back().bReceiverCapture;
	m_lambdaStack.pop_back();
	m_sites.push_back(site);
}

void CapturePass::RecordCapture(SnField *pDecl, SnParagraph *pDeclPara,
	CaptureFlavor flavor)
{
	NLANG_ASSERT(pDeclPara);
	//D-1 (0.13.13a): a capture seen inside a call-site display (the
	//lambda at a formal's default-value root — see EnterLambda) has no
	//callee frame at closure creation: the storage must ride the
	//display the lambda itself carries, so the entry's key paragraph
	//becomes that lambda's block body (RecordSnapshotCapture). The
	//test is whether the declaring paragraph is on the walk path:
	//inside the call-site lambda (its formals, block locals) keeps
	//ordinary semantics; off-path declarations — the host's formals,
	//the only outer names a default can reference — take the snapshot.
	SnParagraph *pKeyPara = pDeclPara;
	bool bCallSiteStorage = false;
	for (auto it = m_lambdaStack.rbegin(); it != m_lambdaStack.rend(); ++it)
	{
		if (!it->bCallSiteDisplay)
			continue;   //an ordinary site above: keep descending
		if (std::find(m_paraStack.begin(), m_paraStack.end(), pDeclPara)
			== m_paraStack.end())
		{
			pKeyPara = it->pLambda->BlockBody();
			NLANG_ASSERT(pKeyPara);  //Phase 0 normalized every body
			bCallSiteStorage = true;
		}
		break;   //the call-site site is the stack bottom
	}
	if (bCallSiteStorage)
	{
		RecordSnapshotCapture(pDecl, pKeyPara, flavor);
		return;
	}
	auto it = m_capturedOf.find(pDecl);
	if (it == m_capturedOf.end())
	{
		CapturedVar var;
		var.pDecl = pDecl;
		var.pDeclPara = pDeclPara;
		var.flavor = flavor;
		it = m_capturedOf.emplace(pDecl, var).first;
		m_capturedByPara[pDeclPara].push_back(&it->second);
		MarkDisplayPara(pDeclPara);
	}
}

//D-1 (0.13.13a): one snapshot capture entry (the caller settled the
//key paragraph and the off-path test): the declaration keeps its own
//host-frame storage — the display field is a snapshot mirror
//(SynthCapturedField). Entries dedup per (declaration, display): a
//nested call-site lambda re-reads the same host formal and shares the
//field. They stay out of m_capturedOf — its first-seen single-storage
//semantics is for ordinary captures; a dual-captured host formal
//keeps both entries.
void CapturePass::RecordSnapshotCapture(SnField *pDecl,
	SnParagraph *pKeyPara, CaptureFlavor flavor)
{
	for (auto *pOther : m_capturedByPara[pKeyPara])
		if (pOther->pDecl == pDecl)
			return;
	auto up = std::make_unique<CapturedVar>();
	up->pDecl = pDecl;
	up->pDeclPara = pKeyPara;
	up->flavor = flavor;
	up->bCallSiteStorage = true;
	auto *pVar = up.get();
	m_callSiteVars.push_back(std::move(up));
	m_capturedByPara[pKeyPara].push_back(pVar);
	MarkDisplayPara(pKeyPara);
}

void CapturePass::AssignAnchors()
{
	//Walk order: a lambda anchors at the nearest display scope inside
	//its emission frame — the chain range bounded below by the nest
	//boundary; a lambda whose bounded range has no display scope
	//promotes its immediate paragraph.
	for (auto &site : m_sites)
	{
		//D-1 (0.13.13a): the lambda at a formal's default-value root
		//has no enclosing paragraph (EnterFunction walks the defaults
		//with the stacks cleared): its emission frame starts at the
		//lambda, so the anchor is the lambda's own block body — the
		//display constructed at the call site, delivered as local 0 of
		//the synthetic method frame (ResolveDisplayParents maps the
		//self-anchor to a null parent). A non-default lambda always has
		//a chain: field initializers fold to constants or anchor in
		//$staticInit's body paragraph.
		if (site.paraChain.empty())
		{
			site.pAnchor = site.pLambda->BlockBody();
			NLANG_ASSERT(site.pAnchor);  //Phase 0 normalized every body
			MarkDisplayPara(site.pAnchor);
			continue;
		}
		SnParagraph *pAnchor = nullptr;
		for (size_t i = site.paraChain.size(); i > site.boundaryDepth; --i)
		{
			if (DisplayParaOf(site.paraChain[i - 1]))
			{
				pAnchor = site.paraChain[i - 1];
				break;
			}
		}
		if (!pAnchor)
		{
			pAnchor = site.paraChain.back();  //the immediate paragraph
			MarkDisplayPara(pAnchor);
		}
		site.pAnchor = pAnchor;
	}
}

} //namespace nlang
