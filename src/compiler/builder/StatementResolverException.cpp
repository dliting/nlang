/*---
	StatementResolverException.cpp — exception-statement resolution:
	try/catch/throw and the v0.13.23 defer statement — per-arm catch type
	gating, dead-alternative detection, least-common-ancestor binding and
	`when` filter conditions. Split from StatementResolverSwitchTry.cpp
	(2026-12-13 source-size guard split; the catch pipeline was also
	factored into its four step functions, zero behavior change).
---*/
#include "StatementResolver.h"
#include <nlang/runtime/StackDump.h>
#include <vector>

namespace nlang
{

//Phase 9d: try body and catch clauses. Phase 9d-2 adds the optional
//finally body. Either at least one catch or a finally body is required;
//each catch type must be Throwable or a subclass (v0.17.1: the wider
//root admits `catch (Cancelled)`/`catch (Throwable)`); each catch var is
//registered in the body's enclosing paragraph scope. Control-flow
//statements (break/continue/return/throw) are rejected inside a finally
//body (m_inFinallyBody flag).
void StatementResolveAccessor::Access(SnTryStmt &sn)
{
	if (sn.IsResolved())
		return;
	NLANG_ASSERT(m_pVisitor);
	if (sn.Catches().empty() && !sn.FinallyBody()) {
		m_Env.Log(CLL_Error, sn.Location(),
			"try statement must have at least one catch clause or a finally block");
		sn.AddFlags(NF_Resolved);
		return;
	}
	if (sn.TryBody())
		sn.TryBody()->Accept(*m_pVisitor);
	for (auto* pCatch : sn.Catches())
		pCatch->Accept(*m_pVisitor);
	if (sn.FinallyBody()) {
		bool prev = m_inFinallyBody;
		m_inFinallyBody = true;
		sn.FinallyBody()->Accept(*m_pVisitor);
		m_inFinallyBody = prev;
	}
	sn.AddFlags(NF_Resolved);
}

//v0.13.1: catch dispatch matched the shared template row — a generic
//instantiation (or a bare type parameter) in the catch position would
//accept every instantiation of the template while spelling one, so the
//shape was rejected by name. v0.13.20 Task 9 (spec D-8, merged in
//v0.13.24) split the gate three ways: a CLOSED instantiation (every
//argument leaf concrete) is admitted — the tryBlocks entry carries the
//catch type's descriptor row (armDescRowIdxs) and the runtime compares
//instantiation identities, so dispatch tells them apart. An OPEN-leaf
//instantiation (`catch (Box<T> e)`) keeps its rejection — tryBlocks is
//a static structure, the row is built at compile time, and a type-
//parameter argument has no instantiation to compare against (admitting
//it would silently never catch). A BARE type parameter keeps its
//rejection separately — exception dispatch walks class rows and a type
//parameter has none (kind-dependent dynamic matching is a different
//semantic surface). v0.13.23 runs the gate once per listed arm and
//reports every offending arm. Returns true when a rejection fired for
//the arm; the caller then skips the Exception-subclass diagnosis for
//that arm, which would name the wrong defect. A closed instantiation
//falls through to that check via its template row, unchanged.
static bool ArgTreeHasOpenLeaf(SnField &arg)
{
	switch (arg.Kind())
	{
	case NK_ClassDecl:
	{
		auto &cls = static_cast<SnClassDecl &>(arg);
		if (cls.IsTypeParamPlaceholder())
			return true;
		for (SnField *pArg : cls.GenericTypeArgs())
			if (pArg && ArgTreeHasOpenLeaf(*pArg))
				return true;
		return false;
	}
	case NK_InterfaceDecl:
		for (SnField *pArg :
			static_cast<SnInterfaceDecl &>(arg).GenericTypeArgs())
		{
			if (pArg && ArgTreeHasOpenLeaf(*pArg))
				return true;
		}
		return false;
	case NK_ArrayTypeToken:
		return ArgTreeHasOpenLeaf(
			*static_cast<SnArrayTypeToken &>(arg).ElemTypeOf());
	default:
		return false;  //struct/enum/keyword leaves are concrete by shape
	}
}

static bool RejectGenericCatchType(BuildEnvironment &env, SnFieldExpr &type)
{
	if (!type.IsResolved())
		return false;
	auto *pResolved = type.Field();
	if (!pResolved || pResolved->Kind() != NK_ClassDecl)
		return false;
	auto &cls = static_cast<SnClassDecl &>(*pResolved);
	if (cls.IsTypeParamPlaceholder())
	{
		env.Log(CLL_Error, type.Location(),
			"catch type cannot be a type parameter: exception dispatch "
			"matches class rows and a type parameter has none.");
		return true;
	}
	if (!cls.IsGenericInstantiation())
		return false;  //ordinary class or a closed shape the walk below decides
	for (SnField *pArg : cls.GenericTypeArgs())
	{
		if (pArg && ArgTreeHasOpenLeaf(*pArg))
		{
			env.Log(CLL_Error, type.Location(),
				"catch type cannot contain a type parameter: the "
				"instantiation row is built at compile time and an open "
				"argument has no identity to compare against.");
			return true;
		}
	}
	return false;  //closed instantiation — admitted (spec D-8)
}

//v0.13.23: the arm's resolved class row, or nullptr for an arm that did
//not resolve to one (its own diagnostic already fired — the dead-arm
//pass adds no cascading noise).
static SnField *ResolvedCatchClassRow(SnFieldExpr *pType)
{
	if (!pType->IsResolved())
		return nullptr;
	return dynamic_cast<SnClassDecl*>(pType->Field());
}

void StatementResolveAccessor::Access(SnCatchClause &sn)
{
	//1. Resolve every listed arm type and gate it (generic shape,
	//Exception subclass), once per arm.
	GateCatchTypeArms(sn);
	//2. v0.13.23: alternatives are tried in listed order (first match
	//wins) — a duplicate or an already-covered later arm can never run.
	CheckCatchDeadArms(sn);
	//3. The binding type is the least common ancestor of the listed
	//rows, 4. then the catch var is registered in its clause scope.
	SnField *pBindType = CatchBindingRow(sn);
	RegisterCatchVariable(sn, pBindType);
	//5. v0.13.23: the `when` filter runs after the type match (§8) and
	//is a condition — the same strict-bool gate as if/while conditions
	//(CheckBoolCondition wording family). The clause variable scopes
	//to the clause including the filter: the filter sits inside the
	//clause but OUTSIDE the body paragraph where step 4 registers the
	//descriptor, so name lookup (parent-chain, body paragraph not on
	//the filter's chain) needs the clause-window swap of the loop-head
	//idiom (0.13.10 Task 9) — swap the descriptor into the enclosing
	//paragraph's map before resolving the filter, restore afterwards
	//so a same-named sibling clause never silently drops.
	SnParagraph *pEnclosing = nullptr;
	SnField *pDisplaced = nullptr;
	const bool bScopedVar = sn.FilterExpr() != nullptr && sn.VarLocal()
		&& (pEnclosing = FindEnclosingParagraph(sn.Parent())) != nullptr;
	if (bScopedVar)
		pDisplaced = pEnclosing->SwapLocal(sn.VarName(), sn.VarLocal());
	if (sn.FilterExpr()) {
		sn.FilterExpr()->Accept(*m_pVisitor);
		CheckBoolCondition(*sn.FilterExpr(), "when filter");
	}
	//6. Resolve body.
	if (sn.Body())
		sn.Body()->Accept(*m_pVisitor);
	if (bScopedVar)
		pEnclosing->RestoreLocal(sn.VarName(), pDisplaced);
}

//Step 1: every listed arm type (v0.13.23: `catch (A | B e)`) resolves
//through the ordinary type channel, then passes the same gates the
//single type always passed: the generic-shape reject, then the
//Exception-subclass check. The single spelling keeps its legacy
//wording verbatim; with several arms each rejection names its arm.
void StatementResolveAccessor::GateCatchTypeArms(SnCatchClause &sn)
{
	auto &types = sn.AlternativeTypeNodes();
	for (auto *pType : types)
		pType->Accept(*m_pVisitor);
	const bool bAlternatives = types.size() > 1;
	for (auto *pType : types) {
		if (RejectGenericCatchType(m_Env, *pType))
			continue;
		if (pType->IsResolved() && pType->Field()
			&& IsThrowableSubclass(pType->Field()))
			continue;
		if (bAlternatives)
			m_Env.Log(CLL_Error, sn.Location(),
				"catch alternative \"%s\" must be Throwable or a subclass.",
				pType->ToString().c_str());
		else
			m_Env.Log(CLL_Error, sn.Location(),
				"catch type must be Throwable or a subclass");
	}
}

//Step 2: dispatch tries the alternatives in listed order (first
//match wins), so an arm equal to an earlier arm can never run, and
//neither can one an earlier arm already covers — both are compile
//errors naming the later arm. The interned rows make "same template
//row + same instantiation arguments" pointer identity (duplicate),
//and the covering test reads the substituted chains: distinct
//instantiations of one template share no inheritance edge
//(instantiation invariance), so they stay legal alternatives, while
//a supertype listed after its subtype stays useful (it catches the
//rest) and only later-covered-by-earlier is rejected.
void StatementResolveAccessor::CheckCatchDeadArms(SnCatchClause &sn)
{
	auto &types = sn.AlternativeTypeNodes();
	for (size_t later = 1; later < types.size(); ++later) {
		SnField *pLater = ResolvedCatchClassRow(types[later]);
		if (!pLater)
			continue;
		for (size_t earlier = 0; earlier < later; ++earlier) {
			SnField *pEarlier = ResolvedCatchClassRow(types[earlier]);
			if (!pEarlier)
				continue;
			if (pEarlier == pLater) {
				m_Env.Log(CLL_Error, sn.Location(),
					"duplicate catch alternative \"%s\".",
					types[later]->ToString().c_str());
				break;
			}
			if (CommonAncestorOf(pLater, pEarlier) == pEarlier) {
				m_Env.Log(CLL_Error, sn.Location(),
					"catch alternative \"%s\" is unreachable after \"%s\".",
					types[later]->ToString().c_str(),
					types[earlier]->ToString().c_str());
				break;
			}
		}
	}
}

//Step 3: fold the listed rows to their least common ancestor (v0.13.23
//D-5 — the compiler ruling Tasks 6/7 share: body access beyond the
//common face is an ordinary member-resolution error, and `e as Sub`
//reaches a branch type's own members). An unresolved or non-class arm
//has already failed the build; the var then falls back to the first
//arm's row so the body still resolves without a cascade of follow-on
//errors.
SnField *StatementResolveAccessor::CatchBindingRow(SnCatchClause &sn)
{
	auto &types = sn.AlternativeTypeNodes();
	SnField *pBindType = types.empty()
		? nullptr : ResolvedCatchClassRow(types[0]);
	for (size_t n = 1; n < types.size() && pBindType; ++n) {
		SnField *pRow = ResolvedCatchClassRow(types[n]);
		pBindType = pRow ? CommonAncestorOf(pBindType, pRow) : nullptr;
	}
	if (!pBindType && !types.empty() && types[0]->IsResolved())
		pBindType = types[0]->Field();
	return pBindType;
}

//Step 4: register the catch var (typed by the bound row; assignable in
//body) in the catch BODY's own paragraph so the var is scoped to its
//clause. Every clause of a function shares the enclosing paragraph and
//AddLocal is first-wins, so enclosing-paragraph registration made a
//second same-named var silently drop and its references bind to the
//first clause's type (a user subclass's own field then failed to
//resolve — or worse, a smaller builtin layout was read out of bounds at
//runtime). v0.13.23: the grammar wraps every catch body in a paragraph
//(WrapBodyParagraph, the sole SnCatchClause constructor's arm), so the
//clause always owns a scope paragraph — no enclosing fallback.
void StatementResolveAccessor::RegisterCatchVariable(
	SnCatchClause &sn, SnField *pBindType)
{
	auto *pEnclosing = FindEnclosingParagraph(sn.Parent());
	NLANG_ASSERT(sn.Body()
		&& sn.Body()->Kind() == NK_Paragraph);
	auto *pScope = static_cast<SnParagraph*>(sn.Body());
	if (!pScope || !pBindType)
		return;
	//0.9.0 semantic restriction: the catch parameter may not reuse
	//a visible type name. The gate still consults the ENCLOSING
	//paragraph — the scope the clause shares with sibling code.
	if (pEnclosing)
		RejectTypeNameVariable(sn.VarName(), *pEnclosing, *m_pCurrType,
			sn.Location());
	auto *pLocal = new SnLocalVar(sn.VarName(),
		pBindType, *sn.Location());
	pScope->AddLocal(sn.VarName(), pLocal);
	//0.13.10 Task 9: publish on the clause for the declaration-keyed
	//slot channel — the paragraph registration above is invisible to
	//the backend once resolution finishes.
	sn.SetVarLocal(pLocal);
}

//v0.13.23: a defer statement resolves its operand through the ordinary
//call channel — the parser gate (IsDeferrableCall, nlang.y) already
//guarantees a call spelling, and the expression resolver owns the
//name/arity/receiver checks and their diagnostics exactly as for a
//call statement. Registration and emission arrive with the defer
//runtime tasks (4/5).
void StatementResolveAccessor::Access(SnDeferStmt &sn)
{
	if (sn.IsResolved())
		return;
	NLANG_ASSERT(m_pVisitor);
	sn.Call()->Accept(*m_pVisitor);
	sn.AddFlags(NF_Resolved);
}

void StatementResolveAccessor::Access(SnThrowStmt &sn)
{
	if (sn.IsResolved())
		return;
	NLANG_ASSERT(m_pVisitor);
	if (m_inFinallyBody) {
		m_Env.Log(CLL_Error, sn.Location(),
			"throw is not allowed inside a finally block");
		sn.AddFlags(NF_Resolved);
		return;
	}
	if (sn.IsRethrow()) {
		//throw; — must be lexically inside a catch handler. Walk
		//parent chain looking for NK_CatchClause.
		auto pParent = sn.Parent();
		bool inCatch = false;
		while (pParent) {
			if (pParent->Kind() == NK_CatchClause) {
				inCatch = true;
				break;
			}
			pParent = pParent->Parent();
		}
		if (!inCatch)
			m_Env.Log(CLL_Error, sn.Location(),
				"throw; (rethrow) is only valid inside a catch block");
	} else {
		sn.Expr()->Accept(*m_pVisitor);
		//EvalDataType is populated by the resolver after Accept().
		auto pType = sn.Expr()->EvalDataType();
		if (pType && !IsExceptionSubclass(pType)) {
			m_Env.Log(CLL_Error, sn.Location(),
				"throw expression must be Exception or a subclass");
		}
	}
	sn.AddFlags(NF_Resolved);
}

} //namespace nlang
