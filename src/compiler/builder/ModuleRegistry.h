/*---
ModuleRegistry.h - compile-time module registry of the NLang compiler.

Maps every translation unit to its dotted module path, tracks which
module owns each merged top-level symbol, and holds each unit's import
gate (module import visibility plan, spec §6).
---*/
#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <cstdint>
#ifndef Q_MOC_RUN
#include <filesystem>
#endif
#include <memory>
#include "SyntaxNode.h"
#include "GenericInstanceRegistry.h"
#include "SyntheticBuiltinRegistry.h"

namespace nlang
{

class SnField;
class SnFunction;
class SnClassDecl;
class TranslationUnit;
class SyntaxTree;
class SnNamespace;
struct ImportSpec;

//Predicate deciding whether a single-segment name is a known library
//namespace (standard library OR a discovered third-party namespace).
//Injected by ModuleBuilder so the registry stays independent of the
//langservice symbol index (dependency inversion).
using LibraryNamespacePredicate =
	std::function<bool(const std::string&)>;

//Spec §7 module-not-found wording — one text for every reporter of an
//import name nothing answers for: the gate resolver (BuildGate) and the
//artifact discovery (ModuleBuilder's import pipeline). A package on the
//search path that failed to open is a likely reason a name has no home,
//so each unreadable package joins the report as a Note line (the
//run-time closure walk's NoteTargetNotFound carries the same list).
std::string ModuleNotFoundText(const std::string& moduleName,
	const std::vector<std::string>& unreadablePackages);

//Module path = the source path made relative to the project root and
//dotted ("utils/helper.n" -> "utils.helper"). Outside the root (or no
//root at all) the path degenerates to the file stem. Shared by unit
//registration and the prelude resolution's project-source dedup.
std::string DeriveModulePath(const std::filesystem::path& filePath,
	const std::string& projectDir);

/*
Compile-time module registry (spec §6): maps every translation unit
to its dotted module path (relative to BuildParams::m_sProjectDir),
tracks which module owns each merged top-level symbol (side table —
NF_ flag bits are fully allocated), and holds each unit's import gate
(exact paths + wildcard prefixes + same-directory
auto-inclusion). External units — the images a unit file or a package
member on the search path carries — join the registry with
isExternal=true (they own their stubs and never share a directory with
a TU). VM/bytecode are untouched: everything here is resolution-time
only.
*/
class ModuleRegistry
{
public:
	//Sentinel owner index: "no module owns this symbol / context".
	//Ownerless nodes are judged per side, so that policy stays outside
	//ShareBarePool: the duplicate check treats an ownerless candidate as
	//a shared-pool member — it shares every pool, so the legacy
	//name-equality conflict stays (DuplicateFieldChecker::SameBarePool)
	//— while IsBareVisible treats an ownerless context as defensively
	//invisible (it never passes the bare filter).
	static constexpr uint32_t NO_OWNER = 0xFFFFFFFFu;

	//v0.13.13b D-1: name prefix of the hidden module holder class
	//(nlang.y creates "$mod_<N>"). The prefix is the only cross-module
	//identification surface for the holder: NF_ModuleHolder does not
	//cross the NCU wire, so the external stub rebuild re-derives the
	//flag from it (CompiledModuleNodeBuilder).
	static constexpr const char *MODULE_HOLDER_PREFIX = "$mod_";

	//--- per-TU import gates ---
	struct ImportGate
	{
		//Exact module paths (compiled-in units and external units alike).
		std::vector<std::string> exact;
		//Wildcard prefixes ("utils." — recursive, D5).
		std::vector<std::string> wildcards;
	};

	//Register a TU; moduleIndex == position in registration order.
	//isLibrary marks an inline library TU (from the search path): it is
	//compiled in but never a project module (no same-directory visibility).
	//packageRoot is the relative starting point for the package name: the
	//project dir for project TUs, the matched search root for library TUs
	//(vendor/graphics.n under root R registers as vendor.graphics).
	//Returns false after filling outErrors on a duplicate package path —
	//the caller logs and aborts the build. Registration also records the
	//unit's hidden module holder class (v0.13.13b D-1, HolderFor): the
	//scan reads members through the root pointer Root() hands out.
	bool RegisterUnit(uint32_t moduleIndex, const TranslationUnit& tu,
		const std::string& packageRoot,
		std::vector<std::string>& outErrors, bool isLibrary = false);

