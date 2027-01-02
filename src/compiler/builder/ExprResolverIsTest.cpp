/*---
    ExprResolverIsTest.cpp — v0.14.31 `expr is Type` resolution.
    The test shares the cast target gate (same grammar slot, same type
    resolution), but never converts: the result is bool, and codegen folds
    a value-typed verdict or emits OP_IsType for a reference operand.
---*/
#include "ExprResolver.h"

namespace nlang {

bool ExprResolveAccessor::ResolveIsTypeTest(SnAsExpr &sn,
	SnField *pSrcType, SnField *pTgtType)
{
	if (pSrcType->Kind() == NK_Void)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"A void expression has no value to test with `is`.");
		return true;
	}
	//An open type parameter has no single runtime shape to compare
	//against; the binding would have to consult the caller's
	//instantiation at every test site. Deferred (see the v0.14.31
	//design note) — reject instead of guessing a verdict.
	if (pSrcType->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl*>(pSrcType)->IsTypeParamPlaceholder())
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"`is` cannot test a value of an open type parameter; "
			"bind the test to a concrete type.");
		return true;
	}
	if (pTgtType->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl*>(pTgtType)->IsTypeParamPlaceholder())
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"`is` cannot use an open type parameter as its target; "
			"name a concrete type.");
		return true;
	}
	sn.SetResolved(pTgtType, TCK_None);
	sn.EvalDataType(SnBuiltinDataType::InstanceOf(NK_Bool));
	return true;
}

} // namespace nlang
