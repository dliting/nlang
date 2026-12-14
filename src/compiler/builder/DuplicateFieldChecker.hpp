#pragma once
#include "SnExtraTypes.h"
#include "BuildEnvironment.h"
#include "SyntaxNodeVisitor.h"
#include "BuiltinNames.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include "TranslationUnit.h"
#include "ModuleRegistry.h"
#include <set>
#include <string>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//The class implements a visitor to fulfill duplicate field checking.
//This class should be used by \a DuplicateFieldChecker;
class DuplicateFieldCheckAccessor
{
	friend class DuplicateFieldChecker;
public:
	explicit DuplicateFieldCheckAccessor(BuildEnvironment &env) :
		m_Env(env), m_pVisitor(nullptr)
	{
	}

	void Access(SnNamespace &sn)
	{
		CheckFields(sn.Members().NameDict());
		CheckModuleVarConflicts(sn);
		for (auto &member : sn.Members())
			member.Accept(*m_pVisitor);
	}

	void Access(SnFunction &sn)
	{
		if (sn.IsImported())
			return;
		CheckFields(sn.Params().NameDict());
	}

	void Access(SnEnumDecl &sn)
	{
		/*
		Phase 12: enum methods live in a separate kind-filtered list.
		Check each table for internal duplicates, then across the two
		tables (a method sharing a member's name is a conflict — the
		member would shadow the method in FindField). CheckFields Accepts
		every field, so the methods' param checks run through their own
		NameDict pass — no separate descend loop needed. (Param
		diagnostics are multi-logged by the pre-existing pass machinery,
		same as class methods.)
		*/
		CheckFields(sn.Members().NameDict());
		CheckFields(sn.Methods().NameDict());
		for (auto &method : sn.Methods()) {
			auto *pMember = sn.Members().find(method.Name());
			if (pMember) {
				m_Env.Log(CLL_Error, method.Location(),
					"\"%s\" conflicts with an existing definition of the "
					"same name.", method.ToString().c_str());
				m_Env.Log(CLL_More, pMember->Location(),
					"See also the definition of \"%s\".",
					pMember->ToString().c_str());
			}
		}
	}

	void Access(SnStructDecl &sn)
	{
		CheckFields(sn.Members().NameDict());
	}

	void Access(SnClassDecl &sn)
	{
		CheckFields(sn.Members().NameDict());
		//Check that child fields don't hide inherited fields.
		auto *pSuper = sn.SuperClass();
		while (pSuper) {
			for (auto &member : pSuper->Members()) {
				if (member.Kind() != NK_ClassField)
					continue;
				auto range = sn.Members().NameDict().equal_range(member.Name());
				for (auto it = range.first; it != range.second; ++it) {
					if (it->second->Kind() == NK_ClassField) {
						m_Env.Log(CLL_Error, it->second->Location(),
							"The field \"%s\" hides an inherited field from \"%s\".",
							member.Name().c_str(), pSuper->Name().c_str());
						break;
					}
				}
			}
			pSuper = pSuper->SuperClass();
		}
		//Traverse members (e.g. SnFunction for param duplicate checks).
		for (auto &member : sn.Members())
			member.Accept(*m_pVisitor);
	}

	void Access(SnInterfaceDecl &sn)
	{
		//Check for duplicate method declarations in the interface body.
		CheckFields(sn.Members().NameDict());
		//Traverse members (SnFunction for param duplicate checks).
		for (auto &member : sn.Members())
			member.Accept(*m_pVisitor);
	}

	void Access(SyntaxNode &sn)
	{
	}

	void Access(SnArrayTypeExpr &)
	{
		//Array type expressions introduce no new fields to check.
	}

	void Access(SnAsExpr &)
	{
		//Phase 8e-1.5: `expr as T` introduces no fields to check.
	}

	void Access(SnDefaultExpr &)
	{
		//v0.13.20: default(T) introduces no fields to check.
	}

	void Access(SnGenericTypeExpr &)
	{
		//Phase 8e-3: `List<T>` introduces no fields to check.
	}

