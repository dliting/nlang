#pragma once
#include "SnExpressions.h"
#include "SyntaxTree.h"
#include "nlang/core/CompiledModule.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace nlang
{

//Source location for stubs constructed from a CompiledModule.
//Distinct from ImportedNodeLocation (which is backed by a RuntimeNode);
//here we have no RuntimeNode — the stub is created directly from .ncu data.
class CompiledModuleNodeLocation : public ISourceLocation
{
public:
	explicit CompiledModuleNodeLocation(const std::string& moduleName) :
		m_moduleName(moduleName)
	{
	}

	~CompiledModuleNodeLocation() override
	{
	}

	std::unique_ptr<ISourceLocation> Clone() const override
	{
		return std::make_unique<CompiledModuleNodeLocation>(m_moduleName);
	}

	std::string ToString() const override
	{
		return "imported from module '" + m_moduleName + "'";
	}

	TranslationUnit *TransUnit() const override
	{
		return nullptr;
	}
private:
	std::string m_moduleName;
};

//LeafNameOfKey lives in nlang/core/CompiledModule.h (shared with the VM
//render sites).

//The parser's canonical shape for a named type leaf: SnNameExpr wrapping
//the identifier (the nlang.y NameExpr production). The stub synthesizer
//creates ONLY this shape for a named reference — every shape-sensitive
//consumer (the resolution passes, the generic creation's SubstituteTypeExpr)
//reads the parser shape, and a bare SnIdentifierExpr leaf would diverge
//from every source-created surface (the substitution crash that shaped
//this rule).
inline SnFieldExpr *NamedLeafExpr(const std::string &name,
	const ISourceLocation &loc)
{
	return new SnNameExpr(
		new SnIdentifierExpr(new std::string(name), loc), loc);
}

//The pre-bound builtin leaf family: an SnIdentifierExpr created through
//the NodeKind ctor — resolved at construction to the builtin datatype
//(scalar types, string, void, the int32 fallback). This and
//NamedLeafExpr above are the synthesizer's ONLY two leaf creations; the
//leaf contract (TemplateSignatureLeaves.h) asserts the resulting
//invariant — bare leaves are exactly the pre-bound family — at the
//stub creation and at the substitution entry, so a future create outside
//these factories fails there instead of diverging silently.
inline SnFieldExpr *PreboundLeafExpr(NodeKind builtinKind,
	const ISourceLocation &loc)
{
	return new SnIdentifierExpr(builtinKind, loc);
}

//Synthesize the type expression for a serialized table key. A dotted key
//('c.S', 'lib.Handler') must take the qualified type path — the same node
//hand-written source produces for `import c; c.S s;` — so Access
//(SnQualifiedTypeExpr) binds it to the owning module's stub through the
//registry. An unqualified-name identifier would resolve against the consumer's
//own root and could silently bind a same-named local type instead.
inline SnFieldExpr *NamedTypeExprFromKey(const std::string &key,
	const ISourceLocation &loc)
{
	std::vector<std::string> segs;
	size_t start = 0;
	for (;;)
	{
		const size_t dot = key.find('.', start);
		segs.emplace_back(key, start,
			(dot == std::string::npos ? key.size() : dot) - start);
		if (dot == std::string::npos)
			break;
		start = dot + 1;
	}
	if (segs.size() == 1)
		return NamedLeafExpr(key, loc);
	auto *pQType = new SnQualifiedTypeExpr(segs[0], segs[1], loc);
	for (size_t i = 2; i < segs.size(); ++i)
		pQType->AppendSegment(segs[i]);
	return pQType;
}

//v2.24 (0.13.14 D1): forward declaration — the instantiation-leaf body
//below recurses back into the per-kind dispatcher, and C++ resolves the
//non-dependent call at definition point.
inline SnFieldExpr *SynthTypeExprFromDesc(const TypeDesc &td,
	const CompiledModule &cm, const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames = nullptr);

//v2.24 (0.13.14 D1): the instantiation leaf's reading-side body shared
//by the class and interface arms of the dispatcher — only the row
//table differs between the families, so the template's row rides as
//the parameter. The row's declared parameters check the argument
//arity: a mismatch is a malformed writer-side descriptor, and the
//throw surfaces that upstream construction bug instead of silently
//degrading a valid-looking signature to the int32 placeholder.
template <typename TRow>
inline SnFieldExpr *SynthGenericInstExpr(const TypeDesc &td,
	const TRow &row, const CompiledModule &cm,
	const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames)
{
	if (td.elems.size() != row.typeParamNames.size())
		throw std::runtime_error(
			"Invalid module: generic instantiation descriptor arity "
			"does not match the template row's declared parameters");
	auto *pArgs = new std::vector<SnFieldExpr*>();
	pArgs->reserve(td.elems.size());
	for (const auto &arg : td.elems)
		pArgs->push_back(
			SynthTypeExprFromDesc(arg, cm, loc, typeParamNames));
	//v0.13.14 (D1c): the base is module-anchored — a bare name would
	//resolve through the consumer's scope, where a same-named local
	//template shadows the import. Prefixing the module's own key takes
	//the qualified-type path (SnQualifiedTypeExpr), the same node
	//hand-written `lib.Box<int>` source produces, and the resolver's
	//generic-use lookup anchors it to the owning module. The row's leaf
	//name is anchored explicitly: class template rows are already bare
	//(the v0.12.3 erasure) but interface rows are package-qualified
	//("lib.Wrapper"), and prefixing a qualified row would double the
	//module ("lib.lib.Wrapper"). An unnamed module (defensive) keeps
	//the row's own spelling.
	const std::string key = cm.name.empty()
		? row.name
		: cm.name + '.' + LeafNameOfKey(row.name);
	return new SnGenericTypeExpr(NamedTypeExprFromKey(key, loc), pArgs,
		loc);
}

//v1.12: synthesize a SYNTACTIC type expression from a serialized type
//descriptor — the same shape the parser would build for hand-written
//source, so the consumer's normal ResolveDataTypes pass binds and
//interns it through the standard channels (named types resolve against
//the root, where the stub builder placed the imported struct/class
//stubs; the List/Dict/func base names go through the built-in generic
//instantiation path; builtin scalar kinds arrive pre-bound via the
//NodeKind ctor). Defensive misses (unknown kinds, out-of-range row
//indices) degrade to the int32 placeholder. Free function since 0.9.10 (moved
//verbatim out of CompiledModuleNodeBuilder for the source-size cap);
//the stub builder and both stub-member helpers share it.
//v0.13.1 D7: typeParamNames is the owning template row's declared
//parameters — an RTK_TypeParam leaf synthesizes the parameter-name
//leaf at its declared position (the parser-canonical shape, like every
//named leaf here), and the consumer's resolver binds it to the
//placeholder through the stub's own declaration
//(BindTypeParamPlaceholderIfAny). Null (a non-template owner) or an
//out-of-range ordinal degrades to the int32 placeholder.
inline SnFieldExpr *SynthTypeExprFromDesc(const TypeDesc &td,
	const CompiledModule &cm, const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames)
{
	//0.7.5: scalar kinds (legacy RTK_Int32/RTK_Float and the
	//RTK_Byte..RTK_Char family) resolve through the registry — the
	//old switch handled only RTK_Float, silently degrading every
	//other scalar to the int32 placeholder (an imported `long`
	//formal/return truncated its 8-byte values at consumer call
	//sites before this arm existed).
	if (int pi = ScalarPrimIndexOfRtk(td.kind); pi >= 0)
		return PreboundLeafExpr(kScalarPrims[pi].kind, loc);
	switch (td.kind)
	{
		case RTK_String:
			return PreboundLeafExpr(NK_String, loc);
		case RTK_TypeParam:
			if (typeParamNames
				&& td.typeParamOrdinal < typeParamNames->size())
				return NamedLeafExpr((*typeParamNames)[td.typeParamOrdinal],
					loc);
			break;   //degrades to the int32 placeholder below
		case RTK_Struct:
			if (td.typeIdx < cm.structs.size())
				return NamedTypeExprFromKey(
					cm.structs[td.typeIdx].name, loc);
			break;  //out-of-range index — int32 placeholder below
		case RTK_Class:
			if (td.typeIdx < cm.classes.size())
				return NamedTypeExprFromKey(
					cm.classes[td.typeIdx].name, loc);
			break;
		//v0.13.9 Task 12 (D14 consumer tier): the identity kind's
		//reading side — the producer writes RTK_Interface + the
		//interfaces-table row (Tier 2), and the consumer rebuilds the
		//named interface leaf exactly as the struct/class arms do, so
		//interface-typed returns, formals, constants and fields stop
		//degrading to the int32 placeholder at the module boundary
		//(the pre-D14 NonSerialized degrade).
		case RTK_Interface:
			if (td.typeIdx < cm.interfaces.size())
				return NamedTypeExprFromKey(
					cm.interfaces[td.typeIdx].name, loc);
			break;
		//v2.24 (0.13.14 D1 consumer tier): the instantiation leaf
		//rebuilds the generic spelling — the base rides the TEMPLATE
		//row's key (a dotted key keeps the module-anchored qualified
		//path, so a same-named consumer type cannot shadow the
		//import) and the arguments recurse with the CALLER's
		//typeParamNames (a nested RTK_TypeParam names the owning
		//template's parameter, not the instantiated row's).
		//Out-of-range rows degrade to the int32 placeholder like the
		//sibling arms; the row-arity throw lives in the shared body.
		case RTK_GenericClassInst:
			if (td.typeIdx < cm.classes.size())
				return SynthGenericInstExpr(td, cm.classes[td.typeIdx],
					cm, loc, typeParamNames);
			break;
		//v0.13.21 Task 9 (NCU 2.35): the struct family — the leaf
		//anchors the TEMPLATE's struct row (its typeParamNames carry
		//the arity check since the constraint lists landed), and the
		//shared body rebuilds the module-anchored instantiation
		//spelling, the same node hand-written `lib.Pair<int,string>`
		//source produces. The consumer's resolution therefore reuses
		//its own instantiation path and lands on the same shell its
		//direct spellings resolve to.
		case RTK_GenericClassStructInst:
			if (td.typeIdx < cm.structs.size())
				return SynthGenericInstExpr(td, cm.structs[td.typeIdx],
					cm, loc, typeParamNames);
			break;
		case RTK_GenericInterfaceInst:
			if (td.typeIdx < cm.interfaces.size())
				return SynthGenericInstExpr(td,
					cm.interfaces[td.typeIdx], cm, loc,
					typeParamNames);
			break;
		case RTK_Array:
			if (!td.elems.empty())
			{
				//v0.12.7: rank 0 is the unannotated Array<E> spelling —
				//the stub rebuilds the generic form so the consumer's
				//boundary rank check governs (the annotation lives on
				//the value, not the stub's spelling).
				if (td.rank == 0)
				{
					auto *pArgs = new std::vector<SnFieldExpr*>();
					pArgs->push_back(
						SynthTypeExprFromDesc(td.elems[0], cm, loc,
							typeParamNames));
					return new SnGenericTypeExpr(
						NamedLeafExpr(kBuiltinArrayTypeName, loc),
						pArgs, loc);
				}
				return new SnArrayTypeExpr(
					SynthTypeExprFromDesc(td.elems[0], cm, loc,
						typeParamNames), loc,
					td.rank);
			}
			break;
		case RTK_List:
			if (!td.elems.empty())
			{
				auto *pArgs = new std::vector<SnFieldExpr*>();
				pArgs->push_back(SynthTypeExprFromDesc(td.elems[0], cm, loc,
					typeParamNames));
				return new SnGenericTypeExpr(
					NamedLeafExpr(kBuiltinListTypeName, loc),
					pArgs, loc);
			}
			break;
		case RTK_Dict:
			if (td.elems.size() >= 2)
			{
				auto *pArgs = new std::vector<SnFieldExpr*>();
				pArgs->push_back(SynthTypeExprFromDesc(td.elems[0], cm, loc,
					typeParamNames));
				pArgs->push_back(SynthTypeExprFromDesc(td.elems[1], cm, loc,
					typeParamNames));
				return new SnGenericTypeExpr(
					NamedLeafExpr(kBuiltinDictTypeName, loc),
					pArgs, loc);
			}
			break;
		case RTK_Func:
			//v2.2: wire order is params..., return — the func<R, P...>
			//spelling takes the return first. The generic-expression
			//shape routes through the resolver's synthetic-decl cache
			//(GetGenericClassDecl), so the rebuilt type is pointer-
			//identical to the consumer's own func<...> syntax — the
			//identity FuncRefMatchesDecl's argument check relies on.
			if (!td.elems.empty())
			{
				auto *pArgs = new std::vector<SnFieldExpr*>();
				//v2.21: the qualifier flags re-stamp on the rebuilt argument
				//expressions — the resolver derives the instantiation key
				//from the argument nodes (TryResolveGenericTypeArgs), so the
				//marks must ride the nodes exactly as the func<...> spelling
				//leaves them. Wire element order is params first, return last;
				//the spelling order is return first.
				const auto elemQualifier = [&td](size_t elemIdx)
					{
						return elemIdx < td.elemFlags.size()
							? td.elemFlags[elemIdx] : 0;
					};
				//Void serializes as the RTK_Void leaf; rebuild the
				//same NK_Void node the parser creates for func<void,...>.
				pArgs->push_back(td.elems.back().kind == RTK_Void
					? PreboundLeafExpr(NK_Void, loc)
					: SynthTypeExprFromDesc(td.elems.back(), cm, loc,
						typeParamNames));
				if (elemQualifier(td.elems.size() - 1) & PTDF_Ref)
					(*pArgs)[0]->AddFlags(NF_Ref);
				for (size_t i = 0; i + 1 < td.elems.size(); ++i)
					{
						auto *pArg = SynthTypeExprFromDesc(td.elems[i], cm, loc,
							typeParamNames);
						const uint8_t quals = elemQualifier(i);
						if (quals & PTDF_Ref)
							pArg->AddFlags(NF_Ref);
						pArgs->push_back(pArg);
					}
				return new SnGenericTypeExpr(
					NamedLeafExpr(kBuiltinFuncTypeName, loc),
					pArgs, loc);
			}
			break;
		default:
			break;
	}
	return PreboundLeafExpr(NK_Int32, loc);
}

//v2.33 (v0.13.19 Task 8): rebuild one template row's constraint list
//from its wire descriptors — the stub-arm mirror of the producer's
//BuildTypeParamConstraintDescs. A family entry copies its byte; a
//nominal entry synthesizes the target expression through the shared
//descriptor channel above (the row's own typeParamNames bind nested
//RTK_TypeParam leaves of an instantiated target); the entries stay
//dense and index-aligned with the names. The caller's SetTypeParam-
//Constraints takes the pTarget exprs into the children list (the
//AddImplementsName discipline), and the consumer's resolver binds
//pTargetDecl on first use — the fresh entries' bBindAttempted is
//false by construction. v2.35 (v0.13.21 Task 9): each entry is one
//parameter's whole conjunction list; every constraint rebuilds.
inline std::vector<SnTypeConstraintList> RebuildTypeParamConstraints(
	const TypeParamConstraintLists& constraints,
	const CompiledModule &cm, const ISourceLocation &loc,
	const std::vector<std::string> *typeParamNames)
{
	std::vector<SnTypeConstraintList> out;
	out.reserve(constraints.size());
	for (const auto& list : constraints) {
		SnTypeConstraintList rebuiltList;
		rebuiltList.reserve(list.size());
		for (const auto& constraint : list) {
			SnTypeConstraint rebuilt;
			rebuilt.kind = constraint.kind;
			rebuilt.family = constraint.family;
			if (constraint.kind == TypeParamConstraintKind::Nominal)
				rebuilt.pTarget = SynthTypeExprFromDesc(
					constraint.target, cm, loc, typeParamNames);
			rebuiltList.push_back(std::move(rebuilt));
		}
		out.push_back(std::move(rebuiltList));
	}
	return out;
}

} //namespace nlang
