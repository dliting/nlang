/*---
ModuleRegistryModuleVars.cpp - module holder tracking and module-variable
lookup for ModuleRegistry (v0.13.13b D-1). Split from ModuleRegistry.cpp
to keep that file within the source-size limit; the module entry table
and its registration paths still live there.
---*/
#include "ModuleRegistry.h"
#include "TranslationUnit.h"
#include <cassert>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

SnClassDecl *ModuleRegistry::HolderFor(uint32_t moduleIdx) const
{
	if (moduleIdx >= m_modules.size())
		return nullptr;
	return m_modules[moduleIdx].pHolder;
}

SnField *ModuleRegistry::FindModuleVarField(const std::string &name,
	uint32_t moduleIdx) const
{
	SnClassDecl *pHolder = HolderFor(moduleIdx);
	if (!pHolder)
		return nullptr;
	SnField *pField = pHolder->FindField(name);
	if (!pField || pField->Kind() != NK_ClassField
		|| !pField->ContainFlags(NF_ModuleVar))
		return nullptr;
	return pField;
}

SnField *ModuleRegistry::FindQualifiedModuleVar(const std::string &path,
	const std::string &varName) const
{
	//First path hit returns — a registered path belongs to exactly one
	//entry (see ModuleFunctions: don't "fix" this into a full scan).
	for (uint32_t i = 0; i < m_modules.size(); ++i)
	{
		if (m_modules[i].path != path)
			continue;
		return FindModuleVarField(varName, i);
	}
	return nullptr;
}

void ModuleRegistry::SetExternalHolder(uint32_t moduleIndex,
	SnClassDecl* pHolder)
{
	NLANG_ASSERT(moduleIndex < m_modules.size());
	m_modules[moduleIndex].pHolder = pHolder;
}

} //namespace nlang
