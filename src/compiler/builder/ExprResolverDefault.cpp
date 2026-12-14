/*---
    ExprResolverDefault.cpp — default(T) 解析分类
    ExprResolveAccessor::Access(SnDefaultExpr&)（v0.13.20 Task 10，
    spec D-9）。独立 TU 按 source-size guard（Values TU 已达帽）。
---*/
#include "ExprResolver.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "BuildEnvironment.h"
#include "ModuleRegistry.h"
#include <nlang/core/TypeArgSpelling.h>

namespace nlang
{

//v0.13.20 Task 10 (spec D-9): the default(T) classification. The
//operand resolves through the ordinary type path (the typeName twin —
//an unresolvable operand keeps the resolver's own diagnostics). A
//bare type parameter takes the runtime arm: the routed ordinal
//carries the slot selector bit (ordinal | slot bit — ContextTypeArgOf
//dispatches the frame cell on the bit; the routed values stay under
//the 0xFF sentinel). Every concrete kind — including instantiations
//over open parameters, arrays and containers (reference kinds: the
//zero is null) — folds to the compile-time zero the emitter lowers by
//kind. Both arms type the expression as the operand row itself (the
//`as` rule: EvalDataType(pTgtType), never pTgtType->EvalDataType()).
void ExprResolveAccessor::Access(SnDefaultExpr &sn)
{
	NLANG_ASSERT(!sn.IsResolved());

	sn.TypeRef()->Accept(*m_pVisitor);
	if (!sn.TypeRef()->IsResolved())
		return;
	SnField *pType = sn.TypeRef()->Field();
	if (!pType)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"default operand did not resolve to a type.");
		return;
	}
	if (m_Env.Registry().DeclaredGenerics().IsPlaceholder(pType))
	{
		const TypeArgDesc arg = BuildTypeArgOf(m_Env.Registry(), *pType);
		sn.SetTypeParamOrdinal(TypeParamRoutedOrdinalOf(arg));
	}
	else
	{
		sn.SetResolved(pType);
	}
	sn.EvalDataType(pType);
	//Both arms mark the expression resolved (the typeName twin sets the
	//flag unconditionally — ExprResolverValues.cpp); the flag-checking
	//drivers (binary operands, call arguments, capture binding) bail on
	//an unflagged node and either report an internal error or leave the
	//caller's method-own row unminted.
	sn.AddFlags(NF_Resolved);
}

} //namespace nlang
