/*---
ModuleRegistry.cpp - compile-time module registry of the NLang compiler.
---*/
#include "ModuleRegistry.h"
#include "BuiltinPrelude.h"
#include "TranslationUnit.h"
#include "SyntaxTree.h"
#include <algorithm>
#include <cassert>
#include <filesystem>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

namespace {

//Directory sentinel for external unit entries: no reasonable directory
//name contains '$', so this never equals a TU directory.
const char EXTERNAL_DIR_SENTINEL[] = "$external$";

//"utils/helper.n" relative path -> dotted module path "utils.helper";
//both separator flavors are folded so a mixed-separator source path
//still yields one canonical module path.
std::string DotifyModulePath(std::filesystem::path relativePath)
{
	relativePath.replace_extension();   //drop ".n"
	std::string dotted = relativePath.generic_string();
	std::replace(dotted.begin(), dotted.end(), '\\', '.');
	std::replace(dotted.begin(), dotted.end(), '/', '.');
	return dotted;
}

//True when the computed relative path leaves the base directory
//("../.."-shaped): such a source is not inside the project root.
bool EscapesBaseDir(const std::filesystem::path& relativePath)
{
	return !relativePath.empty() && *relativePath.begin() == "..";
}

bool ContainsValue(const std::vector<std::string>& list,
	const std::string& value)
{
	return std::find(list.begin(), list.end(), value) != list.end();
}

} //namespace

//Module path = the source path made relative to the project root and
//dotted ("utils/helper.n" -> "utils.helper"). Outside the root (or no
//root at all) the path degenerates to the file stem. Declared in
//ModuleRegistry.h (the prelude resolution shares it for the
//project-source dedup).
std::string DeriveModulePath(const std::filesystem::path &filePath,
	const std::string &projectDir)
{
	std::string modulePath;
	if (!projectDir.empty())
	{
		std::error_code fsError;
		const std::filesystem::path projectRoot =
			std::filesystem::path(projectDir).lexically_normal();
		const std::filesystem::path relativePath = std::filesystem::relative(
			filePath, projectRoot, fsError);
		if (!fsError && !relativePath.empty() && !EscapesBaseDir(relativePath))
			modulePath = DotifyModulePath(relativePath);
	}
	if (modulePath.empty())
		modulePath = filePath.stem().string();
	return modulePath;
}

std::string ModuleNotFoundText(const std::string& moduleName,
	const std::vector<std::string>& unreadablePackages)
{
	std::string text = "Module '" + moduleName +
		"' not found. Check the project Sources list or -I import "
		"path.";
	for (const std::string& package : unreadablePackages)
		text += "\nNote: package '" + package + "' could not be opened.";
	return text;
}

//RegisterUnit's validation half: the two module-path gates, in
//rejection order — dotted stem shape, duplicate package. True =
//rejected (the error is in outErrors).
bool ModuleRegistry::RejectsModulePath(const std::string& stem,
	const std::string& sourceFile, const std::string& modulePath,
	std::vector<std::string>& outErrors) const
{
	//A stem containing a dot ("my.lib.n") would register as module path
	//"my.lib" while DirectoryOf reports "my" — the same-directory set and
	//the `import my.*;` wildcard surface would both silently mis-include
	//it. Dots in a module name mean directories, so the stem must be a
	//single identifier; reject the shape instead of mis-registering it.
	if (stem.find('.') != std::string::npos)
	{
		outErrors.push_back("Source file name '" + stem +
			"' contains a dot before the '.n' extension. Rename the file:"
			" a dot in a module name stands for a directory.");
		return true;
	}
	//Duplicate-package rule: two units resolving to the same dotted
	//package in one build is an error naming BOTH source paths —
	//first-wins would silently bind the import to whichever root the
	//search hit first. Standard library units inline when imported, so a
	//user package named like one (io, thread, ...) collides the moment
	//the program imports that name.
	for (const ModuleEntry& existing : m_modules)
	{
		if (existing.path == modulePath)
		{
			outErrors.push_back("Duplicate package '" + modulePath
				+ "': '" + existing.sourceFile + "' and '" + sourceFile
				+ "'.");
			return true;
		}
	}
	return false;
}

