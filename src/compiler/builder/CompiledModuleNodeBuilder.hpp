#pragma once
#include "CompiledModuleStubMembers.hpp"
#include "CompiledModuleDefaultSupport.hpp"
#include "CompiledModuleStubSupport.hpp"
#include "TemplateSignatureLeaves.h"
#include "SyntaxTree.h"
#include "SnMisc.h"
#include "SnData.h"
#include "SnExpressions.h"
#include "SnStatements.h"
#include "BuildEnvironment.h"
#include "nlang/core/CompiledModule.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/runtime/RnTypes.h>
#include <string>
#include <vector>
#include <memory>
#include <unordered_set>

namespace nlang
{

//Builds Sn* AST stubs directly from a CompiledModule (the in-memory form of
//a .ncu file), bypassing the legacy RnFunction / RuntimeNode pipeline.
//
//Stubs are intentionally minimal: they carry enough structural information
//(name, param count, member names) for VmBackend to skip codegen on them
//(via NF_Imported + missing Body) and for the resolver to recognize the
//symbol as an imported declaration. Formal and return types come from the
//v1.12 type descriptors: this builder synthesizes plain syntactic type
//expressions (the same shapes the parser emits for hand-written source),
//so the consumer's normal ResolveDataTypes pass binds and interns them
//through the standard channels — cross-module call-site type checking is
//real, not skipped.
//
//After BuildFromCompiledModule, the caller can query ImportedFunctions()
//for the created stubs (registry owner tagging in ModuleBuilder::
//RegisterExternalStubs). Phase 5: table keys are package-qualified
//("<pkg>.<name>"), but an imported stub's AST NAME must be the leaf —
//the resolver looks stubs up by the caller's bare callee/type name,
//while the stub's owner tag (the external module) supplies the package.
//The qualified key stays in the CompiledModule tables, where the
//load-time linker resolves it from the peer images.
class CompiledModuleNodeBuilder
{
public:
	//Construct a builder for one source module. registry (optional)
	//enables the declared-prelude superclass link in LinkSuperclassStub.
	CompiledModuleNodeBuilder(SyntaxTree &tree,
		const std::string &moduleName,
		const ModuleRegistry *registry = nullptr) :
		m_Tree(tree), m_moduleName(moduleName), m_pRegistry(registry)
	{
	}