	void Access(SnQualifiedTypeExpr &)
	{
		//Phase 4b: `ns.Type` introduces no fields to check.
	}
private:
	template <class NAME_DICT_T>
	void CheckFields(const NAME_DICT_T &nameMap)
	{
		//Compare fields ordered by name.
		auto iEnd = nameMap.end();
		auto iFirstPrev			= iEnd; //The first previous field with the same name.
		std::string	sPrevName	= "//"; //The previous field name.
		for (auto iCurr = nameMap.begin(); iCurr != iEnd; ++iCurr)
		{
			SnField *pCurrField = iCurr->second;
			if (sPrevName == pCurrField->Name())
			{
				//Find the first field conflicted with the current one.
				NLANG_ASSERT(iFirstPrev != iEnd);
				auto iPrev = iFirstPrev;
				do
				{
					SnField *pPrevField = iPrev->second;
					if (DetectConflict(*pCurrField, *pPrevField))
						break;
					++iPrev;
				} while (iPrev != iCurr);
			}
			else
			{
				sPrevName = pCurrField->Name();
				iFirstPrev = iCurr;
			}
			pCurrField->Accept(*m_pVisitor);
		}
	}

	//v0.13.13b D-1 (module variables, spec §四 D-1, manual §3.7): inside
	//one bare pool a module variable's bare name must be unique. Two arms
	//uphold this, both through the generic redefinition wording:
	//- A module variable and a same-name top-level FUNCTION of the same
	//  bare pool cannot coexist — the name could answer the value
	//  position (the variable) or the call position (the function; the
	//  function also answers the ancestor walk). The function side lives
	//  in the root namespace, so the pair is found by a root Members().
	//  find on the variable name.
	//- Two module variables in DIFFERENT holders cannot share a name when
	//  the holders' units share a bare pool. The merged root carries one
	//  $mod_ holder per unit and the holders are named after distinct
	//  source paths, so the root CheckFields never sees the pair and the
	//  holder's own pass only covers its single unit; a same-pool bare
	//  reader would bind whichever holder registered first. Holders are
	//  therefore compared pairwise, gated on SameBarePool like every
	//  other pool verdict. Out-of-pool pairs (different directories) keep
	//  their own identities — qualified paths and bare reads inside each
	//  unit are unambiguous.
	//Same-unit variable x variable duplicates stay inside the holder's
	//own CheckFields pass (the visitor descends through the root member
	//loop). Units built in separate runs keep the pre-existing posture:
	//an external stub holder never enters the consumer's root, so
	//cross-build pool pairs are checked at each build — the same stance
	//the function face takes. Variable x type-name pairs stay legal
	//(different name spaces, spec §3.6).
	void CheckModuleVarConflicts(SnNamespace &sn)
	{
		std::vector<SnClassDecl*> holders;
		for (auto &member : sn.Members())
			if (member.Kind() == NK_ClassDecl
				&& member.ContainFlags(NF_ModuleHolder))
				holders.push_back(&static_cast<SnClassDecl &>(member));
		for (auto *pHolder : holders)
		{
			for (auto &var : pHolder->Members())
			{
				if (!var.ContainFlags(NF_ModuleVar))
					continue;
				auto *pFunc = sn.Members().find(var.Name());
				if (!pFunc || pFunc->Kind() != NK_Function)
					continue;
				if (SameBarePool(var, *pFunc))
					DetectConflict(var, *pFunc);
			}
		}
		for (size_t i = 0; i < holders.size(); ++i)
			for (size_t j = i + 1; j < holders.size(); ++j)
				for (auto &var : holders[i]->Members())
				{
					if (!var.ContainFlags(NF_ModuleVar))
						continue;
					auto *pOther =
						holders[j]->Members().find(var.Name());
					if (!pOther || !pOther->ContainFlags(NF_ModuleVar))
						continue;
					if (SameBarePool(var, *pOther))
						DetectConflict(var, *pOther);
				}
	}

