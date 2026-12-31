#pragma once
/*---
    CompiledModuleCtorStub.hpp — imported 函数记录的 AST stub 构建：自由
    函数/静态布局（CreateFunctionStub，0.13.1a Task 7 起自 StubMembers 迁
    入）与 method 布局（构造器与实例方法，0.9.11 D10/O2；0.9.12 起实例方
    法共用）。从 CompiledModuleNodeBuilder.hpp 拆出（源尺寸守卫）；所依赖
    的自由助手（SynthTypeExprFromDesc / SynthDefaultExpr / LeafNameOfKey）
    住在同族支持头文件里。
---*/
#include "CompiledModuleDefaultSupport.hpp"
#include "CompiledModuleStubSupport.hpp"
#include "ContractSummaryExpr.h"
#include "SnData.h"
#include "SnExpressions.h"
#include "SnStatements.h"
#include "nlang/core/CompiledModule.h"
#include <stdexcept>
#include <string>
#include <vector>

namespace nlang
{

//Effective per-formal names for a function-record stub: the producer's
//isParam locals entries (ModuleSaver serializes every AllocLocal name
//with its isParam flag, in declaration order) — minus the leading __this
//for method-layout records (bDropThis) — with the "p<i>" placeholder
//fallback. Named-argument binding (BindNamedActual) matches actuals to
//formals by name, so the former bare placeholders made every cross-module
//named call unbindable; missing/misaligned entries degrade to
//placeholders — stub construction never rejects a module over naming.
//The effective names are shared by the param nodes and the v2.3
//ExprDesc formal-reference rebuild — a rebuilt `b = a * 2` must name
//the formals exactly as the stub's own params do.
inline std::vector<std::string> StubFormalNamesOf(const CompiledFunction &cf,
	uint16_t formals, bool bDropThis)
{
	std::vector<std::string> paramNames;
	for (const auto &ld : cf.locals)
		if (ld.isParam)
			paramNames.push_back(ld.name);
	if (bDropThis && !paramNames.empty())
		paramNames.erase(paramNames.begin());
	std::vector<std::string> stubFormalNames(formals);
	for (uint16_t i = 0; i < formals; ++i)
		stubFormalNames[i] =
			(i < paramNames.size() && !paramNames[i].empty())
				? paramNames[i]
				: "p" + std::to_string(i);
	return stubFormalNames;
}

//One stub formal per effective name, typed from the serialized
//descriptors (v1.12: each formal's true type and reference marks come
//from ParamTypeDesc; a missing descriptor degrades to
//the int32 placeholder) and carrying the reconstructed constant-foldable
//default when the record has one (Option B — the resolver applies it
//at consumer call sites). Template over the record shape: CompiledFunction
//and CompiledInterfaceMethod carry the same paramTypeDescs/defaultValues
//fields. Use raw PtrList<SnFormalParam>* — SnFunction takes
//UniquePtrList by value, whose inner_collection* constructor assumes
//ownership and deletes the source list.
template <typename FunctionRecord>
inline PtrList<SnFormalParam> *BuildStubFormalParamNodes(
	const FunctionRecord &rec, const CompiledModule &cm,
	const std::vector<std::string> &stubFormalNames,
	const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames)
{
	auto *pParams = new PtrList<SnFormalParam>();
	for (size_t i = 0; i < stubFormalNames.size(); ++i)
	{
		auto paramName = new std::string(stubFormalNames[i]);
		NodeBits paramFlags = NF_NONE;
		SnFieldExpr *pParamType;
		if (i < rec.paramTypeDescs.size())
		{
			const ParamTypeDesc &ptd = rec.paramTypeDescs[i];
			pParamType = SynthTypeExprFromDesc(ptd.type, cm, loc,
				typeParamNames);
			//v2.21: the & and const marks re-stamp on the formal AND its
			//type node — the post-resolution state of a source-declared
			//formal (the grammar puts & on the type node, resolution
			//propagates it onto the descriptor; const sits on the formal).
			if (ptd.flags & PTDF_Ref)
			{
				paramFlags |= NF_Ref;
				pParamType->AddFlags(NF_Ref);
			}
			if (ptd.flags & PTDF_Const)
				paramFlags |= NF_Const;
		}
		else
		{
			pParamType = PreboundLeafExpr(NK_Int32, loc);
		}
		SnExpression *pDefault = nullptr;
		if (i < rec.defaultValues.size())
			pDefault = SynthDefaultExpr(rec.defaultValues[i], cm,
				rec.name, static_cast<uint16_t>(i), stubFormalNames, loc);
		auto *pParam = new SnFormalParam(paramFlags, pParamType, paramName,
			pDefault, loc);
		pParams->push_back(pParam);
	}
	return pParams;
}

//The flag set every function-record stub carries: NF_Imported (R6-2 —
//SnFunction's constructor does not auto-set it, unlike SnIdentifierExpr;
//without it RegisterStructs/Classes/.../PopulateClassMethods' IsImported()
//gates would not skip these stubs), the producer's table index (0.10.14 —
//rides the stub to the cross-unit slot record, see
//SnFunction::m_iProducerFuncIdx), and the static flag (0.9.10 D5 — the
//resolver's receiver-namespace split MatchesReceiverForm and the
//emitter's slot arity FunctionSlotFor both key on it). No generic-
//declaration label from the OWNER's names here (v0.13.20 Task 3
//follow-up): SetTypeParamNames names a function's OWN type parameters,
//and a member record's owner names serve signature synthesis alone.
//The 0.13.1a Task 7 stash labeled member stubs with the owner's names;
//under the method-level type-parameter semantics that label made a
//non-generic member look like a generic method, so the consumer's
//call-site inference read the owner's parameters as the method's own
//(generic_qualified_static_xmodule: the static's instance clone routed
//into inference with zero method formals). The free-function rebuild
//site still restates its own row's isGeneric-keyed label explicitly;
//a record carrying a method-own table (either member arm) is labeled
//generically by ApplyMethodOwnStubTable below.
inline void ApplyStubFunctionFlags(SnFunction *pFunc,
	const CompiledFunction &cf, uint16_t producerIdx)
{
	pFunc->AddFlags(NF_Imported);   //R6-2
	pFunc->m_iProducerFuncIdx = producerIdx;
	//v0.14.32: keep the producer's exact parameter descriptors for
	//signature dispatch; the synthesized AST may have degraded a
	//NonSerialized leaf to int32.
	pFunc->SetImportedParamTypeDescs(cf.paramTypeDescs);
	if (cf.isStatic)
		pFunc->AddFlags(NF_Static);
}

//v0.13.20 Task 7: the signature-synthesis names of a member record
//with a method-own table — the R leaves name the method's OWN table,
//not the owner row's (a non-generic owner passes no owner names at
//all, so without the swap an R leaf degrades to the int32 placeholder
//and the consumer never sees the method as generic). The double case
//(a generic owner AND a generic method) stays a wire boundary either
//way: the signature's T and R leaves carry plain per-table ordinals
//with no table bit, so one names vector cannot name both tables.
//v0.13.20 in-version fix: the swap moved above CreateFunctionStub so
//the static arm (which rides that creator — BuildClassMethodStubs
//routes records by isStatic) synthesizes its signature the same way
//the instance/ctor arms do.
inline const std::vector<std::string> *MethodOwnSynthNames(
	const CompiledFunction &cf, const std::vector<std::string> *ownerNames)
{
	return cf.methodOwnTypeParamNames.empty()
		? ownerNames : &cf.methodOwnTypeParamNames;
}

//v0.13.20 Task 7: stamp a member record's method-own table onto its
//consumer stub — the own names label the stub as the generic row the
//consumer's call-site inference and constraint gate read (the
//free-function label site's precedent), and the own constraint block
//rebuilds through the v2.33 channel, so the consumer's call throat
//re-checks a constrained method exactly as a same-module call does.
//Both member arms stamp through it: instance methods and ctors in
//CreateMethodStub, statics in CreateFunctionStub (an imported generic
//static method reached the consumer as a non-generic stub before —
//the sealed-import stub path only; source inlining rebuilds the real
//declaration). A free-function record's own row duplicates this table
//on the wire (FillMethodOwnRecordMeta fires on any declaration naming
//parameters), so the stamp there re-states the row the record already
//carries — never a relabel.
inline void ApplyMethodOwnStubTable(SnFunction *pFunc,
	const CompiledFunction &cf, const CompiledModule &cm,
	const ISourceLocation &loc)
{
	if (cf.methodOwnTypeParamNames.empty())
		return;
	pFunc->SetTypeParamNames(cf.methodOwnTypeParamNames);
	if (!cf.methodOwnTypeParamConstraints.empty())
		pFunc->SetTypeParamConstraints(RebuildTypeParamConstraints(
			cf.methodOwnTypeParamConstraints, cm, loc,
			&cf.methodOwnTypeParamNames));
}

//Build a SnFunction stub for an imported free-function or class/interface
//static record. The stub has no Body() — VmBackend.RegisterFunctions and
//GenerateAllBytecode already skip bodyless functions, and the NF_Imported
//flag adds an explicit IsImported() gate for safety. `access` is the
//member's declared access (0.9.12: class statics carry it on the wire);
//free functions and interface statics create FA_Public at the call site.
//`producerIdx` is the record's index in the producer's own function
//table (0.10.14, clamped through ProducerIdxClamp) — it rides the stub
//to the cross-unit slot record; no default value, every creation site
//states it explicitly. `typeParamNames` is SYNTHESIS-only: the names
//the signature's type-parameter leaves bind against (the owner row's
//for a member record, the function's own for a free-function record).
//It never labels the stub — see ApplyStubFunctionFlags. v0.13.20
//in-version fix: a record declaring its OWN parameters (a generic
//static member; a generic free function duplicating its row) swaps in
//the method-own table for synthesis and labels the stub through
//ApplyMethodOwnStubTable — the same handling the method-layout
//creator gives instance methods and ctors, so all three member arms
//reach the consumer labeled generically.
//Rebuild one record's summary clauses onto its stub. All-or-nothing on
//the wire side too: any clause the rebuilder refuses (a name the stub's
//formals cannot bind, an op outside the subset, a corrupt row index)
//drops the whole attachment — a partially attached contract would let
//the caller skip obligations the producer declared.
inline void AttachStubContracts(SnFunction &pFunc,
	const CompiledFunction &cf, const ISourceLocation &loc)
{
	std::vector<SnFormalParam *> stubParams;
	for (auto &param : pFunc.Params())
		stubParams.push_back(&param);
	SnFunction::ContractList clauses;
	for (const auto &clause : cf.summary.clauses)
	{
		SnAssertStmt::Mode mode;
		if (clause.mode == SummaryModeRequires)
			mode = SnAssertStmt::Mode::Requires;
		else if (clause.mode == SummaryModeEnsures)
			mode = SnAssertStmt::Mode::Ensures;
		else if (clause.mode == SummaryModeInvariant)
			mode = SnAssertStmt::Mode::Invariant;
		else
			return;   //not a producer mode: drop the whole attachment
		auto *cond = contract_summary::Rebuild(clause.rows, clause.rootIndex,
			pFunc, stubParams, loc);
		if (!cond)
			return;   //rebuild refused: drop the whole attachment
		clauses.push_back(std::make_unique<SnAssertStmt>(cond, loc, mode));
	}
	pFunc.SetContracts(std::move(clauses));
}

//Generic surface of a free-function stub: the record's own constraint
//block (v2.33, the third template row kind, dense with the stub's
//synth names) plus the static-member arm's method-own table
//(v0.13.20 in-version fix: without the label an imported generic
//static method stayed non-generic at the consumer — the explicit
//spelling "lib.Tag<float>.echo<int>(5)" was rejected ("takes no
//type arguments") and call-site inference missed it; the
//free-function stamp re-states the record's own row). Member
//records (the method/ctor/static stub arms) carry no constraint
//block: their parameters belong to the owner row, whose own stub
//is the authority.
inline void ApplyStubGenericSurface(SnFunction &pFunc,
	const CompiledFunction &cf, const CompiledModule &cm,
	const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames)
{
	if (!cf.typeParamConstraints.empty())
		pFunc.SetTypeParamConstraints(RebuildTypeParamConstraints(
			cf.typeParamConstraints, cm, loc, typeParamNames));
	ApplyMethodOwnStubTable(&pFunc, cf, cm, loc);
}

inline SnFunction *CreateFunctionStub(const CompiledFunction &cf,
	const CompiledModule &cm, const ISourceLocation &loc,
	FieldAccessType access, uint16_t producerIdx,
	const std::vector<std::string> *typeParamNames = nullptr)
{
	//Return type. RTK_Void → no return type (SnFunction::HasReturn() == false).
	//v1.12: the serialized descriptor supplies the true type; the
	//NonSerialized sentinel (func/interface returns) degrades to the
	//int32 placeholder.
	SnFieldExpr *pRetType = nullptr;
	if (cf.returnTypeKind != RTK_Void)
		pRetType = SynthTypeExprFromDesc(cf.returnTypeDesc, cm, loc,
			MethodOwnSynthNames(cf, typeParamNames));

	//paramCount SnFormalParam nodes (free functions and static members
	//carry exactly paramCount of them — a static has no hidden __this;
	//instance methods and ctors ride CreateMethodStub instead).
	auto stubFormalNames = StubFormalNamesOf(cf, cf.paramCount, false);
	auto *pParams = BuildStubFormalParamNodes(cf, cm, stubFormalNames,
		loc, MethodOwnSynthNames(cf, typeParamNames));

	//Create the function name as a heap string (SnFunction takes ownership).
	//Leaf name: see LeafNameOfKey (phase 5 key vs. stub-name split).
	auto pName = new std::string(LeafNameOfKey(cf.name));

	auto *pFunc = new SnFunction(access, NF_Data, pRetType, pName,
		pParams, loc);
	ApplyStubFunctionFlags(pFunc, cf, producerIdx);
	//The generic surface: the record's own constraint block plus the
	//static-member arm's method-own table — both history notes
	//live on the helper above.
	ApplyStubGenericSurface(*pFunc, cf, cm, loc, typeParamNames);
	//v2.37 (0.16.31 design §3): a loader-verified summary re-attaches its
	//contracts as real clause nodes — the SAME fn->Contracts()
	//consumption the verifier serves on the source-inline path, parity
	//by mechanism instead of by reconciliation. A rebuild defect (the
	//stub disagrees with the summary) drops the contracts and the
	//verifier reports an unknown call — never a guessed verdict.
	if (cf.summary.present && !cf.summary.clauses.empty())
		AttachStubContracts(*pFunc, cf, loc);
	return pFunc;
}

//Build a SnFunction stub for an imported METHOD-layout record — a
//constructor or an instance-method member of an imported class/struct
//(0.9.12: instance methods ride the same layout). The method layout
//differs from the free-function layout CreateFunctionStub consumes:
//paramCount counts the hidden __this (paramCount == formals + 1), the
//locals table lists __this as its FIRST isParam entry, and
//paramTypeDescs/defaultValues are per-formal (index 0 == first visible
//parameter). The stub therefore creates formals = paramCount - 1 params,
//named from the locals entries after __this, with defaults/descriptors
//aligned from 0 — the same shapes the parser emits for a hand-written
//`C(int x)` member. `access` is the member's declared access (v2.7 wire).
//A record that cannot name a __this slot is a corrupt image: refusing it
//beats creating a stub whose call frame is one slot off (the
//walker/codegen claim split would trip the observedPeakCursor tripwire
//far from the cause).
//`producerIdx` (0.10.14): the record's index in the producer's own
//function table, clamped by the caller through ProducerIdxClamp — it
//rides the stub to the cross-unit slot record. No default value: every
//creation site states it explicitly.
inline SnFunction *CreateMethodStub(const CompiledFunction &cf,
	const CompiledModule &cm, const ISourceLocation &loc,
	FieldAccessType access, uint16_t producerIdx,
	const std::vector<std::string> *typeParamNames = nullptr)
{
	if (cf.paramCount < 1)
		throw std::runtime_error(
			"imported member '" + cf.name
			+ "' has an inconsistent frame layout");
	const uint16_t formals = cf.paramCount - 1;

	//Formal names: the isParam locals entries minus the leading __this
	//(named-argument binding matches actuals to formals by name).
	auto stubFormalNames = StubFormalNamesOf(cf, formals, true);

	//Return type: constructor records are RTK_Void → no return type
	//(HasReturn() == false, the D1 constructor shape).
	SnFieldExpr *pRetType = nullptr;
	if (cf.returnTypeKind != RTK_Void)
		pRetType = SynthTypeExprFromDesc(cf.returnTypeDesc, cm, loc,
			MethodOwnSynthNames(cf, typeParamNames));

	auto *pParams = BuildStubFormalParamNodes(cf, cm, stubFormalNames,
		loc, MethodOwnSynthNames(cf, typeParamNames));

	//Leaf name (phase 5 key vs. stub-name split): the resolver binds the
	//member by the caller's bare callee name.
	auto pName = new std::string(LeafNameOfKey(cf.name));
	auto *pFunc = new SnFunction(access, NF_Data, pRetType, pName,
		pParams, loc);
	ApplyStubFunctionFlags(pFunc, cf, producerIdx);
	ApplyMethodOwnStubTable(pFunc, cf, cm, loc);
	return pFunc;
}

} //namespace nlang
