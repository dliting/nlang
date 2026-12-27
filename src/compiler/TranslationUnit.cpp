/*-----------------------------------------------------------------------------
	ncomp/intf/TranslationUnit.h
	This file define the implementation of a translation unit in the nlang 
compiler.
-----------------------------------------------------------------------------*/

#include "TranslationUnit.h"
#include "SnExtraTypes.h"
#include <nlang/runtime/StackDump.h>

namespace nlang
{

TranslationUnit::TranslationUnit(const std::string& sFilePath):
	m_sFilePath(sFilePath),
	m_upUsings(nullptr), m_upImports(nullptr)
{
}

//Defined out of line so the header can forward-declare SnNamespace and
//SnParagraph: the unique_ptr members' deleters instantiate here, not in
//every TU that includes the header.
TranslationUnit::~TranslationUnit()
{
	// m_pRoot and m_pScriptParagraph are now unique_ptr - auto-deleted
}

void TranslationUnit::Init(PtrList<SnUsing>* pUsings,
	PtrList<SnField>* pFields, const ISourceLocation &loc)
{
	NLANG_ASSERT(!m_pRoot && !m_upUsings);
	m_upUsings = std::make_unique<UsingList>(pUsings);
	auto pName = new std::string(GLOBAL_NAMESPACE_NAME);
	m_pRoot = std::make_unique<SnNamespace>(pName, pFields, loc);
}

void TranslationUnit::SetScriptParagraph(SnParagraph *pScript)
{
	NLANG_ASSERT(!m_pScriptParagraph);
	m_pScriptParagraph.reset(pScript);
}

} //namespace nlang
