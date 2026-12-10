/*---
    ExprResolverTypeGates.cpp — 二元表达式的操作数类型门（bool/char 族、
    裸类型参数操作数门，以及string/函数句柄/数组/struct的比较准入门）
    从 ExprResolverBinary.cpp 抽取（2026-10-18 source-size 守卫驱动的
    粒度拆分，零行为变化；v0.13.0 审查修复再并入类型参数门；
    合并门禁再并入四个比较准入门）。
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

//0.7.5 strict bool: logical operands feed OP_JumpIfNot and now must be
//bool — the same policy as statement conditions (CheckBoolCondition in
//StatementResolverFlow.cpp; widened together). Comparisons produce
//bool, so `a > 0 && b > 0` keeps working; raw int truthiness is a
//compile error. False = rejected.
bool ExprResolveAccessor::CheckLogicalBoolOperands(SnBinaryExpr &sn)
{
	auto bop = sn.Op();
	const char* szOp = bop == SnBinaryExpr::OP_LogicalAnd
		? "&&" : bop == SnBinaryExpr::OP_LogicalOr
		? "||" : "!";
	const char* szShape = sn.Right()
		? "bool operands" : "a bool operand";
	auto* pLT = sn.Left()->EvalDataType();
	if (pLT && pLT->Kind() != NK_Bool)
	{
		m_Env.Log(CLL_Error, sn.Left()->Location(),
			"operator '%s' requires %s, got \"%s\".",
			szOp, szShape, pLT->ToString().c_str());
		return false;
	}
	if (sn.Right())
	{
		auto* pRT = sn.Right()->EvalDataType();
		if (pRT && pRT->Kind() != NK_Bool)
		{
			m_Env.Log(CLL_Error, sn.Right()->Location(),
				"operator '%s' requires %s, got \"%s\".",
				szOp, szShape, pRT->ToString().c_str());
			return false;
		}
	}
	return true;
}

//0.7.5 strict bool: ==/!= between two bools is the only comparison
//bools support. Relational ordering on bool (< <= > >=) has no
//semantics, and mixed bool/non-bool (true == 1, b == null) must not
//silently compare the raw 0/1 carrier against an int — reject both.
//True = rejected (diagnostic logged).
bool ExprResolveAccessor::RejectBoolMisuse(SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, NodeKind lk, NodeKind rk)
{
	bool lBool = lk == NK_Bool;
	bool rBool = rk == NK_Bool;
	if (!lBool && !rBool)
		return false;
	bool bEq = op == SnBinaryExpr::OP_Equal
		|| op == SnBinaryExpr::OP_NotEqual;
	if (!bEq)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"bool values cannot be ordered; only == and != are "
			"supported.");
		return true;
	}
	if (!(lBool && rBool))
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"a bool value can only be compared with a bool value.");
		return true;
	}
	return false;
}

//0.7.5 char: char×char supports all six comparisons in code-point
//order; a char mixed with anything else (number, bool, string, null)
//is rejected — the comparison dispatch would otherwise silently pick a
//numeric kind and mis-compare. Mirrors the bool gate shape. True =
//rejected (diagnostic logged).
bool ExprResolveAccessor::RejectCharMisuse(SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, NodeKind lk, NodeKind rk)
{
	bool lChar = lk == NK_Char;
	bool rChar = rk == NK_Char;
	if (!lChar && !rChar)
		return false;
	if (!(lChar && rChar))
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"a char value can only be compared with a char value.");
		return true;
	}
	return false;
}

//0.7.5 char: a char is a Unicode scalar value, not a number — 'a'+1 has
//no semantics and must not fall into the numeric ladder (whose legacy
//int fallback would emit a misleading cast diagnostic). Comparing with
//a number is equally rejected: convert explicitly with 'as int' first.
//String operands are exempt ("x" + 'y' is a legal concat). True =
//rejected (diagnostic logged).
bool ExprResolveAccessor::RejectCharArithmetic(SnBinaryExpr &sn,
	NodeKind lk, NodeKind rk)
{
	if (lk != NK_Char && rk != NK_Char)
		return false;
	if (lk == NK_String || rk == NK_String)
		return false;
	m_Env.Log(CLL_Error, sn.Location(),
		"char values do not support arithmetic; convert with 'as int'.");
	return true;
}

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

//v0.13.1 D6: does this operator on type-parameter operands belong to a
//family lifted onto runtime kind dispatch? Equality admits T==T (same
//parameter) and T against the null literal; + admits string
//concatenation with one T side. v0.13.19 D-3 (Task 6) adds the
//arithmetic face: a NUMBER-family-constrained parameter carries its
//kind family on the declaration, so + - * / % and unary minus dispatch
//on the frame's descriptor cell like equality does. Everything else
//stays kind-dependent.
//v0.13.19 D-3 (Task 6): the arithmetic face's spelling set. Shifts and
//the bitwise family stay outside it — the number constraint promises
//numeric KINDS, not every integer-only operator.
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
//- the arithmetic set is the number family's face alone: on an
//  ordered-constrained parameter the capability is genuinely absent
//  (ordered unlocks relations, not addition — the plan's open
//  question ①).
//- everything else (shifts, bitwise, logical) is outside every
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
		return family != TypeParamConstraintFamily::Number;
	default:
		return true;
	}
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
static bool RelationalFaceAdmits(BuildEnvironment &env, SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, bool rT)
{
	if (op != SnBinaryExpr::OP_Less && op != SnBinaryExpr::OP_LessEqual
		&& op != SnBinaryExpr::OP_Greater
		&& op != SnBinaryExpr::OP_GreaterEqual)
		return false;
	SnField *pKey = sn.Left()->EvalDataType();
	if (!IsTypeParamType(pKey) || !rT)
		return false;
	TypeParamConstraintFamily family;
	return FamilyConstraintOfPlaceholder(env, *pKey, family)
		&& (family == TypeParamConstraintFamily::Number
			|| family == TypeParamConstraintFamily::Ordered);
}

static bool IsKindDispatchedOp(BuildEnvironment &env, SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, bool lT, bool rT)
{
	const bool lNull = sn.Left()->ContainFlags(NF_NullLiteral);
	const bool rNull = sn.Right()
		&& sn.Right()->ContainFlags(NF_NullLiteral);
	if (op == SnBinaryExpr::OP_Equal || op == SnBinaryExpr::OP_NotEqual)
		return (lT && rT) || (lT && rNull) || (lNull && rT);
	if (op == SnBinaryExpr::OP_Add)
	{
		SnField *pLT = sn.Left()->EvalDataType();
		SnField *pRT = sn.Right() ? sn.Right()->EvalDataType() : nullptr;
		if ((lT && pRT && pRT->Kind() == NK_String)
			|| (rT && pLT && pLT->Kind() == NK_String))
			return true;
		//No string side: a T + T falls through to the arithmetic arm
		//below (addition and concatenation share the one spelling;
		//the string side decides, the constraint admits).
	}
	//v0.13.19 D-3 (Task 7): the relational face — the ordered family's
	//own capability (number's kinds are inside ordered). A false
	//verdict for a relational operator falls through to the refusal
	//arms below (relational never reaches the arithmetic face).
	if (RelationalFaceAdmits(env, sn, op, rT))
		return true;
	if (!IsArithmeticFaceOp(op))
		return false;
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
	TypeParamConstraintFamily family;
	return FamilyConstraintOfPlaceholder(env, *pKey, family)
		&& family == TypeParamConstraintFamily::Number;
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
bool ExprResolveAccessor::RejectStringNonStringMix(SnBinaryExpr &sn,
	NodeKind lk, NodeKind rk)
{
	if ((lk == NK_String) != (rk == NK_String))
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"cannot compare string with a non-string operand.");
		return true;
	}
	return false;
}

//Phase 13: function handles support content equality only (==/!=), and
//only against another function handle or null. Without this gate
//codegen's dispatch would silently fall to the integer variant
//comparing raw heap indices. True = rejected (diagnostic logged).
bool ExprResolveAccessor::RejectFuncHandleMisuse(SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, SnField *L, SnField *R,
	bool lNull, bool rNull)
{
	bool lFunc = IsFuncTypeDecl(L);
	bool rFunc = IsFuncTypeDecl(R);
	if (!lFunc && !rFunc)
		return false;
	bool bEq = op == SnBinaryExpr::OP_Equal
		|| op == SnBinaryExpr::OP_NotEqual;
	if (!bEq)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"function values cannot be ordered; only == and != "
			"are supported.");
		return true;
	}
	if (!((lFunc && rFunc) || (lFunc && rNull) || (rFunc && lNull)))
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"a function value can only be compared with a "
			"function value or null.");
		return true;
	}
	return false;
}

//0.7.3 B D8: array values support identity comparison only (==/!=), and
//only against another array or null. Without this gate relational mixes
//(`a < b`) and scalar mixes (`a == 5`) compile and silently compare the
//raw heap handle against the operand. Mirrors the function-handle gate
//above; null keeps the sentinel comparison path. True = rejected.
bool ExprResolveAccessor::RejectArrayIdentityMisuse(SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, NodeKind lk, NodeKind rk,
	bool lNull, bool rNull)
{
	bool lArr = lk == NK_ArrayTypeToken;
	bool rArr = rk == NK_ArrayTypeToken;
	if (!lArr && !rArr)
		return false;
	bool bEq = op == SnBinaryExpr::OP_Equal
		|| op == SnBinaryExpr::OP_NotEqual;
	if (!bEq || !((lArr && rArr) || (lArr && rNull) || (rArr && lNull)))
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"array values support identity comparison only "
			"(==/!=), and only against another array or null.");
		return true;
	}
	return false;
}

//v0.13.0 D2: struct values compare by field value, so ==/!= is admitted
//only between two values of the SAME struct type (pointer-identity of the
//declaration, the CastInfo rule). Everything else used to compile and
//silently compare raw heap indices: ordering, mixed types, scalars — and
//null, which a zero-value record can never be, making the comparison
//vacuous. True = rejected (diagnostic logged).
bool ExprResolveAccessor::RejectStructCompareMisuse(SnBinaryExpr &sn,
	SnBinaryExpr::Operator op, SnField *L, SnField *R)
{
	bool lStruct = L && L->Kind() == NK_StructDecl;
	bool rStruct = R && R->Kind() == NK_StructDecl;
	if (!lStruct && !rStruct)
		return false;
	if (op != SnBinaryExpr::OP_Equal && op != SnBinaryExpr::OP_NotEqual)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"struct values cannot be ordered; only == and != "
			"are supported.");
		return true;
	}
	if (!(lStruct && rStruct && L == R))
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"a struct value can only be compared with a struct "
			"value of the same type.");
		return true;
	}
	return false;
}

} //namespace nlang