	//Task 8 (spec §3.2): true when two same-name FUNCTIONS share a bare
	//pool — same owner, the same directory, or ownerless on either side:
	//ownerless symbols (root built-ins, runtime tables) stay visible. An
	//external .ncu stub never shares a bare pool with a local function.
	//Owned pairs delegate to ModuleRegistry::ShareBarePool (single
	//authority, same-source discipline as IsBarePoolScope).
	//The reserved prelude package is a pool of its own (builtin-decls
	//source-of-truth design §6.7): a user declaration of the same bare
	//name is shadowing, not redefinition — the registration walks retire
	//the prelude side instead of flagging the pair.
	bool SameBarePool(const SnField &f1, const SnField &f2)
	{
		auto &reg = m_Env.Registry();
		const uint32_t owner1 = reg.OwnerOf(f1);
		const uint32_t owner2 = reg.OwnerOf(f2);
		if (owner1 == ModuleRegistry::NO_OWNER
			|| owner2 == ModuleRegistry::NO_OWNER)
			return true;
		if (reg.IsPreludeModule(owner1) || reg.IsPreludeModule(owner2))
			return false;
		return reg.ShareBarePool(owner1, owner2);
	}

	bool DetectConflict(const SnField &f1, const SnField &f2)
	{
		if (!f1.ConflictedWith(f2, m_Env.Registry().DeclaredGenerics()))
			return false;
		//Spec §3.2 + phase 5 design §2/§3: same-name FUNCTIONS and TYPES
		//in different bare pools never conflict — their qualified paths
		//differ and the bare pools are disjoint, so each keeps its own
		//identity (a.io.Rec vs b.io.Rec; utils.helper.Cfg vs
		//core.helper.Cfg). Same-pool pairs are real redefinitions. The
		//exemption covers functions and the four type kinds; global
		//fields and mixed-kind pairs keep the legacy name-equality
		//conflict.
		if (f1.Kind() == f2.Kind()
			&& (f1.Kind() == NK_Function
				|| f1.Kind() == NK_ClassDecl
				|| f1.Kind() == NK_StructDecl
				|| f1.Kind() == NK_EnumDecl
				|| f1.Kind() == NK_InterfaceDecl)
			&& !SameBarePool(f1, f2))
			return false;
		//D8: the synthesized script entry (NF_ScriptEntry) and a user-written
		//top-level main() in the same unit are the same-name "main" pair the
		//script-mode duplicate check exists to catch. Give them a dedicated
		//diagnostic instead of the generic redefinition text: report at the
		//explicit main's location (the one without the flag) and emit a
		//single error so the caller can abort before statement resolution
		//(no cascade). Two user-written mains (neither flagged) or a main in
		//a different bare pool keep the generic diagnostic below.
		if (f1.Kind() == NK_Function && f2.Kind() == NK_Function
			&& f1.Name() == "main" && f2.Name() == "main")
		{
			const bool f1Script = f1.ContainFlags(NF_ScriptEntry);
			const bool f2Script = f2.ContainFlags(NF_ScriptEntry);
			if (f1Script != f2Script)
			{
				const SnField &explicitMain = f1Script ? f2 : f1;
				m_Env.Log(CLL_Error, explicitMain.Location(),
					"top-level statements cannot be combined with an "
					"explicit main() function; move the statements into "
					"main() or remove main()");
				m_bScriptEntryConflict = true;
				return true;
			}
		}
		auto &errorField = (f1.IsImported()) ? f2 : f1;
		auto &existField = (&errorField == &f1) ? f2 : f1;
		m_Env.Log(CLL_Error, errorField.Location(),
			"\"%s\" conflicts with an existing definition of the same "
			"name.", errorField.ToString().c_str());
		m_Env.Log(CLL_More, existField.Location(),
			"See also the definition of \"%s\".",
			existField.ToString().c_str());
		return true;
	}

