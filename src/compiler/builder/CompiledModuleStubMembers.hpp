#pragma once
/*---
    CompiledModuleStubMembers.hpp — 类型桩（class/struct/interface）的
    AST 重建（0.9.12 D3）。从 CompiledModuleNodeBuilder.hpp 拆出
    （源尺寸守卫）；函数记录桩（自由函数与构造器/实例方法两种布局）住在
    CompiledModuleCtorStub.hpp（0.13.1a 起自由函数布局也在此），类型/默认
    值合成助手住在同族支持头文件里。类型桩——不触碰 builder 状态。
---*/
#include "CompiledModuleCtorStub.hpp"
#include "CompiledModuleDefaultSupport.hpp"
#include "CompiledModuleStaticFieldStubs.hpp"
#include "CompiledModuleStubSupport.hpp"
#include "SymbolSlots.hpp"
#include "ModuleRegistry.h"
#include "SnMisc.h"
#include "SnData.h"
#include "SnExpressions.h"
#include "SyntaxTree.h"
#include "nlang/core/CompiledModule.h"
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nlang
{

//Struct field members in wire order = producer declaration order — the
//order FindFieldOffset counts, so stub offsets match the runtime
//layout. Type synthesis mirrors the class stub's field loop (descriptor
//first, NonSerialized sentinel falls back to the parallel kind table).
//Struct members are always public (the declaration contract rejects a
//non-public modifier — e2e err_struct_field_private), so no wire access
//byte is needed.
inline void BuildStructFieldStubs(const CompiledStruct &cs,
	const CompiledModule &cm, const ISourceLocation &loc,
	PtrList<SnField> *pMembers)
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
			SynthTypeExprFromDesc(td, cm, loc),
			new std::string(cs.fieldNames[fi]), FA_Public, loc);
		pMembers->push_back(pField);
	}
}

//Constructors rebuild from constructorIndices (declaration order) — a
//cross-module `pkg.Vec(3,4)` needs member declarations to bind
//against; the call itself emits an imported function slot, never local
//bytecode. Each constructor stub carries its declared access
//(constructorAccess) — a private struct ctor stays private at the
//consumer.
inline void BuildStructCtorStubs(const CompiledStruct &cs,
	const CompiledModule &cm, const ISourceLocation &loc,
	PtrList<SnField> *pMembers)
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
			access, ProducerIdxClamp(idx)));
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
	BuildStructFieldStubs(cs, cm, loc, pMembers);
	BuildStructCtorStubs(cs, cm, loc, pMembers);
	auto pName = new std::string(LeafNameOfKey(cs.name));
	auto *pDecl = new SnStructDecl(pName, pMembers, loc);
	pDecl->AddFlags(NF_Imported);   //R6-2
	//v2.20 (0.13.8 item 5): the type-level declared access rides the
	//record tail — the stub carries it for the consumer's gate.
	pDecl->AccessType(static_cast<FieldAccessType>(cs.access));
	//v2.12 (v0.12.4): the const marker survived the wire — rebuild it so
	//the store gate and ctor exemption hold against imported structs.
	if (cs.isConstAggregate)
		pDecl->SetConstAggregate();
	return pDecl;
}

//Own fields only (the wire carries own-only since v2.7). Private fields
//are rebuilt too — FindClassFieldOffset counts every slot along the
//chain, and the visibility gate rejects non-public reads later, at the
//use site. The v1.12 descriptor is the primary type source; the legacy
//parallel kind array is the fallback (scalars resolve exactly through
//SynthTypeExprFromDesc's RuntimeTypeKind arm; anything else degrades to
//the int32 placeholder).
inline void BuildClassFieldStubs(const CompiledClass &cc,
	const CompiledModule &cm, const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames,
	PtrList<SnField> *pMembers)
{
	for (uint16_t fi = 0; fi < cc.fieldCount
		&& fi < cc.fieldNames.size(); ++fi)
	{
		TypeDesc td;
		if (fi < cc.fieldTypeDescs.size())
			td = cc.fieldTypeDescs[fi];
		if (td.kind == RTK_NonSerialized && fi < cc.fieldTypeKinds.size())
			td.kind = cc.fieldTypeKinds[fi];
		auto *pField = new SnClassField(
			SynthTypeExprFromDesc(td, cm, loc, typeParamNames),
			new std::string(cc.fieldNames[fi]),
			fi < cc.fieldAccess.size()
				? static_cast<FieldAccessType>(cc.fieldAccess[fi])
				: FA_Public,
			loc);
		pMembers->push_back(pField);
	}
}