bool ModuleRegistry::RegisterUnit(uint32_t moduleIndex,
	const TranslationUnit& tu, const std::string& packageRoot,
	std::vector<std::string>& outErrors, bool isLibrary)
{
	//Registration order is the module index space shared with
	//AddExternalModule; a drift here would silently mis-own symbols.
	NLANG_ASSERT(moduleIndex == m_modules.size());

	const std::filesystem::path filePath =
		std::filesystem::path(tu.FilePath()).lexically_normal();
	const std::string modulePath = DeriveModulePath(filePath, packageRoot);
	if (RejectsModulePath(filePath.stem().string(), filePath.string(),
			modulePath, outErrors))
		return false;

	ModuleEntry entry;
	entry.path = std::move(modulePath);
	entry.sourceFile = filePath.string();
	entry.isLibrary = isLibrary;
	//v0.13.13b D-1: record the hidden module holder class (the CompileUnit
	//action creates it only when the file declares module variables). The
	//resolution arms read module variables through HolderFor instead of
	//walking the merged tree per lookup.
	if (SnNamespace *pRoot = tu.Root())
	{
		for (auto &member : pRoot->Members())
		{
			if (member.Kind() == NK_ClassDecl
				&& member.ContainFlags(NF_ModuleHolder))
			{
				entry.pHolder = static_cast<SnClassDecl*>(&member);
				break;
			}
		}
	}
	m_modules.push_back(std::move(entry));
	return true;
}

void ModuleRegistry::Reset()
{
	m_modules.clear();
	m_ownerOf.clear();
	m_externalStubs.clear();
	//The per-build registries drop with the tables for the same reason
	//the owner tags do: their entries are keyed by pointers into the
	//previous run's syntax tree, which RegisterUnits' caller has
	//already destroyed. Replacement (not clear-in-place) so the old
	//registry's destructor frees its created nodes with it.
	m_upDeclaredGenerics = std::make_unique<GenericInstanceRegistry>();
	m_upSyntheticBuiltins = std::make_unique<SyntheticBuiltinRegistry>();
}

//The path is carried by no other entry (ModuleFunctions and
//FindModuleType return the first entry matching a path): discovery
//queues a module path once, and never for a name a compiled-in unit
//carries.
uint32_t ModuleRegistry::AddExternalModule(const std::string& name)
{
	NLANG_ASSERT(!IsKnownModule(name));
	ModuleEntry entry;
	entry.path = name;
	entry.isExternal = true;
	m_modules.push_back(std::move(entry));
	return static_cast<uint32_t>(m_modules.size() - 1);
}

const std::string& ModuleRegistry::ModulePathOf(uint32_t moduleIndex) const
{
	static const std::string s_Empty;
	return moduleIndex < m_modules.size()
		? m_modules[moduleIndex].path : s_Empty;
}

std::string ModuleRegistry::DirectoryOf(uint32_t moduleIndex) const
{
	if (moduleIndex >= m_modules.size())
		return std::string();
	const ModuleEntry& entry = m_modules[moduleIndex];
	if (entry.isExternal)
		return EXTERNAL_DIR_SENTINEL;
	//No '.' means a root file: its directory part is empty.
	const size_t lastDot = entry.path.find_last_of('.');
	return lastDot == std::string::npos
		? std::string() : entry.path.substr(0, lastDot);
}

bool ModuleRegistry::IsExternal(uint32_t moduleIndex) const
{
	return moduleIndex < m_modules.size()
		&& m_modules[moduleIndex].isExternal;
}

bool ModuleRegistry::IsLibraryModule(uint32_t moduleIndex) const
{
	return moduleIndex < m_modules.size()
		&& m_modules[moduleIndex].isLibrary;
}

bool ModuleRegistry::IsProjectModule(const std::string& dottedPath) const
{
	for (const ModuleEntry& entry : m_modules)
	{
		//Inline library TUs are not project modules: they are reached only
		//through an explicit import, never same-directory/wildcard.
		if (!entry.isExternal && !entry.isLibrary
			&& entry.path == dottedPath)
			return true;
	}
	return false;
}

