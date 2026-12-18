#pragma once
/*---
    CompiledModuleStructStubs.hpp — 导入 struct 记录的类型桩重建
    （字段成员/构造器/CreateStructStub）。从
    CompiledModuleStubMembers.hpp 拆出（源尺寸守卫），同族支持头
    文件；类与接口桩仍住在 CompiledModuleStubMembers.hpp。
---*/
#include "CompiledModuleCtorStub.hpp"
#include "CompiledModuleStubSupport.hpp"
#include "SymbolSlots.hpp"
#include "SnMisc.h"
#include "SnData.h"
#include "SyntaxTree.h"
#include "nlang/core/CompiledModule.h"
#include <string>

namespace nlang
{

//Struct field members in wire order = producer declaration order — the
//order FindFieldOffset counts, so stub offsets match the runtime
//layout. Type synthesis mirrors the class stub's field loop (descriptor
//first, NonSerialized sentinel falls back to the parallel kind table);
//v2.35: a template row's placeholder leaves name the row's own
//parameters, so the names ride the synthesis like the class stub's.
//Struct members are always public (the declaration contract rejects a
//non-public modifier — e2e err_struct_field_private), so no wire access
//byte is needed.
inline void BuildStructFieldStubs(const CompiledStruct &cs,
	const CompiledModule &cm, const ISourceLocation &loc,
	PtrList<SnField> *pMembers,
	const std::vector<std::string> *typeParamNames)
{
	for (uint16_t fi = 0; fi < cs.fieldCount
		&& fi < cs.fieldNames.size(); ++fi)
	{
		TypeDesc td;
		if (fi < cs.fieldTypeDescs.size())
			td = cs.fieldTypeDescs[fi];
		if (td.kind == RTK_NonSerialized && fi < cs.fieldTypeKinds.size())
			td.kind = cs.fieldTypeKinds[fi];
		auto *pField = new SnStructField(
			SynthTypeExprFromDesc(td, cm, loc, typeParamNames),
			new std::string(cs.fieldNames[fi]), FA_Public, loc);
		pMembers->push_back(pField);
	}
}

//Constructors rebuild from constructorIndices (declaration order) — a
//cross-module `pkg.Vec(3,4)` needs member declarations to bind
//against; the call itself emits an imported function slot, never local
//bytecode. Each constructor stub carries its declared access
//(constructorAccess) — a private struct ctor stays private at the
//consumer. A template row's ctor signatures name the row's own
//parameters (v2.35), so the names ride the rebuild like the class
//ctor stubs'.
inline void BuildStructCtorStubs(const CompiledStruct &cs,
	const CompiledModule &cm, const ISourceLocation &loc,
	PtrList<SnField> *pMembers,
	const std::vector<std::string> *typeParamNames)
{
	for (size_t ci = 0; ci < cs.constructorIndices.size(); ++ci)
	{
		//Out-of-range is a corrupt image — the loader validated the
		//counts, the bound check keeps stub creation defensive.
		const uint16_t idx = cs.constructorIndices[ci];
		if (idx >= cm.functions.size())
			continue;
		const FieldAccessType access = ci < cs.constructorAccess.size()
			? static_cast<FieldAccessType>(cs.constructorAccess[ci])
			: FA_Public;
		pMembers->push_back(CreateMethodStub(cm.functions[idx], cm, loc,
			access, ProducerIdxClamp(idx), typeParamNames));
	}
}

//0.10.14: build a SnStructDecl stub for an imported struct. Own fields
//AND constructors rebuild from the wire (the field data has been
//serialized since v1.12); external field access resolves through the
//stub members exactly like the class stub's.
inline SnStructDecl *CreateStructStub(const CompiledStruct &cs,
	const CompiledModule &cm, const ISourceLocation &loc)
{
	//Field info stays in the loaded CompiledModule, which rides along
	//to the load-time linker as a peer image.
	//SnStructDecl takes UniquePtrList<SnField> by value; pass a raw
	//PtrList* whose ownership is transferred via the implicit
	//inner_collection* constructor.
	auto *pMembers = new PtrList<SnField>();
	//v2.35: a template row's member signatures rebuild against the row's
	//own declared parameters (the class stub's D7 discipline).
	const std::vector<std::string> *typeParamNames =
		cs.typeParamNames.empty() ? nullptr : &cs.typeParamNames;
	BuildStructFieldStubs(cs, cm, loc, pMembers, typeParamNames);
	BuildStructCtorStubs(cs, cm, loc, pMembers, typeParamNames);
	auto pName = new std::string(LeafNameOfKey(cs.name));
	auto *pDecl = new SnStructDecl(pName, pMembers, loc);
	pDecl->AddFlags(NF_Imported);   //R6-2
	//v2.20 (0.13.8 item 5): the type-level declared access rides the
	//record tail — the stub carries it for the consumer's gate.
	pDecl->AccessType(static_cast<FieldAccessType>(cs.access));
	//v2.35 (v0.13.21 Task 9): a template row rebuilds as a generic
	//declaration — the parameter names make IsGenericDeclaration() true,
	//so the consumer's resolver mints instantiations and binds T
	//signatures against the stub, and the creation throat re-checks the
	//declared constraints (the whole conjunction — v2.35's list form —
	//exactly as a same-module row). Field signatures rebuilt above named
	//the row's own parameters for placeholder leaves only when the
	//template tail said so, so the pass mirrors the class stub's.
	if (!cs.typeParamNames.empty()) {
		pDecl->SetTypeParamNames(cs.typeParamNames);
		if (!cs.typeParamConstraints.empty())
			pDecl->SetTypeParamConstraints(RebuildTypeParamConstraints(
				cs.typeParamConstraints, cm, loc, &cs.typeParamNames));
	}
	//v2.12 (v0.12.4): the const marker survived the wire — rebuild it so
	//the store gate and ctor exemption hold against imported structs.
	if (cs.isConstAggregate)
		pDecl->SetConstAggregate();
	return pDecl;
}

} //namespace nlang