//Methods. The producer registers every member function once and pushes
//constructors into methodIndices as well (PopulateClassMethods);
//constructors are rebuilt from constructorIndices by BuildClassCtorStubs,
//so skip their entries here — otherwise every constructor would also
//appear as a ghost instance method. Staticness rides the function
//record (isStatic); the access byte is orthogonal. 0.13.1c: abstractness
//rides the function record (isAbstract) — the stub member feeds Task 5's
//on-demand CollectAbstractObligations/IsAbstractClass, so obligations
//stay visible across the .ncu boundary.
inline void BuildClassMethodStubs(const CompiledClass &cc,
	const CompiledModule &cm, const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames,
	PtrList<SnField> *pMembers)
{
	std::unordered_set<uint16_t> ctorSet(
		cc.constructorIndices.begin(), cc.constructorIndices.end());
	for (size_t mi = 0; mi < cc.methodIndices.size(); ++mi)
	{
		const uint16_t idx = cc.methodIndices[mi];
		//Ctor entry / defensive bound (the loader validated the indices).
		if (ctorSet.count(idx) || idx >= cm.functions.size())
			continue;
		const FieldAccessType access = mi < cc.methodAccess.size()
			? static_cast<FieldAccessType>(cc.methodAccess[mi])
			: FA_Public;
		SnFunction *pMethod = cm.functions[idx].isStatic
			? CreateFunctionStub(cm.functions[idx], cm, loc, access,
				ProducerIdxClamp(idx), typeParamNames)
			: CreateMethodStub(cm.functions[idx], cm, loc, access,
				ProducerIdxClamp(idx), typeParamNames);
		if (mi < cc.methodVirtual.size() && cc.methodVirtual[mi])
			pMethod->AddFlags(NF_Virtual);
		if (cm.functions[idx].isAbstract)
			pMethod->AddFlags(NF_Abstract);
		pMembers->push_back(pMethod);
	}
}

//Constructors carry their declared access (v2.7) — a private ctor
//stays private at the consumer (`new lib.C()` / `lib.C(...)` are
//rejected there).
inline void BuildClassCtorStubs(const CompiledClass &cc,
	const CompiledModule &cm, const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames,
	PtrList<SnField> *pMembers)
{
	for (size_t ci = 0; ci < cc.constructorIndices.size(); ++ci)
	{
		const uint16_t idx = cc.constructorIndices[ci];
		if (idx >= cm.functions.size())
			continue;
		const FieldAccessType access = ci < cc.constructorAccess.size()
			? static_cast<FieldAccessType>(cc.constructorAccess[ci])
			: FA_Public;
		pMembers->push_back(CreateMethodStub(cm.functions[idx], cm, loc,
			access, ProducerIdxClamp(idx), typeParamNames));
	}
}

//v2.25 (0.13.14 D3): rebuild the implements edges — each wire edge
//becomes a synthesized type expression in ImplementsNames(), the
//same shape the parser emits for a hand-written implements clause,
//and the consumer's ResolveClassBases binds them through the
//standard channel (bare edges to the peer interface stub,
//instantiated edges through the Task 3 read side). An open-T edge's
//argument leaves name the row's own parameters — typeParamNames,
//the same binding the member signatures above use, so the stub's
//edge rebuilds as Pair<T, U> and the consumer's instantiation
//substitutes positionally; without it the leaves degrade to the
//int32 placeholder. Without the rebuild at all the edges vanish at
//the boundary: `as` casts and the implements contract check fail
//with "not allowed"/"does not implement" (defect 2).
inline void AppendClassImplementsEdgeStubs(const CompiledClass &cc,
	const CompiledModule &cm, const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames, SnClassDecl *pDecl)
{
	for (const auto &edge : cc.implementsEdges)
		pDecl->AddImplementsName(
			SynthTypeExprFromDesc(edge, cm, loc, typeParamNames));
}

