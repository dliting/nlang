/*-----------------------------------------------------------------------------
	builder/FieldInitializerChecks.hpp
	编译期默认值检查的共享常量折叠面：接口常量（0.9.10 D3.3）与字段
	初始化器（0.9.11 D4）共用的可折叠字面量分类、声明类型门与值域/
	数值适配拒绝。诊断主语参数化（"constant"/"field"），文案随声明
	形态。从 StatementResolverTypes.cpp 抽取（0.9.11 T3.1，零行为变化）。
-----------------------------------------------------------------------------*/
#pragma once
#include "ExprResolverCastFit.hpp"
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/CastInfo.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/RnTypes.h>

namespace nlang
{

//The constant-initializer fold surface (0.9.10 D3.3) mirrors
//VmBackend::ExtractDefaultValue exactly: a string/null/bool/char
//literal, or a numeric literal and its unary negation. The mirror keeps
//declaration-time acceptance and emission-time folding in lockstep.
enum class ConstantFoldKind
{
	NotFoldable,
	Null,
	Bool,
	Char,
	Int32,
	Long,
	ULong,
	Float,
	Double,
	String,
};

inline ConstantFoldKind ClassifyConstantInitializer(SnExpression *pExpr)
{
	if (!pExpr)
		return ConstantFoldKind::NotFoldable;
	if (pExpr->Kind() == NK_LiteralExpr)
	{
		auto &lit = static_cast<SnLiteralExpr &>(*pExpr);
		if (lit.ContainFlags(NF_NullLiteral))
			return ConstantFoldKind::Null;
		if (lit.Value().Type() == RnString::Instance())
			return ConstantFoldKind::String;
		//Bool/char carriers are int32/uint32; TryGetConstantLiteral
		//covers only the numeric rows, so classify them here.
		if (lit.Value().Type()->Kind() == NK_Bool)
			return ConstantFoldKind::Bool;
		if (lit.Value().Type()->Kind() == NK_Char)
			return ConstantFoldKind::Char;
	}
	ConstLiteralValue value;
	if (!TryGetConstantLiteral(pExpr, value))
		return ConstantFoldKind::NotFoldable;
	switch (value.kind)
	{
		case NK_Int32:  return ConstantFoldKind::Int32;
		case NK_Long:   return ConstantFoldKind::Long;
		case NK_ULong:  return ConstantFoldKind::ULong;
		case NK_Float:  return ConstantFoldKind::Float;
		case NK_Double: return ConstantFoldKind::Double;
		default:        return ConstantFoldKind::NotFoldable;
	}
}

inline NodeKind FoldKindNodeKind(ConstantFoldKind kind)
{
	switch (kind)
	{
		case ConstantFoldKind::Bool:   return NK_Bool;
		case ConstantFoldKind::Char:   return NK_Char;
		case ConstantFoldKind::Int32:  return NK_Int32;
		case ConstantFoldKind::Long:   return NK_Long;
		case ConstantFoldKind::ULong:  return NK_ULong;
		case ConstantFoldKind::Float:  return NK_Float;
		case ConstantFoldKind::Double: return NK_Double;
		case ConstantFoldKind::String: return NK_String;
		default:                       return NK_Void;
	}
}

//0.9.10 D3.3: the declared type must be a compile-time scalar or string;
//object and array constants need shared runtime storage, which this
//version deliberately excludes.
inline bool IsConstantValueType(SnField *pType)
{
	if (!pType || pType->IsArrayType())
		return false;
	return pType->Kind() == NK_String
		|| ScalarPrimIndexOf(pType->Kind()) >= 0;
}

//Fold gate shared by both declaration forms: the initializer must be a
//foldable literal (foldKind from ClassifyConstantInitializer, computed
//once by the caller). pInit may be null (the declaration location is
//used then). subject names the declaration form in the text.
//True = rejected.
inline bool RejectConstantFoldability(BuildEnvironment &env,
	SnField &field, SnExpression *pInit, ConstantFoldKind foldKind,
	const char *subject)
{
	if (foldKind != ConstantFoldKind::NotFoldable)
		return false;
	env.Log(CLL_Error, pInit ? pInit->Location() : field.Location(),
		"the initializer of %s \"%s\" must be a constant expression.",
		subject, field.Name().c_str());
	return true;
}

//String/number domain split of one constant: the declared string slot
//takes exactly a string literal, a scalar slot exactly a numeric one.
//True = rejected with its diagnostic.
inline bool RejectConstantDomainMismatch(BuildEnvironment &env,
	SnField &field, SnExpression *pInit, SnField &declared, SnField &source,
	ConstantFoldKind foldKind, const char *subject)
{
	if ((declared.Kind() == NK_String)
		== (foldKind == ConstantFoldKind::String))
		return false;
	env.Log(CLL_Error, pInit->Location(),
		"the initializer of %s \"%s\" has incompatible type "
		"\"%s\"; expected \"%s\".",
		subject, field.Name().c_str(), source.ToString().c_str(),
		declared.ToString().c_str());
	return true;
}

//Assignment compatibility of a numeric constant: the normal cast table
//plus the constant-fit exemption for explicit narrowings, so e.g.
//`static const byte B = 5;` passes while `static const int A = 0.5;`
//keeps the explicit-conversion diagnostic. True = rejected.
inline bool RejectConstantNumericMismatch(BuildEnvironment &env,
	SnField &field, SnExpression *pInit, SnField &declared, SnField &source,
	const char *subject)
{
	auto castInfo = GetCastInfo(&source, &declared);
	if (castInfo.Kind() == TCK_Same || castInfo.Kind() == TCK_Auto)
		return false;
	ConstantFitOutcome fit;
	const int ri = ScalarPrimIndexOf(declared.Kind());
	if (ri >= 0 && castInfo.Kind() == TCK_Explicit)
		fit = TryConstantFit(*pInit, kScalarPrims[ri]);
	if (fit.verdict == CF_Fits)
		return false;
	if (fit.verdict == CF_OutOfRange)
		env.Log(CLL_Error, pInit->Location(),
			"the initializer of %s \"%s\": constant %s out of "
			"range for '%s'",
			subject, field.Name().c_str(), fit.constantText,
			kScalarPrims[ri].name);
	else
		env.Log(CLL_Error, pInit->Location(),
			"the initializer of %s \"%s\" has incompatible type "
			"\"%s\"; expected \"%s\".",
			subject, field.Name().c_str(), source.ToString().c_str(),
			declared.ToString().c_str());
	return true;
}

//Fold/domain/fit surface shared by both declaration forms once the
//declared-type gate has passed: foldability, then the value's domain
//and numeric fit against the declared slot.
inline void CheckConstantValueSurface(BuildEnvironment &env,
	SnField &field, SnExpression *pInit, SnField &declared,
	const char *subject)
{
	const ConstantFoldKind foldKind
		= ClassifyConstantInitializer(pInit);
	if (RejectConstantFoldability(env, field, pInit, foldKind, subject))
		return;
	//null binds every scalar slot as its zero sentinel, the same bridge
	//ordinary declarations grant — but string is a value type (0.13.4):
	//the null literal has no string value.
	if (foldKind == ConstantFoldKind::Null)
	{
		if (declared.Kind() == NK_String)
			env.Log(CLL_Error, pInit->Location(),
				"the initializer of %s \"%s\" cannot be null: string "
				"is a value type; use \"\" or string.EMPTY.",
				subject, field.Name().c_str());
		return;
	}
	auto *pSourceType = SnBuiltinDataType::InstanceOf(
		FoldKindNodeKind(foldKind));
	if (RejectConstantDomainMismatch(env, field, pInit, declared,
		*pSourceType, foldKind, subject))
		return;
	if (declared.Kind() == NK_String)
		return;
	RejectConstantNumericMismatch(env, field, pInit, declared,
		*pSourceType, subject);
}

//0.9.11 D9: clone a foldable initializer into a fresh literal node at the
//initializer's own location (defined in ClassFieldInitializerInjection.cpp;
//shared with the D-3 member-ref fold, which folds a static const's own
//initializer into the use site).
SnExpression *CloneConstantInitializer(SnExpression *pInit);

//v0.13.13b D-3: fold a member-reference initializer (enum member or
//self-folding static const) into its literal value, mirroring the
//expression channel's scope chain, using list, module prefixes and access
//admission. Resolution is silent except at the report site: bMayReport
//emits the consumer channel's own access-denied text for a found-but-
//denied member (no new diagnostic sentence, Ruling ③); the caller rewrites
//the initializer only when a node comes back. owner is the enclosing class
//or struct declaration: both the scope-chain start and the accessor whose
//AllowAccess geometry the admission rules run against.
SnExpression *FoldMemberRefInitializer(BuildEnvironment &env,
	SyntaxNode &owner, SnExpression *pInit, bool bMayReport,
	bool &rbAccessDenied);

//v0.12.6 Task 7 (spec D3/D12): does this static const field fold at
//compile time into its DefaultValueDesc? ONE predicate shared by every
//consumer of "folded" — the resolver's $staticInit synthesis filter,
//the backend's slot registration (0xFFFF entry, no slot) and the
//access-site constant-read phase — so the three can never disagree
//(a divergence would emit a slot-less OP_LoadStatic). The surface is
//CheckConstantValueSurface read as a predicate: declaration-time
//checks and this function mirror each other, with the same
//fold/domain/fit arms. Anything false here is a runtime const instead
//(slot-backed, lazily initialized). The template covers class fields
//and interface constants (identical faces).
template <typename FieldT>
inline bool StaticConstFoldsAtCompileTime(FieldT& field)
{
	if (!field.ContainFlags(NF_Static) || !field.ContainFlags(NF_Const))
		return false;
	SnExpression *pInit = field.Initializer();
	if (!pInit)
		return false;
	SnField *pDeclared = field.EvalDataType();
	if (!IsConstantValueType(pDeclared))
		return false;
	const ConstantFoldKind foldKind = ClassifyConstantInitializer(pInit);
	if (foldKind == ConstantFoldKind::NotFoldable)
		return false;
	//null folds as the zero sentinel of any scalar/string slot. A
	//user-written string null never reaches codegen (the declaration
	//check in CheckConstantValueSurface rejects it), but folding the
	//sentinel here keeps the predicate a mirror of the check surface
	//instead of re-routing the errored field to a runtime const.
	if (foldKind == ConstantFoldKind::Null)
		return true;
	auto *pSourceType = SnBuiltinDataType::InstanceOf(
		FoldKindNodeKind(foldKind));
	//String/scalar domain split (RejectConstantDomainMismatch shape).
	if ((pDeclared->Kind() == NK_String)
		!= (foldKind == ConstantFoldKind::String))
		return false;
	if (pDeclared->Kind() == NK_String)
		return true;
	//Numeric fit (RejectConstantNumericMismatch shape): same/auto
	//converts implicitly; an explicit narrowing folds only when the
	//literal fits the declared slot.
	auto castInfo = GetCastInfo(pSourceType, pDeclared);
	if (castInfo.Kind() == TCK_Same || castInfo.Kind() == TCK_Auto)
		return true;
	ConstantFitOutcome fit;
	const int ri = ScalarPrimIndexOf(pDeclared->Kind());
	if (ri >= 0 && castInfo.Kind() == TCK_Explicit)
		fit = TryConstantFit(*pInit, kScalarPrims[ri]);
	return fit.verdict == CF_Fits;
}

//0.9.11 D4: a class or struct field initializer is a compile-time
//default. Only scalar and string slots carry one (the gate names the
//field form); the fold/domain/fit surface is shared with interface
//constants. Class defaults are applied by constructor injection, struct
//defaults by allocation-time materialization. The template covers both
//field node types (identical Initializer()/EvalDataType() faces).
template <typename FieldT>
inline void CheckFieldInitializer(BuildEnvironment &env, FieldT &field)
{
	SnExpression *pInit = field.Initializer();
	if (!pInit)
		return;
	SnField *pDeclared = field.EvalDataType();
	if (!pDeclared)
		return;	//the type expression already failed to resolve
	if (!IsConstantValueType(pDeclared))
	{
		env.Log(CLL_Error, field.Location(),
			"field \"%s\" cannot have an initializer: only scalar "
			"and string fields support compile-time defaults",
			field.Name().c_str());
		return;
	}
	//v0.13.13b D-3: foldable member refs were already rewritten to plain
	//literals by the PreFoldMemberRefInitializers pass (the fallback
	//rewrite here keeps the two sites from diverging); the denied-ref
	//case reaches this channel: an inaccessible member gets the
	//access diagnostic, not the constant-expression rejection. A folded
	//node still runs the surface below — the clone carries the target's
	//own type, so domain/fit re-checks against the declared slot.
	bool bDenied = false;
	SnExpression *pFolded = FoldMemberRefInitializer(env, *field.Parent(),
		pInit, true, bDenied);
	if (pFolded)
	{
		field.ReplaceChildNode(pInit, pFolded);
		pInit = pFolded;
	}
	else if (bDenied)
		return;
	CheckConstantValueSurface(env, field, pInit, *pDeclared, "field");
}

} //namespace nlang
