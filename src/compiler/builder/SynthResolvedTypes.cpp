/*---
    SynthResolvedTypes.cpp — born-resolved type expression synthesis
    (lambda/closure plan Task 6). Split from LambdaDisplaySynthesis.cpp
    (v0.13.20 Task 5's size-guard split, zero behavior change): the
    display synthesis passes all build their fields, formals and returns
    through this one entry, so it owns a TU of its own.
---*/
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/runtime/NodeConsts.h>

namespace nlang
{

//Builds an ALREADY-RESOLVED type expression from a resolved type row.
//An array row (either spelling) becomes a rank-annotated SnArrayTypeExpr
//over the born element; anything else becomes a named reference with the
//field bound and NF_Resolved set. Ordinary synthesis cannot do this: its
//output relies on later resolution passes to bind m_pField, and none run
//after resolution.
SnExpression *SynthBornResolvedTypeExpr(SnField *pRow,
	const ISourceLocation &loc)
{
	NLANG_ASSERT(pRow);
	if (auto *pToken = dynamic_cast<SnArrayTypeToken *>(pRow))
	{
		//Annotated array spelling: the token carries element and rank.
		auto *pElemExpr = dynamic_cast<SnFieldExpr *>(
			SynthBornResolvedTypeExpr(pToken->ElemTypeOf(), loc));
		NLANG_ASSERT(pElemExpr);
		auto *pArr = new SnArrayTypeExpr(pElemExpr, loc, pToken->Rank());
		pArr->EvalDataType(pRow);
		pArr->m_pField = pRow;  //friend channel
		pArr->AddFlags(NF_Resolved);
		return pArr;
	}
	if (pRow->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl *>(pRow)->IsArrayType())
	{
		//Array<E> generic spelling: rank-1 annotation over the element.
		SnField *pElemRow = ArrayInstantiationElem(pRow);
		NLANG_ASSERT(pElemRow);
		auto *pElemExpr = dynamic_cast<SnFieldExpr *>(
			SynthBornResolvedTypeExpr(pElemRow, loc));
		NLANG_ASSERT(pElemExpr);
		auto *pArr = new SnArrayTypeExpr(pElemExpr, loc, 1);
		pArr->EvalDataType(pRow);
		pArr->m_pField = pRow;
		pArr->AddFlags(NF_Resolved);
		return pArr;
	}
	if (IsBuiltinType(pRow->Kind()))
	{
		auto *pLeaf = new SnIdentifierExpr(pRow->Kind(), loc);
		pLeaf->EvalDataType(pRow);
		pLeaf->m_pField = pRow;
		pLeaf->AddFlags(NF_Resolved);
		return pLeaf;
	}
	auto *pNamed = new SnIdentifierExpr(new std::string(pRow->Name()), loc);
	pNamed->EvalDataType(pRow);
	pNamed->m_pField = pRow;
	pNamed->AddFlags(NF_Resolved);
	return pNamed;
}

//v2.37 (0.16.31 design §3): the postcondition result reference of a
//rebuilt contract clause. The source-path shape is an identifier NAMED
//"result", born-resolved to the owning function — ContractChecker::Bind
//matches the name (anything else fails Lookup: the generic synthesizer
//naming the identifier after the field itself reported "unknown contract
//name '<fn>'" at every consumer), the verifier's call-site store matches
//the Field (the callee). Same protected channel as the type factory
//above, a dedicated shape.
SnExpression *SynthBornResolvedResultRef(SnField *pRow,
	const ISourceLocation &loc)
{
	NLANG_ASSERT(pRow);
	auto *pResult = new SnIdentifierExpr(new std::string("result"), loc);
	pResult->EvalDataType(pRow);
	pResult->m_pField = pRow;
	pResult->AddFlags(NF_Resolved);
	return pResult;
}

} //namespace nlang