//Build a SnClassDecl stub for an imported CompiledClass. 0.9.12 (v2.7):
//the stub carries the class's full member surface — own fields (private
//included: the consumer's offset walk counts every slot along the stub
//chain), methods (static and instance, each with its declared access and
//virtual flag), and constructors with their declared access. Every
//member is a bodyless NF_Imported stub: calls emit imported function
//slots, never local bytecode. Inherited fields and methods come through
//the superclass stub chain (LinkSuperclassStub), not the record.
inline SnClassDecl *CreateClassStub(const CompiledClass &cc,
	const CompiledModule &cm, const ISourceLocation &loc)
{
	auto pName = new std::string(LeafNameOfKey(cc.name));
	auto *pMembers = new PtrList<SnField>();
	//v0.13.1 D7: a template row's member signatures rebuild against the
	//row's own declared parameters — the T leaves name them by ordinal,
	//and the consumer's resolver binds the identifiers through the stub
	//declaration (SetTypeParamNames below → IsGenericDeclaration()).
	const std::vector<std::string> *typeParamNames =
		cc.isTemplate ? &cc.typeParamNames : nullptr;
	BuildClassFieldStubs(cc, cm, loc, typeParamNames, pMembers);
	BuildClassMethodStubs(cc, cm, loc, typeParamNames, pMembers);
	BuildClassCtorStubs(cc, cm, loc, typeParamNames, pMembers);

	//v0.12.6 Task 8: static fields + the $staticInit stub member
	//(CompiledModuleStaticFieldStubs.hpp).
	AppendClassStaticFieldStubs(cc, cm, loc, pMembers);
	//v0.12.6 Task 8: the class's $staticInit stub member — consumer
	//first-active-use gates call it through the imported function slot
	//(FunctionSlotFor routes $staticInit to the namespace branch; the
	//ordinal replay in CrossUnitOwnerMeta skips it by name).
	if (cc.staticInitFuncIdx != 0xFFFF
	    && cc.staticInitFuncIdx < cm.functions.size()) {
		pMembers->push_back(CreateFunctionStub(
			cm.functions[cc.staticInitFuncIdx], cm, loc, FA_Public,
			ProducerIdxClamp(cc.staticInitFuncIdx)));
	}

	auto *pDecl = new SnClassDecl(pName, nullptr, pMembers, loc);
	pDecl->AddFlags(NF_Imported);   //R6-2
	AppendClassImplementsEdgeStubs(cc, cm, loc, typeParamNames, pDecl);
	//v2.20 (0.13.8 item 5): the type-level declared access rides the
	//record tail — the stub carries it for the consumer's gate.
	pDecl->AccessType(static_cast<FieldAccessType>(cc.access));
	//v0.13.1 D7: a template row rebuilds as a generic declaration — the
	//parameter names make IsGenericDeclaration() true, so the consumer's
	//resolver creates instantiations and binds T signatures against the
	//stub (BindTypeParamPlaceholderIfAny walks it).
	if (cc.isTemplate)
		pDecl->SetTypeParamNames(cc.typeParamNames);
	//v2.12 (v0.12.4): the const marker survived the wire — rebuild the
	//own bit so the store gate, ctor exemption, and copy-on-read seal
	//hold against imported classes (the chain query re-derives from the
	//superclass stub link).
	if (cc.isConstAggregate)
		pDecl->SetConstAggregate();
	return pDecl;
}

//0.9.10 D3: exported constants rebuild as `public static const` fields
//whose synthesized literal initializer folds again at the consumer's use
//sites (the declaration contract already ran at the producer; imported
//stubs are exempt from re-checking). v0.12.6 Task 8: a runtime constant
//(slotIdx valid) rebuilds initializer-less with the producer slot row
//rider instead — the consumer's read gates the interface's lazy
//initializer (kind 1) and loads the resolved slot (D11 across modules).
inline void BuildInterfaceConstantStubs(const CompiledInterface &ci,
	const CompiledModule &cm, const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames,
	PtrList<SnField> *pMembers)
{
	for (const auto &constant : ci.constants)
	{
		if (constant.slotIdx != 0xFFFF)
		{
			auto *pField = new SnClassField(
				SynthTypeExprFromDesc(constant.type, cm, loc,
					typeParamNames),
				new std::string(constant.name), FA_Public, loc);
			pField->AddFlags(NF_Static);
			pField->AddFlags(NF_Const);
			pField->m_iProducerSlotIdx = constant.slotIdx;
			pMembers->push_back(pField);
			continue;
		}
		SnExpression *pInit = SynthScalarDefault(constant.value, cm, loc);
		if (!pInit)
			throw std::runtime_error(
				"imported interface '" + ci.name
				+ "' has a malformed constant value record");
		auto *pField = new SnClassField(
			SynthTypeExprFromDesc(constant.type, cm, loc, typeParamNames),
			new std::string(constant.name), FA_Public, loc, pInit);
		pField->AddFlags(NF_Static);
		pField->AddFlags(NF_Const);
		pMembers->push_back(pField);
	}
}