	//v0.13.13b D-1: the hidden module holder class recorded at unit
	//registration (compiled-in units) or hung by SetExternalHolder when
	//an external image declares module variables; null when the unit
	//declares none and for out-of-range indexes. Resolution arms read
	//module variables through FindModuleVarField instead of it directly.
	SnClassDecl *HolderFor(uint32_t moduleIdx) const;

	//v0.13.13b D-1: the holder's module variable named name (null when the
	//unit declares no such variable). The kind/flag guard lives here: the
	//holder is a class the bare name must never bind as a whole, and only
	//its NF_ModuleVar fields are user-visible bindings. This entry answers
	//same-module bare access without an admission question — private and
	//protected spellings only bind across module boundaries, and the
	//declaration order is irrelevant (a function may reference a variable
	//declared below it). Task 4's cross-unit arms reuse this entry with
	//the import gate wrapped around the call.
	SnField *FindModuleVarField(const std::string& name,
		uint32_t moduleIdx) const;

	//v0.13.13b D-1: the module variable of the unit registered at dotted
	//path (project, inline library or external unit — first path hit,
	//like ModuleFunctions and FindModuleType; a registered path belongs
	//to exactly one entry). Null when no such unit or no such variable.
	//The qualified VALUE arm's lookup: the import gate and the access
	//admission wrap the call site, not this entry.
	SnField *FindQualifiedModuleVar(const std::string& path,
		const std::string& varName) const;

	//v0.13.13b D-1: next holder-class sequence number (name "$mod_<N>").
	//Registry scope, not parser scope: one build parses units through
	//several parser instances and the names must not repeat in one tree.
	//Not cleared by Reset — cross-build reuse is legal (the $disp_N
	//display-class convention; NCU type names are module-qualified).
	int NextModuleHolderIndex() { return ++m_holderSeq; }

	//Register an external unit by its module path (a unit file's or a
	//package member's image found at discovery); returns its module index
	//(stubs get TagOwner'd with it by the caller). No other entry carries
	//the path: discovery queues a module path once, and never for a name
	//a compiled-in unit carries. External directories never equal TU
	//directories (see DirectoryOf).
	uint32_t AddExternalModule(const std::string& name);

	//Resolve one TU's ImportSpec list into its gate. Every module the
	//specs may name is registered by now — compiled-in units and external
	//units alike, the artifact units' registration preceding the gates.
	//Same-directory project modules auto-added (D7). Wildcard matches
	//compiled-in and external module paths alike. Unresolved names land
	//in outErrors (spec §7 wording).
	bool BuildGate(uint32_t moduleIndex,
		const std::vector<ImportSpec>& specs,
		std::vector<std::string>& outErrors,
		const std::vector<std::string>& unreadablePackages,
		const LibraryNamespacePredicate& isLibraryNamespace);

	//"utils.helper" / "main"; empty before RegisterUnit.
	const std::string& ModulePathOf(uint32_t moduleIndex) const;
	//Drop every entry and owner tag. A second build on the same
	//builder must not append to the previous run's entries or keep
	//owner keys pointing into its destroyed AST.
	void Reset();
	//Directory part in dotted form: "" / "utils" / "utils.sub".
	//External modules: unique sentinel (never equals a TU dir).
	//Footgun: an out-of-range or NO_OWNER index also returns "" —
	//callers must rule those out before comparing directories.
	std::string DirectoryOf(uint32_t moduleIndex) const;
	bool IsExternal(uint32_t moduleIndex) const;
	//True for an inline library TU module (search-path <name>.n).
	bool IsLibraryModule(uint32_t moduleIndex) const;
	//True for a reserved prelude package's unit ("lang"/"containers" —
	//implicitly imported into every build, own in every unit image;
	//builtin-decls source-of-truth design §6.7). NO_OWNER is false.
	bool IsPreludeModule(uint32_t moduleIndex) const;

