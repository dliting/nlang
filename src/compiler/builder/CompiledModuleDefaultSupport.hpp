#pragma once
//Reconstruction of imported default-value expressions (v2.3). Split from
//CompiledModuleNodeBuilder.hpp, which sat at the 500-line source-size
//cap: the literal stubs (Option B Step 4) and the ExprDesc rebuild ride
//the same hand-off (CompiledFunction record → synthesized AST), so the
//family lives together. Free functions — they touch no builder state.
#include "CompiledModuleStubSupport.hpp"
#include "SnMisc.h"
#include "SnData.h"
#include "SnExpressions.h"
#include "nlang/core/CompiledModule.h"
#include "nlang/core/ExprDesc.h"
#include <nlang/runtime/RnTypes.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace nlang
{

//v2.3 reject for a malformed ExprDesc stream. A valid producer never
//writes one (the writer validates shapes as it encodes), so this
//surfaces corrupt/hand-made images, not source errors.
[[noreturn]] inline void ThrowMalformedDefault(
	const std::string &funcName, const char *what)
{
	throw std::runtime_error("imported function '" + funcName
		+ "' has a malformed default-value expression (" + what + ")");
}

//Literal arms of SynthDefaultExpr (Option B Step 4): reconstruct an
//SnLiteralExpr from the scalar DefaultValueDesc channels. Returns
//nullptr for anything else. For RTK_String, the producer's
//stringConstants index is resolved against cm.stringConstants and the
//content is embedded directly — VmBackend's codegen re-interns it into
//the consumer's pool at call-site emission. The RTTI ctor flags the
//node NF_Imported/NF_Resolved (parse-time parity).
inline SnExpression *SynthScalarDefault(const DefaultValueDesc &dv,
	const CompiledModule &cm, const ISourceLocation &loc)
{
	switch (dv.tag)
	{
		case RTK_Null:
		{
			auto *lit = new SnLiteralExpr(*RnInt32::Instance(), 0, loc);
			lit->AddFlags(NF_NullLiteral);
			return lit;
		}
		case RTK_Int32:
			return new SnLiteralExpr(*RnInt32::Instance(),
				static_cast<int32_t>(dv.intValue), loc);
		//0.9.10: typed 4-byte carriers; plain RTK_Int32 would make the
		//rebuilt constant int-typed at every consumer use site.
		case RTK_Bool:
			return new SnLiteralExpr(*RnBool::Instance(),
				static_cast<int32>(dv.intValue), loc);
		case RTK_Char:
			return new SnLiteralExpr(*RnChar::Instance(),
				static_cast<uint32>(dv.intValue), loc);
		case RTK_Long:
			return new SnLiteralExpr(*RnLong::Instance(),
				static_cast<int64>(dv.longValue), loc);
		case RTK_ULong:
			return new SnLiteralExpr(*RnULong::Instance(),
				static_cast<uint64>(dv.longValue), loc);
		case RTK_Double:
			return new SnLiteralExpr(*RnDouble::Instance(),
				dv.doubleValue, loc);
		case RTK_Float:
			return new SnLiteralExpr(*RnFloat::Instance(),
				dv.floatValue, loc);
		case RTK_String:
		{
			if (dv.stringIdx >= cm.stringConstants.size())
				return nullptr;  //malformed — skip default
			const std::string &content = cm.stringConstants[dv.stringIdx];
			return new SnLiteralExpr(*RnString::Instance(),
				new std::string(content), loc);
		}
		default:
			return nullptr;
	}
}

//Reconstruct an Sn expression for a formal default from the serialized
//DefaultValueDesc. Returns nullptr when the formal has no default
//(RTK_Void / unknown tag).
//
//RTK_Expr (v2.3) rebuilds the full tree via SynthExprDescNode. Literal
//results come back pre-resolved; the compound v2.3 nodes are NOT — they
//resolve in ResolveFunctionFormals like any hand-written default.
inline SnExpression *SynthDefaultExpr(const DefaultValueDesc &dv,
	const CompiledModule &cm, const std::string &funcName,
	uint16_t paramIdx, const std::vector<std::string> &stubFormalNames,
	const ISourceLocation &loc);

//Rebuild one node of an UNRESOLVED Sn expression tree from an ExprDesc
//stream (grammar in ExprDesc.h). Formal references create plain
//identifiers — ResolveFunctionFormals binds them to the stub formals by
//name; calls create module-qualified member invokes — the same shape a
//hand-written `lib.helper(...)` parses into, bound through the
//imported-module registry.
inline SnExpression *SynthExprDescNode(ExprDescCursor &cur,
	const CompiledModule &cm, const std::string &funcName,
	const std::vector<std::string> &stubFormalNames,
	const ISourceLocation &loc, int depth);

//Literal arms of the node rebuild: a tagged scalar payload straight off
//the cursor (same kind set as the writer's EncodeLiteralDesc).
inline SnExpression *SynthExprDescLiteral(uint8_t tag,
	ExprDescCursor &cur, const CompiledModule &cm,
	const std::string &funcName, const ISourceLocation &loc)
{
	switch (tag)
	{
		case RTK_Int32:
		{
			uint32_t v = 0;
			if (!cur.U32(v)) ThrowMalformedDefault(funcName, "truncated stream");
			return new SnLiteralExpr(*RnInt32::Instance(),
				static_cast<int32_t>(v), loc);
		}
		case RTK_Long:
		{
			int64_t v = 0;
			if (!cur.I64(v)) ThrowMalformedDefault(funcName, "truncated stream");
			return new SnLiteralExpr(*RnLong::Instance(),
				static_cast<int64>(v), loc);
		}
		case RTK_ULong:
		{
			int64_t v = 0;
			if (!cur.I64(v)) ThrowMalformedDefault(funcName, "truncated stream");
			return new SnLiteralExpr(*RnULong::Instance(),
				static_cast<uint64>(v), loc);
		}
		case RTK_Double:
		{
			double v = 0.0;
			if (!cur.F64(v)) ThrowMalformedDefault(funcName, "truncated stream");
			return new SnLiteralExpr(*RnDouble::Instance(), v, loc);
		}
		case RTK_Float:
		{
			float v = 0.0f;
			if (!cur.F32(v)) ThrowMalformedDefault(funcName, "truncated stream");
			return new SnLiteralExpr(*RnFloat::Instance(), v, loc);
		}
		case RTK_String:
		{
			uint32_t idx = 0;
			if (!cur.U32(idx))
				ThrowMalformedDefault(funcName, "truncated stream");
			if (idx >= cm.stringConstants.size())
				ThrowMalformedDefault(funcName, "string index out of range");
			return new SnLiteralExpr(*RnString::Instance(),
				new std::string(cm.stringConstants[idx]), loc);
		}
		case RTK_Null:
		{
			auto *lit = new SnLiteralExpr(*RnInt32::Instance(), 0, loc);
			lit->AddFlags(NF_NullLiteral);
			return lit;
		}
		default:
			return nullptr;
	}
}

//ED_Call arm: create the outer identifier chain of the dotted module path,
//left to right (single segment = the common `lib.helper()` shape).
inline SnExpression *SynthModuleChainExpr(const std::string &modulePath,
	const ISourceLocation &loc)
{
	SnExpression *pChain = nullptr;
	size_t segStart = 0;
	while (segStart != std::string::npos)
	{
		const size_t dot = modulePath.find('.', segStart);
		const std::string seg = dot == std::string::npos
			? modulePath.substr(segStart)
			: modulePath.substr(segStart, dot - segStart);
		auto *pSeg = new SnIdentifierExpr(new std::string(seg), loc);
		pChain = pChain
			? static_cast<SnExpression *>(
				new SnMemberExpr(pChain, pSeg, loc))
			: pSeg;
		segStart = dot == std::string::npos ? std::string::npos : dot + 1;
	}
	return pChain;
}

//ED_FuncRef/ED_StaticMember arm: validate the qualified reference key,
//then rebuild `chain.leaf` — the AST the parser builds for that source
//spelling, bound at the consumer's use site through its own import
//registry (the same rebinding path as the ED_Call member invoke).
//Two-segment keys name a producing-module free function and must hit
//its function table; deeper keys name a static member of a producing-
//module class or interface, whose table row (if any) lives under a
//different spelling (class statics key bare — methods dispatch by
//receiver), so the module-path prefix is the authority there.
inline SnExpression *SynthExprDescRef(ExprDescCursor &cur,
	const CompiledModule &cm, const std::string &funcName,
	const ISourceLocation &loc)
{
	uint16_t keyLen = 0;
	if (!cur.U16(keyLen) || keyLen == 0)
		ThrowMalformedDefault(funcName, "truncated stream");
	std::vector<char> keyBuf(keyLen);
	if (!cur.Bytes(keyBuf.data(), keyLen))
		ThrowMalformedDefault(funcName, "truncated stream");
	const std::string key(keyBuf.data(), keyLen);
	const size_t firstDot = key.find('.');
	const size_t lastDot = key.find_last_of('.');
	if (firstDot == std::string::npos || firstDot == 0
		|| lastDot + 1 == key.size())
		ThrowMalformedDefault(funcName, "unqualified reference key");
	if (firstDot == lastDot)
	{
		//Free-function leg: the function table is the authority (its
		//keys carry the producing module's prefix).
		if (cm.FindFunction(key) < 0)
			throw std::runtime_error("imported function '" + funcName
				+ "' has a default expression naming '" + key
				+ "', which is not a function of the producing module");
	}
	else
	{
		//Static-member leg ("<module>.<Class>.<member>").
		const std::string prefix = cm.modulePath + ".";
		if (key.size() <= prefix.size()
			|| key.compare(0, prefix.size(), prefix) != 0)
			ThrowMalformedDefault(funcName,
				"reference key not prefixed by the producing module");
	}
	return new SnMemberExpr(
		SynthModuleChainExpr(key.substr(0, lastDot), loc),
		new SnIdentifierExpr(new std::string(key.substr(lastDot + 1)), loc),
		loc);
}

//v0.16.27 family F: synthesis is a throwing factory — a malformed
//stream raises the named reader error MID-build, and a completed
//subtree (or a partially filled argument list) still held in a raw
//local at that moment leaked (pinned by default_exprdesc_tests'
//malformed probes). Each guard owns the partial product until Adopt
//hands it to the parent node; the list guard drains its elements
//first, the same shell-then-elements contract as the grammar's
//list %destructor block. The consumer's CtorStub caller gets the
//same guarantee: a caught LoadImports error no longer strands the
//half-built default.
class SynthTreeGuard
{
public:
	explicit SynthTreeGuard(SnExpression *p = nullptr) : m_p(p) {}
	~SynthTreeGuard() { delete m_p; }
	SynthTreeGuard(const SynthTreeGuard&) = delete;
	SynthTreeGuard &operator=(const SynthTreeGuard&) = delete;
	SnExpression *Adopt() { SnExpression *p = m_p; m_p = nullptr; return p; }
private:
	SnExpression *m_p;
};

class SynthArgListGuard
{
public:
	SynthArgListGuard() : m_p(new PtrList<SnExpression>()) {}
	~SynthArgListGuard()
	{
		if (m_p == nullptr)
			return;
		for (SnExpression *p : *m_p)
			delete p;
		delete m_p;
	}
	SynthArgListGuard(const SynthArgListGuard&) = delete;
	SynthArgListGuard &operator=(const SynthArgListGuard&) = delete;
	PtrList<SnExpression> *Adopt()
	{
		PtrList<SnExpression> *p = m_p;
		m_p = nullptr;
		return p;
	}
	PtrList<SnExpression> *List() const { return m_p; }
private:
	PtrList<SnExpression> *m_p;
};

//ED_Call arm's target header: read the dotted key and arity fields and
//validate the producing-module target. A free-function key (single dot)
//is checked against cm's function table (its keys carry the producing
//module's prefix; the row pins the declaring arity). A three-or-more-
//segment key names a static method: class statics key bare in the
//table, so no row exists under that spelling — the producing-module
//prefix gates the wire, and the use-site bind checks the member.
//Returns the key, the last-dot offset splitting receiver chain from
//leaf spelling, and the argument count to synthesize.
inline void ReadExprDescCallTarget(ExprDescCursor &cur,
	const CompiledModule &cm, const std::string &funcName,
	std::string &key, size_t &lastDot, uint8_t &argCount)
{
	uint16_t keyLen = 0;
	if (!cur.U16(keyLen) || keyLen == 0)
		ThrowMalformedDefault(funcName, "truncated call");
	std::vector<char> keyBuf(keyLen);
	if (!cur.Bytes(keyBuf.data(), keyLen))
		ThrowMalformedDefault(funcName, "truncated call key");
	uint32_t paramCount = 0;
	argCount = 0;
	if (!cur.U32(paramCount) || !cur.U8(argCount))
		ThrowMalformedDefault(funcName, "truncated call");
	key.assign(keyBuf.data(), keyLen);
	const size_t firstDot = key.find('.');
	lastDot = key.find_last_of('.');
	if (lastDot == std::string::npos || lastDot == 0
		|| lastDot + 1 == key.size())
		ThrowMalformedDefault(funcName, "unqualified call key");
	if (firstDot == lastDot)
	{
		//Free-function leg: the function table is the authority.
		const int targetIdx = cm.FindFunction(key);
		if (targetIdx < 0 || cm.functions[targetIdx].paramCount != paramCount
			|| argCount != paramCount)
			throw std::runtime_error("imported function '" + funcName
				+ "' has a default expression calling '" + key
				+ "', which is not a function of the producing module");
	}
	else
	{
		//Static-method leg ("<module>.<Class>.<method>").
		const std::string prefix = cm.modulePath + ".";
		if (key.size() <= prefix.size()
			|| key.compare(0, prefix.size(), prefix) != 0)
			ThrowMalformedDefault(funcName,
				"call key not prefixed by the producing module");
		if (argCount != paramCount)
			ThrowMalformedDefault(funcName, "call arity mismatch");
	}
}

//ED_Call arm: after the target validates (see ReadExprDescCallTarget),
//create `modulePath.leaf(args...)` — the AST the parser builds for
//that source spelling, resolved by the normal module-qualified call
//path.
inline SnExpression *SynthExprDescCall(ExprDescCursor &cur,
	const CompiledModule &cm, const std::string &funcName,
	const std::vector<std::string> &stubFormalNames,
	const ISourceLocation &loc, int depth)
{
	std::string key;
	size_t lastDot = 0;
	uint8_t argCount = 0;
	ReadExprDescCallTarget(cur, cm, funcName, key, lastDot, argCount);
	//Family F: a later argument's synthesis can still throw — the
	//guard keeps the completed ones until the invoke adopts the list.
	SynthArgListGuard args;
	for (uint8_t i = 0; i < argCount; ++i)
		args.List()->push_back(SynthExprDescNode(cur, cm, funcName,
			stubFormalNames, loc, depth + 1));
	auto *pInvoke = new SnInvokeExpr(new std::string(key.substr(lastDot + 1)),
		UniquePtrList<SnExpression>(args.Adopt()), loc);
	return new SnMemberExpr(
		SynthModuleChainExpr(key.substr(0, lastDot), loc),
		pInvoke, loc);
}

//The tag dispatch (see SynthExprDescNode above).
inline SnExpression *SynthExprDescNode(ExprDescCursor &cur,
	const CompiledModule &cm, const std::string &funcName,
	const std::vector<std::string> &stubFormalNames,
	const ISourceLocation &loc, int depth)
{
	if (depth > kMaxExprDescDepth)
		ThrowMalformedDefault(funcName, "expression too deep");
	uint8_t tag = 0;
	if (!cur.U8(tag))
		ThrowMalformedDefault(funcName, "truncated stream");
	if (SnExpression *pLit = SynthExprDescLiteral(tag, cur, cm, funcName,
			loc))
		return pLit;
	switch (tag)
	{
		case ED_FormalRef:
		{
			uint8_t idx = 0;
			if (!cur.U8(idx))
				ThrowMalformedDefault(funcName, "truncated stream");
			if (idx >= stubFormalNames.size() || stubFormalNames[idx].empty())
				ThrowMalformedDefault(funcName, "formal index out of range");
			return new SnIdentifierExpr(
				new std::string(stubFormalNames[idx]), loc);
		}
		case ED_Neg:
			return new SnBinaryExpr(SnBinaryExpr::OP_Neg,
				SynthExprDescNode(cur, cm, funcName, stubFormalNames,
					loc, depth + 1),
				loc);
		case ED_BitNot:
			return new SnBinaryExpr(SnBinaryExpr::OP_BitNot,
				SynthExprDescNode(cur, cm, funcName, stubFormalNames,
					loc, depth + 1),
				loc);
		case ED_Binary:
		{
			uint8_t opCode = 0;
			if (!cur.U8(opCode) || opCode > EDB_BitXor)
				ThrowMalformedDefault(funcName, "bad binary operator");
			//Family F: the right operand's synthesis can still throw —
			//the guards free whichever operand never reached the parent.
			SynthTreeGuard left(SynthExprDescNode(cur, cm, funcName,
				stubFormalNames, loc, depth + 1));
			SynthTreeGuard right(SynthExprDescNode(cur, cm, funcName,
				stubFormalNames, loc, depth + 1));
			static const SnBinaryExpr::Operator kOps[] = {
				SnBinaryExpr::OP_Add, SnBinaryExpr::OP_Sub,
				SnBinaryExpr::OP_Mul, SnBinaryExpr::OP_Div,
				SnBinaryExpr::OP_Mod,
				SnBinaryExpr::OP_Shl, SnBinaryExpr::OP_Shr,
				SnBinaryExpr::OP_BitAnd, SnBinaryExpr::OP_BitOr,
				SnBinaryExpr::OP_BitXor,
			};
			//Positional wire-code table: one row per EDB_* code.
			static_assert(sizeof(kOps) / sizeof(kOps[0])
				== EDB_BitXor + 1, "kOps must cover every EDB binary code");
			return new SnBinaryExpr(kOps[opCode], left.Adopt(),
				right.Adopt(), loc);
		}
		case ED_Call:
			return SynthExprDescCall(cur, cm, funcName,
				stubFormalNames, loc, depth);
		case ED_FuncRef:
		case ED_StaticMember:
			return SynthExprDescRef(cur, cm, funcName, loc);
		default:
			ThrowMalformedDefault(funcName, "unknown node tag");
	}
}

//The RTK_Expr dispatch (see SynthDefaultExpr above).
inline SnExpression *SynthDefaultExpr(const DefaultValueDesc &dv,
	const CompiledModule &cm, const std::string &funcName,
	uint16_t paramIdx, const std::vector<std::string> &stubFormalNames,
	const ISourceLocation &loc)
{
	if (dv.tag == RTK_Expr)
	{
		ExprDescCursor cur(dv.exprBytes);
		//Family F: the trailing-bytes reject fires AFTER the tree is
		//whole — the guard frees it when that check throws.
		SynthTreeGuard expr(SynthExprDescNode(cur, cm, funcName,
			stubFormalNames, loc, 0));
		if (!cur.AtEnd())
			ThrowMalformedDefault(funcName, "trailing bytes");
		return expr.Adopt();
	}
	if (dv.tag == RTK_Unfoldable)
	{
		//Producer's original default was outside the fold surface and
		//the ExprDesc subset (e.g. a cast). Cross-module callers can't
		//reconstruct it; reject at consumer-side stub construction
		//(LoadImports catches + logs as compile error).
		throw std::runtime_error(
			"imported function '" + funcName + "' has a default for "
			"parameter " +
			std::to_string(static_cast<unsigned long>(paramIdx)) +
			" outside the cross-module subset; supported: "
			"int/float/double/long/ulong/string/bool/char/null "
			"literals, formal parameter references, unary - and ~, "
			"+ - * / % << >> & | ^ combinations over those, calls of "
			"exported free functions or static members, and by-name "
			"references to free functions or static members as "
			"function values");
	}
	return SynthScalarDefault(dv, cm, loc);
}

} //namespace nlang
