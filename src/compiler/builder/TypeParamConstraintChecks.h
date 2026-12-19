/*---
    TypeParamConstraintChecks.h — v0.13.19 (spec D-2/D-3): the
    type-parameter constraints at the argument points. Four exported
    pieces serve the consumption sites: the combined position walk
    (family kinds and nominal targets in one pass) behind the
    instantiation creation throats' gates (RejectViolatedClassTypeArgs /
    RejectViolatedInterfaceTypeArgs — every creation path, stub rebuilds
    included, funnels there, so there is no second checkpoint) and the
    generic free function's two argument points (the invoke inference
    completion and the func-value reference channels, both behind the
    one func gate, RejectViolatedFuncTypeArgs);
    the open-position walk (CheckOpenPositionTypeArgs, Task 5) over the
    argument lists' OPEN positions — an argument that is the referencing
    template's own type parameter, judged transitively against that
    parameter's own declared constraint;
    the nominal satisfaction primitive (the same judgment the
    open-position checks consume); and the declaration-side target
    resolution that binds each nominal constraint to its class or
    interface declaration before any argument ever reaches the walks.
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
class ExprResolveAccessor;
class ISourceLocation;
class SnClassDecl;
class SnField;
class SnFunction;
class SnInterfaceDecl;
class SnStructDecl;

//v0.13.19 (spec D-3): family membership of one kind byte — the single
//judgment behind every family refusal. Out-of-family kinds
//(interface/struct/enum/array/func/class) fail this membership test
//alone; there are no special-case branches. The closed walk below is
//the one consumer: the op arms dispatch by the operand kind's own
//primitive tables and the loader bounds-checks the family byte
//itself, so neither goes through this predicate.
bool KindInFamily(uint8_t rtk, TypeParamConstraintFamily family);

//v0.13.19 (spec D-3): the constraint's diagnostic spelling for a family
//constraint: the family's own keyword ("number", "ordered"). Shared by
//the family refusal (the closed walk) and the open-position refusal
//(the restatement diagnosis names the same keyword).
const char *FamilySpellingOf(TypeParamConstraintFamily family);

//v0.13.19 Task 5 (spec D-2's transitive judgment): does one declared
//FAMILY constraint satisfy another — the kind tables' inclusion, number
//⊆ ordered and nothing else. The open-position walk judges a
//referencing declaration's own family promise against the referenced
//template's family requirement with this primitive.
bool FamilySatisfiesFamily(TypeParamConstraintFamily ownerFamily,
	TypeParamConstraintFamily requiredFamily);

//One violating argument position, in the shape the named refusal
//needs. The constraint's spelling is the family's keyword or the
//nominal target's canonical spelling — the refusal message quotes
//whichever the parameter declared.
struct ConstraintViolation
{
	size_t ordinal = 0;
	std::string argSpelling;        //canonical spelling of the argument
	std::string constraintSpelling; //the constraint as the refusal names it
	std::string paramName;
};

//Position-walk the declared constraints against the argument list.
//True = a constrained position carries an argument its constraint
//refuses (a family position out of its kind family, or a nominal
//position an argument of no matching face reaches); `violation` is
//filled with the first one. False = every checked position holds.
//The unchecked positions: OPEN positions — an argument that is the
//owning template's placeholder flowing through is
//CheckOpenPositionTypeArgs' domain (the open-position walk below),
//never this walk's — and nominal constraints whose target never
//bound (the one binding attempt already logged its refusal or
//not-found; source and imported declarations share the same lazy
//binding pass, the wire rebuilding the block on all three row kinds).
bool FindConstraintViolation(BuildEnvironment &env,
	const std::vector<std::string> &paramNames,
	const std::vector<SnTypeConstraintList> &constraints,
	const std::vector<SnField*> &typeArgs, std::vector<ConstraintViolation> &violations);

//v0.13.19 Task 5 (spec D-2's open-position arm): the transitive walk
//over one reference's OPEN argument positions. An argument that is
//the REFERENCING template's own type parameter (an interned
//placeholder) is never judged as a closed position — the placeholder
//carries no face of its own; the judged subject is that parameter's
//own declared constraint, which must promise at least as much as the
//referenced template requires on that position (the C# shape: the
//derived declaration must restate the constraint):
//- an unconstrained position satisfies nothing (refused);
//- a family constraint satisfies a family requirement only when its
//  family is inside it (FamilySatisfiesFamily: number is inside
//  ordered);
//- a nominal constraint satisfies a nominal requirement through the
//  same judgment a closed argument faces (ArgSatisfiesNominal-
//  Constraint, the requirement's target canonicalized against the
//  OPEN argument list, so F-bounded spellings compare like for like);
//  a family promise never satisfies a nominal requirement nor the
//  other way around.
//A referenced position with no constraint walks nothing —
//unconstrained nested references stay green; an unbindable promise or
//requirement (nominal, target never resolved) skips the position — the
//unbound discipline of the closed walk, the owning declaration's own
//refusal already spoke. Violations are named at the REFERENCING
//template's declaration point (its own location), one named
//diagnostic per defect, memoed per (referenced template, argument
//identity) — the RefuseInstanceTypeArgs discipline: the defect is
//declaration-level, so every repeat trip (creation retries, a func
//body's second call) stays silent while the true return keeps
//refusing them. Consumption contract: the free-function gate treats
//true as a refusal (the sibling gates' contract — the call stays
//unresolved); the two creation throats take the diagnostic WITHOUT
//refusing the creation — the open argument keeps flowing through
//exactly as before (an open position is never judged as a closed
//position, and the ok leg's restated declarations must instantiate),
//so the named error at the referencing declaration IS the refusal:
//no instantiation of the shape can slip through a later point (the
//funnel this task closes). True = a violation was found.
bool CheckOpenPositionTypeArgs(BuildEnvironment &env,
	SyntaxNode &referenced, const std::vector<SnField*> &typeArgs);

//The named refusal (spec D-2's shape): the argument, the constraint,
//the parameter and the owning declaration, in the double-quote
//diagnostic family's spelling. pLoc is the USE site the refusal
//anchors at (v0.13.21 Task 7 — the spelled instantiation/call, null
//from internal canonicalizations, which keep the declaration anchor);
//pDeclLoc names the constraint's declaration in the trailing
//parenthetical (omitted when no use site is known — the declaration
//is then the anchor itself).
void LogConstraintViolation(BuildEnvironment &env,
	const ISourceLocation *pLoc, const ISourceLocation *pDeclLoc,
	const ConstraintViolation &violation,
	const std::string &ownerName);

//v0.13.19 (spec D-2's judgment face): does one CONCRETE argument
//satisfy a nominal constraint? A class argument walks its implements
//edges against an interface target and its superclass chain against a
//class target; an interface argument satisfies an interface target by
//identity alone (NLang interfaces have no inheritance slot) and a
//class target never; every other kind (scalar, enum, struct, array,
//func) carries no face a nominal constraint can unlock. An
//instantiated target spelled over the owner's own parameters (the
//F-bounded shape) is canonicalized against ownerTypeArgs before the
//comparison, so the judgment the argument faces is the constraint the
//owner's arguments make of it. Comparison is canonical node identity:
//every creation funnels through the mint throat's (template, arguments)
//cache, so identity is the compiled form of comparing the canonical
//spellings position by position. Task 5's open-position checks consume
//the same primitive.
bool ArgSatisfiesNominalConstraint(ExprResolveAccessor &accessor,
	SnField &arg, const SnTypeConstraint &constraint,
	const std::vector<SnField*> &ownerTypeArgs);

//v0.13.19 Task 4 (spec D-4): the nominal constraint target a
//type-parameter placeholder carries — the shared side-lookup of the
//member-unlock face, read by the resolution arm (candidate and field
//lookups) and the backend (layout and dispatch) alike. The placeholder
//node itself stays empty — the unconstrained shape is pinned
//byte-identical by the err legs — so the owner's constraint list is
//read through the registry's reverse map at the placeholder's own
//parameter position. Returns the bound class or interface target;
//null when the type is not a placeholder, the position is unconstrained
//or family-constrained, or the target never bound (its one binding
//attempt already logged the refusal or not-found — imported
//declarations included: the stub rebuilds the constraint block from
//the wire and the same lazy binding pass resolves the synthesized
//target against the consumer's scope).
SnField* NominalTargetOfPlaceholder(BuildEnvironment &env,
	const SnField &placeholder);

//v0.13.21 (spec D-5): every nominal target of the placeholder's
//conjunction, in declaration order, same-target repeats folded — the
//conjunction's member-unlock face set. The resolution channels search
//the faces in order and the first face answering the member owns it;
//the backend's layout face picks the first class-kind face (interface
//faces carry no instance fields). Empty when the type is not a
//placeholder or the position carries no bound nominal entry.
void CollectNominalTargetsOfPlaceholder(BuildEnvironment &env,
	const SnField &placeholder, std::vector<SnField*> &targets);

//v0.13.19 Task 6 (spec D-3): the FAMILY constraint a type-parameter
//placeholder carries — the resolver-side admission face of the
//kind-dispatched T opcodes (the arithmetic arm this task lands; Task
//7's relational arm reuses the same read). The same registry walk
//NominalTargetOfPlaceholder takes: the owner's constraint list read at
//the placeholder's own parameter position. Returns true with the
//declared family when the constraint is a family constraint; false
//answers every other shape — not a placeholder, or an unconstrained
//or nominal position (an imported declaration's family constraints
//rebuild from the wire on all three row kinds, so the admission
//judges imported templates exactly like source ones).
bool FamilyConstraintOfPlaceholder(BuildEnvironment &env,
	const SnField &placeholder, TypeParamConstraintFamily &family);

//v0.13.19 (spec D-2's argument-point arms): the constraint gate over a
//generic free function's bound type arguments — the one gate behind
//BOTH argument points of a free function (it has no mint throat): the
//invoke channel runs it at the inference completion (the shared
//success tail), and the func-value reference channel runs it right
//after the signature unification fills the arguments (the bare
//BindFuncRefToExpected and the module-qualified UnifyFreeGenericStaticRef
//stamp through the same gate). The gate resolves the function's
//nominal targets first — binding writes the constraint vector, hence
//the non-const signature (a reference from an earlier declaration runs
//ahead of the function's own declaration pass — the v0.13.15 eager
//base-binding discipline). True = refused: the named diagnostic is
//logged at pLoc and the caller leaves the call or the reference
//unresolved (the sibling gates' contract). No memo — each site is its
//own defect, reported at its own location.
bool RejectViolatedFuncTypeArgs(BuildEnvironment &env,
	const ISourceLocation *pLoc, SnFunction &func,
	const std::vector<SnField*> &typeArgs);

//v0.13.19 (spec D-2/D-3): the two creation throats' argument-point gates
//— the class and interface twins of the func gate above, one position
//walk for family kinds and nominal targets. Refusal happens BEFORE the
//two-phase publish, so nothing caches: the refusal is memoed against the
//(template, arguments) key and logged once, and a later reference to
//the same pair does not repeat the identical diagnostic (the depth
//guard's one-defect-one-diagnostic discipline). pUseLoc is the
//spelling site the refusal anchors at (v0.13.21 Task 7; null keeps
//the declaration anchor). True = refused; the creation returns null.
bool RejectViolatedClassTypeArgs(BuildEnvironment &env,
	SnClassDecl &tmpl, const std::vector<SnField*> &typeArgs,
	const ISourceLocation *pUseLoc);
bool RejectViolatedInterfaceTypeArgs(BuildEnvironment &env,
	SnInterfaceDecl &tmpl, const std::vector<SnField*> &typeArgs,
	const ISourceLocation *pUseLoc);

//v0.13.21 (spec D-2): the struct mint's constraint gate — the class
//gate's closed walk verbatim (family and nominal positions), WITHOUT
//the open-position walk: a struct instantiation materializes layout,
//so an open position cannot flow through (the mint refuses outright —
//RejectStructOpenPositionArgs below, called right after this gate by
//GetDeclaredGenericStructDecl). True = refused; the creation returns
//null. pUseLoc is the spelling site (the class gate's contract,
//v0.13.21 Task 7).
bool RejectViolatedStructTypeArgs(BuildEnvironment &env,
	SnStructDecl &tmpl, const std::vector<SnField*> &typeArgs,
	const ISourceLocation *pUseLoc);

//v0.13.21 (spec D-2): the struct mint's open-position refusal — a
//type-parameter placeholder in any argument position cannot close a
//synthesized row (layout needs concrete kinds), so the mint refuses
//with the spec's frozen wording. pFieldContext non-null (a field
//declaration's type is being resolved) names the field-level form;
//null takes the top-level form, anchored at pUseLoc (the spelling
//site). Memoed per (template, arguments) like the sibling refusals —
//a refused mint never caches, so every retry of the same pair stays
//silent while the refusal holds. True = refused.
bool RejectStructOpenPositionArgs(BuildEnvironment &env,
	SnStructDecl &tmpl, const std::vector<SnField*> &typeArgs,
	const SnField *pFieldContext, const ISourceLocation *pUseLoc);

//Resolve every nominal constraint target of a declaration against the
//declaration's own scope, bind the resolved class or interface
//declaration into the constraint (pTargetDecl), and enforce the
//constraint-target face (spec D-2): a class or interface name binds; a
//struct, an enum or another type parameter's name is refused with the
//constraint-position diagnostic; a bare generic declaration name rides
//the existing provide-type-args family; a builtin face class — bare or
//instantiated — is refused (a face class joins no user class chain and
//its only satisfier would be itself, the single-point primitive
//constraint the spec rules out); Object binds like any other class
//(D-1's ruling: the one builtin exception). An unresolvable name
//reports through the existing not-found family. Idempotent: an already
//bound target never re-resolves, so the declaration pass and the
//creation-time completion can both run it (the implements names'
//contract). The three overloads cover every declaration that carries
//type-parameter constraints.
void ResolveTypeParamConstraintTargets(BuildEnvironment &env,
	SnClassDecl &owner);
void ResolveTypeParamConstraintTargets(BuildEnvironment &env,
	SnInterfaceDecl &owner);
void ResolveTypeParamConstraintTargets(BuildEnvironment &env,
	SnFunction &owner);
//v0.13.21: the struct declaration's twin (generic structs declare
//constraint positions like classes do).
void ResolveTypeParamConstraintTargets(BuildEnvironment &env,
	SnStructDecl &owner);

} //namespace nlang
