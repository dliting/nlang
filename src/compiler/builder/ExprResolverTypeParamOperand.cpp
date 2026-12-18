/*---
    ExprResolverTypeParamOperand.cpp — 裸类型参数操作数的族面准入
    （占位符判定、数值字面量判定、算术/关系/位运算三张族面、混合
    字面量对的准入臂与拒诊文案分臂）。v0.13.21 Task 6:
    source-size 守卫驱动的粒度拆分——自 ExprResolverTypeGates.cpp
    迁出（位面与混合臂并入后超文件上限），零行为变化。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include "TypeParamConstraintChecks.h"
#include <nlang/runtime/PrimitiveTypes.h>

namespace nlang
{

//v0.13.0 review fix: an operator applied to a bare type-parameter
//operand is kind-dependent — equality means content for a string
//instantiation, field value for a struct, identity for a class, inline
//scalar compare for an int — and the dictionary model resolves that
//kind per instantiation at RUNTIME, which a shared body compiled once
//cannot see. Such operands used to fall through to the raw slot
//comparison (silently wrong for string and struct arguments); every
//SnBinaryExpr operator family rejected by name until runtime kind info
//landed. v0.13.1 D6 lifts the rejection for ==/!= (T with T of the
//same parameter, T with the null literal) and for the string
//concatenation + (one side string, the other T): both dispatch on the
//receiver's instantiation kind at runtime. Ordering and arithmetic on
//T stay rejected, and plain assignment is a different node and stays
//legal: storage and transfer are kind-independent.
static bool IsTypeParamType(SnField *pType)
{
	return pType && pType->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl *>(pType)->IsTypeParamPlaceholder();
}

//v0.13.21 Task 6: a numeric literal operand — the five literal token
//kinds the mixed-pair faces admit (int32/long/ulong/float/double).
//The null literal is Int32-kinded but flagged, so the flag excludes
//it; char/bool/string literals are outside the number face by kind.
static bool IsNumericLiteralOperand(SnExpression *pExpr)
{
	if (!pExpr || pExpr->Kind() != NK_LiteralExpr)
		return false;
	if (pExpr->ContainFlags(NF_NullLiteral))
		return false;
	const SnField *pType = pExpr->EvalDataType();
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

//v0.13.1 D6: does this operator on type-parameter operands belong to a
//family lifted onto runtime kind dispatch? Equality admits T==T (same
//parameter) and T against the null literal; + admits string
//concatenation with one T side. v0.13.19 D-3 (Task 6) adds the
//arithmetic face: a NUMBER-family-constrained parameter carries its
//kind family on the declaration, so + - * / % and unary minus dispatch
//on the frame's descriptor cell like equality does. v0.13.21 Task 6
//adds the bitwise face (& | ^ ~, the number family's second capability
//group) and the mixed pairs — a numeric literal against the constrained
//placeholder in either order, Number family only, the literal guarded
//at runtime (OP_CheckLiteralDomain). Everything else stays
//kind-dependent.
//v0.13.19 D-3 (Task 6): the arithmetic face's spelling set. Shifts stay
//outside every face — the number constraint promises numeric KINDS,
//not every integer-only operator.
static bool IsArithmeticFaceOp(SnBinaryExpr::Operator op)
{
	switch (op)
	{
	case SnBinaryExpr::OP_Add:
	case SnBinaryExpr::OP_Sub:
	case SnBinaryExpr::OP_Mul:
	case SnBinaryExpr::OP_Div:
	case SnBinaryExpr::OP_Mod:
	case SnBinaryExpr::OP_Neg:
		return true;
	default:
		return false;
	}
}

//v0.13.19 Task 6 fix round 1: the family-aware capability key behind
//the refusal-message arm split. A constraint-face message is honest
//only when the operator sits OUTSIDE the parameter's declared family
//face — a genuine capability gap the constraint cannot fix. Operators
//INSIDE the face are refused by shape (a mixed operand, a not-yet-
//wired dispatch) and keep the historical text. The face map:
//- the six comparisons are inside EVERY family's face: equality rides
//  the D6 lift for every parameter regardless of constraint, and both
//  families (Number, Ordered) declare ordered kinds, so the relations
//  sit in the declared face even ahead of the dispatch wiring — a
//  pre-wiring refusal must not claim the constraint forbids them.
//- the arithmetic set and the bitwise family (& | ^ ~) are the number
//  family's face alone: on an ordered-constrained parameter the
//  capability is genuinely absent (ordered unlocks relations, not
//  addition or bit arithmetic — the plan's open question ①; Task 6
//  joins the bitwise family to the arithmetic set's face).
//- everything else (shifts, logical) is outside every
//  family's face.
static bool OpOutsideFamilyFace(SnBinaryExpr::Operator op,
	TypeParamConstraintFamily family)
{
	switch (op)
	{
	case SnBinaryExpr::OP_Equal:
	case SnBinaryExpr::OP_NotEqual:
	case SnBinaryExpr::OP_Less:
	case SnBinaryExpr::OP_LessEqual:
	case SnBinaryExpr::OP_Greater:
	case SnBinaryExpr::OP_GreaterEqual:
		return false;
	case SnBinaryExpr::OP_Add:
	case SnBinaryExpr::OP_Sub:
	case SnBinaryExpr::OP_Mul:
	case SnBinaryExpr::OP_Div:
	case SnBinaryExpr::OP_Mod:
	case SnBinaryExpr::OP_Neg:
	case SnBinaryExpr::OP_BitAnd:
	case SnBinaryExpr::OP_BitXor:
	case SnBinaryExpr::OP_BitOr:
	case SnBinaryExpr::OP_BitNot:
		return family != TypeParamConstraintFamily::Number;
	default:
		return true;
	}
}

//The number-family face a placeholder carries — the shared tail of
//every admission arm (the conjunction may pair family entries with
//nominal targets; the face reads the first family entry).
static bool NumberFaceOf(BuildEnvironment &env, SnField *pParam)
{
	TypeParamConstraintFamily family;
	return FamilyConstraintOfPlaceholder(env, *pParam, family)
		&& family == TypeParamConstraintFamily::Number;
}

//v0.13.19 D-3 (Task 7): the relational face's admission test — a
//both-placeholder pair of ONE parameter whose declared family is
//number or ordered (the number kinds are inside ordered, so both
//family constraints unlock the same four opcodes; the executing
//frame's descriptor cell picks the kind at runtime). Everything else
//keeps the refusal: a concrete operand or the null literal has a
//fixed or reference kind, an unconstrained or nominal parameter
//promises no order, and a non-relational operator answers false so
//the caller falls through to the arithmetic arm. Distinct parameters
//pass the family test here only to be refused by the cross-parameter
//arm downstream (the existing message).
//v0.13.21 Task 6: the mixed arm — the placeholder against a NUMERIC
//literal, either order, Number family only. A numeric literal has no
//ordering face against char/string instantiations, so an ordered
//constraint admits no mixing (the gate keeps the capability honest);
//the admitted pair is guarded against the instantiation kind at
//runtime (OP_CheckLiteralDomain).
static bool RelationalFaceAdmits(BuildEnvironment &env, SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, bool rT)
{
	if (op != SnBinaryExpr::OP_Less && op != SnBinaryExpr::OP_LessEqual
		&& op != SnBinaryExpr::OP_Greater
		&& op != SnBinaryExpr::OP_GreaterEqual)
		return false;
	SnField *pLT = sn.Left()->EvalDataType();
	SnField *pRT = sn.Right() ? sn.Right()->EvalDataType() : nullptr;
	const bool lT = IsTypeParamType(pLT);
	TypeParamConstraintFamily family;
	const bool lLit = !lT && IsNumericLiteralOperand(sn.Left());
	const bool rLit = sn.Right() && !rT
		&& IsNumericLiteralOperand(sn.Right());
	if (lLit != rLit)
	{
		SnField *pParam = lLit ? pRT : pLT;
		return pParam && FamilyConstraintOfPlaceholder(env, *pParam, family)
			&& family == TypeParamConstraintFamily::Number;
	}
	if (!lT || !rT)
		return false;
	return FamilyConstraintOfPlaceholder(env, *pLT, family)
		&& (family == TypeParamConstraintFamily::Number
			|| family == TypeParamConstraintFamily::Ordered);
}

//v0.13.21 Task 6: the bitwise face — the number family's second
//capability group (& | ^ ~), T op T of one parameter, ~ the unary
//shape (no right operand, like unary minus). The number constraint
//promises numeric KINDS; the bitwise capability joins arithmetic in
//the family's declared face. float/double instantiations carry no
//registry row — they fail at runtime with the concrete-semantics
//named error (the closed-face doctrine: the family defines what
//exists, the instantiation picks the kinds). Literal mixing stays out:
//a bit pattern has no literal face worth guarding.
static bool BitwiseFaceAdmits(BuildEnvironment &env, SnBinaryExpr &sn,
	SnBinaryExpr::Operator op)
{
	switch (op)
	{
	case SnBinaryExpr::OP_BitAnd:
	case SnBinaryExpr::OP_BitXor:
	case SnBinaryExpr::OP_BitOr:
	case SnBinaryExpr::OP_BitNot:
		break;
	default:
		return false;
	}
	SnField *pKey = sn.Left()->EvalDataType();
	if (!IsTypeParamType(pKey))
		return false;
	if (!NumberFaceOf(env, pKey))
		return false;
	if (op == SnBinaryExpr::OP_BitNot)
		return true;
	return sn.Right()
		&& IsTypeParamType(sn.Right()->EvalDataType());
}

//v0.13.1 D6: the string-concatenation face of `+` — one side T, the
//other side string. No string side: a T + T falls through to the
//arithmetic arm (addition and concatenation share the one spelling;
//the string side decides, the constraint admits).
static bool StringConcatFaceAdmits(SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, bool lT, bool rT)
{
	if (op != SnBinaryExpr::OP_Add)
		return false;
	SnField *pLT = sn.Left()->EvalDataType();
	SnField *pRT = sn.Right() ? sn.Right()->EvalDataType() : nullptr;
	return (lT && pRT && pRT->Kind() == NK_String)
		|| (rT && pLT && pLT->Kind() == NK_String);
}

//v0.13.21 Task 6: the arithmetic mixed arm — the placeholder against a
//numeric literal, either order, Number family (the same ruling as the
//relational mixed arm; ordered stays out). Exactly one literal side:
//the other side is necessarily the placeholder (the caller reaches
//this face only with at least one placeholder operand, and a
//placeholder is never a literal).
static bool MixedLiteralFaceAdmits(BuildEnvironment &env,
	SnBinaryExpr &sn, bool lT, bool rT)
{
	const bool lLit = !lT && IsNumericLiteralOperand(sn.Left());
	const bool rLit = sn.Right() && !rT
		&& IsNumericLiteralOperand(sn.Right());
	if (lLit != rLit)
		return NumberFaceOf(env, lLit ? sn.Right()->EvalDataType()
			: sn.Left()->EvalDataType());
	return false;
}

static bool IsKindDispatchedOp(BuildEnvironment &env, SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, bool lT, bool rT)
{
	const bool lNull = sn.Left()->ContainFlags(NF_NullLiteral);
	const bool rNull = sn.Right()
		&& sn.Right()->ContainFlags(NF_NullLiteral);
	if (op == SnBinaryExpr::OP_Equal || op == SnBinaryExpr::OP_NotEqual)
		return (lT && rT) || (lT && rNull) || (lNull && rT);
	if (StringConcatFaceAdmits(sn, op, lT, rT))
		return true;
	//v0.13.19 D-3 (Task 7): the relational face — the ordered family's
	//own capability (number's kinds are inside ordered). A false
	//verdict for a relational operator falls through to the refusal
	//arms below (relational never reaches the arithmetic face).
	if (RelationalFaceAdmits(env, sn, op, rT))
		return true;
	//v0.13.21 Task 6: the bitwise face — the number family's second
	//capability group (& | ^ ~, both-placeholder pairs and the unary
	//shape); a false verdict falls through (bitwise is outside the
	//arithmetic face, so it reaches the refusal arms).
	if (BitwiseFaceAdmits(env, sn, op))
		return true;
	if (!IsArithmeticFaceOp(op))
		return false;
	//v0.13.21 Task 6: the mixed arm — exactly one numeric-literal side
	//against the constrained placeholder.
	if (MixedLiteralFaceAdmits(env, sn, lT, rT))
		return true;
	//The unary minus shape keys on the left placeholder alone (no
	//right operand); a right operand must be a placeholder too — a
	//concrete operand's kind is already fixed, so the pair has no
	//single dispatch (the v1 deferral the spec's D-3 names). Different
	//placeholders are admitted here and refused by the cross-parameter
	//arm below (the existing message pins it). Ordered stays outside
	//this face — char and string are ordered, and `+` there is
	//concatenation, not a registry row; Task 7's relational arm
	//extends the family face on its own ruling.
	SnField *pKey = sn.Left()->EvalDataType();
	if (!IsTypeParamType(pKey) || (sn.Right() && !rT))
		return false;
	return NumberFaceOf(env, pKey);
}

//v0.13.19 D-3 (Task 6): the message arm split, keyed by
//OpOutsideFamilyFace. An operator INSIDE the family face refused by
//SHAPE (a concrete operand mixes in, or the parameter is
//unconstrained) keeps the historical text byte-identical — the
//dispatch defect is the shape or the unknown kind. An operator OUTSIDE
//the face on a FAMILY-constrained parameter names the constraint
//instead: the kind family IS known at the declaration point; what is
//missing is the capability.
static void LogTypeParamOperandRefusal(BuildEnvironment &env,
	SnBinaryExpr &sn, SnBinaryExpr::Operator op, SnField *pKey)
{
	TypeParamConstraintFamily family;
	if (FamilyConstraintOfPlaceholder(env, *pKey, family)
		&& OpOutsideFamilyFace(op, family))
	{
		env.Log(CLL_Error, sn.Location(),
			"operator \"%s\" is not available for the type parameter "
			"\"%s\" under its constraint.",
			SnBinaryExpr::OperatorSymbol(op),
			static_cast<SnClassDecl *>(pKey)->Name().c_str());
		return;
	}
	env.Log(CLL_Error, sn.Location(),
		"operator '%s' cannot be applied to a type parameter: "
		"the operand kind is not known until the instantiation.",
		SnBinaryExpr::OperatorSymbol(op));
}

bool ExprResolveAccessor::RejectTypeParamOperand(SnBinaryExpr &sn,
	SnBinaryExpr::Operator op)
{
	SnField *pLT = sn.Left()->EvalDataType();
	SnField *pRT = sn.Right() ? sn.Right()->EvalDataType() : nullptr;
	const bool lT = IsTypeParamType(pLT);
	const bool rT = IsTypeParamType(pRT);
	if (!lT && !rT)
		return false;
	if (!IsKindDispatchedOp(m_Env, sn, op, lT, rT))
	{
		LogTypeParamOperandRefusal(m_Env, sn, op, lT ? pLT : pRT);
		return true;
	}
	//Both admitted families read the executing frame's descriptor cell
	//at runtime (0.13.1a: static and free generic bodies carry one —
	//receiver head, caller forward, or call-site row), so the former
	//instance-context rule is gone; a null cell degrades to the named
	//runtime error.
	//Two different parameters may resolve to different kinds in one
	//instantiation — no single dispatch could compare them.
	if (lT && rT && pLT != pRT)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"values of different type parameters cannot be "
			"compared.");
		return true;
	}
	return false;
}

//Mixed string/non-string has no semantics ("a" < 5), in either operand
//order. Since 0.13.4 string is a value type, so the null literal is not
//an exempt other side either — `s == null` is a mixed compare like any
//other. Class/interface/array null checks keep their own paths (the
//null literal is Int32-typed and converts to those targets only).
//True = rejected (diagnostic logged).

} //namespace nlang
