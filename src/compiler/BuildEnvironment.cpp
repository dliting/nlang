/*-----------------------------------------------------------------------------
	nlang/compiler/BuildEnvironment.cpp
	This file define the implementation of a compile environment for nlang.
-----------------------------------------------------------------------------*/

#include "BuildEnvironment.h"
#include "SnArrayTypeToken.h"
#include "ScriptLocation.h"
#include "SnExtraTypes.h"
#include "builder/ModuleRegistry.h"
#include "ModuleBuilderImports.h"
#include "codegen/VmBackend.h"   //complete type for ~unique_ptr<VmBackend>
#include <nlang/langservice/SymbolIndex.h>
#include <algorithm>
#include <cassert>
#include <cstdarg>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#ifdef NLANG_ENABLE_LLVM
#include <llvm/IR/Module.h>
#include <llvm/IR/LLVMContext.h>
#include <nlang/runtime/StackDump.h>
#endif

namespace nlang
{

BuildEnvironment::BuildEnvironment(const BuildParams& params,
	CompileLogger& logger):
	m_Params(params), m_Logger(logger), m_pCurrModule(nullptr),
	m_upRegistry(std::make_unique<ModuleRegistry>()),
	m_upLibraryIndex(std::make_unique<langservice::SymbolIndex>())
{
	ClearFlags();
	if (!m_Params.m_sStdLibDir.empty())
		m_upLibraryIndex->LoadLibraryDir(m_Params.m_sStdLibDir);
}

BuildEnvironment::~BuildEnvironment()
{
	// m_upBackend is now unique_ptr - auto-deleted
	// v0.16.27: the LLVM meta module (flag-gated) is unique_ptr too —
	// released with the member; the hand delete is gone.
}

void BuildEnvironment::Backend(VmBackend* p)
{
	m_upBackend.reset(p);
}

ModuleRegistry& BuildEnvironment::Registry()
{
	return *m_upRegistry;
}

const ModuleRegistry& BuildEnvironment::Registry() const
{
	return *m_upRegistry;
}

langservice::SymbolIndex& BuildEnvironment::LibraryIndex()
{
	return *m_upLibraryIndex;
}

//Definitions of the seam declarations in ModuleBuilderImports.h. They
//live here, not in the import TUs, so referencing them pulls no builder
//machinery: a consumer linking only the environment (the langservice
//tests, IDE indexer) stays linkable without the loader libraries, and
//BuildEnvironment::HasLibrarySource shares the discovery rule by calling
//the same functions the import walk uses.

//Effective library search directories: explicit/configured import dirs
//first, then the stdlib dir, so the standard library is discoverable even
//when a direct BuildParams caller did not list it (the tool layer normally
//prepends it through BuildLibrarySearchPath).
std::vector<std::string> EffectiveLibraryDirs(const BuildParams &params)
{
	std::vector<std::string> dirs;
	dirs.assign(params.m_ImportDirs.begin(), params.m_ImportDirs.end());
	if (!params.m_sStdLibDir.empty()
		&& std::find(dirs.begin(), dirs.end(), params.m_sStdLibDir)
			== dirs.end())
		dirs.push_back(params.m_sStdLibDir);
	return dirs;
}

//Every (file, root) match across the effective library dirs: the
//duplicate-package diagnosis must see the second root too, so the scan
//does not stop at the first hit.
std::vector<std::pair<std::string, std::string>>
FindLibrarySourceMatches(const BuildParams &params,
	const std::string& dottedName)
{
	std::string rel = dottedName;
	std::replace(rel.begin(), rel.end(), '.', '/');
	std::vector<std::pair<std::string, std::string>> matches;
	for (const auto &dir : EffectiveLibraryDirs(params))
	{
		const std::string path = dir + "/" + rel + ".n";
		std::ifstream test(path, std::ios::binary);
		if (test.good())
			matches.push_back({ path, dir });
	}
	return matches;
}

bool BuildEnvironment::IsLibraryPackage(const std::string& name) const
{
	return m_upLibraryIndex && m_upLibraryIndex->HasPackage(name);
}

bool BuildEnvironment::HasLibrarySource(const std::string& name) const
{
	const auto iFound = m_LibrarySourceProbes.find(name);
	if (iFound != m_LibrarySourceProbes.end())
		return iFound->second;
	//Existence only: the resolver asks knowability per chain segment, so
	//a legal deep chain (web.form.body.Form.post) probes each prefix once per
	//build instead of once per use.
	const bool present =
		!FindLibrarySourceMatches(m_Params, name).empty();
	m_LibrarySourceProbes.emplace(name, present);
	return present;
}

//Knowability through the installed probe - a consumer that ran no
//import pipeline holds no pair, so nothing is known.
bool BuildEnvironment::ArtifactKnowability(
	const std::string& name) const
{
	if (!m_spArtifactPackages || !m_fnArtifactKnowability)
		return false;
	return m_fnArtifactKnowability(*this, *m_spArtifactPackages, name);
}

void BuildEnvironment::LoadLibrarySource(const std::string& path,
	const std::string& packageRoot)
{
	//The package is the path relative to the matched root — the same rule
	//LoadLibraryDir applies — not the root itself: a lazily inlined
	//third-party source must index under the package name its consumers
	//spell (vendor/graphics.n under R is "vendor.graphics").
	m_upLibraryIndex->LoadFileOnce(path,
		langservice::SymbolIndex::PackageUnderRoot(path, packageRoot));
}

namespace {

//True when the declaration table's own rows spell tableKey with an access a
//consumer can actually use. Every declaration table starts with the unit's
//own rows and ends with the cross-unit placeholder slots codegen pushed
//(CompiledModule's layout: one import list per table), so the own range is
//the size minus that table's import count. keyOf spells one row's key and
//accessOf reads that row's access byte, which lets the five declaration
//tables share this one walk.
//
//The reachability rule is the accessor's own (spec D-2): FA_Public always
//passes, and FA_Protected passes only when candidatePath — the declaring
//module — shares its package with accessorPath (ModuleRegistry::
//SamePackagePaths, the first-full-segment rule); private stays owner-only.
//This mirrors ModuleRegistry::ForeignNamespaceAccessDenied exactly, so the
//note never advises a spelling the accessor's tier refuses. A row never
//spells FA_Default either: the producer writes the access the parser
//already promoted (SnField::OnAddedToParent turns a missing clause into
//FA_Public at namespace level), and the loader refuses a FA_Default byte,
//so the byte on the wire is one of the three spelled levels.
template <typename Row, typename KeyOf, typename AccessOf>
bool OwnRangePubliclyDeclares(const std::vector<Row> &rows,
	size_t importCount, const std::string &tableKey,
	const std::string &accessorPath, const std::string &candidatePath,
	KeyOf keyOf, AccessOf accessOf)
{
	const size_t own = rows.size() > importCount
		? rows.size() - importCount : rows.size();
	for (size_t i = 0; i < own; ++i)
	{
		if (tableKey != keyOf(rows[i]))
			continue;
		const FieldAccessType access =
			static_cast<FieldAccessType>(accessOf(rows[i], i));
		if (access == FA_Public)
			return true;
		if (access == FA_Protected
			&& ModuleRegistry::SamePackagePaths(accessorPath,
				candidatePath))
			return true;
	}
	return false;
}

//True when image declares tableKey as one of its module's own top-level
//members *and* that member is publicly reachable, so the note never advises a
//spelling the consumer could not use even after adding the import (see
//OwnRangePubliclyDeclares for the reachability rule). tableKey is the
//module-qualified spelling - the candidate's
//module path, a dot, the member name - because that is the key an own row
//carries. The two spellings that key bare cannot be admitted here: the
//prelude's top-level members ride every image, so a bare match would name
//a sub-module that declares nothing of that name. The same rule costs a
//generic class in an artifact sub-module its hint (its row keys the bare
//name as well), which leaves that miss with the wording it had before the
//package split. Methods key bare too - they belong to their class, not to
//the module - and a foreign row in a table carries its producer's own
//module prefix, so neither can answer for the candidate either. The enum
//access byte lives in its own parallel table, and a row without one
//predates that table: an unspelled access at namespace level means
//public, exactly as the consumer's stub rebuild reads it
//(CompiledModuleNodeBuilder's enum arm). Interfaces are the one table
//with no import list: a foreign interface's row is a contentless
//placeholder keyed with its producer's qualified name
//(VmBackend::RegisterForeignInterfacePlaceholders), so that key can
//never equal a candidate's "<candidate>.<member>" tableKey, own rows
//precede the placeholders in table order, and an own interface's row
//carries the access the producer declared
//(VmBackend::RegisterInterfaceRows). Do NOT pin this protection on the
//access byte: a placeholder row carries FA_Public on the wire (the
//loader refuses FA_Default bytes outright).
bool ImageDeclaresMember(const CompiledModule &image,
	const std::string &tableKey, const std::string &accessorPath,
	const std::string &candidatePath)
{
	return OwnRangePubliclyDeclares(image.functions,
			image.functionImports.size(), tableKey,
			accessorPath, candidatePath,
			[](const CompiledFunction &fn) -> const std::string &
			{ return fn.name; },
			[&image](const CompiledFunction &, size_t i)
			{ return image.functions[i].access; })
		|| OwnRangePubliclyDeclares(image.classes,
			image.classImports.size(), tableKey,
			accessorPath, candidatePath,
			[](const CompiledClass &cls) -> const std::string &
			{ return cls.name; },
			[&image](const CompiledClass &, size_t i)
			{ return image.classes[i].access; })
		|| OwnRangePubliclyDeclares(image.structs,
			image.structImports.size(), tableKey,
			accessorPath, candidatePath,
			[](const CompiledStruct &st) -> const std::string &
			{ return st.name; },
			[&image](const CompiledStruct &, size_t i)
			{ return image.structs[i].access; })
		|| OwnRangePubliclyDeclares(image.enumKeys,
			image.enumImports.size(), tableKey,
			accessorPath, candidatePath,
			[](const std::string &key) -> const std::string &
			{ return key; },
			[&image](const std::string &, size_t i)
			{ return i < image.enumAccess.size()
				? image.enumAccess[i]
				: static_cast<uint8_t>(FA_Public); })
		|| OwnRangePubliclyDeclares(image.interfaces, 0, tableKey,
			accessorPath, candidatePath,
			[](const CompiledInterface &iface) -> const std::string &
			{ return iface.name; },
			[&image](const CompiledInterface &, size_t i)
			{ return image.interfaces[i].access; });
}

//The source arm of the reverse lookup below: the disk subtree walk - the
//wildcard union's own source arm, so discovery and the note cannot disagree
//about what a package holds. Each candidate's declaration file is parsed
//into a scratch index instead of the build's library index: loading it
//there would make the unimported module knowable to this build's later
//passes and turn a diagnostic into an order-dependent fact. That index's
//symbol face covers function headers and type declaration headers alike
//(the scanner records both kinds), so a package that exists only as
//sources gets the same hints as the packaged form.
std::set<std::string> ProbeLibrarySubtree(const BuildParams &params,
	const std::string &packagePath, const std::string &memberName,
	const std::string &accessorPath)
{
	std::set<std::string> hits;
	langservice::SymbolIndex scratch;
	for (const std::string &candidate
		: SubtreeUnitModulePaths(params, packagePath))
	{
		if (hits.count(candidate) > 0)
			continue;
		for (const auto &match : FindLibrarySourceMatches(params, candidate))
		{
			//The candidate path already is the file's package relative to
			//the root it was found under - the rule LoadLibrarySource
			//applies - so the scratch entry answers Resolve(candidate, …).
			scratch.LoadFileOnce(match.first, candidate);
			//The whole package face rather than Resolve's first symbol: one
			//name can be spelled by an overload set or by a function and a
			//type sharing it, and the candidate answers as soon as any of
			//those declarations is usable by this accessor (the artifact
			//arm applies the same tier rule to its rows).
			for (const langservice::SymbolInfo *pSym
				: scratch.CompletePackage(candidate))
			{
				if (pSym->name != memberName)
					continue;
				if (pSym->access == langservice::DeclAccess::Public
					|| (pSym->access == langservice::DeclAccess::Protected
						&& ModuleRegistry::SamePackagePaths(
							accessorPath, candidate)))
				{
					hits.insert(candidate);
					break;
				}
			}
			if (hits.count(candidate) > 0)
				break;
		}
	}
	return hits;
}

//The artifact arm of the reverse lookup below: the package member tables -
//the wildcard union's own artifact arm. A member table lists module paths,
//not the members those modules declare, so each candidate's unit image is
//read to reach its declaration tables. FindArtifactUnit memoizes its
//answers in the build's cache, which is sound here: discovery looked every
//import name up before any expression resolved, so the only entries this
//probe can add name modules no TU imports and nothing else reads their
//verdict for. A refused artifact's error text stays unreported - the import
//path that would have reported it already ran. knownHits are the candidates
//the source arm already answered, whose image needs no read.
std::set<std::string> ProbeMemberTableSubtree(const BuildParams &params,
	ArtifactPackageCache &cache, const std::string &packagePath,
	const std::string &memberName, const std::set<std::string> &knownHits,
	const std::string &accessorPath)
{
	std::set<std::string> hits;
	for (const std::string &candidate
		: CollectPackageMemberUnion(params, cache, packagePath))
	{
		//This union does include the package root, whose own members the
		//miss already ruled out, and it is deduped by construction, so no
		//candidate is met twice here.
		if (candidate == packagePath || knownHits.count(candidate) > 0)
			continue;
		//Bound by reference: the image is the unit's whole set of
		//declaration tables, and only their keys are read.
		const ArtifactUnit &unit =
			FindArtifactUnit(params, cache, candidate);
		if (unit.found
			&& ImageDeclaresMember(unit.image,
				candidate + "." + memberName, accessorPath, candidate))
		{
			hits.insert(candidate);
		}
	}
	return hits;
}

} //namespace

//Seam declaration in BuildEnvironment.h. The reverse lookup behind the
//qualified-member-miss note: forward resolution knows the package and
//knows the member is missing from it, and only the search path's own
//catalogue can say which sub-module would have admitted it.
std::vector<std::string> BuildEnvironment::SubModulesDeclaringMember(
	const std::string &packagePath, const std::string &memberName,
	uint32_t accessorModule) const
{
	//The accessor's module path, resolved once for both arms: NO_OWNER (a
	//script TU outside the module grid) spells the empty path, which
	//SamePackagePaths refuses against every candidate, so an unowned
	//consumer keeps the public-only candidate face.
	const std::string accessorPath =
		accessorModule != ModuleRegistry::NO_OWNER
			? m_upRegistry->ModulePathOf(accessorModule)
			: std::string();
	//A set is the answer's shape: both arms enumerate the same candidates
	//when a package exists in both forms (the standard library ships as
	//sources and as stdlib.npkg), the note must list its candidates in
	//lexicographic module-path order rather than in the order the search
	//path happened to offer them, and the answer has to be deduped before
	//the singular/plural wording is chosen.
	std::set<std::string> hits =
		ProbeLibrarySubtree(m_Params, packagePath, memberName, accessorPath);
	if (const auto &spCache = ArtifactPackages())
	{
		const std::set<std::string> artifactHits = ProbeMemberTableSubtree(
			m_Params, *spCache, packagePath, memberName, hits, accessorPath);
		hits.insert(artifactHits.begin(), artifactHits.end());
	}
	return { hits.begin(), hits.end() };
}

SnArrayTypeToken* BuildEnvironment::InternArrayTypeToken(SnField *pElemType,
	uint8_t rank)
{
	NLANG_ASSERT(pElemType);
	auto key = std::make_pair(pElemType, rank);
	auto iFound = m_InternedArrayTokens.find(key);
	if (iFound != m_InternedArrayTokens.end())
		return iFound->second.get();
	//First use creates the token, later lookups share it — the pointer
	//stays a stable type identity. Direct new (not make_unique): the
	//token constructor is private and friendship does not extend into
	//make_unique's instantiation.
	std::unique_ptr<SnArrayTypeToken> upToken(
		new SnArrayTypeToken(pElemType, ScriptLocation(), rank));
	auto *pToken = upToken.get();
	m_InternedArrayTokens.emplace(key, std::move(upToken));
	return pToken;
}

void BuildEnvironment::Log(CompileLogLevel level, const char* szFormat, ...)
{
	va_list ap;
	va_start(ap, szFormat);
	m_Logger.VLog(level, nullptr, szFormat, ap);
	va_end(ap);
}

void BuildEnvironment::Log(CompileLogLevel level, const ISourceLocation* pLoc,
	const char* szFormat, ...)
{
	va_list ap;
	va_start(ap, szFormat);
	m_Logger.VLog(level, pLoc, szFormat, ap);
	va_end(ap);
}

void BuildEnvironment::VLog(CompileLogLevel level, const ISourceLocation& loc,
	const char* szFormat, va_list& ap)
{
	m_Logger.VLog(level, &loc, szFormat, ap);
}

void BuildEnvironment::LogReportedClassLevelDiag(const void* pDiagKey,
	uintptr_t siteTag, CompileLogLevel level, const ISourceLocation* pLoc,
	const char* szFormat, va_list& ap)
{
	//First report for this (node, site) wins; the re-walk's repeat is
	//dropped while distinct diagnostics about the same node (the
	//generic miss and its package hint) each keep their slot.
	if (!m_ReportedClassLevelDiagKeys.insert({pDiagKey, siteTag}).second)
		return;
	m_Logger.VLog(level, pLoc, szFormat, ap);
}

void BuildEnvironment::LogClassLevelDiag(const void* pDiagKey,
	CompileLogLevel level, const ISourceLocation* pLoc,
	const char* szFormat, ...)
{
	va_list ap;
	va_start(ap, szFormat);
	LogReportedClassLevelDiag(pDiagKey, uintptr_t(0), level, pLoc,
		szFormat, ap);
	va_end(ap);
}

void BuildEnvironment::LogClassLevelDiag(const void* pDiagKey,
	uintptr_t siteTag, CompileLogLevel level, const ISourceLocation* pLoc,
	const char* szFormat, ...)
{
	va_list ap;
	va_start(ap, szFormat);
	LogReportedClassLevelDiag(pDiagKey, siteTag, level, pLoc, szFormat, ap);
	va_end(ap);
}

void BuildEnvironment::CurrModule(Module &module)
{
	m_pCurrModule = &module;
#ifdef NLANG_ENABLE_LLVM
	auto sName = m_pCurrModule->Name().ToString();
	//v0.16.27: the unique_ptr assignment releases a prior module —
	//repeated CurrModule calls used to overwrite the only owner and leak.
	m_upCurrMetaModule = std::make_unique<llvm::Module>(sName, MetaContext());
#endif
}

#ifdef NLANG_ENABLE_LLVM
llvm::LLVMContext & BuildEnvironment::MetaContext()
{
	static llvm::LLVMContext s_Context;
	return s_Context;
}
#endif

} //namespace nlang