	//NO_OWNER context (no tagged ancestor) never passes a gate: both
	//return false for moduleIndex == NO_OWNER — the gate queries are
	//NO_OWNER-safe (no m_modules[NO_OWNER] indexing).
	bool IsModuleImported(uint32_t moduleIndex,
		const std::string& dottedPath) const;
	//v0.12.7 V1 bare-pool admission: owner's path is in importer's
	//gate.exact (same-directory auto-adds + explicit imports; never
	//wildcards). Definition beside IsModuleImported.
	bool IsExactImportedBy(uint32_t importer, uint32_t owner) const;
	//The import-gate policy in one place: may the module at moduleIndex
	//reference dottedPath? A node synthesized from an imported module's
	//signature (its nearest owner is an EXTERNAL registry entry) was not
	//authored by the consumer — its references were already validated
	//when the producer compiled, so the consumer-side gate does not
	//apply. Otherwise dottedPath must be listed in the TU's gate (exact
	//or wildcard). NO_OWNER never passes (see IsModuleImported).
	bool ImportGateAllows(uint32_t moduleIndex,
		const std::string& dottedPath) const
	{
		return IsExternal(moduleIndex)
			|| IsModuleImported(moduleIndex, dottedPath);
	}
	//Package-level admission: true when the module's gate holds ANY
	//import inside the package rooted at pkgRoot — the exact root, a
	//submodule entry (exact or wildcard), or the root wildcard. Unlike
	//ImportGateAllows this asks about package membership rather than one
	//dotted path: array-operator lowering is driven by any import inside
	//the tensor package while its candidate module is picked separately
	//(v0.13.18 split spec D-6). NO_OWNER never passes; external modules
	//pass, matching ImportGateAllows. Definition beside IsModuleImported.
	bool ImportGateAllowsPackage(uint32_t moduleIndex,
		const std::string& pkgRoot) const;
	//Module import visibility (D1/D7): shared "same bare pool" core —
	//bare-visible entities live in one pool per directory, so same-
	//directory modules always collide and cross-directory ones never do.
	//Callers must rule NO_OWNER out first (DirectoryOf contract); the
	//NO_OWNER policy differs per caller and stays outside (see the
	//NO_OWNER note above).
	bool ShareBarePool(uint32_t ownerA, uint32_t ownerB) const
	{
		if (ownerA == ownerB)
			return true;
		if (IsExternal(ownerA) || IsExternal(ownerB))
			return false;
		return DirectoryOf(ownerA) == DirectoryOf(ownerB);
	}
	//True when name is a TU compiled into this build (project module or an
	//inline library TU) — a known non-external module. The unified
	//"compiled in" surface after libraries are inlined.
	bool IsCompiledInModule(const std::string& dottedPath) const;
	//Registered module paths (compiled-in units and external units).
	//Exact path equality — the only form the class/module conflict hint
	//(spec §6.2) may claim: naming a strict prefix as "a module path"
	//would name a path that exists nowhere.
	bool IsKnownModule(const std::string& dottedPath) const;
	//Stub table of an external unit (filled once its image is built into
	//stubs; consumed by ModuleFunctions).
	void SetExternalStubs(uint32_t moduleIndex,
		std::vector<SnFunction*> stubs);
	//v0.13.13b D-1: hang the holder stub rebuilt from an external image
	//onto its entry (RegisterExternalStubs: the image's $mod_-prefixed
	//class record is recognized by the prefix, never by an NF_ModuleHolder
	//wire flag). Only the registry entry reaches the holder: its stub is
	//not a root member — the leaf name is module-local (every image owns
	//its $mod_0), so the compiled-in uniqueness of root names does not
	//carry across units.
	void SetExternalHolder(uint32_t moduleIndex, SnClassDecl* pHolder);
	//Functions of a module matching calleeName: project module → root
	//top-level free functions owned by it; inline library TU → functions
	//inside namespace <path> owned by it; external module → same-name
	//subset of its stub table.
	std::vector<SnFunction*> ModuleFunctions(
		const std::string& path,
		const std::string& calleeName) const;

	//Same-name functions across a whole package: every registered unit
	//whose path is pkgRoot itself or a dotted submodule (pkgRoot.*).
	//Implicit lowerings resolve through this instead of a hard-coded
	//submodule path, so the physical module split stays invisible to
	//the language surface (a package exposes one primitive per name).
	std::vector<SnFunction*> ModuleFunctionsInPackage(
		const std::string& pkgRoot,
		const std::string& calleeName) const;

	//Find a type declaration (class/struct/enum/interface) named
	//typeName inside the registered unit path — project, inline library
	//or external unit stub alike. Returns null when the unit or the
	//type is not present.
	SnField* FindModuleType(const std::string& path,
		const std::string& typeName) const;

	//Owner side table: tag a merged top-level member (also used for
	//namespace members one+ levels deep — namespaces can span TUs).
	void TagOwner(SnField& member, uint32_t moduleIndex);
	//Forget a member's owner tag. The table is pointer-keyed, so an
	//entry whose node dies (a merged-away namespace shell) must be
	//dropped: a later allocation reusing the address would silently
	//inherit the dead node's owner. Guarded by MergeTransUnits' sweep;
	//no direct unit test — standalone SnField nodes have no supported
	//lifetime outside the AST (hand new/delete of one crashes even with
	//no registry involved), so only the sweep's observable effects are
	//covered (namespaceCrossTUTagsEachSide).
	void EraseOwner(SnField& member);
	//NO_OWNER when the member carries no tag.
	uint32_t OwnerOf(const SnField& member) const;