bool ModuleRegistry::IsPreludeModule(uint32_t moduleIndex) const
{
	//Any reserved prelude package path ("lang", "containers"). The size
	//guard rules out NO_OWNER with it (0xFFFFFFFF >= size).
	return moduleIndex < m_modules.size()
		&& IsPreludePackageName(m_modules[moduleIndex].path);
}

bool ModuleRegistry::IsCompiledInModule(const std::string& dottedPath) const
{
	//Project modules and inline library TUs alike (no isExternal, no
	//isLibrary filter) — the unified compiled-in surface.
	for (const ModuleEntry& entry : m_modules)
	{
		if (!entry.isExternal && entry.path == dottedPath)
			return true;
	}
	return false;
}

//Import gate construction — ApplyWildcardImport, ApplyNonWildcardImport,
//ApplyImportSpec, BuildGate — lives in ModuleRegistryGate.cpp.

bool ModuleRegistry::IsModuleImported(uint32_t moduleIndex,
	const std::string& dottedPath) const
{
	//NO_OWNER context never passes a gate (no m_modules[NO_OWNER]).
	if (moduleIndex >= m_modules.size())
		return false;
	const ImportGate& gate = m_modules[moduleIndex].gate;
	if (ContainsValue(gate.exact, dottedPath))
		return true;
	for (const std::string& prefix : gate.wildcards)
	{
		if (dottedPath.rfind(prefix, 0) == 0)
			return true;
	}
	return false;
}

//v0.12.7 name-resolution design V1: the bare-pool admission half of the
//import gate — the owner module is in the importer's EXACT list (the
//same-directory auto-adds D7 and the explicit imports alike). Wildcards
//are deliberately not consulted: a wildcard admits qualified paths only,
//never unqualified names.
bool ModuleRegistry::IsExactImportedBy(uint32_t importer,
	uint32_t owner) const
{
	if (importer >= m_modules.size() || owner >= m_modules.size())
		return false;
	return ContainsValue(m_modules[importer].gate.exact,
		m_modules[owner].path);
}

bool ModuleRegistry::IsKnownModule(const std::string& dottedPath) const
{
	for (const ModuleEntry& entry : m_modules)
	{
		if (entry.path == dottedPath)
			return true;
	}
	return false;
}

void ModuleRegistry::SetExternalStubs(uint32_t moduleIndex,
	std::vector<SnFunction*> stubs)
{
	//Stubs can only belong to an external entry — same defensive
	//contract as BuildGate's moduleIndex preconditions.
	NLANG_ASSERT(moduleIndex < m_modules.size()
		&& m_modules[moduleIndex].isExternal);
	m_externalStubs[moduleIndex] = std::move(stubs);
}

std::vector<SnFunction*> ModuleRegistry::CompiledInFunctions(
	uint32_t moduleIndex, const std::string& calleeName) const
{
	std::vector<SnFunction*> owned;
	SnNamespace* pRoot = TheAST().Root();
	if (pRoot == nullptr)
		return owned;
	//Library units and project modules are the same kind of unit now:
	//every member sits on root and carries its owner tag, so the
	//`namespace <path>` container lookup is gone. Identity = PackageOf.
	auto range = pRoot->Members().NameDict().equal_range(calleeName);
	for (auto iField = range.first; iField != range.second; ++iField)
	{
		SnField& member = *iField->second;
		if (member.Kind() == NK_Function && OwnerOf(member) == moduleIndex)
			owned.push_back(static_cast<SnFunction*>(&member));
	}
	return owned;
}