//0.9.12 (v2.7): instance-method signatures. The signature records carry
//no formal names (unlike function records' locals tables), so the stubs
//create "p<i>" placeholders — positional binding works, named-argument
//calls against an imported interface method do not bind. Interface
//members are implicitly public and non-static. Void signatures carry
//the RTK_Void kind byte (the producer stamps it); any other kind
//synthesizes through the standard descriptor channel (NonSerialized
//degrades to the int32 placeholder, mirroring the function-record
//degradation).
inline void BuildInterfaceMethodStubs(const CompiledInterface &ci,
	const CompiledModule &cm, const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames,
	PtrList<SnField> *pMembers)
{
	for (const auto &sig : ci.instanceMethods)
	{
		std::vector<std::string> stubFormalNames(sig.paramTypeDescs.size());
		for (size_t i = 0; i < sig.paramTypeDescs.size(); ++i)
			stubFormalNames[i] = "p" + std::to_string(i);
		auto *pParams = BuildStubFormalParamNodes(sig, cm, stubFormalNames,
			loc, typeParamNames);
		SnFieldExpr *pRetType = nullptr;
		if (sig.returnType.kind != RTK_Void)
			pRetType = SynthTypeExprFromDesc(sig.returnType, cm, loc,
				typeParamNames);
		auto *pFunc = new SnFunction(FA_Public, NF_Data, pRetType,
			new std::string(sig.name), pParams, loc);
		pFunc->AddFlags(NF_Imported);   //R6-2
		pMembers->push_back(pFunc);
	}
}

//0.9.10 D5 + 0.9.12 (v2.7): build a SnInterfaceDecl stub — statics and
//constants as before, plus bodyless instance-method stubs rebuilt from
//the signature records. Interface-typed calls dispatch by name through
//the receiver's runtime class (EmitMemberInterfaceCall), so the stubs
//need no NF_Virtual and no bodies; the implements contract checks bind
//against these signatures across modules.
inline SnInterfaceDecl *CreateInterfaceStub(const CompiledInterface &ci,
	const CompiledModule &cm, const ISourceLocation &loc)
{
	auto pName = new std::string(LeafNameOfKey(ci.name));
	auto *pMembers = new PtrList<SnField>();
	//v2.19 (0.13.1c Task 8): a template row's signatures rebuild against
	//the row's own declared parameters (SetTypeParamNames below →
	//IsGenericDeclaration()).
	const std::vector<std::string> *typeParamNames =
		ci.isTemplate ? &ci.typeParamNames : nullptr;
	for (auto idx : ci.staticMethodIndices)
	{
		if (idx < cm.functions.size())
			pMembers->push_back(CreateFunctionStub(cm.functions[idx], cm,
				loc, FA_Public, ProducerIdxClamp(idx), typeParamNames));
	}
	BuildInterfaceConstantStubs(ci, cm, loc, typeParamNames, pMembers);
	BuildInterfaceMethodStubs(ci, cm, loc, typeParamNames, pMembers);
	//v0.12.6 Task 8: the interface's $staticInit stub member — consumer
	//kind-1 gates (runtime constant read, interface static method call)
	//call it through the imported function slot. Interface statics ride
	//the namespace branch of the cross-unit record already, so no
	//FunctionSlotFor special case is involved on this owner kind.
	if (ci.staticInitFuncIdx != 0xFFFF
	    && ci.staticInitFuncIdx < cm.functions.size())
	{
		pMembers->push_back(CreateFunctionStub(
			cm.functions[ci.staticInitFuncIdx], cm, loc, FA_Public,
			ProducerIdxClamp(ci.staticInitFuncIdx)));
	}
	auto *pDecl = new SnInterfaceDecl(pName, pMembers, loc);
	pDecl->AddFlags(NF_Imported);   //R6-2
	//v2.20 (0.13.8 item 5): the type-level declared access rides the
	//record tail — the stub carries it for the consumer's gate.
	pDecl->AccessType(static_cast<FieldAccessType>(ci.access));
	//v2.19 (0.13.1c Task 8): a template row rebuilds as a generic
	//declaration — the parameter names make IsGenericDeclaration() true,
	//so the consumer's resolver creates instantiations and binds T
	//signatures against the stub (BindTypeParamPlaceholderIfAny's
	//NK_InterfaceDecl arm walks it).
	if (ci.isTemplate)
		pDecl->SetTypeParamNames(ci.typeParamNames);
	return pDecl;
}