	//Package name of a member: the OWNING unit's dotted path ("" when
	//unowned). Deliberately NOT derived from the AST namespace chain —
	//the container exists only where a library file literally writes
	//`namespace <path>`, so the chain cannot express a path-derived
	//package for project units. Call contract: valid only for top-level
	//members merged into root and for library members; class methods
	//keep their unqualified-name rule on the caller's side.
	std::string PackageOf(const SnField& member) const;
	//PackageOf, dotted with the member's name; the unqualified name when the
	//member has no package.
	std::string QualifiedName(const SnField& member) const;

	//Nearest ancestor (Parent() chain) carrying an owner tag — the
	//"current TU" for a resolver context (spec F18); NO_OWNER at root.
	uint32_t OwnerOfContext(const SyntaxNode& context) const;

	//The one shape test behind both foreign-namespace verdicts below: is
	//member a top-level (namespace-level) declaration? A direct child of a
	//namespace (the root is a namespace, so root-pushed stubs pass), a null
	//parent (detached stubs), or a field of the hidden module-holder class
	//all answer yes — module variables are top-level declarations stored
	//on a per-unit $mod_ holder, storage and not scope (§3.9.3). Members
	//written inside a class / struct / interface / enum body answer false
	//and keep the geometric AllowAccess rules.
	bool IsNamespaceLevelMember(const SnField& member) const;

	//0.13.8 item 5 (Task 4): the registry-aware foreign-namespace access
	//verdict — true when member is owned by a FOREIGN module (NO_OWNER —
	//builtin decls — is explicitly admitted), sits at namespace level BY
	//KIND, and carries a non-public declared access. The kind test is
	//IsNamespaceLevelMember (module variables count as namespace level
	//through their holder, §3.9.3); IsField() is not the proxy —
	//namespaces carry NF_Field (RnMisc.h s_DefaultFlags), so the
	//legacy-flags proxy never identifies the root level. Protected's
	//package rule (spec D5.2, realized by spec D-2 in 0.13.18) registers
	//here: an accessor whose module shares the owner's package is admitted
	//(SamePackagePaths); private stays owner-only and public crosses as
	//before. An ownerless accessor context follows the registry's
	//NO_OWNER-never-passes doctrine.
	bool ForeignNamespaceAccessDenied(const SnField& member,
		uint32_t accessorModule) const;

	//The positive half of the same shape test, for the admission chain:
	//true when member sits at namespace level BY KIND (see
	//IsNamespaceLevelMember — module variables included) under a FOREIGN
	//owner — the module tier (public, or protected within one package) is
	//then the complete access rule and the geometric AllowAccess rules
	//describe only class-body members (spec D-2: the relaxation holds for
	//namespace-level members, class members keep the geometry). Call this
	//only after ForeignNamespaceAccessDenied returned false: the shape
	//test does not re-read the access level, so a denied member would
	//still answer true here. Own-module and ownerless members answer
	//false — their verdict stays with the geometry exactly as before D-2.
	bool ForeignNamespaceTierAdmits(const SnField& member,
		uint32_t accessorModule) const;

	//True when two dotted module paths name the SAME package: their first
	//FULL segments are equal — "web.app" and "web.form.multipart" are both
	//package web, while "net" and "network.x" share only a string prefix
	//and are not. A single-segment path is its own package root. An empty
	//path names no package and matches nothing. The string layer is
	//deliberate: the candidate-advertisement arm in BuildEnvironment has
	//paths (candidate + accessor) but no module indexes to compare.
	static bool SamePackagePaths(const std::string& left,
		const std::string& right);

	//SamePackagePaths over the two modules' registered paths. NO_OWNER
	//and stale indexes name no package, so either side being one makes
	//the verdict false (NO_OWNER-never-passes).
	bool SamePackage(uint32_t left, uint32_t right) const;

	//Declared-generic placeholder/instantiation state for this build
	//(both the resolver and the VM backend reach it through here).
	GenericInstanceRegistry& DeclaredGenerics() const
	{
		return *m_upDeclaredGenerics;
	}

	//Synthetic builtin declarations created on demand for this build
	//(builtin generic instantiations, ByteStream/FileStream
	//singletons, static-face qualifiers). Same per-build scope and
	//the same ownership duty as DeclaredGenerics.
	SyntheticBuiltinRegistry& SyntheticBuiltins() const
	{
		return *m_upSyntheticBuiltins;
	}

