/*---
ModuleBuilderScriptEntries.cpp - v0.9.1 script mode's entry synthesis:
each unit's top-level statement paragraph gets wrapped in a synthesized
int main() between RegisterUnits and ExpandTypeAliases. Split from
ModuleBuilder.cpp (2026-11-29 source-size split, zero behavior change).
---*/

#include "ModuleBuilder.h"
#include "TranslationUnit.h"
#include "SyntaxTree.h"
#include <nlang/runtime/StackDump.h>
#include <filesystem>
#include <string>

namespace nlang
{

//v0.9.1 script mode: wrap each unit's top-level statement paragraph in a
//synthesized int main(). Runs after RegisterUnits (library identity known,
//D14) and before ExpandTypeAliases (alias expansion must reach the wrapped
//body, D2).
void ModuleBuilder::SynthesizeScriptEntries()
{
	for (auto& pTransUnit : *m_upTransUnits)   // mirrors RegisterUnits
	{
		SnParagraph* pScript = pTransUnit->ScriptParagraph();
		if (pScript == nullptr)
			continue;
		const std::string absPath = std::filesystem::absolute(
			std::filesystem::path(pTransUnit->FilePath()))
			.lexically_normal().string();
		if (m_inlinedLibraryFiles.count(absPath) > 0)
		{
			// D14: imported units execute nothing; a silent skip would betray
			// Python instincts, so reject cleanly.
			std::string message = "imported unit \"" + absPath
				+ "\" contains top-level statements";
			m_upEnv->Log(CLL_Error, "%s", message.c_str());
			continue;
		}
		// Non-library units synthesize UNCONDITIONALLY (D5): a user-written
		// main() in the same file lands in the same bare pool (same owner,
		// same directory -- DuplicateFieldChecker SameBarePool), so the
		// synthesized second main triggers the existing "is conflicted"
		// diagnostic. Skipping synthesis when a main already exists would
		// instead leave ONE main and zero diagnostics -- silently dropping
		// every top-level statement.
		SnFunction* pMain =
			BuildScriptEntry(pTransUnit->DetachScriptParagraph());
		// Ownership of the paragraph moved TU -> SnFunction inside the
		// builder; the function joins the unit root and reaches the tree
		// root via the regular MergeTransUnits merge.
		pTransUnit->Root()->Members().push_back(pMain);
	}
}

//Build the synthesized entry around one paragraph (takes ownership of
//pScript as the function body). Flags mirror the handwritten bare
//"int main()" combination exactly, except NF_ScriptEntry marks it as the
//synthesized script entry so the duplicate-main diagnostic can tell it
//apart from a user-written main (D8); the flag is compile-only and is
//never serialized.
SnFunction* ModuleBuilder::BuildScriptEntry(SnParagraph* pScript)
{
	//Location: the paragraph's own location carries a null TranslationUnit
	//pointer (it propagates from the TopMemberList epsilon), which would
	//strip the file attribution from every diagnostic, debugger frame and
	//backtrace entry of the synthesized entry. The first statement's
	//location is file-attributed; the grammar only parks non-empty
	//paragraphs, so a first statement always exists.
	const ISourceLocation *pEntryLoc = nullptr;
	for (auto &stmt : pScript->Statements())
	{
		pEntryLoc = stmt.Location();
		break;
	}
	NLANG_ASSERT(pEntryLoc);
	SnNameExpr* pRet = new SnNameExpr(
		new SnIdentifierExpr(NK_Int32, *pEntryLoc), *pEntryLoc);
	SnFunction* pMain = new SnFunction(FA_Default, NF_ScriptEntry, pRet,
		new std::string("main"), new PtrList<SnFormalParam>(),
		*pEntryLoc);
	pMain->Body(pScript);
	return pMain;
}

} //namespace nlang