	//Walk cm.functions/classes/structs and append Sn* stubs to m_Tree.Root().
	//Throws std::runtime_error on policy violations (e.g. imported module
	//defining main() — see Layer 6).
	//
	//Import-collision policy: a FUNCTION whose name already exists in
	//root stays as a DETACHED stub (registered, never pushed into
	//root — see TakeDetachedStubs()); value positions assume FindField's
	//single same-named candidate per scope. TYPE stubs no longer skip on
	//a name collision — the built-in skip era ended when those classes
	//moved to the stdlib prelude and RegisterBuiltinClasses went empty,
	//and the current contracts need same-named type stubs to coexist in
	//root, owner-tagged by RegisterExternalStubs: FindModuleType's
	//owner-filtered scan keeps the qualified spelling live, the bare-
	//pool resolution (own unit wins, foreign-only collisions go
	//ambiguous) keeps the bare spelling stable, and
	//DuplicateFieldChecker exempts same-named types in different bare
	//pools. A same-named import therefore stays reachable through its
	//qualified spelling instead of vanishing.
	//
	//The one deliberate exception (v2.26, 0.13.14): PRELUDE-MIRROR
	//rows skip entirely — a prelude member's record rides every image
	//(IsOwnUnit's prelude arm), and this consumer's own prelude
	//injection IS the same declaration; a stub would re-attribute the
	//type to the exporting module and collide with the prelude in the
	//bare pool. The writer marks the rows (isPreludeMirror); a user
	//type that merely shares a prelude name keys qualified, carries no
	//marker, and keeps its stub.
	void BuildFromCompiledModule(const CompiledModule &cm)
	{
		CheckNoMainFunction(cm);

		//Own entries only: a unit image's tables carry placeholder tail
		//slots after the own entries (one per import record, in order).
		//Placeholders target OTHER modules — stubbing them into this
		//consumer's tree would mis-attribute their ownership.
		const size_t ownFuncs =
			cm.functions.size() - cm.functionImports.size();
		const size_t ownStructs =
			cm.structs.size() - cm.structImports.size();
		const size_t ownClasses =
			cm.classes.size() - cm.classImports.size();
		const size_t ownEnums =
			cm.enumNames.size() - cm.enumImports.size();

		auto loc = CompiledModuleNodeLocation(cm.name);

		//Helper: is there already a top-level field with this name in root?
		//Built-ins are injected by BuildFromRuntime before we run.
		auto nameExistsInRoot = [this](const std::string &name) -> bool {
			for (auto &m : TheRoot().Members())
				if (m.Name() == name)
					return true;
			return false;
		};

		//Build a set of CompiledFunction indices that are actually class
		//methods or constructors (referenced by some CompiledClass's
		//methodIndices / constructorIndices, or by some CompiledStruct's
		//constructorIndices — 0.9.11 v2.6). These must NOT be promoted to
		//free-function stubs — they belong to their owning type and are
		//already represented (via class/struct stub members) on the
		//consumer side. Without this filter, List.add / Dict.set / a struct
		//ctor would be promoted to root as free functions, and the user's
		//own free `add` would then be wrongly deduped against the imported
		//List.add (R10-1 collision).
		std::unordered_set<uint32_t> methodOrCtorIndices;
		for (size_t ci = 0; ci < ownClasses; ++ci)
		{
			for (uint16_t mi : cm.classes[ci].methodIndices)
				methodOrCtorIndices.insert(mi);
			for (uint16_t ctorIdx : cm.classes[ci].constructorIndices)
				methodOrCtorIndices.insert(ctorIdx);
		}
		for (size_t si = 0; si < ownStructs; ++si)
			for (uint16_t ctorIdx : cm.structs[si].constructorIndices)
				methodOrCtorIndices.insert(ctorIdx);
		//0.9.10 D5: interface statics are likewise owned by their
		//interface stub, never promoted to free functions.
		for (const auto &iface : cm.interfaces)
			for (uint16_t si : iface.staticMethodIndices)
				methodOrCtorIndices.insert(si);
		//0.10.14: enum methods are likewise owned by their enum stub —
		//without this they were promoted to free stubs under the leaf
		//name (the double creation the enum import corrects).
		for (size_t ei = 0; ei < ownEnums; ++ei)
			for (uint16_t mi : cm.enumMethodIndices[ei])
				methodOrCtorIndices.insert(mi);

		//Functions first so that subsequent class/struct stub members can
		//reference them by name if needed (resolver does name-based lookup
		//later, so physical order among siblings doesn't matter — but having
		//functions first matches the typical parser emission order).
		for (uint32_t i = 0; i < ownFuncs; ++i)
		{
			if (methodOrCtorIndices.count(i))
				continue;  //class method/ctor — owned by its class, not free
			//v2.20 (0.13.8 item 5): the free-function record carries its
			//declared access on the wire — the stub carries the same byte
			//(the consumer's visibility gate judges the import by what
			//the producer declared).
			//0.10.14: the table index rides the stub — the namespace
			//branch of the cross-unit slot record carries it.
			//0.13.1a Task 7: generic records pass their type parameter
			//names so T leaves synthesize by name. v0.13.20 Task 3
			//follow-up: this is the ONLY stub site whose names are the
			//function's OWN parameters (a free function's record names
			//them, FillGenericRecordMeta's own-parameters arm), so the
			//generic-declaration label applies here and only here — a
			//member record's names belong to its owner row and labeling
			//the member would make the consumer's method-level inference
			//read the owner's parameters as the method's own.
			const std::vector<std::string> *genericNames = nullptr;
			if (cm.functions[i].isGeneric
			    && !cm.functions[i].typeParamNames.empty())
				genericNames = &cm.functions[i].typeParamNames;
			SnFunction *stub = CreateFunctionStub(cm.functions[i], cm,
				loc, static_cast<FieldAccessType>(cm.functions[i].access),
				ProducerIdxClamp(i), genericNames);
			if (genericNames)
				stub->SetTypeParamNames(*genericNames);
			if (nameExistsInRoot(LeafNameOfKey(cm.functions[i].name)))
			{
				//R10-1: no second root entry for an existing name — but
				//the stub stays registered (ImportedFunctions) so its
				//module's stub table remains complete: qualified calls
				//resolve through the stub table, never the shared root.
				//Ownership passes to the caller via TakeDetachedStubs().
				m_detachedStubs.emplace_back(stub);
				m_importedFuncs.push_back(stub);
				continue;
			}
			m_Tree.Root()->Members().push_back(stub);
			m_importedFuncs.push_back(stub);
		}

		//Structs.
		for (size_t si = 0; si < ownStructs; ++si)
		{
			SnStructDecl *stub = CreateStructStub(cm.structs[si], cm, loc);
			m_Tree.Root()->Members().push_back(stub);
			m_importedTypes.push_back(stub);
		}

		//Classes. 0.9.12 (v2.7): each stub rebuilds its full member
		//surface — own fields, methods (static/instance, access, virtual
		//flag) and constructors (CreateClassStub); the super links run
		//after the loop so a subclass stub can point at its peer stub
		//regardless of declaration order.
		std::vector<std::pair<SnClassDecl*, const CompiledClass*>> classStubs;
		std::unordered_map<std::string, SnClassDecl*> peerStubs;
		for (size_t ci = 0; ci < ownClasses; ++ci)
		{
			//v0.13.13b D-1: the module holder class record ($mod_N, the
			//carriage of the producer's module variables) never enters the
			//consumer's root and never joins the super-link peer set: its
			//leaf name is module-local (every image owns its $mod_0), and
			//only the registry entry reaches it (SetExternalHolder — the
			//resolution arms read module variables through HolderFor).
			//The wire carries no NF_ModuleHolder/NF_ModuleVar (NCU 2.23
			//ruling: the holder is an ordinary class record), so the
			//flags are re-derived from the prefix here — the prefix is the
			//one cross-module identification surface — exactly mirroring
			//what the grammar side emits (nlang.y holder action).
			if (LeafNameOfKey(cm.classes[ci].name).rfind(
				ModuleRegistry::MODULE_HOLDER_PREFIX, 0) == 0)
			{
				SnClassDecl *holder = CreateClassStub(cm.classes[ci],
					cm, loc);
				holder->AddFlags(NF_ModuleHolder);
				for (auto &member : holder->Members())
					if (member.Kind() == NK_ClassField
						&& member.ContainFlags(NF_Static))
						member.AddFlags(NF_ModuleVar);
				m_holderStubs.push_back(holder);
				m_detachedTypeStubs.emplace_back(holder);
				continue;
			}
			//v2.26 (0.13.14): the prelude mirror never becomes the
			//module's own stub (the policy above) — its key stays bare,
			//so the consumer's own prelude injection binds every
			//reference, and its method records stay covered by the
			//methodOrCtorIndices filter above (the functions loop must
			//keep skipping them as class-owned).
			if (cm.classes[ci].isPreludeMirror)
				continue;
			SnClassDecl *stub = CreateClassStub(cm.classes[ci], cm, loc);
			//The leaf contract, enforced at the creation entry: a template
			//row whose signatures diverge from the canonical leaf shapes
			//(bare leaves must be pre-bound builtins) fails here in
			//Debug, before any consumer sees the stub
			//(TemplateSignatureLeaves.h).
			NLANG_ASSERT(!cm.classes[ci].isTemplate
				|| TemplateClassSignaturesAreCanonical(*stub));
			m_Tree.Root()->Members().push_back(stub);
			m_importedTypes.push_back(stub);
			classStubs.emplace_back(stub, &cm.classes[ci]);
			peerStubs.emplace(LeafNameOfKey(cm.classes[ci].name), stub);
		}
		for (auto &link : classStubs)
			LinkSuperclassStub(*link.first, *link.second, cm, peerStubs,
				TheRoot(), m_pRegistry, loc);

		//0.9.10 D5 + 0.9.12 (v2.7): interfaces — statics, constants and
		//bodyless instance-method stubs.
		for (const auto &iface : cm.interfaces)
		{
			SnInterfaceDecl *stub = CreateInterfaceStub(iface, cm, loc);
			m_Tree.Root()->Members().push_back(stub);
			m_importedTypes.push_back(stub);
		}

		//0.10.14: enums — value members + member-method stubs, bound
		//through the same FindModuleType channel as structs/classes.
		for (size_t ei = 0; ei < ownEnums; ++ei)
		{
			SnEnumDecl *stub = CreateEnumStub(cm.enumKeys[ei],
				cm.enumNames[ei], cm.enumMethodIndices[ei],
				cm.enumMethodAccess[ei],
				ei < cm.enumAccess.size()
					? static_cast<FieldAccessType>(cm.enumAccess[ei])
					: FA_Public, cm, loc);
			m_Tree.Root()->Members().push_back(stub);
			m_importedTypes.push_back(stub);
		}
	}

