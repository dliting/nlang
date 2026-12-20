/*---
    ExprResolverEnumOps.cpp — the enum operand gate of the binary
    operators. Enumerations are distinct types: arithmetic, shift and
    bitwise operators reject them instead of silently folding the
    underlying value; ordered comparisons and equality stay legal, and
    string concatenation keeps the enum→string coercion. Split out of
    ExprResolverBinary.cpp for the source-size guard.
---*/
#include "ExprResolver.h"
#include "SnExpressions.h"
#include "SnMisc.h"

namespace nlang {

namespace {

//True when the expression is an enumeration value: an enum-typed
//variable carries NK_EnumDecl directly (SnEnumMember's own row
//masquerades as Int32), an enum literal reaches its declaring enum
//through the member field. Inside an enum method `this` is the
//underlying int32 (spec 4.6.2), not an enum value.
bool IsEnumValueExpr(SnExpression *pExpr)
{
	if (pExpr == nullptr)
		return false;
	if (pExpr->Kind() == NK_ThisExpr)
		return false;
	SnField *pType = pExpr->EvalDataType();
	if (pType != nullptr && pType->Kind() == NK_EnumDecl)
		return true;
	switch (pExpr->Kind())
	{
	case NK_IdentifierExpr:
	case NK_MemberExpr:
	{
		SnField *pField =
			static_cast<SnFieldExpr *>(pExpr)->Field();
		return pField != nullptr
			&& pField->Kind() == NK_EnumMember;
	}
	default:
		return false;
	}
}

//The operator's source spelling, for the enum diagnostic.
const char *BinaryOpSpelling(SnBinaryExpr::Operator op)
{
	switch (op)
	{
	case SnBinaryExpr::OP_Add: return "+";
	case SnBinaryExpr::OP_Sub: return "-";
	case SnBinaryExpr::OP_Mul: return "*";
	case SnBinaryExpr::OP_Div: return "/";
	case SnBinaryExpr::OP_Mod: return "%";
	case SnBinaryExpr::OP_Shl: return "<<";
	case SnBinaryExpr::OP_Shr: return ">>";
	case SnBinaryExpr::OP_BitAnd: return "&";
	case SnBinaryExpr::OP_BitOr: return "|";
	case SnBinaryExpr::OP_BitXor: return "^";
	case SnBinaryExpr::OP_BitNot: return "~";
	default: return "?";
	}
}

} // namespace

//An enumeration is a distinct type, not an int spelling: arithmetic,
//shift and bitwise operators reject it instead of silently folding the
//underlying value (the C#/Java model; ordered comparisons and equality
//stay legal and compare the representation). Cast to int first when the
//underlying value is really wanted.
bool ExprResolveAccessor::RejectEnumOperand(SnBinaryExpr &sn,
	SnBinaryExpr::Operator op)
{
	//String concatenation is not arithmetic: `"x" + Color.Red` stays
	//the enum→string coercion of §4.6.3.
	auto IsStringOperand = [](SnExpression *pExpr) {
		SnField *pType = pExpr ? pExpr->EvalDataType() : nullptr;
		return pType != nullptr && pType->Kind() == NK_String;
	};
	if (IsStringOperand(sn.Left()) || IsStringOperand(sn.Right()))
		return false;
	SnExpression *pOperands[2] = {sn.Left(), sn.Right()};
	for (SnExpression *pExpr : pOperands)
	{
		if (IsEnumValueExpr(pExpr))
		{
			m_Env.Log(CLL_Error, pExpr->Location(),
				"operator '%s' is not defined for enum values; "
				"compare them or cast to their integer value first.",
				BinaryOpSpelling(op));
			return true;
		}
	}
	return false;
}

//The arithmetic operand gate: enum values first (with the string
//concatenation exemption), then the char family's arithmetic rule.
bool ExprResolveAccessor::RejectArithmeticOperands(SnBinaryExpr &sn,
	SnBinaryExpr::Operator op)
{
	if (RejectEnumOperand(sn, op))
		return true;
	auto* L = sn.Left()->EvalDataType();
	auto* R = sn.Right() ? sn.Right()->EvalDataType() : nullptr;
	return RejectCharArithmetic(sn, L ? L->Kind() : NK_Int32,
		R ? R->Kind() : NK_Int32);
}

} // namespace nlang
