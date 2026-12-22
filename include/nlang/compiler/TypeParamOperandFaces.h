/*-----------------------------------------------------------------------------
	ncomp/intf/TypeParamOperandFaces.h
	Shared predicates for the type-parameter operand faces: the
	resolution-side admission gate and the emission-side rekey tests must
	see the SAME predicate, or a pair the gate admits mis-keys at
	emission (or the reverse). Extracted from three static twins in the
	v0.13.21 closeout review.
-----------------------------------------------------------------------------*/

#pragma once
#include <nlang/compiler/SnExpressions.h>

namespace nlang
{

//True when an EvalDataType() result is the type-parameter placeholder
//declaration of a generic (the dispatch key of the T operator families).
inline bool IsTypeParamType(SnField *pType)
{
	return pType && pType->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl *>(pType)->IsTypeParamPlaceholder();
}

//A numeric literal operand: the five literal kinds the mixed-pair
//faces admit (int32/long/ulong/float/double). The null literal is
//Int32-kinded but flagged, so the flag excludes it; char/bool/string
//literals are outside the number face by kind.
inline bool IsNumericLiteralOperand(SnExpression *pExpr)
{
	if (!pExpr || pExpr->Kind() != NK_LiteralExpr)
		return false;
	if (pExpr->ContainFlags(NF_NullLiteral))
		return false;
	SnField *pType = pExpr->EvalDataType();
	if (!pType)
		return false;
	switch (pType->Kind())
	{
	case NK_Int32:
	case NK_Long:
	case NK_ULong:
	case NK_Float:
	case NK_Double:
		return true;
	default:
		return false;
	}
}

} // namespace nlang