//0.10.14: build a SnEnumDecl stub for an imported enum. Value members
//rebuild from the sparse name table (empty slots = explicit-value gaps,
//skipped; member value = table index). Member methods rebuild from the
//v2.9 method tables as instance-method stubs (CreateMethodStub — an
//enum method's receiver is the enum value) with their declared access.
//v2.20 (0.13.8 item 5): declaredAccess carries the enum's type-level
//byte (CompiledModule::enumAccess) — the stub carries it too.
//The stub joins ImportedTypes() so FindModuleType binds "<pkg>.<Enum>".
inline SnEnumDecl *CreateEnumStub(const std::string &qualifiedKey,
	const std::vector<std::string> &valueNames,
	const std::vector<uint16_t> &methodIndices,
	const std::vector<uint8_t> &methodAccess,
	FieldAccessType declaredAccess,
	const CompiledModule &cm, const ISourceLocation &loc)
{
	auto *pValues = new PtrList<SnEnumMember>();
	for (size_t vi = 0; vi < valueNames.size(); ++vi)
	{
		if (valueNames[vi].empty())
			continue;   //explicit-value gap (sparse fill)
		auto *pMember = new SnEnumMember(
			new std::string(valueNames[vi]), nullptr, loc);
		pMember->SetValue(static_cast<int32_t>(vi));
		pValues->push_back(pMember);
	}
	auto *pMethods = new PtrList<SnFunction>();
	for (size_t mi = 0; mi < methodIndices.size(); ++mi)
	{
		const uint16_t idx = methodIndices[mi];
		//Out-of-range is a corrupt image (the loader validated the
		//counts); the bound check keeps stub creation defensive.
		if (idx >= cm.functions.size())
			continue;
		const FieldAccessType access = mi < methodAccess.size()
			? static_cast<FieldAccessType>(methodAccess[mi])
			: FA_Public;
		pMethods->push_back(CreateMethodStub(cm.functions[idx], cm, loc,
			access, ProducerIdxClamp(idx)));
	}
	auto pName = new std::string(LeafNameOfKey(qualifiedKey));
	auto *pDecl = new SnEnumDecl(pName, pValues, pMethods, loc);
	pDecl->AddFlags(NF_Imported);   //R6-2
	pDecl->AccessType(declaredAccess);   //v2.20: type-level byte
	return pDecl;
}

//0.9.10 D5: point a class stub's SuperClass at its peer stub from the
//same module so inherited members resolve through the normal chain
//walk. A super from another imported module, a synthesized builtin, or
//a DECLARED prelude class (owner-gated — e.g. the Exception base of an
//imported exception subclass) falls back to the consumer root's entry;
//a consumer-owned class of the same name is NOT hijacked. registry may
//be null in hosts without one (the prelude arm is skipped).
//v2.27 (0.13.15): edge priority — a generic-instantiation base (closed
//or open) carries its declaration shape in the wire edge and never
//reaches the name channel: that channel keys the ERASED template row
//and would flatten `Box<int>` to plain Box. Rebuild the base from the
//edge; an open position's RTK_TypeParam leaf names this row's own
//parameter (typeParamNames). The loader's anchor verdict guarantees
//the erased link names the row the edge anchors.
inline void LinkSuperclassStub(SnClassDecl &stub, const CompiledClass &cc,
	const CompiledModule &cm,
	const std::unordered_map<std::string, SnClassDecl*> &peerStubs,
	SnNamespace &root, const ModuleRegistry *registry,
	const ISourceLocation &loc)
{
	if (cc.superClassEdge.kind != RTK_NonSerialized)
	{
		const std::vector<std::string> *typeParamNames =
			cc.isTemplate ? &cc.typeParamNames : nullptr;
		stub.SuperName(
			SynthTypeExprFromDesc(cc.superClassEdge, cm, loc,
				typeParamNames));
		return;
	}
	if (cc.superClassIdx < 0
		|| cc.superClassIdx >= static_cast<int16_t>(cm.classes.size()))
		return;
	const std::string superLeaf =
		LeafNameOfKey(cm.classes[cc.superClassIdx].name);
	auto it = peerStubs.find(superLeaf);
	if (it != peerStubs.end())
	{
		stub.SuperClass(it->second);
		return;
	}
	SnField *pRoot = root.FindField(superLeaf);
	if (pRoot && pRoot->Kind() == NK_ClassDecl)
	{
		auto *pRootClass = static_cast<SnClassDecl*>(pRoot);
		if (pRootClass->ContainFlags(NF_Imported)
			|| pRootClass->IsBuiltinClass()
			|| (registry
				&& registry->IsPreludeModule(
					registry->OwnerOf(*pRootClass))))
			stub.SuperClass(pRootClass);
	}
}

} //namespace nlang
