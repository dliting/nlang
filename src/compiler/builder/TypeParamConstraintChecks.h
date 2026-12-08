/*---
    TypeParamConstraintChecks.h — v0.13.19 (spec D-2/D-3): the
    kind-family constraint checks at the argument points. One judgment
    serves the two consumption sites: the instantiation creation throat
    (the class and interface twins — every creation path, stub rebuilds
    included, funnels there, so there is no second checkpoint) and the
    generic free function's inference completion (a free function has
    no creation throat; the shared invoke success tail is its single
    checkpoint).
---*/
#pragma once
#include <nlang/compiler/SnData.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nlang
{

class BuildEnvironment;
class ISourceLocation;
class ModuleRegistry;
class SnField;
class SnFunction;

//v0.13.19 (spec D-3): family membership of one kind byte — the single
//judgment behind every family refusal. Out-of-family kinds
//(interface/struct/enum/array/func/class) fail this membership test
//alone; there are no special-case branches. Exported for the op arms
//and the wire of the later tasks of this version.
bool KindInFamily(uint8_t rtk, TypeParamConstraintFamily family);

//One violating argument position, in the shape the named refusal
//needs.
struct FamilyConstraintViolation
{
	size_t ordinal = 0;
	std::string argSpelling;   //canonical spelling of the argument
	std::string paramName;
	TypeParamConstraintFamily family = TypeParamConstraintFamily::Number;
};

//Position-walk the declared constraints against the argument list.
//True = a family-constrained position carries an out-of-family
//argument; `violation` is filled with the first one. False = every
//checked position holds. The unchecked positions: nominal constraints
//(the next task's argument-point arm) and OPEN positions — an
//unconstrained-placeholder argument is the open-position checks'
//domain, never this walk's.
bool FindFamilyConstraintViolation(const ModuleRegistry &reg,
	const std::vector<std::string> &paramNames,
	const std::vector<SnTypeConstraint> &constraints,
	const std::vector<SnField*> &typeArgs,
	FamilyConstraintViolation &violation);

//The named refusal (spec D-2's shape): the argument, the constraint,
//the parameter and the owning declaration, in the double-quote
//diagnostic family's spelling.
void LogFamilyConstraintViolation(BuildEnvironment &env,
	const ISourceLocation *pLoc,
	const FamilyConstraintViolation &violation,
	const std::string &ownerName);

//v0.13.19 (spec D-2's argument-point arms): the family gate over a
//generic free function's bound type arguments — the one gate behind
//BOTH argument points of a free function (it has no mint throat): the
//invoke channel runs it at the inference completion (the shared
//success tail), and the func-value reference channel runs it right
//after the signature unification fills the arguments (the bare
//BindFuncRefToExpected and the module-qualified UnifyFreeGenericStaticRef
//stamp through the same gate). True = refused: the named diagnostic is
//logged at pLoc and the caller leaves the call or the reference
//unresolved (the sibling gates' contract). No memo — each site is its
//own defect, reported at its own location.
bool RejectViolatedFuncTypeArgs(BuildEnvironment &env,
	const ISourceLocation *pLoc, const SnFunction &func,
	const std::vector<SnField*> &typeArgs);

} //namespace nlang
