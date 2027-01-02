/*---
ModuleBuilderChecks.h - internal seam of the ModuleBuilder check
translation units: declarations shared between ModuleBuilderChecks.cpp
and the split check TUs (ModuleBuilderMethodContracts.cpp,
ModuleBuilderStaticNamespace.cpp, ModuleBuilderInterfaceContracts.cpp).
Split from ModuleBuilderChecks.cpp (2026-10-17 maintainability
refactor, zero behavior change).
---*/
#pragma once
#include <set>
#include <string>
#include <vector>

namespace nlang
{

class SnNamespace;
class SnClassDecl;
class SnField;
class SnFieldExpr;
class SnFunction;
class SnInterfaceDecl;
class BuildEnvironment;
class GenericInstanceRegistry;
//struct (not class): MSVC decorates the two differently, so the
//forward declaration here must match the real declaration in
//TypeDef.h or the symbol mangles apart from its callers.
struct ISourceLocation;

//Class collector shared by the circular-inheritance check and the
//method-contract driver (ModuleBuilderMethodContracts.cpp).
//Definition in ModuleBuilderChecks.cpp.
void CollectClasses(SnNamespace &root,
	std::vector<SnClassDecl*> &classes);

//Render a method signature for diagnostics; shared by the contracts
//and static-namespace TUs. Definition in ModuleBuilderChecks.cpp.
//v0.13.20: renders the method's own type-parameter face between the
//name and the parameter list ("pick<R>(class R): class R").
std::string FormatSignature(const std::string &name, const SnFunction &f);

//Interfaces reachable along the inheritance chain of one class, deduped
//by pointer (definition in ModuleBuilderChecks.cpp). Shared by the
//override-signature bijection (ModuleBuilderMethodContracts.cpp) and
//the interface-completeness walk (ModuleBuilderInterfaceContracts.cpp).
void CollectChainImplements(const SnClassDecl &cls,
	std::vector<const SnInterfaceDecl*> &out);

//v0.14.32: `override` validation for one class — mandatory on a
//same-signature method over an inherited virtual/abstract or interface
//method, illegal without such a target (definition in
//ModuleBuilderOverrideContracts.cpp).
void CheckOverrideModifiers(SnClassDecl &cls, BuildEnvironment &env);

//v0.13.20 (spec D-6) — the signature-comparison primitives shared by
//the two method-contract TUs (definitions in ModuleBuilderChecks.cpp).
//TypeExprsIdentical: two type expressions are identical when their
//array-ness matches and their resolved rows are identical under the
//registry's row identity relation (GenericInstanceRegistry::
//TypeRowsIdentical — placeholders by table kind + in-declaration
//ordinal, instantiation shells by template + argument trees; the
//registry interns one node per declaring method/class, so pointer
//comparison alone rejects every same-shape pair). Since the
//duplicate-declaration fix the row relation is the single identity
//this seam and the conflict gate both consume.
bool TypeExprsIdentical(const GenericInstanceRegistry &generics,
	const SnFieldExpr *pA, const SnFieldExpr *pB);
//ValueSignaturesIdentical: the value surface only (static flag, param
//count, per-param and return types). The override-mismatch
//classification reads the value relation alone to name which face of
//the identity differs.
bool ValueSignaturesIdentical(const GenericInstanceRegistry &generics,
	const SnFunction &a, const SnFunction &b);
//SignaturesIdentical: the full override identity — the value surface
//plus the own type-parameter table count.
bool SignaturesIdentical(const GenericInstanceRegistry &generics,
	const SnFunction &a, const SnFunction &b);
//OwnTypeParamCount: the size of a method's own type-parameter table.
//Instantiation clones drop the own names (the clone copies the
//signature only), so their count resolves through the record-owning
//template row.
size_t OwnTypeParamCount(const GenericInstanceRegistry &generics,
	const SnFunction &f);

//Step 2 of the method-contract pass (definition in
//ModuleBuilderInterfaceContracts.cpp): every method of every interface
//along the chain must be implemented by the first same-name method in
//dispatch order with a fully identical signature. v0.13.20 (spec D-6)
//adds the own-parameter implementation ban — a generic method cannot
//implement an interface method; same wording as the bijection
//pre-pass, and this walk also covers inherited dispatch winners.
void CheckInterfaceContracts(SnClassDecl &cls, BuildEnvironment &env,
	const std::set<std::string> &rejectedNames);

//Per-name static-family rules of the method-contract family (definition
//in ModuleBuilderStaticNamespace.cpp): true when an own static claims an
//inherited virtual dispatch slot (0.9.10 D2.4) — the declared Object's
//protocol methods are inherited virtuals like any other since the
//builtin-decls migration.
bool CheckStaticNameRules(SnClassDecl &cls, const std::string &name,
	const std::vector<SnFunction*> &funcs, BuildEnvironment &env);

//Dictionary-model contract for generic class declarations (definition
//in GenericDeclContracts.cpp): members mix freely — bodies, fields and
//native members in one template row. Rejected: a member neither native
//nor with a body, and initializers/default values on bare
//type-parameter-typed members (no concrete kind exists for either).
void CheckGenericDeclContract(SnClassDecl &cls, BuildEnvironment &env);

//v0.13.20: method-level type-parameter contract (definition in
//GenericDeclContracts.cpp): the OWN type-parameter list of a member
//method — arity cap plus three name-collision families (owning-class
//type parameters, the method's own formal parameters, owning-class
//member names). Unlike CheckGenericDeclContract this runs for every
//class, generic or not: a non-generic class declares generic methods
//just as well.
void CheckMethodTypeParamContracts(SnClassDecl &cls,
	BuildEnvironment &env);

//Null unless the declared type is a bare type-parameter reference (T,
//not T[] or List<T>); returns the parameter name (definition in
//GenericDeclContracts.cpp). Shared by the class contract and the
//interface member contract (0.13.1c) — the interface gates read the
//same placeholder binding the class gates do.
const std::string *BareTypeParamName(const SnFieldExpr *pType,
	BuildEnvironment &env);

//0.13.1b: declaration-time cap on a generic declaration's type
//parameters (definition in GenericDeclContracts.cpp) — ordinals are
//0-based and travel one byte per descriptor table, whose top bit is
//the slot selector and whose top value (0xFF) is the no-ordinal
//marker, so each table spans ordinals 0-126. Shared by the class
//path, the free-function path, and — v0.13.20 — the member-method
//path (CheckMethodTypeParamContracts).
void CheckGenericTypeParamCount(const std::vector<std::string> &names,
	const std::string &declName, const ISourceLocation *pLoc,
	BuildEnvironment &env);

//v0.13.21: declaration-time distinctness of a generic declaration's
//type-parameter names (definition in GenericDeclContracts.cpp). A
//duplicate would intern one placeholder for both positions
//(PlaceholderFor keys on the {template, name} pair) and silently bind
//every later reference to the first ordinal — the declaration is
//rejected instead. Shared by every declaring pass: class, free
//function, member method, interface, and (v0.13.21) struct.
void CheckGenericTypeParamNamesDistinct(
	const std::vector<std::string> &names, const std::string &declName,
	const ISourceLocation *pLoc, BuildEnvironment &env);

//A member named like one of the declaration's type parameters would
//shadow the parameter, where the parameter name IS a type in the
//declaration's scope (definition in GenericDeclContracts.cpp). Shared
//by the class and struct declaring passes; declKind spells the
//declaration kind in the diagnostic.
void CheckMemberNotTypeParamName(const std::vector<std::string> &names,
	const char *declKind, const std::string &declName,
	const std::string &memberName, const ISourceLocation *pLoc,
	BuildEnvironment &env);

//v0.12.3: reject arrays of a type parameter at the array-token intern
//entry points (definition in GenericDeclContracts.cpp) — the element
//kind is not representable in the template's shared row, and a token
//interned over the placeholder would fail the registration walk with
//a backend internal error. True = rejected (rule diagnostic logged).
bool RejectTypeParamArrayElement(SnField *pElemField,
	BuildEnvironment &env, const ISourceLocation *pLoc);

} //namespace nlang
