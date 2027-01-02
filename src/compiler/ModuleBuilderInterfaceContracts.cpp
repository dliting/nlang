/*---
ModuleBuilderInterfaceContracts.cpp - method-contract (interface
completeness) checking of ModuleBuilder: Step 2 of the two-step
contract pass. Split from ModuleBuilderMethodContracts.cpp (v0.13.20
size-guard split); the same pass gained the own-parameter
implementation ban (spec D-6). The override-signature bijection (Step
1) and the shared signature-comparison primitives live in their own
TUs behind the internal seam (ModuleBuilderChecks.h).
---*/

#include "ModuleBuilder.h"
#include "ModuleBuilderChecks.h"
#include "SyntaxTree.h"
#include "builder/ModuleRegistry.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <set>
#include <string>
#include <vector>

namespace nlang
{

namespace {

//The signature-mismatch tail of the completeness walk: the dispatch
//winner exists but its identity differs from the interface member.
static void ReportInterfaceMismatch(BuildEnvironment &env,
	SnClassDecl &cls, const SnInterfaceDecl &iface,
	const SnFunction &required, const SnFunction &winner)
{
	env.Log(CLL_Error, winner.Location(),
		"The class \"%s\" does not implement the method \"%s\" "
		"required by interface \"%s\" (found \"%s\" with a "
		"different signature).",
		cls.Name().c_str(),
		FormatSignature(required.Name(), required).c_str(),
		iface.Name().c_str(),
		FormatSignature(required.Name(), winner).c_str());
	env.Log(CLL_More, required.Location(),
		"See also the declaration of \"%s.%s\".",
		iface.Name().c_str(),
		FormatSignature(required.Name(), required).c_str());
}

//v0.13.20 (spec D-6): a dispatch winner that declares its own type
//parameters cannot implement the interface method. Interface members
//take no type parameters (the grammar has no arm for them), and an
//interface-typed call site mints no method type-argument row while
//the dispatched generic body reads slot two. The declared-method arm
//of this ban lives in the bijection pre-pass
//(ModuleBuilderMethodContracts.cpp, ReportUnmatchedOwnMethod); this
//walk also sees INHERITED winners, which the declared-method bijection
//never does — one wording, two sites.
static void ReportOwnParamInterfaceBan(BuildEnvironment &env,
	const SnFunction &winner, const SnInterfaceDecl &iface,
	const SnFunction &required)
{
	env.Log(CLL_Error, winner.Location(),
		"The method \"%s\" declares its own type parameters and "
		"cannot implement the interface method \"%s\" required by "
		"interface \"%s\".",
		winner.Name().c_str(),
		FormatSignature(required.Name(), required).c_str(),
		iface.Name().c_str());
	env.Log(CLL_More, required.Location(),
		"See also the declaration of \"%s.%s\".",
		iface.Name().c_str(),
		FormatSignature(required.Name(), required).c_str());
}

//One interface member against its dispatch winner: the FIRST same-name
//method in dispatch order must be fully signature-identical. The
//own-parameter ban fires when the winner carries a method type-
//parameter table and the VALUE surface still matches — the method is
//an implementing shape an interface call site cannot drive, and the
//ban wording is more precise than the mismatch it preempts.
static void CheckInterfaceMemberImplemented(
	const GenericInstanceRegistry &generics,
	SnClassDecl &cls, const SnInterfaceDecl &iface,
	const SnFunction &required, BuildEnvironment &env)
{
	auto *pWinner = cls.FindSignatureWinner(required, generics);
	if (!pWinner)
	{
		//A same-name overload is not the implementation — report the
		//nearest one as the mismatch anchor when it exists.
		auto *pNamesake = cls.FindDispatchWinner(required.Name());
		if (pNamesake)
		{
			if (OwnTypeParamCount(generics, *pNamesake) > 0
				&& ValueSignaturesIdentical(generics, *pNamesake, required))
				ReportOwnParamInterfaceBan(env, *pNamesake, iface, required);
			else
				ReportInterfaceMismatch(env, cls, iface, required,
					*pNamesake);
			return;
		}
		env.Log(CLL_Error, cls.Location(),
			"The class \"%s\" does not implement the method "
			"\"%s\" required by interface \"%s\".",
			cls.Name().c_str(),
			FormatSignature(required.Name(), required).c_str(),
			iface.Name().c_str());
		return;
	}
	return;
}

} //namespace

//Step 2 — interface completeness (upgrade of the former name-only
//CheckInterfaceImplementation): every method of every interface along
//the chain must be implemented by the FIRST same-name method in
//dispatch order, with a fully identical signature (the v0.13.20
//own-parameter ban rides the same walk).
void CheckInterfaceContracts(SnClassDecl &cls, BuildEnvironment &env,
	const std::set<std::string> &rejectedNames)
{
	auto &generics = env.Registry().DeclaredGenerics();
	std::vector<const SnInterfaceDecl*> ifaces;
	CollectChainImplements(cls, ifaces);
	for (auto *pIface : ifaces)
		for (auto &member : pIface->Members())
		{
			if (member.Kind() != NK_Function)
				continue;
			//0.9.10 D2.5: static interface members implement themselves
			//in place and impose no obligation on implementors.
			if (member.ContainFlags(NF_Static))
				continue;
			if (rejectedNames.count(member.Name()))
				continue;
			//const iterator chain (see the contract collection in
			//ModuleBuilderMethodContracts.cpp).
			auto &required = static_cast<const SnFunction&>(member);
			CheckInterfaceMemberImplemented(generics, cls, *pIface,
				required, env);
		}
}

} //namespace nlang
