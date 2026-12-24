/*---
    ExprResolverCastFit.cpp — 常量适配与精度损失判定（0.7.5 cast 规则，spec §2.2）
    从 ExprResolverCast.cpp 抽取（2026-09-29 可维护性重构，零行为变化）：
    纯函数，无 resolver 状态，供 RejectIncompatibleCast 的常量适配门
    与 FixupExprType 的精度损失警告共享。
---*/
#include "ExprResolverCastFit.hpp"
#include <nlang/compiler/SnExpressions.h>
#include <nlang/runtime/NodeConsts.h>
#include <nlang/runtime/RnTypes.h>
#include <nlang/runtime/Variant.h>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace nlang
{

//The integer-constant evaluator's one arithmetic step: int64 domain,
//every overflow/undefined corner declines (the caller then reports the
//shape as a non-constant, never a wrapped value). Split into the three
//operator families so each piece stays inside the source-size guard.
static bool FoldMulDivMod(SnBinaryExpr::Operator op, int64 a, int64 b,
	int64& out)
{
	switch (op)
	{
	case SnBinaryExpr::OP_Mul:
		if (a == 0 || b == 0) { out = 0; return true; }
		if (a == -1 && b == INT64_MIN) return false;
		if (b == -1 && a == INT64_MIN) return false;
		if (a > 0)
		{
			if (b > 0 ? (a > INT64_MAX / b)
				: (b < INT64_MIN / a))
				return false;
		}
		else
		{
			if (b > 0 ? (a < INT64_MIN / b)
				: (a != 0 && b < INT64_MAX / a))
				return false;
		}
		out = a * b;
		return true;
	case SnBinaryExpr::OP_Div:
	case SnBinaryExpr::OP_Mod:
		if (b == 0 || (a == INT64_MIN && b == -1))
			return false;
		out = op == SnBinaryExpr::OP_Div ? a / b : a % b;
		return true;
	default:
		return false;
	}
}

static bool FoldAddSub(SnBinaryExpr::Operator op, int64 a, int64 b,
	int64& out)
{
	if (op == SnBinaryExpr::OP_Add)
	{
		if ((b > 0 && a > INT64_MAX - b)
			|| (b < 0 && a < INT64_MIN - b))
			return false;
		out = a + b;
		return true;
	}
	if (op == SnBinaryExpr::OP_Sub)
	{
		if ((b < 0 && a > INT64_MAX + b)
			|| (b > 0 && a < INT64_MIN + b))
			return false;
		out = a - b;
		return true;
	}
	return false;
}

static bool FoldBitwise(SnBinaryExpr::Operator op, int64 a, int64 b,
	int64& out)
{
	switch (op)
	{
	case SnBinaryExpr::OP_BitAnd: out = a & b; return true;
	case SnBinaryExpr::OP_BitOr:  out = a | b; return true;
	case SnBinaryExpr::OP_BitXor: out = a ^ b; return true;
	case SnBinaryExpr::OP_Shl:
	case SnBinaryExpr::OP_Shr:
		break;
	default:
		return false;
	}
	if (b < 0 || b >= 64)
		return false;
	const unsigned count = static_cast<unsigned>(b);
	if (op == SnBinaryExpr::OP_Shl)
	{
		//Two's-complement bit pattern, then the signed read: shifting a
		//negative value is defined here, and the high bits must survive
		//the round trip.
		const uint64 bits = static_cast<uint64>(a) << count;
		if ((bits >> count) != static_cast<uint64>(a))
			return false;
		std::memcpy(&out, &bits, sizeof(out));
		return true;
	}
	//The language's arithmetic shift for a negative left operand (both
	//MSVC and GCC agree); defined here instead of relying on the
	//implementation's signed-shift choice.
	if (a >= 0)
		out = a >> count;
	else
		out = ~(~a >> count);
	return true;
}

static bool FoldIntBinary(SnBinaryExpr::Operator op, int64 a, int64 b,
	int64& out)
{
	switch (op)
	{
	case SnBinaryExpr::OP_Add:
	case SnBinaryExpr::OP_Sub:
		return FoldAddSub(op, a, b, out);
	case SnBinaryExpr::OP_Mul:
	case SnBinaryExpr::OP_Div:
	case SnBinaryExpr::OP_Mod:
		return FoldMulDivMod(op, a, b, out);
	case SnBinaryExpr::OP_BitAnd:
	case SnBinaryExpr::OP_BitOr:
	case SnBinaryExpr::OP_BitXor:
	case SnBinaryExpr::OP_Shl:
	case SnBinaryExpr::OP_Shr:
		return FoldBitwise(op, a, b, out);
	default:
		return false;
	}
}

//Forward: the two arms below recurse through it.
bool TryGetConstantLiteral(SnExpression* e, ConstLiteralValue& v);

//The unary arm of the constant evaluator (`-x` and the 2^63 ulong
//special case). Kind-exact member reads: an int32 literal writes only
//the 4-byte m_Int member.
static bool FoldConstantNegation(const SnBinaryExpr* pBin,
	ConstLiteralValue& v)
{
	if (!TryGetConstantLiteral(pBin->Left(), v))
		return false;
	if (v.kind == NK_ULong)
	{
		//2^63 is the one negated ulong a legal program can write:
		//`-9223372036854775808` lexes as the unsigned literal (signs are
		//unary operators) then negates. Fold it to long INT64_MIN;
		//anything else is out of range for every signed target.
		if (v.u == (uint64(1) << 63))
		{
			v.kind = NK_Long;
			v.i = INT64_MIN;
			return true;
		}
		return false;	// other negated ulong: not a candidate
	}
	if (v.kind == NK_Int32 || v.kind == NK_Long) v.i = -v.i;
	else if (v.kind == NK_Double || v.kind == NK_Float) v.d = -v.d;
	else return false;
	return true;
}

//The binary arm: both sides must fold to integer kinds; a floating side
//is not a candidate (the same domain the constant-fit gate applies).
//The result kind is NK_Int32 when it fits (the enum/switch consumers'
//contract), NK_Long otherwise.
static bool FoldConstantBinary(const SnBinaryExpr* pBin,
	ConstLiteralValue& v)
{
	ConstLiteralValue lv, rv;
	if (!TryGetConstantLiteral(pBin->Left(), lv)
		|| !TryGetConstantLiteral(pBin->Right(), rv))
		return false;
	auto IntValue = [](const ConstLiteralValue& c, int64& out) {
		if (c.kind == NK_Int32 || c.kind == NK_Long)
		{
			out = c.i;
			return true;
		}
		if (c.kind == NK_ULong && c.u <= static_cast<uint64>(INT64_MAX))
		{
			out = static_cast<int64>(c.u);
			return true;
		}
		return false;
	};
	int64 a = 0, b = 0, folded = 0;
	if (!IntValue(lv, a) || !IntValue(rv, b))
		return false;
	if (!FoldIntBinary(pBin->Op(), a, b, folded))
		return false;
	if (folded >= INT32_MIN && folded <= INT32_MAX)
	{
		v.kind = NK_Int32;
		v.i = folded;
	}
	else
	{
		v.kind = NK_Long;
		v.i = folded;
	}
	return true;
}

//True when e folds to an integer constant (literals, signs, and the
//+ - * / % & | ^ << >> subset over them — the compile-time constant
//expression surface enum initializers, array sizes and const-field
//defaults share). A fold failure (division by zero, overflow,
//non-integer operand) is false.
bool TryGetConstantLiteral(SnExpression* e, ConstLiteralValue& v)
{
	if (e == nullptr)
		return false;
	if (e->Kind() == NK_LiteralExpr)
	{
		Variant& val = static_cast<SnLiteralExpr*>(e)->Value();
		v.kind = val.Type()->Kind();
		if (v.kind == NK_ULong)                 v.u = val.Get<uint64>();
		else if (v.kind == NK_Double)           v.d = val.Get<double>();
		else if (v.kind == NK_Long)             v.i = val.Get<int64>();
		else if (v.kind == NK_Int32)            v.i = val.Get<int32>();
		else if (v.kind == NK_Float)            v.d = val.Get<float>();
		else return false;
		return true;
	}
	if (e->Kind() == NK_BinaryExpr)
	{
		auto* pBin = static_cast<SnBinaryExpr*>(e);
		if (pBin->Op() == SnBinaryExpr::OP_Neg && !pBin->Right())
			return FoldConstantNegation(pBin, v);
		if (!pBin->Right())
			return false;
		return FoldConstantBinary(pBin, v);
	}
	return false;
}

//Domain gate: int-like sources reach integer targets only, ulong only
//unsigned targets (tiering puts <= INT64_MAX into long, so a ulong
//literal never fits a signed target), double only the float target —
//integer targets never accept float constants (int x = 2e5 is an
//error).
static bool ConstantFitDomain(NodeKind srcKind, const ScalarPrimInfo& tgt)
{
	if (!PrimCategoryIsNumeric(tgt.category)) return false;
	if (srcKind == NK_Int32 || srcKind == NK_Long || srcKind == NK_ULong)
		return tgt.category != PC_Float;
	return srcKind == NK_Double && tgt.kind == NK_Float;
}

//bits==64 short-circuits the shifts (1<<63 on int64 is not portable).
bool IntFitsRow(int64 v, const ScalarPrimInfo& p)
{
	int bits = p.slotWidth * 8;
	if (p.category == PC_UInt)
		return v >= 0 && (bits == 64 || (uint64)v <= ((uint64(1) << bits) - 1));
	return bits == 64 ||
		(v >= -(int64(1) << (bits - 1)) && v < (int64(1) << (bits - 1)));
}
static bool UIntFitsRow(uint64 v, const ScalarPrimInfo& p)
{
	return p.category == PC_UInt &&
		(p.slotWidth == 8 || v <= ((uint64(1) << (p.slotWidth * 8)) - 1));
}
//Exact-mantissa rule (0.7.5 literal tiering): an unsuffixed constant
//is a double, and it binds a float formal only when the value survives
//the double→float round trip — 0.5 / 0.0 bind, 0.1 / 2.9 need the
//`f` suffix (C#-aligned; the suffix is the language's answer, not a
//silent rounding).
static bool DoubleFitsFloat(double v)
{
	float f = static_cast<float>(v);
	return std::isfinite(f) && static_cast<double>(f) == v;
}

ConstantFitOutcome TryConstantFit(SnExpression& srcExpr,
	const ScalarPrimInfo& tgtRow)
{
	ConstantFitOutcome out;
	ConstLiteralValue v;
	if (!TryGetConstantLiteral(&srcExpr, v))
		return out;
	if (!ConstantFitDomain(v.kind, tgtRow))
		return out;
	const bool fits = (v.kind == NK_ULong) ? UIntFitsRow(v.u, tgtRow)
		: (v.kind == NK_Double) ? DoubleFitsFloat(v.d)
		: IntFitsRow(v.i, tgtRow);
	if (fits)
	{
		out.verdict = CF_Fits;
		return out;
	}
	out.verdict = CF_OutOfRange;
	if (v.kind == NK_ULong)
		std::snprintf(out.constantText, sizeof(out.constantText), "%llu",
			(unsigned long long)v.u);
	else if (v.kind == NK_Double)
		std::snprintf(out.constantText, sizeof(out.constantText), "%g", v.d);
	else
		std::snprintf(out.constantText, sizeof(out.constantText), "%lld",
			(long long)v.i);
	return out;
}

//Lossy implicit pairs (spec §2.2): int/uint/long/ulong → float;
//long/ulong → double. 32-bit integers → double are exact (52-bit
//mantissa covers every int32/uint32 value), float → double is exact.
bool IsLossyImplicitPair(NodeKind s, NodeKind d)
{
	int si = ScalarPrimIndexOf(s), di = ScalarPrimIndexOf(d);
	if (si < 0 || di < 0) return false;
	const ScalarPrimInfo& src = kScalarPrims[si];
	const ScalarPrimInfo& dst = kScalarPrims[di];
	if (dst.category != PC_Float) return false;
	if (src.category != PC_SInt && src.category != PC_UInt) return false;
	//int/uint/long/ulong → float; long/ulong → double. The
	//src.slotWidth>=4 guard excludes byte/ubyte/short/ushort → float —
	//their value ranges are always exactly representable.
	return (dst.slotWidth == 4 && src.slotWidth >= 4)
		|| (dst.slotWidth == 8 && src.slotWidth == 8);
}

//Exemption: a constant operand whose value survives the conversion
//exactly (float f = 5 is silent; float f = 16777217 warns). (int64)f
//for an out-of-int64-range float saturates to INT64_MIN on the target
//— deterministic, and the != verdict correctly reports lossy.
bool ConstantExactlyRepresentable(SnExpression* e, NodeKind d)
{
	ConstLiteralValue v;
	if (!TryGetConstantLiteral(e, v)) return false;
	if (v.kind == NK_Int32 || v.kind == NK_Long)
	{
		if (d == NK_Float)  { float  f = (float)v.i;   return (int64)f == v.i; }
		if (d == NK_Double) { double x = (double)v.i;  return (int64)x == v.i; }
	}
	if (v.kind == NK_ULong)
	{
		if (d == NK_Float)  { float  f = (float)v.u;   return (uint64)f == v.u; }
		if (d == NK_Double) { double x = (double)v.u;  return (uint64)x == v.u; }
	}
	return false;
}

} //namespace nlang
