/*---
ModuleBuilderMethodContracts.cpp - method-contract checking of
ModuleBuilder: the class-side override-signature bijection (Step 1 of
the two-step contract pass; Step 2, the interface-completeness walk,
lives in ModuleBuilderInterfaceContracts.cpp since the v0.13.20
size-guard split). Split from ModuleBuilderChecks.cpp (2026-10-17
maintainability refactor, zero behavior change); the static-family
name rules live in ModuleBuilderStaticNamespace.cpp (0.9.10); the
shared signature-comparison primitives live in ModuleBuilderChecks.cpp.
v0.13.20 (spec D-6) adds the method type-parameter override identity:
the own-table count joins the signature identity (an unused own
parameter still sizes the frame row), an override may not restate
type-parameter constraints (CS0460 stance), and a method that declares
its own type parameters cannot implement an interface method (the
declared-method arm of the ban; the completeness walk owns the
inherited arm, one wording for both).
---*/

#include "ModuleBuilder.h"
#include "ModuleBuilderChecks.h"
#include "SyntaxTree.h"
#include "builder/ModuleRegistry.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace nlang
{

//==================== method-contract checking (P1) ====================
//
//Virtual and interface dispatch are NAME-BASED: the call site lays out
//arguments per the statically bound signature, the runtime picks the
//first same-name method from the runtime class (VmExecutorOpsCalls
//FindMethodByName). Any same-name method whose signature differs from
//the one a call site bound to therefore reads arguments bit-wrong with
//no diagnostic. These checks reject every such shape at the declaration
//site.
//
//0.9.12 D-new-10: imported base stubs take part on equal footing — the
//runtime walk crosses module boundaries the same way, so the contract
//walk must too (access levels are not filtered either). Only builtin
//classes terminate the walk: their AST stubs carry no full member
//surface.

namespace {

//Contract set of one own-method name: the ancestor same-name virtual
//methods (cycle-guarded like the other chain walks) plus the same-name
//methods of every interface along the chain. ifaceOf carries the
//implementing-relation marker per entry — null for ancestor virtuals,
//the interface for interface members — so the mismatch classification
//below can name which relation the own method failed. Ancestor members
//iterate through the non-const Members() overload (cls is non-const).
void CollectContractSet(SnClassDecl &cls,
	const std::vector<const SnInterfaceDecl*> &ifaces,
	const std::string &name,
	std::vector<const SnFunction*> &contract,
	std::vector<std::string> &owners,
	std::vector<const SnInterfaceDecl*> &ifaceOf)
{
	std::set<SnClassDecl*> seen;
	for (auto *pSuper = cls.SuperClass(); pSuper && !seen.count(pSuper);
		pSuper = pSuper->SuperClass())
	{
		seen.insert(pSuper);
		if (pSuper->IsBuiltinClass())
			break;
		for (auto &member : pSuper->Members())
			if (member.Kind() == NK_Function && member.Name() == name
				&& member.ContainFlags(NF_Virtual)
				&& !member.ContainFlags(NF_Static))
			{
				contract.push_back(static_cast<SnFunction*>(&member));
				owners.push_back(pSuper->Name());
				ifaceOf.push_back(nullptr);
			}
	}
	//Interface members iterate through the CONST Members() overload
	//(ifaces holds const pointers) — cast to const SnFunction.
	//0.9.10 (D2.5): static interface members are not implements
	//obligations — they implement themselves in place.
	for (auto *pIface : ifaces)
		for (auto &member : pIface->Members())
			if (member.Kind() == NK_Function && member.Name() == name
				&& !member.ContainFlags(NF_Static))
			{
				contract.push_back(static_cast<const SnFunction*>(&member));
				owners.push_back(pIface->Name());
				ifaceOf.push_back(pIface);
			}
}

//The contract set is a set of SIGNATURES (spec §2.1), not a set of
//declaration entries: a multi-level override chain puts the same
//signature in the contract at every level (implicit virtual
//propagation NF_Virtual-marks each override), and several interfaces
//may require the same signature — entries must not multiply the
//bijection. Dedup by the full override identity (value surface plus
//own type-parameter count since v0.13.20 — two same-name obligations
//with equal value surfaces but different own tables are distinct
//slots), keeping the first declaration as the diagnostic anchor
//(e2e sentinel: virtual_deep_dispatch.n, a 4-level same-signature
//chain, must stay green).
void DedupContractSignatures(const GenericInstanceRegistry &generics,
	std::vector<const SnFunction*> &contract,
	std::vector<std::string> &owners,
	std::vector<const SnInterfaceDecl*> &ifaceOf)
{
	std::vector<const SnFunction*> deduped;
	std::vector<std::string> dedupedOwners;
	std::vector<const SnInterfaceDecl*> dedupedIfaces;
	for (size_t i = 0; i < contract.size(); ++i)
	{
		bool duplicate = false;
		for (auto *pKept : deduped)
			if (SignaturesIdentical(generics, *pKept, *contract[i]))
			{
				duplicate = true;
				break;
			}
		if (!duplicate)
		{
			deduped.push_back(contract[i]);
			dedupedOwners.push_back(owners[i]);
			dedupedIfaces.push_back(ifaceOf[i]);
		}
	}
	contract.swap(deduped);
	owners.swap(dedupedOwners);
	ifaceOf.swap(dedupedIfaces);
}

//CS0460 stance (spec D-6): an overriding method may not SPELL
//constraints on its own type parameters — they are inherited from the
//method it overrides, verbatim or not (the rule is against specifying
//constraints, not against specifying different ones). Runs after a
//full identity match: only a matched pair is an override relation.
//Vacuous for non-generic matches — an empty own table cannot spell
//constraints.
bool ReportRestatedConstraints(const SnFunction &own,
	const SnFunction &base, const std::string &baseOwner,
	BuildEnvironment &env)
{
	for (auto &list : own.TypeParamConstraints())
		for (auto &constraint : list)
			if (constraint.kind != TypeParamConstraintKind::None)
			{
				env.Log(CLL_Error, own.Location(),
					"Constraints for the overriding method \"%s\" are "
					"inherited from the base method and cannot be "
					"specified explicitly. Remove the constraint list "
					"from the override.",
					own.Name().c_str());
				env.Log(CLL_More, base.Location(),
					"See also the declaration of \"%s.%s\".",
					baseOwner.c_str(),
					FormatSignature(base.Name(), base).c_str());
				return true;
			}
	return false;
}

//The ordinary slot-claim mismatch (the pre-v0.13.20 diagnostic): the
//own method's VALUE surface differs from every contract entry. Report
//against the nearest-anchor contract entry — the first with the same
//param count (the signature the author most likely aimed at), else
//entry 0.
void ReportSlotClaimMismatch(const std::string &name, const SnFunction &own,
	const std::vector<const SnFunction*> &contract,
	const std::vector<std::string> &owners, BuildEnvironment &env)
{
	size_t anchor = 0;
	for (size_t i = 0; i < contract.size(); ++i)
		if (contract[i]->Params().size() == own.Params().size())
		{
			anchor = i;
			break;
		}
	env.Log(CLL_Error, own.Location(),
		"The method \"%s\" claims the virtual dispatch slot of "
		"\"%s.%s\" with a different signature \"%s\". Align the "
		"signature to override, or rename the method.",
		own.Name().c_str(),
		owners[anchor].c_str(),
		FormatSignature(name, *contract[anchor]).c_str(),
		FormatSignature(name, own).c_str());
	env.Log(CLL_More, contract[anchor]->Location(),
		"See also the declaration of \"%s.%s\".",
		owners[anchor].c_str(),
		FormatSignature(name, *contract[anchor]).c_str());
}

bool MatchOwnMethodsToContract(const GenericInstanceRegistry &generics,
	const std::string &name,
	const std::vector<SnFunction*> &funcs,
	const std::vector<const SnFunction*> &contract,
	const std::vector<std::string> &owners,
	const std::vector<const SnInterfaceDecl*> &ifaceOf,
	std::vector<bool> &taken,
	BuildEnvironment &env)
{
	bool nameRejected = false;
	for (auto *pOwn : funcs)
	{
		size_t hit = contract.size();
		for (size_t i = 0; i < contract.size(); ++i)
			if (!taken[i]
				&& SignaturesIdentical(generics, *pOwn, *contract[i]))
			{
				hit = i;
				break;
			}
		if (hit < contract.size())
		{
			taken[hit] = true;
			if (ReportRestatedConstraints(*pOwn, *contract[hit],
				owners[hit], env))
				nameRejected = true;
			continue;
		}
		//v0.14.32: an own method with no contract signature is an
		//overload, not a slot claim — it stays legal. The override
		//modifier checks live in ModuleBuilderOverrideContracts.cpp.
	}
	return nameRejected;
}

//Uncovered contract signatures (rare: multi-signature contract with a
//partial own set) — report at the class.
bool ReportUnmatchedContractSignatures(SnClassDecl &cls,
	const std::string &name,
	const std::vector<const SnFunction*> &contract,
	const std::vector<bool> &taken,
	const std::vector<const SnInterfaceDecl*> &ifaceOf,
	BuildEnvironment &env)
{
	bool nameRejected = false;
	for (size_t i = 0; i < contract.size(); ++i)
		//v0.14.32: a concrete ancestor method is inherited as-is; only
		//abstract and interface signatures are obligations. A descendant
		//overload no longer discharges (or blocks) the inherited slot.
		if (!taken[i]
			&& (ifaceOf[i] != nullptr
				|| contract[i]->ContainFlags(NF_Abstract)))
		{
			env.Log(CLL_Error, cls.Location(),
				"The class \"%s\" does not implement the method "
				"\"%s\" required by its inheritance contract.",
				cls.Name().c_str(),
				FormatSignature(name, *contract[i]).c_str());
			nameRejected = true;
		}
	return nameRejected;
}


} //namespace

//Per-name instance-family checks: same-class virtual uniformity first
//(the more local violation), then the ancestor/interface bijection.
//An empty instance family means every same-name own method is static:
//inherited instance methods stay in force, and CheckInterfaceContracts
//validates interface completeness on its own.
static bool CheckInstanceNameContracts(const GenericInstanceRegistry &generics,
	SnClassDecl &cls,
	const std::vector<const SnInterfaceDecl*> &ifaces,
	const std::string &name,
	const std::vector<SnFunction*> &instanceFuncs,
	BuildEnvironment &env)
{
	//v0.14.32: a name no longer owns one slot — same-name methods with
	//different signatures are independent overload slots.
	//Contract set, deduped by the full override identity (anchor =
	//first declaration). Ancestor virtuals and interface instance
	//signatures only.
	std::vector<const SnFunction*> contract;
	std::vector<std::string> owners;
	std::vector<const SnInterfaceDecl*> ifaceOf;
	CollectContractSet(cls, ifaces, name, contract, owners, ifaceOf);
	DedupContractSignatures(generics, contract, owners, ifaceOf);
	if (instanceFuncs.empty() || contract.empty())
		return false;
	std::vector<bool> taken(contract.size(), false);
	bool nameRejected = MatchOwnMethodsToContract(generics, name,
		instanceFuncs, contract, owners, ifaceOf, taken, env);
	if (ReportUnmatchedContractSignatures(cls, name, contract, taken,
		ifaceOf, env))
		nameRejected = true;
	return nameRejected;
}

//Per-name body of CheckOverrideSignatures: static rules, then instance
//uniformity and the ancestor/interface bijection. Every rejection
//records the name so subclasses skip it (topmost-first error recovery).
static void CheckMethodNameContracts(const GenericInstanceRegistry &generics,
	SnClassDecl &cls,
	const std::vector<const SnInterfaceDecl*> &ifaces,
	const std::string &name,
	const std::vector<SnFunction*> &funcs,
	BuildEnvironment &env,
	std::set<std::string> &rejectedNames)
{
	if (rejectedNames.count(name))
		return;
	//0.9.10 D2.4: statics live in a separate namespace — split the
	//families once and send each through its own rules.
	std::vector<SnFunction*> instanceFuncs;
	for (auto *pOwn : funcs)
		if (!pOwn->ContainFlags(NF_Static))
			instanceFuncs.push_back(pOwn);
	if (CheckStaticNameRules(cls, name, funcs, env)
		|| CheckInstanceNameContracts(generics, cls, ifaces, name,
			instanceFuncs, env))
		rejectedNames.insert(name);
}

//Step 1 — class-side bijection (spec §2.1): for every name the class
//itself declares as a method, the set of its own same-name methods must
//be in bijection with the contract set (ancestor same-name virtual
//methods + same-name methods of every interface along the chain).
static void CheckOverrideSignatures(const GenericInstanceRegistry &generics,
	SnClassDecl &cls,
	BuildEnvironment &env,
	std::set<std::string> &rejectedNames)
{
	std::vector<const SnInterfaceDecl*> ifaces;
	CollectChainImplements(cls, ifaces);

	//Group own methods by name (names sorted by std::map; each
	//per-name vector keeps declaration order).
	std::map<std::string, std::vector<SnFunction*>> own;
	for (auto &member : cls.Members())
		if (member.Kind() == NK_Function)
			own[member.Name()].push_back(static_cast<SnFunction*>(&member));

	for (auto &kv : own)
		CheckMethodNameContracts(generics, cls, ifaces, kv.first,
			kv.second, env, rejectedNames);
}

//Generic-declaration contract (CheckGenericDeclContract) lives in
//GenericDeclContracts.cpp (2026-10-27 size-guard split). The
//interface-completeness walk (Step 2) lives in
//ModuleBuilderInterfaceContracts.cpp (v0.13.20 size-guard split).

void ModuleBuilder::CheckMethodContracts()
{
	SnNamespace &root = TreeRoot();
	std::vector<SnClassDecl*> classes;
	CollectClasses(root, classes);
	auto &generics = m_upEnv->Registry().DeclaredGenerics();

	//Topmost-first chain processing with inherited rejected-name sets:
	//each class is processed once (after its superclass, if any), and a
	//name rejected higher up is skipped below it. The processed mark is
	//set BEFORE recursing into the superclass — a reported-but-ongoing
	//inheritance cycle (see the chain-walk guards) must not recurse
	//forever here either; pre-order marking leaves the DAG behavior
	//unchanged (parents still process before children).
	std::map<SnClassDecl*, std::set<std::string>> rejectedByClass;
	std::set<SnClassDecl*> processed;
	std::function<void(SnClassDecl*)> process = [&](SnClassDecl *pCls)
	{
		if (!pCls || processed.count(pCls)
			|| pCls->ContainFlags(NF_Imported) || pCls->IsBuiltinClass())
			return;
		processed.insert(pCls);
		process(pCls->SuperClass());
		std::set<std::string> rejected =
			pCls->SuperClass() ? rejectedByClass[pCls->SuperClass()]
				: std::set<std::string>();
		CheckOverrideModifiers(*pCls, *m_upEnv);
		CheckOverrideSignatures(generics, *pCls, *m_upEnv, rejected);
		CheckInterfaceContracts(*pCls, *m_upEnv, rejected);
		CheckGenericDeclContract(*pCls, *m_upEnv);
		//Unconditional: a non-generic class declares generic methods
		//just as well (v0.13.20).
		CheckMethodTypeParamContracts(*pCls, *m_upEnv);
		rejectedByClass[pCls] = std::move(rejected);
	};
	for (auto *pClass : classes)
		process(pClass);
}

} //namespace nlang