	//v0.16.29 de-singleton (design §1.3): the tree this registry's root
	//scans read. Attached once by the owning ModuleBuilder's
	//constructor; NOT cleared by Reset (the handle names the tree
	//object — the entries' owner tags point INTO the tree and are
	//Reset's business); a standalone registry (no AttachTree) keeps
	//the null handle and the null-root short circuits answer as
	//before (test_generic_decl's standalone registry shape).
	void AttachTree(SyntaxTree &tree) { m_pTree = &tree; }
	//The attached tree's root; null with no tree attached.
	SnNamespace *TreeRoot() const;

	uint32_t ModuleCount() const
	{
		return static_cast<uint32_t>(m_modules.size());
	}
private:
	//A registered PROJECT TU module path ("utils.helper") — an inline
	//library TU and an external unit are not project modules.
	bool IsProjectModule(const std::string& dottedPath) const;

	//RegisterUnit's validation half: the two module-path gates, in
	//rejection order (dotted stem shape, duplicate package). True =
	//rejected, error already in outErrors.
	bool RejectsModulePath(const std::string& stem,
		const std::string& sourceFile, const std::string& modulePath,
		std::vector<std::string>& outErrors) const;

	//BuildGate's per-spec arm: resolves one ImportSpec into gate
	//entries (compiled-in or external unit / wildcard union) or an
	//outErrors entry. See BuildGate for the contract.
	void ApplyImportSpec(const ImportSpec& spec, ImportGate& gate,
		std::vector<std::string>& outErrors,
		const std::vector<std::string>& unreadablePackages,
		const LibraryNamespacePredicate& isLibraryNamespace) const;
	//Non-wildcard arm of ApplyImportSpec: a registered module, a
	//signature-only library fallback, or an unresolvable dotted path.
	void ApplyNonWildcardImport(const std::string& name, ImportGate& gate,
		std::vector<std::string>& outErrors,
		const std::vector<std::string>& unreadablePackages,
		const LibraryNamespacePredicate& isLibraryNamespace) const;

	//Same-name functions of a compiled-in module owned by moduleIndex.
	//Every member sits on the unit root with its owner tag (phase 5
	//removed the shell syntax); the owner tag is the only membership rule.
	std::vector<SnFunction*> CompiledInFunctions(uint32_t moduleIndex,
		const std::string& calleeName) const;

	//Wildcard arm of ApplyImportSpec (D11 union semantics): the exact
	//module "X" plus every "X."-prefixed module, compiled-in and
	//external alike. An empty union is reported as an error (D10)
	//instead of a silent no-op.
	void ApplyWildcardImport(const std::string& name, ImportGate& gate,
		std::vector<std::string>& outErrors) const;

	struct ModuleEntry
	{
		std::string path;      //"utils.helper" / "lib"
		std::string sourceFile; //the TU that registered it (duplicate diagnostics)
		bool isExternal = false;
		bool isLibrary = false; //inline library TU (search path), not a project module
		ImportGate gate;       //TU entries only (BuildGate)
		//v0.13.13b D-1: the unit's hidden module holder class (null when the
		//unit declares no module variables; external units get theirs from
		//SetExternalHolder once the image's stubs are built).
		SnClassDecl *pHolder = nullptr;
	};
	std::vector<ModuleEntry> m_modules;
	//v0.13.13b D-1: holder-class name sequence (see NextModuleHolderIndex;
	//survives Reset so parallel parser instances never collide).
	int m_holderSeq = 0;
	std::unordered_map<const SnField*, uint32_t> m_ownerOf;
	//External module index → its function stubs (import visibility
	//plan: qualified calls resolve through the stub table, never
	//through the shared root).
	std::unordered_map<uint32_t, std::vector<SnFunction*>> m_externalStubs;
	//Declared-generic machinery for this build (placeholders and
	//instantiations, owned node lifetime). Per-build scope: see
	//GenericInstanceRegistry.h.
	std::unique_ptr<GenericInstanceRegistry> m_upDeclaredGenerics
		= std::make_unique<GenericInstanceRegistry>();
	//Synthetic builtin declarations for this build (see
	//SyntheticBuiltinRegistry.h).
	std::unique_ptr<SyntheticBuiltinRegistry> m_upSyntheticBuiltins
		= std::make_unique<SyntheticBuiltinRegistry>();
	//v0.16.29: the attached tree whose root the scans read (AttachTree).
	SyntaxTree *m_pTree = nullptr;
};

} //namespace nlang