	//Stubs built for each CompiledFunction entry, in source-module order.
	//Caller (RegisterExternalStubs) tags each one with its module's
	//registry entry. Complete: it also holds the detached stubs (names
	//that already existed in root), which never became root members.
	const std::vector<SnFunction*>& ImportedFunctions() const
	{
		return m_importedFuncs;
	}

	//Take ownership of the detached stubs (names that already existed
	//in root — R10-1 collisions). They are registered in
	//ImportedFunctions() but are NOT root members; the caller keeps
	//them alive so the registry stub table stays valid until the
	//build ends.
	std::vector<std::unique_ptr<SnFunction>> TakeDetachedStubs()
	{
		return std::move(m_detachedStubs);
	}

	//v0.13.13b D-1: the module holder stubs rebuilt from holder-class
	//records (see the class loop): empty when the image declares no
	//module variables. Caller (RegisterExternalStubs) hangs each on the
	//unit's registry entry via SetExternalHolder and tags it with the
	//external index (TagUnitMembers' holder descent, external twin).
	const std::vector<SnClassDecl*>& HolderStubs() const
	{
		return m_holderStubs;
	}

	//Take ownership of the holder stubs — registered on the registry
	//entries but NOT root members (module-local leaf names); the caller
	//keeps them and their field stubs alive until the build ends.
	std::vector<std::unique_ptr<SnField>> TakeDetachedTypeStubs()
	{
		return std::move(m_detachedTypeStubs);
	}