std::vector<SnFunction*> ModuleRegistry::ModuleFunctions(
	const std::string& path, const std::string& calleeName) const
{
	//First path hit returns — a registered path belongs to exactly one
	//entry (compiled in or external; AddExternalModule asserts it): the
	//artifact discovery never queues a name a compiled-in unit carries
	//(don't "fix" this into a full scan).
	for (uint32_t i = 0; i < m_modules.size(); ++i)
	{
		if (m_modules[i].path != path)
			continue;
		if (m_modules[i].isExternal)
		{
			//Same-name subset of the module's stub table (all overloads).
			const auto iFound = m_externalStubs.find(i);
			if (iFound == m_externalStubs.end())
				return std::vector<SnFunction*>{};
			std::vector<SnFunction*> matching;
			for (SnFunction* pStub : iFound->second)
				if (pStub->Name() == calleeName)
					matching.push_back(pStub);
			return matching;
		}
		return CompiledInFunctions(i, calleeName);
	}
	return std::vector<SnFunction*>{};
}

namespace {

//The source-level declarations a `path.Type` reference can bind.
bool IsBindableTypeDecl(const SnField& member)
{
	switch (member.Kind())
	{
	case NK_ClassDecl:
	case NK_StructDecl:
	case NK_EnumDecl:
	case NK_InterfaceDecl:
		return true;
	default:
		return false;
	}
}

} //namespace

SnField* ModuleRegistry::FindModuleType(const std::string& path,
	const std::string& typeName) const
{
	//Find the registered unit for path — project, inline library, or
	//external unit. External entries own the type stubs created by
	//CompiledModuleNodeBuilder and tagged in RegisterExternalStubs, so
	//the same owner-filtered scan serves all three: `path.Type` binds
	//the declaration that unit owns, never a same-name type another
	//unit merged into the same container.
	for (uint32_t i = 0; i < m_modules.size(); ++i)
	{
		if (m_modules[i].path != path)
			continue;

		//Every member sits on root (phase 5 removed the shell syntax); the
		//unit's identity is the owner tag, not any container.
		SnNamespace* pRoot = TheAST().Root();
		if (pRoot == nullptr)
			return nullptr;

		//Owner-filtered scan, like the function side.
		auto range = pRoot->Members().NameDict().equal_range(typeName);
		for (auto iField = range.first; iField != range.second; ++iField)
			if (IsBindableTypeDecl(*iField->second)
				&& OwnerOf(*iField->second) == i)
				return iField->second;
	}
	return nullptr;
}

void ModuleRegistry::TagOwner(SnField& member, uint32_t moduleIndex)
{
	m_ownerOf[&member] = moduleIndex;
}

void ModuleRegistry::EraseOwner(SnField& member)
{
	m_ownerOf.erase(&member);
}

uint32_t ModuleRegistry::OwnerOf(const SnField& member) const
{
	const auto iFound = m_ownerOf.find(&member);
	return iFound == m_ownerOf.end() ? NO_OWNER : iFound->second;
}

uint32_t ModuleRegistry::OwnerOfContext(const SyntaxNode& context) const
{
	for (const SyntaxNode* pNode = &context; pNode != nullptr;
		pNode = pNode->Parent())
	{
		//Only SnField ancestors (functions / namespaces / classes) can
		//carry an owner tag; other chain nodes just don't match.
		const SnField* pField = dynamic_cast<const SnField*>(pNode);
		if (pField != nullptr)
		{
			const auto iFound = m_ownerOf.find(pField);
			if (iFound != m_ownerOf.end())
				return iFound->second;
		}
	}
	return NO_OWNER;
}

//See the header declaration. The holder arm is the 0.13.13b shape: a
//module variable's Parent() is the hidden $mod_ holder class, so a bare
//Kind() test would classify every module variable as a class member and
//keep it out of the tier verdicts (D-2's cross-package protected
//explanation and the same-package relaxation both silently missed
//module variables). The NF_ModuleHolder flag answers for compiled-in
//holders (parser-set, nlang.tab) and stub-rebuild holders
//(CompiledModuleNodeBuilder) alike.
bool ModuleRegistry::IsNamespaceLevelMember(const SnField& member) const
{
	const SyntaxNode* pParent = member.Parent();
	if (pParent == nullptr)
		return true;                       //detached stub (R10-1)
	if (pParent->Kind() == NK_Namespace)
		return true;                       //includes the root namespace
	return pParent->Kind() == NK_ClassDecl
		&& pParent->ContainFlags(NF_ModuleHolder);
}

