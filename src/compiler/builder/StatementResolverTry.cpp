/*---
    StatementResolverTry.cpp — 异常语句解析：try/catch/finally、throw、
    catch类型闸。v0.13.20 Task 9（spec D-8）分臂：闭合实例化解禁按实例
    身份匹配，开放叶实例化与裸类型参数维持拒绝。
    从 StatementResolverSwitch.cpp 拆出（2026-12-14 文件行数守卫），
    零行为变化。
---*/
#include "StatementResolver.h"
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//Phase 9d: try body and catch clauses. Phase 9d-2 adds the optional
//finally body. Either at least one catch or a finally body is required;
//each catch type must be Exception or a subclass; each catch var is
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
//shape was rejected by name. v0.13.20 Task 9 (spec D-8, polish item 1)
//split the gate three ways: a CLOSED instantiation (every argument
//leaf concrete) is admitted — the tryBlocks entry carries the catch
//type's descriptor row and the runtime compares instantiation
//identities, so dispatch tells them apart. An OPEN-leaf instantiation
//(`catch (Box<T> e)`) keeps its rejection — tryBlocks is a static
//structure, the row is built at compile time, and a type-parameter
//argument has no instantiation to compare against (admitting it would
//silently never catch; review round 2 M3). A BARE type parameter keeps
//its rejection separately — exception dispatch walks class rows and a
//type parameter has none (kind-dependent dynamic matching is a
//different semantic surface; review round 1). Returns true when a
//rejection fired; the caller then skips the generic
//Exception-subclass diagnosis below, which names the wrong defect. A
//closed instantiation falls through to that check via its template
//row, unchanged.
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

static bool RejectGenericCatchType(BuildEnvironment &env, SnCatchClause &sn)
{
	if (!sn.CatchType()->IsResolved())
		return false;
	auto *pResolved = sn.CatchType()->Field();
	if (!pResolved || pResolved->Kind() != NK_ClassDecl)
		return false;
	auto &cls = static_cast<SnClassDecl &>(*pResolved);
	if (cls.IsTypeParamPlaceholder())
	{
		env.Log(CLL_Error, sn.Location(),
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
			env.Log(CLL_Error, sn.Location(),
				"catch type cannot contain a type parameter: the "
				"instantiation row is built at compile time and an open "
				"argument has no identity to compare against.");
			return true;
		}
	}
	return false;  //closed instantiation — admitted (spec D-8)
}

void StatementResolveAccessor::Access(SnCatchClause &sn)
{
	//1. Resolve catch type (must be Exception or subclass).
	sn.CatchType()->Accept(*m_pVisitor);
	const bool bGenericCatchRejected = RejectGenericCatchType(m_Env, sn);
	if (!bGenericCatchRejected
		&& (!sn.CatchType()->IsResolved()
			|| !IsExceptionSubclass(sn.CatchType()->Field()))) {
		m_Env.Log(CLL_Error, sn.Location(),
			"catch type must be Exception or a subclass");
	}

	//2. Register the catch var in the catch BODY's own paragraph so the
	//var is scoped to its clause. Every clause of a function shares the
	//enclosing paragraph and AddLocal is first-wins, so enclosing-
	//paragraph registration made a second same-named var silently drop
	//and its references bind to the first clause's type (a user
	//subclass's own field then failed to resolve — or worse, a smaller
	//builtin layout was read out of bounds at runtime). A bare-statement
	//body (no braces) has no paragraph of its own; the var keeps the
	//legacy enclosing-paragraph registration there.
	auto *pEnclosing = FindEnclosingParagraph(sn.Parent());
	auto *pBodyParagraph = (sn.Body()
		&& sn.Body()->Kind() == NK_Paragraph)
		? static_cast<SnParagraph*>(sn.Body()) : nullptr;
	auto *pScope = pBodyParagraph ? pBodyParagraph : pEnclosing;
	//3. Register catch var (typed by catch type; assignable in body).
	if (pScope && sn.CatchType()->IsResolved()
		&& sn.CatchType()->Field()) {
		//0.9.0 semantic restriction: the catch parameter may not reuse
		//a visible type name. The gate still consults the ENCLOSING
		//paragraph — the scope the clause shares with sibling code.
		if (pEnclosing)
			RejectTypeNameVariable(sn.VarName(), *pEnclosing, *m_pCurrType,
				sn.Location());
		auto *pLocal = new SnLocalVar(sn.VarName(),
			sn.CatchType()->Field(), *sn.Location());
		pScope->AddLocal(sn.VarName(), pLocal);
		//0.13.10 Task 9: publish on the clause for the declaration-keyed
		//slot channel — the paragraph registration above is invisible to
		//the backend once resolution finishes.
		sn.SetVarLocal(pLocal);
	}

	//4. Resolve body.
	if (sn.Body())
		sn.Body()->Accept(*m_pVisitor);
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