	//Struct/class stubs created into root, in source-module order.
	//Caller (RegisterExternalStubs) tags each with its module's
	//registry entry so FindModuleType can bind "<pkg>.<Type>" through
	//the owner-filtered root scan. Same-named type stubs coexist in
	//root (see the import-collision policy above); only the function
	//arm has detached stubs.
	const std::vector<SnField*>& ImportedTypes() const
	{
		return m_importedTypes;
	}

	const std::string& ModuleName() const
	{
		return m_moduleName;
	}

private:
	//Layer 6 policy: imported module must not define main().
	//Phase 5: the entry judgment uses the qualified key — a root main.n
	//in the imported module is keyed "<module>.main", so the bare "main"
	//comparison would miss it.
	void CheckNoMainFunction(const CompiledModule &cm)
	{
		const std::string entryKey = cm.name + ".main";
		for (const auto &cf : cm.functions)
		{
			if (cf.name == entryKey)
			{
				throw std::runtime_error(
					"imported module '" + cm.name +
					"' must not define main(); main() is reserved for the root module");
			}
		}
	}

	SyntaxTree &m_Tree;
	std::string m_moduleName;
	const ModuleRegistry *m_pRegistry;  //non-owning; enables the prelude superclass link
	std::vector<SnFunction *> m_importedFuncs;
	std::vector<SnField *> m_importedTypes;
	//Registered stubs that did NOT join the root (R10-1 collisions);
	//owned here until the caller takes them via TakeDetachedStubs().
	std::vector<std::unique_ptr<SnFunction>> m_detachedStubs;
	//v0.13.13b D-1: holder stubs (module-local leaf names, never root
	//members): m_holderStubs borrows what m_detachedTypeStubs owns, for
	//the caller's RegisterExternalStubs pass (see HolderStubs()).
	std::vector<SnClassDecl *> m_holderStubs;
	std::vector<std::unique_ptr<SnField>> m_detachedTypeStubs;

	//Shortcut to the root namespace (avoids repeated m_Tree.Root() calls
	//in inner loops).
	SnNamespace &TheRoot() { return *m_Tree.Root(); }
};

} //namespace nlang