	BuildEnvironment &m_Env;
	ISyntaxNodeVisitor *m_pVisitor;
	//D8: set when a synthesized script entry (NF_ScriptEntry) clashes with a
	//user-written top-level main() in the same unit. The checker reports the
	//dedicated diagnostic and the caller uses this to abort resolution before
	//statement resolution cascades further errors.
	bool m_bScriptEntryConflict = false;
};

//The helper class to detect conflict fields.
//The fields defined in imported nodes or in statements will not be checked.
class DuplicateFieldChecker
{
public:
	explicit DuplicateFieldChecker(BuildEnvironment &env) : m_Accessor(env)
	{
	}

	//Check all fields in a namespace except those declared in statements.
	void Check(SnNamespace &root)
	{
		SyntaxNodeVisitor<DuplicateFieldCheckAccessor> visitor(m_Accessor);
		m_Accessor.m_pVisitor = &visitor;
		root.Accept(visitor);
	}

	//D8: true when Check reported a synthesized script entry (NF_ScriptEntry)
	//clashing with a user-written top-level main() in the same unit.
	bool HasScriptEntryConflict() const
	{
		return m_Accessor.m_bScriptEntryConflict;
	}

	/*
	Phase 13: check the alias-form usings of one translation unit for name
	clashes. The comparison is deliberately TU-local: it must run BEFORE the
	units are merged (unit roots intact), because an alias in TU1 may legally
	share its name with a member of TU2 — TU1's use sites are already
	expanded by then. Compared sets: other aliases of the same unit, the
	unit's own root members, built-in type names in the tree root (int/
	float/string), lazily synthesized built-in class names, the built-in
	generic class names, the reserved stdlib namespace names, every prelude
	package's declared root members (preludeRoots — the units are not
	merged yet, so the merged tree cannot answer; a declared builtin name
	must not be hijackable by an alias, final-sweep lock), and the roots of
	the units this TU IMPORTS (importedRoots — concurrency import redesign:
	a package class is as hijackable as a prelude one; unimported packages
	stay outside, which is the D1 visibility rule itself).
	*/
	void CheckUnitAliases(const TranslationUnit &unit, SnNamespace &treeRoot,
		const std::vector<SnNamespace*> &preludeRoots,
		const std::vector<SnNamespace*> &importedRoots)
	{
		auto pUsings = unit.Usings();
		if (!pUsings)
			return;

		std::set<std::string> aliasNames;
		for (auto pUsing : *pUsings)
		{
			if (!pUsing->IsAlias())
				continue;
			const auto sName = pUsing->AliasName();
			if (!aliasNames.insert(sName).second)
			{
				m_Accessor.m_Env.Log(CLL_Error, pUsing->Location(),
					"The type alias \"%s\" is defined more than once in "
					"this translation unit.", sName.c_str());
				continue;
			}
			//Names that resolution would route somewhere else than the
			//alias: same-unit declarations, built-in types and classes,
			//built-in generics, reserved stdlib namespaces, prelude
			//declarations, imported units' declarations.
			//0.8.3: "Func" dropped — func is a keyword, so it can no
			//longer be spelled as a type alias name; List/Dict stay
			//(plain identifiers, spellable as alias names).
			auto declaredIn = [](const std::vector<SnNamespace*> &roots,
				const std::string &name) {
				for (auto *pRoot : roots)
				{
					if (pRoot && pRoot->FindField(name))
						return true;
				}
				return false;
			};
			if ((unit.Root() && unit.Root()->FindField(sName))
				|| treeRoot.FindField(sName)
				|| sName == kBuiltinListTypeName || sName == kBuiltinDictTypeName
				|| IsBuiltinClassName(sName)
				|| m_Accessor.m_Env.IsLibraryPackage(sName)
				|| declaredIn(preludeRoots, sName)
				|| declaredIn(importedRoots, sName))
			{
				m_Accessor.m_Env.Log(CLL_Error, pUsing->Location(),
					"The name \"%s\" cannot be used as a type alias.",
					sName.c_str());
			}
		}
	}
private:
	DuplicateFieldCheckAccessor m_Accessor;
};

} //namespace nlang