//0.13.8 item 5 (Task 4): see the declaration. The shape test is
//IsNamespaceLevelMember; class-body members fail it and keep the
//geometric rules.
bool ModuleRegistry::ForeignNamespaceAccessDenied(const SnField& member,
	uint32_t accessorModule) const
{
	const uint32_t owner = OwnerOf(member);
	if (owner == NO_OWNER || owner == accessorModule)
		return false;
	if (!IsNamespaceLevelMember(member))
		return false;   //class-body member: the geometric rules decide
	//Protected's package rule (spec D5.2, realized by spec D-2): an
	//accessor whose module shares the owner's package — the first full
	//segment of the dotted path — is admitted; every other foreign
	//accessor is denied. Private stays owner-only, public crosses module
	//borders as before. FA_Default never reaches this verdict: source
	//nodes resolve it to FA_Public on wiring and stub rows carry a
	//spelled level (ModuleLoader's corrupt-byte checks), so the levels
	//here are exactly {private, protected, public}.
	const FieldAccessType access = member.AccessType();
	if (access == FA_Public)
		return false;
	if (access == FA_Protected
		&& SamePackage(owner, accessorModule))
		return false;   //D-2: top-level protected admits same-package siblings
	return true;
}

//See the declaration. Deliberately narrower than ForeignNamespaceAccess-
//Denied: this answers only the shape question (namespace level by
//IsNamespaceLevelMember, foreign owner) that says the module tier is the
//whole rule; the access level was already cleared by the denial test, so
//the levels needing no extra test here are exactly the admitted ones.
//Class-body members and own-module/ownerless members answer false so
//their geometric AllowAccess rules keep deciding — spec D-2 moved only
//the namespace-level verdict to the tier. Module variables reach the
//tier through the holder arm of the shape test (M5 of the D-2 brief):
//they are top-level declarations, and a hidden storage class must not
//hide them from the package rule.
bool ModuleRegistry::ForeignNamespaceTierAdmits(const SnField& member,
	uint32_t accessorModule) const
{
	const uint32_t owner = OwnerOf(member);
	if (owner == NO_OWNER || owner == accessorModule)
		return false;
	return IsNamespaceLevelMember(member);
}

bool ModuleRegistry::SamePackage(uint32_t left, uint32_t right) const
{
	//ModulePathOf hands "" for NO_OWNER and stale indexes alike, so the
	//empty-path rule in SamePackagePaths carries the registry's
	//NO_OWNER-never-passes doctrine without a caller-side guard.
	return SamePackagePaths(ModulePathOf(left), ModulePathOf(right));
}

bool ModuleRegistry::SamePackagePaths(const std::string& left,
	const std::string& right)
{
	//Compare each path's first full segment, never a string prefix:
	//find the first dot (npos compares the whole path) and match the
	//two segments. An empty path names no package, so it matches
	//nothing — callers resolve real module paths on both sides.
	if (left.empty() || right.empty())
		return false;
	const size_t leftEnd = left.find('.');
	const size_t rightEnd = right.find('.');
	return left.compare(0, leftEnd, right, 0, rightEnd) == 0;
}

std::string ModuleRegistry::PackageOf(const SnField& member) const
{
	//The unit's dotted path is the package name; an untagged member
	//(built-in type, synthetic generic instantiation) has no package.
	//Deliberately NOT derived from the AST namespace chain: the container
	//exists only where a library file literally writes `namespace <path>`,
	//so the chain cannot express a path-derived package for project units.
	const uint32_t owner = OwnerOf(member);
	if (owner == NO_OWNER || owner >= m_modules.size())
		return std::string();
	return m_modules[owner].path;
}

std::string ModuleRegistry::QualifiedName(const SnField& member) const
{
	const std::string pkg = PackageOf(member);
	if (pkg.empty())
		return member.Name();
	return pkg + "." + member.Name();
}

} //namespace nlang
