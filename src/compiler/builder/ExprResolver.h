#pragma once
#include "SnExpressions.h"
#include "ModuleRegistry.h"
#include "SyntaxNodeVisitor.h"
#include "BuiltinNames.h"
#include "SnArrayTypeToken.h"
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/TypeArgInference.h>
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/runtime/Flagable.h>
#include <functional>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

enum FindFuncResult
{
	//The function name is not found.
	FFR_FuncNameNotFound,
	//The function is found but the parameter types are not compatible.
	FFR_Incompatible,
	//The function is found and the parameter types are compatible but not 
	//exactly matched, automatic type cast is needed.
	FFR_ApproximateMatch,
	//The function is found and exactly matched, no type cast is needed.
	FFR_ExactMatch
};

enum ExprResolveFlag : uint8
{
	ERF_None = 0,
	//Don't search in using namespaces.
	ERF_IgnoreUsings = 1,
	//Don't search in remote ancestors.
	ERF_SearchInParentOnly = 2,
};

typedef uint8 ExprResolveFlagSet;

//0.13.8 item 5 (Task 4): the single cross-module access admission — the
//registry-aware foreign-namespace gate composed with the geometric
//AllowAccess rules. The accessor's module derives INSIDE
//(OwnerOfContext): every rewire site keeps passing exactly the accessor
//it always checked (they differ per site by design).
inline bool AccessAdmitted(const ModuleRegistry &reg,
	const SnField &member, const SnField &accessor)
{
	const uint32_t accessorModule = reg.OwnerOfContext(accessor);
	if (reg.ForeignNamespaceAccessDenied(member, accessorModule))
		return false;
	//D-2: a foreign namespace-level member is fully decided by the module
	//tier the denial test just cleared — the geometric AllowAccess rules
	//describe class members, and re-applying them to a namespace member
	//would re-reject what the package rule admitted (a namespace-level
	//protected declaration never passes AllowProtectedAccess's class-kind
	//test). Own-module and ownerless members still answer through the
	//geometry.
	if (reg.ForeignNamespaceTierAdmits(member, accessorModule))
		return true;
	//0.13.18 (net split W2): a namespace-level member of the accessor's
	//OWN unit is reachable at every tier from that unit's class bodies
	//too (§3.9.3: within its own unit every member is reachable
	//regardless of access level) — the resolver used to fall through to
	//AllowAccess's class geometry here, which describes class-body
	//members and wrongly rejected the same unit's private/protected
	//free functions and module variables from method/constructor bodies.
	//The owner tag is the only unit-precise discriminator: namespaces
	//inline across units, so a parent-chain comparison (the geometry)
	//cannot tell the units apart. NO_OWNER never passes — ownerless
	//members keep the geometric verdict they always had.
	if (accessorModule != ModuleRegistry::NO_OWNER
		&& reg.OwnerOf(member) == accessorModule
		&& reg.IsNamespaceLevelMember(member))
		return true;
	//0.13.18 (regex split): a public member of a namespace-level type is
	//reachable wherever the type itself is. The type's tier is a module
	//question (spec D-2, §3.9.3: same-unit consumers reach every tier,
	//same-package consumers reach protected), but AllowPublicAccess
	//answers a member's parent chain with class geometry, which reads a
	//top-level protected class as unreachable outside its subclass chain
	//and silently dropped the type's whole static face from every
	//class-body consumer (the regex split's RENode.makeChar and
	//REProg.kOpAlt shapes; free functions survived only through the
	//private-sibling arm of the same walk — the asymmetry the corpus
	//pins away). Asking the enclosing type through this same verdict is
	//where its package admission lives: the walk climbs enclosing type
	//through enclosing namespace up to the root namespace, whose absent
	//parent ends the recursion and whose public-access verdict admits.
	//Members nested
	//one type deeper keep the full geometry (the module tier never
	//speaks for a class-scope declaration), and the member's own
	//protected/private access still rides the geometry below.
	if (member.AccessType() == FA_Public)
	{
		const SyntaxNode *pParent = member.Parent();
		if (pParent != nullptr && pParent->IsField())
		{
			const SnField &enclosing =
				static_cast<const SnField &>(*pParent);
			if (reg.IsNamespaceLevelMember(enclosing)
				&& AccessAdmitted(reg, enclosing, accessor))
				return true;
		}
	}
	return member.AllowAccess(accessor);
}

//FindModuleType wrapped with the foreign non-public admission: a denial
//reads as not-found (rbDenied distinguishes the two, so a site whose
//not-found fallback would re-advertise the private type under a
//misleading name — the qualified ctor-invoke path — can consume with
//the not-a-member wording instead).
inline SnField *FindAdmittedModuleType(const ModuleRegistry &reg,
	const std::string &modulePath, const std::string &typeName,
	uint32_t accessorModule, bool &rbDenied)
{
	rbDenied = false;
	SnField *pType = reg.FindModuleType(modulePath, typeName);
	if (pType != nullptr && reg.ForeignNamespaceAccessDenied(*pType,
		accessorModule))
	{
		rbDenied = true;
		return nullptr;
	}
	return pType;
}

//0.9.10 D2.4: call-form namespaces. A member call through a type name
//only reaches static members; a member call through a value only reaches
//instance members; a bare call is namespace-level.
enum class InvokeReceiverForm
{
	Bare,
	TypeName,
	Value
};
InvokeReceiverForm ClassifyInvokeReceiver(const SnInvokeExpr &invoke);

//0.9.10 D2.4: a receiver expression that names a type (class / interface /
//enum) — that form selects the static namespace. Shared by the invoke and
//member-value channels (definition in ExprResolverInvokeMatch.cpp).
bool ReceiverNamesType(SnExpression *pOuter);

//0.9.10 D2.4: first same-name member of ONE namespace (static vs instance)
//along the receiver's chain — the rebind and cross-namespace diagnostic
//search for the receiver-namespace split (definition in
//ExprResolverInvokeMatch.cpp). No access check: the rebind caller gates
//the result with AllowAccess, the diagnostic callers only pick a message.
SnFunction *FindMethodInNamespace(SyntaxNode *pContext,
	const std::string &name, bool bStatic);

//Array redesign B: pure SHAPE test — identifier, or member access whose
//inner name is an identifier (the lvalue shapes whose Field() binding IS
//the variable/field itself). Array-ness is the IsArrayValued() property
//on SnExpression, not part of this check. Shared with StatementResolver.
bool IsPlainLvalueShape(const SnExpression& expr);

//Array redesign B: depth of the array-type chain (int[] = 1, int[][] = 2).
//Depth >= 2 is a jagged declaration form — an array-of-array has no heap
//layout (multi-dimensional brackets [,] annotate one flat record, they
//do not nest) and the EvalDataType masquerade degrades it twice
//silently — so
//declaration sites reject it (fields/params/return types in
//ResolveDataTypes; local declarations and the for-var/foreach-var
//handlers in StatementResolver — the latter resolve via the visitor where
//an SnArrayTypeExpr never resolves, so their gates are shape-based).
//v0.12.7: the generic spelling counts too (Array<E> = 1 + depth(E), spec
//D12 — Array<Array<int>> is T[][] in generic clothes), so every gate
//above sees both spellings with one predicate.
//Definition lives in ExprResolverTypes.cpp.
int ArrayTypeDepth(const SnFieldExpr* pType);

//v0.13.9 phase 3: true when & on the type is a no-op mark — identity
//reference types (class, interface, interned array token; container and
//Array<E> instantiations are class decls). Slot-copy types (scalars,
//enum, struct, string) bind references with real aliasing semantics
//(spec 3.1). Shared by the reference-binding contract (declaration
//side) and the generic fork warning hook (instantiation points judge
//T& members against the bound type argument with this predicate).
//Definition in ExprResolverValues.cpp.
bool IsRefNoOpType(const SnField *pTypeField);

//v0.13.9 phase 3: & cannot appear in a container/generic type argument
//(the grammar rejects the spelling; only the func-type arms own it), so
//a marked argument reaching a creation path is a bypass — the check
//asserts instead of diagnosing. Shared by the synthetic-builtin and
//user-generic instantiation shells. Definition in ExprResolverValues.cpp.
void AssertNoRefTypeArgs(const std::vector<SnField *> &typeArgs);

//Per-argument reject gate of the generic type-argument loop: void and
//out are func-only features (void only in the return slot, out only on
//parameter slots), and a jagged argument has no VM layout (spec §5.5).
//True = rejected with the named diagnostic. Definition in
//ExprResolverTypeArgs.cpp.
bool RejectInvalidTypeArg(BuildEnvironment &env, SnFieldExpr *pTA,
	const std::string &baseName, bool bFirstArg);

//v0.13.16 Task 5 (D-1): per-argument reject gate of the same loop — a
//type argument of a non-func generic use cannot contain a reference
//parameter (TypeArgDesc carries no ref bit, so the marked signature
//would equate with its by-value twin). func's own slots keep the mark.
//True = rejected with the named "reference parameter" diagnostic.
//Definition in ExprResolverTypeArgs.cpp.
bool RejectRefParamTypeArg(BuildEnvironment &env, SnFieldExpr *pTA,
	const std::string &baseName);

/*
Phase 13: bind a pending bare-function reference (see IsUnboundFuncRef)
to the expected func<...> type of the injection site. Validates the
exact signature, then rebinds the identifier: EvalDataType becomes the
func declaration — codegen detects the bound state structurally (a
value-position identifier whose Field() is an SnFunction) and emits
OP_MakeFunc. The 24 node-flag bits are fully allocated, so pending and
bound states are structural, not flag-based.
\return false after logging a named diagnostic (non-func expected type,
method without receiver, default parameters, imported stub, signature
mismatch) — the caller should stop resolving the statement.
Shared by ExprResolver (argument positions) and StatementResolver
(assignment / return / subscript-store positions).
*/
bool BindFuncRefToExpected(BuildEnvironment &env, SnIdentifierExpr &idExpr,
	SnField *pExpected);

//0.13.10 Task 5: signature unification of a GENERIC declaration against
//an expected func instantiation (the value-binding twin of the invoke
//channel's inference). True = outArgs filled, indexed by type-parameter
//ordinal; false = arity/shape mismatch (the binder's existing
//"does not match the signature" diagnostic stays the report).
bool UnifyGenericFuncRefAgainst(const SnFunction &func,
	SnClassDecl *pFuncDecl, GenericInstanceRegistry &generics,
	std::vector<SnField*> &outArgs);

//0.13.10 Task 5: unify a generic CLASS's type parameters from the
//expected func instantiation's slots (the inferred static-reference
//arm, Tag.tag against func<string>). True = outBindings filled, indexed
//by the class's type-parameter ordinal. On failure rbUnderdetermined
//marks the CS0411 shape: the signature mentions none of the class's
//parameters, so the expected type gives no binding.
bool UnifyClassStaticRefAgainst(const SnFunction &method,
	SnClassDecl &tmpl, SnClassDecl *pFuncDecl,
	GenericInstanceRegistry &generics, std::vector<SnField*> &outBindings,
	bool &rbUnderdetermined);

/*
Phase 13 Step 2: bind a pending bound-method reference (receiver.name in
a value position, see IsUnboundMemberFuncRef) to the expected func<...>
type of the injection site. Selects the handle form exactly like the
direct-call codegen does (virtual / interface-declared methods dispatch
by name at runtime, everything else binds a static function index), with
named rejects for enum receivers, native methods (including native
overrides found by a subclass scan for by-name bindings) and out-carrying
signatures on by-name bindings. On success the member and its inner
identifier carry the func declaration — codegen detects the bound state
structurally, like the unqualified-name form.
\return false after logging a named diagnostic — the caller should stop
resolving the statement.
*/
bool BindMemberFuncRefToExpected(BuildEnvironment &env,
	SnMemberExpr &snMember, SnField *pExpected,
	ExprResolveAccessor *pAccessor = nullptr);

/*
Phase 13: loose pending predicate — true while a bare function
reference carries a non-func EvalDataType (its function's return type).
Consumed ONLY by the ModuleBuilder TU-end sweep, which reports any
reference that never met an expected type; the bind sites (argument /
assignment / return / subscript / init-list positions) use the strict
IsUnboundFuncRef below (review round-1 F1 split — see the .cpp comments
for why a func-typed EvalDataType alone does not prove a binding).
*/
bool IsPendingFuncRef(SyntaxNode &expr);
//Phase 13 (review round-1 F1): strict bind-site predicate — true unless
//the reference's own signature satisfies the func type it carries (a
//func-typed RETURN type leaking through ResolveFieldExprAs is NOT a
//binding). All bind sites use this form; IsPendingFuncRef above is the
//loose form kept for the end-of-build sweep only.
bool IsUnboundFuncRef(SyntaxNode &expr);
//Phase 13 Step 2: strict bind-site predicate for receiver-bound method
//references (receiver.name in a value position whose inner name resolved
//to a class/interface/enum method). Same F1 discipline as
//IsUnboundFuncRef; the bind sites pair it with
//BindMemberFuncRefToExpected above.
bool IsUnboundMemberFuncRef(SyntaxNode &expr);
//v2.2: a function owned by a namespace — or by nothing at all, for a
//detached imported stub that never joined the consumer root — is a
//module-qualified free function (lib.seven): referenced without a
//receiver, so wording and codegen split on this form everywhere the
//member func-reference channel branches (the VM side keeps its own
//static copy in EmitExprMember.cpp: subsystem boundary).
inline bool IsModuleOwnedFunction(const SnField &func)
{
	auto *pOwner = func.Parent();
	return pOwner == nullptr || pOwner->Kind() == NK_Namespace;
}
//0.9.14 D-new-3: the receiverless arm of the member func-reference
//channel — a module-owned free function (`lib.seven`) or a static method
//(`B.f` through the type name, bare `f` inside the owning class). Both
//carry no receiver and always take the static OP_MakeFunc form; wording
//and gate checks branch on this predicate (the VM side keeps its own
//static copy in EmitExprMember.cpp: subsystem boundary).
//Class-decl collector shared by the func-ref bind TUs (walks the
//subtree, collects NK_ClassDecl nodes depth-first).
void CollectClassDecls(SyntaxNode &node, std::vector<SnClassDecl*> &out);

inline bool IsReceiverlessFuncRefTarget(const SnField &func)
{
	return IsModuleOwnedFunction(func) || func.ContainFlags(NF_Static);
}
//Phase 13 (review round-1 F7): type arguments of a generic instantiation
//(List<T> → {T}, Dict<K,V> → {K,V}; empty otherwise). Shared with
//StatementResolver's Dict subscript-store bind site. Pure node reads
//(the node carries its type args and out flags); the CREATE functions
//below take the per-build registry.
std::vector<SnField*> GetGenericTypeArgs(SnClassDecl* pClass);
//Phase 13: out-flag read of a func instantiation (parallel to
//GetGenericTypeArgs; default-empty on miss).
//Definition in ExprResolverGenerics.cpp.
//v0.13.9 phase 3: &-mark read of a func instantiation (same parallel
//discipline; default-empty on miss).
//Definition in ExprResolverGenerics.cpp.
const std::vector<uint8>& GetGenericRefFlags(SnClassDecl* pClass);
//D9 fork warning: declared-template instantiation point check — a T&
//formal whose argument binds an identity type warns (writes reach only
//the local formal). Definition in RefBindJudgment.cpp. The struct twin
//covers the struct ctor's T& formals (v0.13.21).
void WarnIdentityRefFormals(BuildEnvironment &env, const SnClassDecl &tmpl,
	const std::vector<SnField*> &typeArgs, const ISourceLocation *pLoc);
void WarnIdentityRefFormals(BuildEnvironment &env, const SnStructDecl &tmpl,
	const std::vector<SnField*> &typeArgs, const ISourceLocation *pLoc);

//The resolved SuperName's shared binding contract (face reject, const
//inheritance, the not-a-class diagnostic and the SuperClass bind
//itself) — one authority for the two binding
//sites: the class pass and the generic-instantiation completion, whose
//creation can fire ahead of the class pass. Requires a SuperName.
//Definition in ExprResolverBuiltinClasses.cpp.
void BindSuperclassIfClass(BuildEnvironment &env, SnClassDecl &sn);

//Reference-only use below; definition in ScriptLocation.h.
class ScriptLocation;

//Reference-only use below; definition in ModuleRegistry.h.
class ModuleRegistry;

//Reference-only use below; definition in
//nlang/compiler/GenericInstanceRegistry.h.
class GenericInstanceRegistry;

//Reference-only use below; definition in SnMisc.h.
class SnNamespace;

//Helpers shared across the ExprResolver*.cpp TUs (2026-09-25/26 splits).
//Definitions live across those TUs; builder-internal.
bool HasNamedArgument(SnInvokeExpr& invoke);
size_t ArgCountOf(SnInvokeExpr& invoke);
bool HasOutArgument(SnInvokeExpr& invoke);
std::string JoinDots(const std::vector<std::string>& segs);
std::vector<std::string> SplitDots(const std::string& dotted);
std::vector<std::string> OuterIdentifierChain(
	const SnMemberExpr& snMember);
bool IsGenericClassDecl(SnClassDecl* pClass);
SnClassDecl* GetGenericClassDecl(ModuleRegistry& reg,
	const std::string& baseName,
	const std::vector<SnField*>& typeArgs,
	const std::vector<uint8>& refFlags, const ISourceLocation* pLoc);
//Location pass-through for on-demand created decls (built-in classes,
//generic instantiations): the caller's location when one exists, the
//fallback otherwise. Polymorphic locations must flow through
//ISourceLocation — punning to ScriptLocation reads past the end of the
//smaller imported-module location object. Definition in
//ExprResolverBuiltinClasses.cpp.
const ISourceLocation& DeclLocation(const ISourceLocation* pLoc,
	ScriptLocation& fallback);
bool IsFuncTypeDecl(SnField *pType);
//0.9.0: the bare `{...}` node of an expression whose target type is not
//set yet — the shared entry point of target-type inference (deferred
//call arguments, nested entries, statement-side propagation). Null when
//the expression is not a brace list awaiting a target. Definition in
//ExprResolverInitList.cpp.
SnInitListExpr *UntypedInitListOf(SnExpression &expr);
//0.13.10: the lambda counterpart of UntypedInitListOf — the node whose
//expected function type can only come from its parent (the deferred
//call arguments, the statement-side propagations). Null when the
//expression is not a lambda awaiting a target. Definition in
//ExprResolverLambda.cpp.
SnLambdaExpr *UntypedLambdaOf(SnExpression &expr);
//v0.13.14 (T6, D7): the deferred-actual roster — the untyped shapes
//whose type can only come from the chosen formal's post-binding
//publication. ONE function shared by CollectDeferredArgs and the
//call-site inference's stage-1 skip so the two rosters cannot drift.
//Definition in ExprResolverInvoke.cpp.
bool IsDeferredInvokeActual(const SnExpression &expr);
//0.13.10: the deferred arguments of an invoke — the untyped shapes whose
//target type can only come from the chosen overload's formal (the bare
//brace argument and the lambda). Shared by the bare call path and the
//eager caller-scope prologues (member-receiver, module-qualified), which
//skip exactly these. Definition in ExprResolverInvoke.cpp.
std::vector<SnExpression*> CollectDeferredArgs(SnInvokeExpr &invoke);
//v0.13.13a D-2(b): the new-expression twin — the same untyped shapes
//over the ctor actuals of `new T(args)` / `T<A>(args)` (the class-name
//child of the Args() view is not an argument). Definition in
//ExprResolverInvoke.cpp.
std::vector<SnExpression*> CollectDeferredArgs(SnNewExpr &newExpr);
//0.13.10: the failure-tail sweep of the qualified/thread paths — a
//consumed member stops the walker, so an unclaimed deferred argument
//resolves here for its missing-target diagnostic (the bare path's
//AcceptDeferredArgs contract). Definition in ExprResolverInvoke.cpp.
void SweepDeferredInvokeArgs(ISyntaxNodeVisitor &visitor,
	SnInvokeExpr &invoke);
//The sweep of an already-collected deferred-argument list — the
//SweepDeferredInvokeArgs body without the re-collect, exported for the
//paths that hold the list from their ResolveExpressionList skip list
//(the new-expression ctor arm, the constructor binding tails).
//Idempotent — resolved arguments drop out. Definition in
//ExprResolverInvoke.cpp.
void AcceptDeferredArgs(ISyntaxNodeVisitor &visitor,
	const std::vector<SnExpression*> &deferredArgs);
//0.9.0: the target shapes a collection initializer lowers to — array
//tokens, structs, List/Dict instantiations, non-builtin user classes.
//Scalars / string / func types / builtin classes / interfaces / enums
//are false (the emitter would leave the target slot unstaged). Single
//authority shared by the init-list target gate and the bare-brace
//argument admission (ExprResolverBinding.cpp). Definition in
//ExprResolverInitList.cpp.
bool IsInitListTargetShape(SnField *pType);
//The stamped type row for an array init-list target: the interned
//rank-1 token over the ELEMENT row — the token spelling stamps as-is,
//every other array-typed shape creates. Definition beside the upstream
//peel that produces its input shapes, ExprResolverInitListTarget.cpp.
SnField *CreateInitListTypeRow(SnField *pTargetField,
    BuildEnvironment &env);
//0.10.10: the slot types init-list entries bind against — the array
//element type / the List value slot / the Dict key+value slots. Both
//null = the target types its entries per field (struct/class).
struct InitListSlotTypes
{
	SnField *pKeyType = nullptr;
	SnField *pValueType = nullptr;
};
bool IsBarePoolScope(const SyntaxNode &scope);
//0.9.x shadow guard: the binding kinds a TYPE-position name (SnNameExpr)
//may take — type declarations (IsTypeField: the NF_Type|NF_Field family)
//or a namespace (using heads; namespaces carry no NF_Type). Everything
//else (locals, params, class fields, functions, enum members) is a value
//binding that must not hijack a type position. Definition in
//ExprResolverMemberFields.cpp.
bool IsTypeOrNamespaceBinding(const SnField *pField);
//2026-09-26 second split: builtin-class creation and the func signature
//match are consumed from the Values/New and Cast TUs respectively.
SnClassDecl* GetBuiltinClassDecl(ModuleRegistry& reg,
	const std::string& name, const ISourceLocation* pLoc);
bool FuncRefMatchesDecl(const SnFunction &func, SnClassDecl *pFuncDecl);

//Library declaration symbol (nlang_langservice); the stdlib-call
//resolution reads signatures (param/return types, arity) from it.
namespace langservice { struct SymbolInfo; }

//Scope kinds of the invoke candidate scan (defined in SnMisc.h); forward
//declarations suffice for the reference parameters below.
class SnFunctionParentField;
class SnEnumDecl;

//The maximum number of concurrently-nested generic instantiations (a
//template family where each member names the next template chains one
//creation per link). C++-template-depth magnitude: deep enough for real
//container layering, low enough that a runaway self-referential chain
//(A<A<T>> inside A<T>) dies with a diagnostic instead of a stack
//overflow.
constexpr int kMaxGenericInstantiationDepth = 16;


/*
0.13.10: the lambda block body's resolution back-channel. The statement
resolver owns the statement machinery (locals, returns) the expression
accessor lacks, so the lambda typing arm hands it the block. Implemented
by StatementResolveAccessor, which wires itself at construction.
*/
class ILambdaBodyResolver
{
public:
	virtual ~ILambdaBodyResolver() = default;
	virtual void ResolveLambdaBlockBody(SnLambdaExpr &lambda) = 0;
};


/*
The syntax node accessor for expression resolving.
This class should be used with \a ExprResolver.
*/
class ExprResolveAccessor : public ChildNodeListController, 
	public Flagable<uint8>
{
	friend class ExprResolver;
public:
	//Implicit-lowering invoke: resolve the params, then bind the callee
	//from an explicit package-wide candidate set (the physical module
	//that declares it is not part of the language contract). Sets the
	//invoke's field, bindings and result type so codegen sees an
	//ordinary resolved call; false = a diagnostic fired.
	bool ResolveLoweredInvoke(SnInvokeExpr &invoke,
		const std::vector<SnFunction*> &candidates);

	void Access(SnLiteralExpr &);

	void Access(SnNameExpr &);

	void Access(SnArrayTypeExpr &);

	//Phase 8e-3: resolve `List<T>` (and future built-in generics).
	//Creates or fetches a cached synthetic SnClassDecl per (base, typeArgs)
	//tuple to preserve pointer identity for CalcTypeDistance.
	void Access(SnGenericTypeExpr &);

	//Phase 4b: resolve a qualified type reference "ns.Type" in a type
	//position (library-defined class/struct/enum/interface).
	void Access(SnQualifiedTypeExpr &);

	void Access(SnIdentifierExpr &);

	void Access(SnInvokeExpr &);

	//Phase 9c: resolve a named argument `name = expr` at a call site.
	//Resolves the inner expression and propagates its EvalDataType so
	//the parent SnInvokeExpr sees the value's type for overload matching.
	//The name itself is consumed by TryBindArgs when matching formals.
	void Access(SnNamedArgExpr &);

	//v0.13.9 phase 4: the out argument marker is retired — a pure
	//diagnostic arm that rejects `out ident` at a call site and points
	//at the reference-formal spelling.
	void Access(SnOutArgExpr &);

	void Access(SnMemberExpr &);

	void Access(SnCastExpr &);

	//Phase 8e-1.5: resolve `expr as T` cast expression.
	void Access(SnAsExpr &);

	//Resolve binary/unary operator expression.
	void Access(SnBinaryExpr &);

	//Resolve new expression.
	void Access(SnNewExpr &);
	//Resolve new array expression.
	void Access(SnNewArrayExpr &);

	//Phase 8e-6: resolve collection initializer (bare [..] or new T{..}).
	//For bare form, uses InferredTarget set by AssignStmt resolver.
	void Access(SnInitListExpr &);

	//Resolve subscript expression.
	void Access(SnSubscriptExpr &);

	//v0.12.7 Task 11: resolve a slice item h[:s[:st]] inside a subscript
	//list. Every present part must resolve to an integer; the item
	//itself carries Int32 (a marker for the parent's view typing).
	void Access(SnSliceItemExpr &);

	//Resolve this expression.
	void Access(SnThisExpr &);

	//Resolve typeName(Type): concrete types fold to the canonical
	//spelling; type-parameter operands read the receiver's
	//instantiation at run time (rejected in static members).
	void Access(SnTypeNameExpr &);

	//Resolve default(Type) (v0.13.20, spec D-9): a bare type parameter
	//takes the runtime arm (the routed ordinal); every concrete kind
	//folds to the compile-time zero, lowered by kind at emission.
	void Access(SnDefaultExpr &);

	//0.13.10: resolve a lambda `(p) -> body`. Current scope: the
	//parameter-shape gate — every cover-list item that arrived as a raw
	//expression is rejected by name (spec §3.5). Typing through the
	//expected-type channel lands in the same entry.
	void Access(SnLambdaExpr &);

	//Resolve class declaration.
	void Access(SnClassDecl &);

	//Resolve interface declaration (resolve method signatures only).
	void Access(SnInterfaceDecl &);

	//Resolve class field.
	void Access(SnClassField &);

	//Default action.
	void Access(SyntaxNode &)
	{
		NLANG_ASSERT(false && "invalid expression.");
	}

	//0.13.10 Task 5: the inferred static-reference arm (Tag.tag against
	//an expected func<...>): unify the CLASS's type parameters from the
	//expected func slots, create/adopt the instantiation through
	//GetDeclaredGenericClassDecl, and rebind the member pair to the
	//clone — the explicit-spelling shape. False = unification mismatch
	//(the named diagnostic is logged; the caller stops the statement).
	bool BindInferredGenericStaticClone(BuildEnvironment &env,
		SnMemberExpr &snMember, SnFunction &tmplMethod, SnClassDecl &tmpl,
		SnClassDecl *pFuncDecl);

	/*
	v0.13.14 (T6): the generic-receiver CALL rewrite's probe (the
	StatementResolver pre-pass's hook). A QualifiedGenericReceiver
	constructor shape (`wide<int>(7)`, `lib.identity<int>(7)`) parses as
	an SnNewExpr whose class name is an SnGenericTypeExpr; when the head
	names an ADMITTED generic free function at this site, the call is
	what the user wrote — rewrite the node into the invoke (plus the
	member chain for the qualified form) carrying the whole detached
	head. The probe derives its own context from the tree (the nearest
	SnFunction ancestor as accessor, OwnerOfContext for the module);
	local variables are invisible to it by design — the spelling is a
	call, so post-rewrite resolution follows the language's value-first
	invoke semantics. True = the node was rewritten (the old shell is
	gone); false = leave today's path (construction, misread shape,
	non-generic or inadmissible head).
	Definition in ExprResolverGenericRewrite.cpp.
	*/
	bool MaybeRewriteGenericFunctionCall(SnNewExpr &newExpr);

	//One type argument substituted against a creation's argument
	//vector: a placeholder maps to the creation's concrete arg, a
	//nested instantiation re-creates with substituted arguments (the
	//class and interface registry channels both carry the
	//instance→template reverse lookup), a concrete argument passes
	//through. v0.13.19 (spec D-2): public — the nominal-constraint
	//satisfaction primitive (TypeParamConstraintChecks.cpp) rides the
	//same canonicalization the implements edges do, so an F-bounded
	//target and an implements edge judge one canonical node.
	SnField* SubstitutedEdgeTypeArg(SnField* pArg,
		const std::vector<SnField*>& typeArgs);
private:
	explicit ExprResolveAccessor(BuildEnvironment &env) : m_Env(env),
		m_pVisitor(nullptr), m_pContext(nullptr), m_pAccessor(nullptr)
	{
	}

	//Resolve every expression in the list, skipping already-resolved ones
	//and anything in pDeferredArgs — the bare brace arguments that wait
	//for the callee's formal type (0.9.0). Null skips nothing. The exit
	//applies the identity-rescue stashes targeting this list. The list
	//view type varies with the owner shape (new-expr args vs. invoke
	//params — 0.13.13a D-3 filters the postfix callee out of the
	//latter), so the machinery is generic over it; the definition lives
	//in ExprResolver.cpp with an explicit instantiation per list type.
	template <class LIST_T>
	bool ResolveExpressionList(LIST_T &exprs,
		const std::vector<SnExpression*> *pDeferredArgs = nullptr);

	//0.13.1c identity rescue: one staged splice. The fragment parse of a
	//misread `a<b, c>(d)` shape succeeded; its rescued arguments wait in
	//rescued (ownership unassigned) while the owning list finishes the
	//current pass — splicing mid-pass would walk a live list. Apply
	//(from ResolveExpressionList's exit) detaches the misread node,
	//splices the rescued arguments in its place, and resolves them.
	struct RescueStash
	{
		//Identity token of the target list: the address of the list
		//view object whose ResolveExpressionList exit applies this
		//splice. Void because the concrete view type differs between
		//the owner shapes (0.13.13a D-3); comparison happens from the
		//template context where &exprs converts implicitly.
		void *pList;
		SnNewExpr *pMisread;
		std::vector<SnExpression*> rescued;
	};

	//0.13.1c identity rescue: the head resolved to a value, so the type
	//reading of the shape is falsified and the comparison reading is the
	//only sound one. Re-parses the span's verbatim source bytes in
	//forced comparison reading. True = splice staged for the owning
	//list's exit; false = fall back to the 0.13.1b diagnostic.
	bool TryRescueComparisonReading(SnGenericTypeExpr &genType);

	//The value-head arm of LogDeclaredGenericMiss (extracted for the
	//source-size guard): a function head says calls carry no
	//type-argument spelling; any other value head tries the comparison
	//rescue first and names the parenthesized fix on failure.
	bool LogValueHeadMiss(SnGenericTypeExpr &genType,
		const std::string &baseName, SnField *pValueHead);

	//0.13.1c identity rescue: apply the staged splices targeting this
	//list, then the caller recomputes the list's resolution result over
	//the repaired children. Generic over the list view type like its
	//caller (the splice itself works at the raw Children() level).
	template <class LIST_T>
	void ApplyRescueStash(LIST_T &exprs);

	std::vector<RescueStash> m_rescueStash;

	//0.9.0: argument prologue of Access(SnInvokeExpr&) — collects the
	//deferred arguments (untyped brace shapes, 0.13.10 also lambdas)
	//into the out vector, resolves every other argument, and validates
	//the call syntax. False = the call is consumed as failed (the sweep
	//already reported the deferred args).
	bool ResolveInvokeArguments(SnInvokeExpr &snInvoke,
		std::vector<SnExpression*> &deferredArgs);

	//Chosen-callee admission gates of Access(SnInvokeExpr&) — the Phase
	//9e out-on-dispatched veto and the Phase 12 bare-method reject.
	//False = rejected (diagnostic logged, brace-arg sweep run).
	bool AdmitChosenCallee(SnInvokeExpr &snInvoke, SnFunction *pCallee,
		const std::vector<FormalBinding> &bindings,
		const std::vector<SnExpression*> &deferredArgs);

	//0.7.3 B: token binder at the binding tails. The array-valued
	//property is derived from the interned SnArrayTypeToken carried in
	//EvalDataType; declaration-channel shapes already carry the token,
	//the arms create it for fresh allocations and container element
	//shapes. An accessor member (not a free function) because writing
	//EvalDataType needs the SnExpression friendship.
	void BindArrayTypeToken(SnExpression &expr);

	//2026-09-26 decomposition of Access(SnAsExpr&): the array-operand
	//guard and the cast-kind adjudication (the shape-decided arm + the two
	//reject families). Each returns true when the expression is
	//consumed (rejected with a named diagnostic, or resolved as a
	//shape-decided rendering); false falls through to the binding tail.
	bool RejectAsArrayOperand(SnAsExpr &sn);
	//v0.14.31: `expr is Type` resolution — validates the operand/target
	//shapes and records the bool result type. True when the expression is
	//fully resolved (or a diagnostic was logged).
	bool ResolveIsTypeTest(SnAsExpr &sn, SnField *pSrcType,
		SnField *pTgtType);
	bool ResolveAsCastKind(SnAsExpr &sn, SnField *pSrcType,
		SnField *pTgtType, TypeCastKind kind);
	//0.13.11 split of ResolveAsCastKind: the two `as` verdicts the operand
	//and target shapes decide on their own — the typed null (`null as T[]`,
	//v0.12.7) and the function-value rendering (`f as string`, Phase 13) —
	//both settled before the conversion-matrix verdict is consulted.
	bool TryResolveAsShapeCase(SnAsExpr &sn, SnField *pSrcType,
		SnField *pTgtType);

	//2026-10-29 decomposition of Access(SnAsExpr&): resolve the cast
	//target and run its type-position gate (the v0.12.2 face gate — a
	//face class target has no runtime shape to cast to). Returns the
	//target field, or nullptr when unresolved/rejected (diagnostic
	//logged).
	SnField* ResolveAsCastTarget(SnAsExpr &sn);

	/*
	Module import visibility (spec §6.2 rule 5): resolve a dotted call
	chain (utils.helper.help(), lib.add(2,3)) against the module registry
	when the leftmost identifier resolves as nothing else (no local, field
	or type — m12 excludes function candidates so a cross-directory
	function name never shadows a module path's first segment). v1 shape:
	the chain is exactly module path + function name; qualified VALUE
	access is out of scope. Returns false when the chain does not match
	the module fallback's contract — the normal resolution path keeps the
	expression. Every matching branch consumes the member (resolved or
	diagnosed).
	*/
	bool TryResolveModuleQualified(SnMemberExpr &snMember);

	//Non-function field probe for the priority test above: true when the
	//name resolves as a local / field / type in the current context.
	bool ProbeNonFunctionField(const std::string &name);

	//spec §6.2 last line: after a failed class-path resolution, note the
	//module path sharing the name (silent when none does).
	void MaybeLogModuleHint(const std::string &name);

	//D10 (concurrency import redesign): an unqualified-name miss where a stamped
	//package declares the name — note the package and the import fix.
	//True = note logged (the caller suppresses the generic visibility /
	//module-path guesses: a package hit is the specific answer). With a
	//node key the note dedupes through LogClassLevelDiag alongside the
	//miss it accompanies.
	bool MaybeLogPackageHint(const std::string &name,
		const void* pDedupKey = nullptr);

	//spec D-9 (0.13.14d): a qualified name whose package prefix resolved but
	//whose member did not — name the sub-module that declares the member and
	//the import that would have admitted it. Candidates the TU already
	//imported drop out, so the advice never repeats an import line the file
	//has. True = note logged (the miss's own wording stays as it was).
	bool MaybeLogSubmoduleHint(const std::string &packagePath,
		const std::string &memberName);

	//v0.13.25 B3 (spec §2.2): the type-qualified member-miss note — the
	//owner-type dimension of the reverse lookup (SubModulesDeclaringType-
	//Member). The core takes the receiver TYPE declaration plus the
	//member name; the identifier and invoke wrappers derive the receiver
	//from the enclosing member expression and no-op unless it binds a type
	//(an enum member re-anchors to its owning enum, mirroring the receiver
	//switch). The emission points are terminal sites only — the bare-name
	//fallback's tail and the invoke-failure arm — never a mid-chain
	//decline (the qualified route's decline is not terminal: the generic
	//path can still resolve the chain through the module-variable arms).
	//A struct receiver keeps a distinguishing wording instead of a
	//candidate list. Dedup rides the class-level key family on the member
	//expression, so a re-walk prints the note once.
	bool MaybeLogTypeMemberHint(SyntaxNode &keySite,
		SnField *pReceiverType, const std::string &memberName);
	bool MaybeLogTypeMemberHint(SnIdentifierExpr &idExpr);
	bool MaybeLogTypeMemberHint(SnInvokeExpr &invoke);

	//0.9.10: nearest enclosing function of the current resolution context —
	//the static-method gates (this / implicit this) inspect its NF_Static
	//flag. Null at namespace/module scope.
	SnFunction *EnclosingFunction() const;

	//0.9.10: an unqualified name that binds to a class field is the implicit
	//this.field form — rejected inside a static method. True = rejected
	//with its diagnostic.
	bool RejectImplicitThisInStatic(SnIdentifierExpr &idExpr, SnField *pField);

	//0.9.10 D2.4: the member VALUE channel (receiver.name with no invoke)
	//shares the invoke path's receiver-namespace split. The plain identifier
	//search is namespace-blind — it walks the receiver's whole chain, so an
	//own static shadows an inherited instance method and a static-only name
	//binds as a receiver-bearing handle (silent garbage at runtime). Called
	//from Access(SnIdentifierExpr) with the receiver context active; rebinds
	//rpField in place when the receiver form's own namespace holds the
	//same-name member. False = rejected with its diagnostic.
	bool ApplyReceiverNamespaceFilter(SnIdentifierExpr &idExpr,
		SnField *&rpField);

	//0.9.10 D3.4: an interface constant is referenced only through the
	//qualified `I.NAME` member form. True = the bare binding was
	//rejected with the qualification hint.
	bool RejectBareInterfaceConstant(SnIdentifierExpr &idExpr,
		SnField &field);

	void ResolveFieldExprAs(SnFieldExpr &expr, SnField *pField);

	/*
	Member-expression resolution phases (the Access(SnMemberExpr&)
	decomposition): the accessor is a thin orchestrator running these in
	order; each Try* phase returns true when it consumed the expression
	(resolved or diagnosed — the builtin by-name families log their own
	errors), false to fall through to the next phase. pSavedContext
	threads the caller's scope: every consuming path restores m_pContext
	from it before returning.
	*/
	bool TryResolveMemberHead(SnMemberExpr &snMember,
		SnExpression *pOuterExpr);
	//The module/package-path arm run of the chain head (split from
	//TryResolveMemberHead for the 50-line function cap).
	bool TryResolveModulePathHeads(SnMemberExpr &snMember);
	//v0.12.6: rebind a constructor-shadowed class-name qualifier to the
	//owning type (see ExprResolverMember.cpp) before the receiver
	//context switch classifies it.
	void RebindCtorShadowedQualifier(SnMemberExpr &snMember);
	void SwitchContextToReceiver(SnMemberExpr &snMember);
	bool RejectVoidReceiverMemberAccess(SnMemberExpr &snMember,
		SyntaxNode *pSavedContext);
	bool RejectArrayReceiverMethodCall(SnMemberExpr &snMember,
		SnExpression *pOuterExpr, SyntaxNode *pSavedContext);
	bool TryResolveStringBuiltinMethod(SnMemberExpr &snMember,
		SnFieldExpr *pInnerExpr, SyntaxNode *pSavedContext);
	//0.13.4 field-side sibling: `string.EMPTY` — bind a prelude String
	//face static const through the keyword-type qualifier.
	bool TryResolveStringBuiltinConstant(SnMemberExpr &snMember,
		SnFieldExpr *pInnerExpr, SyntaxNode *pSavedContext);
	//v0.12.2 face bridges (String here, Array in Task 3): per-argument
	//kind policy from the DECLARED formals, and the resolve tail binding
	//the declared return type. Shared shape — the emitter keeps its
	//name-keyed fast paths (declarations are the interface, opcodes the
	//implementation).
	void CheckFaceArgKinds(SnInvokeExpr &invoke, SnFunction &fn,
		const char *ownerName);
	void BindFaceMethodResult(SnMemberExpr &snMember,
		SnFieldExpr *pInnerExpr, SnFunction &fn);
	bool TryResolveArrayLengthMethod(SnMemberExpr &snMember,
		SnExpression *pOuterExpr, SnFieldExpr *pInnerExpr,
		SyntaxNode *pSavedContext);
	bool TryResolveArrayBuiltinInvoke(SnMemberExpr &snMember,
		SnFieldExpr *pInnerExpr, SnInvokeExpr &invoke,
		SyntaxNode *pSavedContext);
	SnField *ResolveStreamSpecialTypeArg(SnInvokeExpr &invoke,
		NodeKind wantKind, const char *pMethodDisp,
		SyntaxNode *pSavedContext);
	void ResolveStreamMethodTail(SnMemberExpr &snMember,
		SnFieldExpr *pInnerExpr, SnInvokeExpr &invoke,
		const std::string &name, NodeKind retKind,
		SyntaxNode *pSavedContext);
	//v0.12.7 Task 8.5: only the four serialization specials resolve
	//by name (the io.n declarations cannot express their semantics);
	//the ordinary stream methods resolve through their declared
	//signatures like any native class member.
	bool TryResolveStreamBuiltinMethod(SnMemberExpr &snMember,
		SnFieldExpr *pInnerExpr, SyntaxNode *pSavedContext);
	//Access's builtin by-name method families, historical dispatch order
	//(extracted for the 50-line function budget).
	bool TryResolveBuiltinMethodFamilies(SnMemberExpr &snMember,
		SnExpression *pOuterExpr, SnFieldExpr *pInnerExpr,
		SyntaxNode *pSavedContext);
	//0.9.10 D2.4: type-name receiver calling an instance method with no
	//same-name static — kept for the non-class toString family's enum
	//type-name guard. Logs the diagnostic, restores the context, returns
	//true.
	bool RejectTypeNameProtocolCall(SnInvokeExpr &invoke,
		const std::string &name, SyntaxNode *pSavedContext);
	bool IsNonClassToStringReceiver(SnMemberExpr &snMember);
	bool TryResolveNonClassToString(SnMemberExpr &snMember,
		SnFieldExpr *pInnerExpr, SyntaxNode *pSavedContext);
	//Phase-2 D5: the func<...> handle face (toString only) — the last
	//by-name-dispatched synthetic family. The container four left with
	//their declared templates (ExprResolverMemberFunc.cpp).
	bool TryResolveFuncHandleMethod(SnMemberExpr &snMember,
		SnFieldExpr *pInnerExpr, SyntaxNode *pSavedContext);
	void ResolveInvokeArgsInCallerScope(SnFieldExpr *pInnerExpr,
		SyntaxNode *pSavedContext);
	//v0.13.20 Task 4 fix round (review F1): the spelled head's twin of
	//the argument carve-out above — resolve a member-receiver invoke's
	//EXPLICIT TYPE-ARGUMENT HEAD expressions in the caller's scope
	//(resolve only; extraction/validation stay at the convergence
	//point, TryResolveGenericTypeArgs).
	void ResolveExplicitHeadInCallerScope(SnFieldExpr *pInnerExpr,
		SyntaxNode *pSavedContext);
	void FinishResolvedMember(SnMemberExpr &snMember,
		SnFieldExpr *pInnerExpr);
	//Round-12/14 shared rejection for the builtin by-name method families:
	//named arguments cannot bind by-name dispatch, out arguments can never
	//write back through pResult-only intrinsics. Logs only — the calling
	//phase owns the m_pContext restore; returns true when rejected.
	bool RejectNamedOrOutArguments(SnInvokeExpr &invoke);

	/*
	Walk the scope chain from parent upward, returning the first field
	named sName that grants access. pFuncFilter (Module import visibility,
	D1/D7) narrows the bare pool: when set, an NK_Function candidate in a
	bare-pool scope (IsBarePoolScope) must also pass it, other scopes and
	other field kinds are untouched.
	*/
	SnField *FindFieldInAncestor(const std::string &sName, SyntaxNode &parent,
		const SnField &accessor, ExprResolveFlagSet flags,
		std::function<bool(SnField &)> pFuncFilter = nullptr,
		const ISourceLocation *pSpillLoc = nullptr);

	/*
	v0.12.6: the unscoped-enum spill behind FindFieldInAncestor. Enum
	members are visible in the scope that declares their enum (C++-style
	unscoped semantics), so when a scope's own members miss, its child
	enums answer. Imported stubs stay out — cross-module enum access
	keeps the qualified form (manual §4.6.4). Two same-scope enums
	sharing the member name never pick silently: the collision is
	diagnosed and the build fails.
	*/
	SnField *FindEnumMemberSpill(SyntaxNode &scope, const std::string &sName,
		const SnField &accessor, const ISourceLocation *pLoc);

	/*
	0.9.x: the scope-chain walk behind the SnNameExpr shadow guard. Value
	bindings are transparent (IsTypeOrNamespaceBinding decides); the first
	type/namespace declaration along the chain wins. Mirrors
	FindFieldInAncestor minus the bare-pool function filter (functions are
	values, never type bindings, so the filter cannot apply here).
	0.9.0 semantic restriction: bIncludeNamespaces=false narrows the walk
	to type declarations only (the variable-name gate must not reserve
	the stdlib package names).
	*/
	SnField *FindTypeNameInAncestor(const std::string &sName,
		SyntaxNode &parent, const SnField &accessor,
		bool bIncludeNamespaces = true);

	/*
	0.13.8 D8.4: bare type resolution at one bare-pool scope. The same
	top-level type name may be declared by several units (the
	DuplicateFieldChecker exempts cross-pool same-name), so the single-
	candidate FindField answer is the first-registered child regardless
	of origin. Selection order: the accessor's own unit wins outright;
	otherwise the function-side admission model (ownerless /
	ShareBarePool / IsExactImportedBy) filters — one admitted candidate
	answers, several diagnose the ambiguity naming every owner. A single
	never-admitted foreign candidate stays visible (types are global).
	True = rpOut holds the answer; false = no answer at this scope
	(rbAmbiguous marks the diagnosed ambiguity so the ancestor walk must
	not fall back to the first-registered child).
	*/
	bool FindTypeInPoolScope(const std::string &sName, SyntaxNode &scope,
		const SnField &accessor, SnField *&rpOut, bool &rbAmbiguous);

	/*
	0.9.x: the shadow guard of Access(SnNameExpr&) — exchange a value
	binding found by the inner resolution for the type/namespace binding
	the type position requires. True = bound (the inner identifier is
	rebound too); false = the named miss is logged, the caller stops.
	Definition in ExprResolverValues.cpp.
	*/
	bool TryRebindShadowedTypeName(SnNameExpr &nameExpr,
		SnFieldExpr &fieldExpr);
	//Access(SnNameExpr&)'s bare-generic guard: a generic declaration used
	//bare is not a type (only its instantiations are). True = rejected.
	bool RejectBareGenericTypeUse(SnFieldExpr &fieldExpr,
		const ISourceLocation *pLoc);

	SnField *FindFieldInUsings(const std::string &sName, const UsingList &usings,
		const SnField & accessor);

	/*
	Module import visibility (D1/D7): the bare-pool visibility test for a
	function candidate in a bare-pool scope (IsBarePoolScope is the scope-
	side authority; this is the owner-side test). curModule is the caller's
	precomputed OwnerOfContext (the "current TU"). Ownerless symbols (root
	built-ins, runtime tables) stay visible; an owned function must belong
	to the current TU or share its directory — external owners and other
	directories are out (M2: a namespace declared in another directory is
	just as foreign). Class/interface/enum scope candidates never reach
	this test: their scopes keep full visibility (types stay global, spec
	§5.5).
	*/
	bool IsBareVisible(SnFunction &func, uint32_t curModule);

	/*
	Module import visibility (F20): the guiding diagnostic for a name that
	only exists as a function OUTSIDE the current TU's bare pool. Silent
	under ERF_SearchInParentOnly (a member-scoped miss is never fixed by
	an import — obj.method() cannot resolve to a global function) and when
	no foreign function carries the name. curModule is the caller's
	precomputed OwnerOfContext, shared with the visibility test.
	\return true when the hint was logged — the caller must then suppress
	its generic failure text (M4).
	*/
	bool MaybeLogVisibilityHint(const std::string &name,
		const ISourceLocation *pLoc, uint32_t curModule);

	/*
	2026-09-27 decomposition of the invoke-resolution family
	(ExprResolverInvoke.cpp) — the candidate-collection primitives of
	FindFuncByInvoke, the two named-rejection gates of
	Access(SnInvokeExpr), the ambiguity diagnostic of MatchInvokeAgainst
	and the two named-reason sweeps of LogInvokeFailure. MaybeLog*
	return true when their diagnostic fired (the caller then skips the
	generic text); Reject* return true when they logged a rejection.
	*/
	void SearchFuncScope(SnFunctionParentField &parent, bool bBarePool,
		const std::string &sFuncName, uint32_t curModule,
		InvokeReceiverForm form, std::vector<SnFunction*> &candidates,
		bool &rbImportedMatch);
	void SearchSuperclassChain(SnClassDecl &classDecl,
		const std::string &sFuncName, uint32_t curModule,
		InvokeReceiverForm form, std::vector<SnFunction*> &candidates,
		bool &rbImportedMatch);
	void SearchEnumScope(SnEnumDecl &enumDecl,
		const std::string &sFuncName, InvokeReceiverForm form,
		std::vector<SnFunction*> &candidates, bool &rbImportedMatch);
	//v0.13.19 Task 4 (spec D-4): the constraint-target side-lookup of the
	//method channel — the member-unlock arm of CollectInvokeCandidates.
	//Definition in ExprResolverInvokeScopes.cpp.
	void SearchConstraintTargetScope(SyntaxNode &context,
		const std::string &sFuncName, uint32_t curModule,
		InvokeReceiverForm form, std::vector<SnFunction*> &candidates,
		bool &rbImportedMatch);
	bool CollectInvokeCandidates(SnInvokeExpr &invoke, bool bSearchInAncestor,
		std::vector<SnFunction*> &candidates, bool &rbImportedMatch,
		bool &rbVisibilityHintLogged);
	/*
	The plain scope-chain walk of candidate collection — the loop half
	split out of CollectInvokeCandidates (2026-12-09 source-size split,
	zero behavior change): every function-parent and enum scope from the
	resolution context upward, each searched through the shared primitives
	above. Definition in ExprResolverInvokeScopes.cpp.
	*/
	void WalkScopeChainForCandidates(const std::string &sFuncName,
		uint32_t curModule, InvokeReceiverForm form, bool bSearchInAncestor,
		std::vector<SnFunction*> &candidates, bool &rbImportedMatch);
	bool TryBindDelegateCall(SnInvokeExpr &snInvoke);

	/*
	0.13.13a D-3: the postfix shape of a call — the callee is a child
	expression (`f(1)(2)`, `(cb)(1)`) rather than a name. Resolve the
	callee, then bind the invoke against the callee's func type through
	the shared delegate channel. A callee that fails to resolve has
	already reported its own diagnostic: the invoke reports nothing more,
	and a non-func-typed callee reports the not-callable error.
	*/
	void ResolveCalleeExprInvoke(SnInvokeExpr &snInvoke, SnExpression &callee,
		std::vector<SnExpression*> &deferredArgs);

	/*
	v0.13.13a D-3 split: the name-shape channel of Access(SnInvokeExpr&)
	— overload lookup by callee name with its chosen-callee gates and
	success/failure tails. Extracted from Access for the 50-line
	function budget; the postfix callee-expression shape never reaches
	it. Definition in ExprResolverInvokeNamed.cpp.
	*/
	void ResolveNameShapeInvoke(SnInvokeExpr &snInvoke,
		std::vector<SnExpression*> &deferredArgs);

	//v0.13.14 (T6): the two probes behind the public
	//MaybeRewriteGenericFunctionCall (same file): the bare form walks
	//the scope chain from the misread node's parent (the bare-pool
	//filter mirrors the invoke path's candidate gate); the qualified
	//form gates on the module function table, the import gate and
	//access admission before rebuilding the member chain.
	bool MaybeRewriteBareGenericCall(SnNewExpr &newExpr,
		SnGenericTypeExpr &genType, SnFunction &accessor,
		uint32_t curModule);
	bool MaybeRewriteQualifiedGenericCall(SnNewExpr &newExpr,
		SnQualifiedTypeExpr &qualifiedBase, SnFunction &accessor,
		uint32_t curModule);
	//v0.13.20 Task 4: the `this.` receiver probe — the grammar keeps
	//the MemberExpr as the call base (MakeCallReceiverChainBase), so
	//the head names a method of the accessor's enclosing class; the
	//enclosing class's member table admits on a generic declaration
	//method of that name, and the rewrite rebuilds the member call
	//with the spelled head.
	bool MaybeRewriteThisGenericCall(SnNewExpr &newExpr,
		SnMemberExpr &receiverChain, SnFunction &accessor);
	//v0.13.20 in-version fix: the instantiated type-name receiver
	//twin (`Tag<float>.echo<int>(5)`). The grammar keeps the same
	//MemberExpr base when its receiver tail is a GenericTypeExpr;
	//the rewrite is structural and delegates every semantic judgment
	//to the ordinary member resolver.
	bool MaybeRewriteInstantiatedReceiverGenericCall(
		SnNewExpr &newExpr, SnMemberExpr &receiverChain);
	//v0.13.20 Task 4: the shared tail of the member-receiver rewrites
	//— rebuilds the member chain the qualified segments spell
	//(segments[0] anchors the chain, the invoke closes it with the
	//spelled head riding it). The class-name and value receivers
	//share the shape: the post-rewrite member call follows the
	//language's value-first semantics, so a value receiver binding a
	//method and a class-name receiver binding a static dispatch by the
	//walk itself.
	SnMemberExpr *BuildReceiverChainCall(SnNewExpr &newExpr,
		const std::vector<std::string> &segments,
		const std::string &calleeName, const ISourceLocation &loc);
	//v0.13.14 (T6 review F1): the bare-form probe's admission scan.
	//The post-rewrite invoke collects the FULL same-name overload set
	//from every function-parent scope (SearchFuncScope's equal_range),
	//so the probe must too — the single-entry FindFieldInAncestor walk
	//saw only the first entry per scope, making a legal mixed overload
	//set (generic + non-generic, same name) admit or decline on
	//declaration order. Per scope the entry SET decides: an admitted
	//generic function admits; any other admitted entry of that scope
	//declines (nearest-scope-wins, the value lookup's discipline — the
	//inner scope's type keeps the construction reading); all-invisible
	//entries keep the walk walking. Shared with the miss diagnostic's
	//function-arm choice (LogValueHeadMiss), so the mixed set names the
	//actionable fix regardless of which entry the value head found.
	SnFunction *FindAdmittedGenericFunctionInAncestor(
		const std::string &sName, SyntaxNode &startParent,
		const SnField &accessor, uint32_t curModule);
	//The per-scope entry-set scan of the admission walk above: returns
	//the first admitted generic function of the set, with rbAnyAdmitted
	//telling whether the scope held any admitted entry at all (the
	//nearest-scope-wins decline).
	SnFunction *ScanAdmittedGenericInScope(
		const SnFunctionParentField &parentField,
		const std::string &sName, bool bBarePool, const SnField &accessor,
		uint32_t curModule, bool &rbAnyAdmitted);

	bool RejectBareMethodCall(SnInvokeExpr &snInvoke, SnFunction *pCallee);
	bool RejectTypeNameInstanceCall(SnInvokeExpr &snInvoke,
		SnFunction *pCallee);
	//0.9.10 D2.4: the namespace-filtered search found no callee, but the
	//opposite namespace holds a same-name member on the receiver's chain —
	//report the call-form mismatch instead of the generic not-found text.
	bool RejectCrossNamespaceCall(SnInvokeExpr &snInvoke);
	void LogAmbiguousCall(SnInvokeExpr &invoke, SnFunction *pFirst,
		SnFunction *pTied);
	bool MaybeLogImportedFuncRef(SnInvokeExpr &invoke,
		bool bNameMatchedImported);
	bool MaybeLogPendingFuncRef(SnInvokeExpr &invoke);

	/*
	Find the best function declaration matched witch an invoke expression.
	Precondition: the parameters in the invoke expression are all resolved.
	On ExactMatch / ApproximateMatch, outBindings is filled with per-formal
	binding decisions (Phase 9c).
	Phase 13: rbNameMatchedImported is set when a no-viable-bind
	FFR_Incompatible had an NF_Imported candidate among the name-matched
	set (NOT on the ambiguity verdict, whose report is complete on its
	own) — it lets the caller report the imported-arg rejection reason
	instead of a generic message.
	Module import visibility (Task 6): the root and namespace scopes of
	the chain are filtered to the current TU's directory (the bare pool,
	D1/D7). rbVisibilityHintLogged mirrors rbNameMatchedImported: it is
	set when this Incompatible already logged the "not visible here"
	hint, so the caller does not append its generic failure text (M4).
	Delegates the matching itself to MatchInvokeAgainst after collecting
	the same-name candidates along the scope chain (enum branch included).
	*/
	FindFuncResult FindFuncByInvoke(SnFunction *&pFunc, SnInvokeExpr &invoke,
		std::vector<FormalBinding> &outBindings,
		bool &rbNameMatchedImported, bool &rbVisibilityHintLogged,
		std::vector<SnFunction*> *pOutCandidates = nullptr,
		bool *pbAmbiguousCall = nullptr);

	/*
	Module import visibility (M3b): the TryBindArgs / type-distance core
	of FindFuncByInvoke — the single matching implementation shared by the
	bare path (candidates collected along the scope chain there) and the
	module-qualified call path (candidates from the module table). Silent
	on not-found / incompatible (the caller reports those with its own
	context); the ambiguity error is logged here (candidate-set
	independent) AND reported through rbAmbiguous so callers can tell it
	apart from a no-viable-bind FFR_Incompatible. pFunc is nulled on every
	failure path by contract.
	*/
	FindFuncResult MatchInvokeAgainst(SnInvokeExpr &invoke,
		const std::vector<SnFunction*> &candidates, SnFunction *&pFunc,
		std::vector<FormalBinding> &outBindings, bool &rbAmbiguous);
	//v0.13.14 (T6): the rewritten generic-receiver call's head resolves
	//ONCE, at MatchInvokeAgainst's entry — a failed head keeps the invoke
	//failing with its own diagnostic (the m_bGenericTypeHeadFailed flag
	//makes LogInvokeFailure stop there). True = resolved (or no head).
	bool ResolveExplicitTypeArgHead(SnInvokeExpr &invoke);
	//The candidate sweep under MatchInvokeAgainst (bind / closest
	//distance / current-TU tie-break). Returns the best distance; -1 when
	//nothing binds. rpTied carries the equal-distance pair member for
	//the ambiguity diagnostic. outBestTypeArgs carries the winning
	//candidate's inferred type arguments (0.13.1a: a generic free
	//function's call check is the unification; empty for ordinary wins).
	int SweepInvokeCandidates(SnInvokeExpr &invoke,
		const std::vector<SnFunction*> &candidates,
		std::vector<FormalBinding> &outBestBindings, bool &rbAmbiguous,
		SnFunction *&rpBest, SnFunction *&rpTied,
		std::vector<SnField*> &outBestTypeArgs);

	//One candidate's distance score for the sweep above; false = the
	//candidate declines (shape mismatch, named arguments on a generic
	//free function, unification failure, negative binding distance).
	//Extracted from the sweep for the source-size guard; the scoring
	//rule lives in the 0.13.1a D4 note below.
	bool ScoreInvokeCandidate(const GenericInstanceRegistry &generics,
		SnInvokeExpr &invoke, SnFunction &candidate,
		const std::vector<SnExpression*> &actuals,
		std::vector<FormalBinding> &outBindings,
		std::vector<SnField*> &outTypeArgs, int &rnDistance);

	//v0.13.14 (T6): ScoreInvokeCandidate's generic arm — the
	//explicit-spelling arity gate before inference, then the call-site
	//inference; a miss retains the record the named diagnosis consumes
	//(m_pGenericInferFailFunc / m_genericInferFail). Lives in
	//ExprResolverGenericRewrite.cpp with the generic-call machinery.
	//v0.13.20 Task 3: candidate is the unification surface (the
	//instance clone the caller addressed; a free function is its own);
	//row the arity/names/window identity (the template row — the
	//retained failure record and the arity gate key on it).
	bool ScoreGenericCandidate(const GenericInstanceRegistry &generics,
		SnInvokeExpr &invoke, SnFunction &candidate, SnFunction &row,
		const std::vector<SnExpression*> &actuals,
		std::vector<SnField*> &outTypeArgs);

	//v0.13.20 Task 4: the spelled-seed applicability predicate built
	//from the accessor's own explicit spelling — empty when the call
	//spelled none (the exact-match rule then governs). Split out of
	//ScoreGenericCandidate for the source-size guard.
	SpelledSeedFits BuildSpelledSeedFits() const;

	//0.13.1a Task 5: the named diagnosis for the sweep's retained
	//generic-inference failure (conflicting type arguments / unbound
	//with the return-position hint). False (nothing logged) when no
	//failure was retained or it does not belong to this call.
	bool MaybeLogGenericInferFailure(SnInvokeExpr &invoke,
		const std::vector<SnFunction*> &candidates);

	//v0.13.20 Task 4: the spelled-non-generic-target escape of
	//LogIncompatibleInvoke — a call carries an explicit type-argument
	//head and every same-name candidate is non-generic (the spelling
	//excluded them all at scoring), so the user's target cannot honor
	//the head: the diagnosis names the target and the is-not-generic
	//text (the function head's LogValueHeadMiss wording mirrored for
	//the method face — the spec ruling against Java's
	//ignore-the-witness behavior). False (nothing logged) when the
	//spelling is absent, the candidate set is empty, or any candidate
	//is generic (the inference-failure diagnosis above owns that
	//call).
	bool MaybeLogNonGenericSpelledTarget(SnInvokeExpr &invoke,
		const std::vector<SnFunction*> &candidates);

	//v0.13.14 (T6, D7): the unbound-parameter arm of the diagnosis
	//above — the deferred-formal / return-only / plain wordings.
	//v0.13.20 Task 4 size split: lives in ExprResolverGenericMiss.cpp;
	//bMethodOwned is the caller's IsMethodOwnedCandidate verdict (the
	//discriminator stays with its other consumers in
	//ExprResolverInvokeDiag.cpp).
	void LogUnboundTypeArg(SnInvokeExpr &invoke,
		const TypeArgInferenceOutcome &outcome, const SnFunction &failed,
		bool bMethodOwned);

	//The FFR_Incompatible arm of LogInvokeFailure — the escape ladder
	//(ambiguity already reported, the type-argument head's own complete
	//diagnostic, the named generic-inference diagnosis, imported-stub
	//and pending-function-reference notes) before the generic
	//incompatibility summary with its per-argument notes.
	void LogIncompatibleInvoke(SnInvokeExpr &invoke, SnFunction *pCallee,
		bool bNameMatchedImported,
		const std::vector<SnFunction*> &candidates,
		bool bAmbiguityAlreadyLogged);

	/*
	0.9.11 T6 (D10): the constructor-call twin of MatchInvokeAgainst —
	overload matching over the candidate ctors of one class/struct with
	the same TryBindArgs / ComputeBindingDistance core (closest binding
	wins, a tie at the smallest viable distance is ambiguous). Fully
	silent: the caller owns the class/struct-flavored diagnostics, so no
	out-bindings are handed back (codegen rebuilds them from the selected
	ctor's Params()). Returns the selected ctor, or null on no viable
	bind; rbAmbiguous separates the tie from a plain no-match. 0.13.11: on
	a successful match the winning bindings convert the arguments of
	\p argsOwner (the node owning the actual-argument children) to the
	formals' types in place, mirroring the invoke path's call-site
	conversion.
	*/
	SnFunction *MatchCtorAgainst(SyntaxNode &argsOwner,
		const std::vector<SnExpression*> &actuals,
		const std::vector<SnFunction*> &candidates, bool &rbAmbiguous);

	/*
	Module import visibility (M3b): the SUCCESS tail of Access(SnInvokeExpr),
	shared with the module-qualified call path so both bind a callee exactly
	alike — Phase 13 function-reference argument rebinding, implicit cast
	wrappers (approximate matches only), binding storage and the resolved
	type (ResolveFieldExprAs; a void return yields a null EvalDataType).
	\return false when a function-reference argument failed to bind (the
	binder logged); the invoke stays unresolved and the caller just stops.
	*/
	bool ResolveInvokeWithFunc(SnInvokeExpr &invoke, SnFunction &func,
		FindFuncResult match, std::vector<FormalBinding> &bindings);

	//v0.13.20 Task 4: the post-match argument-staging decision of the
	//success tail above — the approximate match's ordinary fixup or the
	//generic winner's substituted staging, keyed on the winner's
	//template row. Split out of ResolveInvokeWithFunc for the
	//source-size guard.
	void ApplyPostMatchStaging(SnInvokeExpr &invoke,
		std::vector<FormalBinding> &bindings, FindFuncResult match,
		SnFunction *pRow);

	//Phase 13: the func-ref argument binder of ResolveInvokeWithFunc
	//(source-size split) — binds unbound identifier/member function
	//references against the chosen overload's formal func types. Logs
	//and returns false on the first failure.
	bool BindArgFuncRefs(std::vector<FormalBinding> &bindings);

	//Phase 9e: out arguments on virtual (or by-name dispatched) methods are
	//rejected — the writeback mask is baked into the call instruction

	/*
	v0.16.30: the compile-time named-retirement arms of the not-found
	branch — a deleted stdlib name reports its replacement instead of
	the generic text (import-state independent; invoke shape only —
	io_func_chain_retired pins the chain boundary). v0.16.30 review
	fix: the arms are gated to the name's own vocabulary — the
	package arm under the row's module path when the call is
	module-qualified, and never over a resolved member receiver or a
	bare call shadowed by a live same-name declaration; the class arm
	only over a receiver class the compilation did not author.
	Defined in ExprResolverRetiredDiag.cpp.
	*/
	bool MaybeLogRetiredNameMiss(SnInvokeExpr &invoke,
		const std::string &modulePath);

	/*
	The failure branch of Access(SnInvokeExpr) — not-found, imported-stub
	and generic incompatibility diagnostics. Shared with the module-qualified
	call path so both surfaces report identically (spec §7 / M4). Takes
	failure results only (FFR_Incompatible / FFR_FuncNameNotFound).
	modulePath carries the qualified callee's dotted module path (empty
	for every bare/instance shape — the retirement gate reads it).
	*/
	void LogInvokeFailure(SnInvokeExpr &invoke, FindFuncResult res,
		SnFunction *pCallee, bool bNameMatchedImported,
		const std::vector<SnFunction*> &candidates,
		bool bAmbiguityAlreadyLogged = false,
		const std::string &modulePath = std::string());

	/*
	The failure tail of Access(SnInvokeExpr) — the 0.9.0 ctor fallback
	(TryResolveCtorInvoke) ahead of the shared diagnostics. Split out of
	Access for the 50-line function budget. deferredArgs gates the
	ctor route (count-only binding has no target for a brace argument)
	and receives the missing-target sweep on the way out.
	*/
	void ResolveFailedInvoke(SnInvokeExpr &snInvoke, FindFuncResult res,
		SnFunction *pCallee, bool bNameMatchedImported,
		bool bVisibilityHintLogged,
		const std::vector<SnFunction*> &candidates,
		const std::vector<SnExpression*> &deferredArgs,
		bool bAmbiguousCall = false);

	/*
	Per-argument detail for an incompatible call, shared by the bare and
	module-qualified paths: among the name-matched candidates, pick the
	first whose arguments route (correct arity / out markers) and log each
	bound argument that cannot implicitly bind its formal — a void result,
	a non-printable value for a string formal, or a scalar/array mismatch.
	Returns true when at least one detail line was logged; the caller still
	emits the summary so the call site stays named.
	*/
	SnFunction *SelectRoutableCandidate(SnInvokeExpr &invoke,
		const std::vector<SnFunction*> &candidates,
		std::vector<FormalBinding> &outBindings);
	bool MaybeLogArgumentMismatch(SnInvokeExpr &invoke,
		const std::vector<SnFunction*> &candidates);
	//True when an argument of argType implicitly binds formalType through
	//the same two gates the real invoke path uses: CalcTypeDistance
	//(candidate admission) followed by an implicit-only cast kind
	//(Same/Auto/Box). Mirrors ComputeBindingDistance +
	//FixupParamTypesWithBindings so the per-argument verdict matches the
	//final compile result (string->float passes the distance but has no
	//implicit cast; Object->string has a cast — an unboxing — but no
	//distance, so spec 5.5 keeps it explicit).
	bool CanImplicitlyBind(const SnField &argType,
		const SnField &formalType) const;
	void LogArgumentTypeMismatch(SnExpression &arg, const SnField &argType,
		const SnField &formalType, const std::string &callee, int paramIdx);
	bool LogSingleArgumentMismatch(SnExpression &arg,
		const SnFormalParam &formal, const std::string &callee, int paramIdx);

	/*
	Phase 13: locate the delegate target of a bare invoke — a non-function
	field (local / param / class field) whose value type is a func<...>
	instantiation. Returns nullptr when the callee name is not a func
	value (the normal free-function/method paths take over). Shadowing
	rule: name lookup finds the func value before any same-named function.
	*/
	SnField *FindDelegateTarget(SnInvokeExpr &invoke);

	/*
	Phase 13: bind an invoke to a func-typed field's signature (delegate
	call). Validates arity, out agreement and argument types, rebinds
	pending function-reference arguments against the func's parameter
	slots, then resolves the invoke with the func's return type as
	EvalDataType (nullptr for a void return — the established
	void-invoke convention). Every path consumes the invoke: errors are
	logged here, success resolves it.
	*/
	void BindDelegateInvoke(SnInvokeExpr &invoke, SnField *pDelegateField);

	/*
	0.13.13a D-3: the binding body behind BindDelegateInvoke, split out so
	the postfix callee-expression shape can enter with a null value field
	(its codegen receiver loads the callee expression instead — the shape
	marker there is the callee child, and Field() stays null).
	*/
	void BindDelegateInvokeAgainst(SnInvokeExpr &invoke, SnClassDecl *pFuncDecl,
		SnField *pDelegateField);

	/*
	2026-09-27 decomposition of the delegate-binding family
	(ExprResolverDelegate.cpp): the per-argument gate of BindDelegateInvoke
	(out-marker agreement, pending function-reference rebinding, and the
	conversion-free admission below) and that admission itself — a
	delegate call has no fixup pass, so only distance 0 and reference
	upcasts pass raw bits soundly.
	*/
	bool CheckDelegateArgument(SnExpression &arg, SnField *pFormal,
		size_t i);
	bool AdmitsDelegateArgType(SnField *pArgType, SnField *pFormal) const;

	/*
	Phase 9c: validate caller-side argument syntax — independent of any
	candidate. Reports specific errors for:
	  - positional argument following a named argument
	  - duplicate name in named arguments (e.g. foo(a=1, a=2))
	Returns true if syntax is well-formed; false after logging the error.
	Called before FindFuncByInvoke so candidate-specific failures don't
	mask these structural errors.
	*/
	bool ValidateInvokeSyntax(const SnInvokeExpr &invoke);

	/*
	Phase 9c: try to bind an actual-argument list to a candidate callee's
	formal parameters. Handles positional args, named args, and default
	param expressions. Returns true if every formal is bound (either by
	caller or by default); false if any required formal is left unbound or
	a caller-side error occurs (positional after named, etc.). Does NOT
	log — caller reports a generic "not compatible" error when no
	candidate matches. 0.9.11 T6: the list parameter (not an invoke node)
	lets constructor matching reuse this core from every call shape.
	*/
	bool TryBindArgs(const std::vector<SnExpression*> &actuals,
		const SnFunction &callee, std::vector<FormalBinding> &outBindings);

	/*
	Phase 9c: sum of CalcTypeDistance over the bound (positional / named)
	entries. B_Default contributes 0. Returns -1 if any bound entry has
	incompatible types.
	*/
	int ComputeBindingDistance(
		const std::vector<FormalBinding> &bindings) const;

	//Distance of one typed binding: the raw ladder plus the
	//fitted-constant promotion (a fitting constant binds at its natural
	//rung; see BindingConstantFits). -1 = incompatible.
	int TypedBindingDistance(SnExpression &caller, SnField &srcT,
		SnField &tgtT) const;

	/*
	Phase 9c: apply implicit cast wrappers (SnCastExpr) to caller-side
	expressions in bindings where needed (TCK_Auto / TCK_Box). B_Default
	entries are skipped — their type was validated against the formal at
	declaration time (StatementResolver Step 2). 0.13.11: \p argsOwner is
	any node whose children are the actual arguments (SnInvokeExpr,
	SnNewExpr, SnSuperCallStmt), so the constructor call paths convert
	their arguments too.
	*/
	void FixupParamTypesWithBindings(SyntaxNode &argsOwner,
		std::vector<FormalBinding> &bindings);

	/*
	v0.13.20 Task 4: the generic winner's argument staging — a formal
	whose type is a bound placeholder stages the argument at the
	SUBSTITUTED width (the spelling's or the inference's concrete type),
	never at the actual's own width: the erased callee round-trips the
	slot bits, so a constant-fit literal a spelled seed admitted
	(pick<float>(0.5)) must arrive as Float bits exactly like the plain
	non-generic surface stages it. Exact-type actuals substitute to
	their own type and splice nothing (the earlier legs' behavior).
	Only the direct placeholder leaf participates — a nested formal
	(List<R>) never admits a converting actual (the inference conflict
	owns that call), so the leaf substitution is the whole surface.
	*/
	void FixupSubstitutedParamTypes(SnInvokeExpr &invoke,
		std::vector<FormalBinding> &bindings, const SnFunction &row);

	/*
	0.9.0 (D11): resolve the deferred arguments once the overload is
	chosen — each formal's declared type becomes the target (an init
	list's target, or 0.13.10 a lambda's expected function type). False
	when an argument failed (its diagnostic is logged); the call stays
	unresolved, mirroring the func-ref path. 0.9.13 B2: named arguments
	resolve through their SnNamedArgExpr wrapper, located via the
	argsOwner's child list. v0.13.11: \p argsOwner is any node whose
	children are the actual arguments (SnInvokeExpr, SnNewExpr,
	SnSuperCallStmt) — the constructor binding tails share this channel
	(ctor calls reject named arguments before matching, so the wrapper
	scan never fires there).
	v0.13.14 (T6, D7) stage 2: pCallee non-null and generic publishes the
	SUBSTITUTED formal type to the deferred argument — the call's bound
	type arguments substitute into the formal's type tree (the invoke
	paths pass the chosen function; the constructor paths pass null).
	*/
	bool ResolveDeferredArgs(SyntaxNode &argsOwner,
		std::vector<FormalBinding> &bindings,
		SnFunction *pCallee = nullptr);

	//v0.13.14 (T6, D7) stage 2: the deferred argument's target formal —
	//a generic callee's formal with the call's bound type arguments
	//substituted in (the SubstituteInvokeReturnType discipline: a
	//transient copy whose resolved field is registry-owned and outlives
	//it); an unresolved substitution falls back to the raw formal (the
	//declaration's own diagnostic already fired). Substitution applies
	//only to the invoke shape — argsOwner an SnInvokeExpr with bound
	//InferredTypeArgs and a non-null generic callee; every other owner
	//returns the raw formal.
	SnField *SubstitutedFormalTarget(const FormalBinding &binding,
		SyntaxNode &argsOwner, SnFunction *pCallee);

	/*
	v0.13.13a D-2(a): the constructor twin of ResolveInvokeWithFunc's
	binding tail — run after the ctor is selected: the chosen ctor's
	formals stamp the pending function references (BindArgFuncRefs) and
	give the untyped lambdas their expected type (ResolveDeferredArgs).
	Null \p pCtor (selection already logged its mismatch) or an
	unbindable argument shape sweeps the deferred arguments as plain
	expressions, mirroring the invoke-failure tail: each answers with its
	own missing-target diagnostic instead of staying silent. The call
	stays consumed either way — false only reports that full binding did
	not complete. Defined in ExprResolverNewCtor.cpp.
	*/
	bool BindDeferredCtorArgs(SnInvokeExpr &invoke, SnFunction *pCtor);
	/*
	v0.13.13a D-2(b): the new-expression twin of the tail above — the
	`new T(args)` / `T<A>(args)` spelling. \p deferredArgs is the list
	the caller skipped through ResolveExpressionList; a failed selection
	sweeps exactly those. Defined in ExprResolverNewCtor.cpp.
	*/
	bool BindDeferredCtorArgs(SnNewExpr &newExpr, SnFunction *pCtor,
		const std::vector<SnExpression*> &deferredArgs);
	/*
	The shared binding tail behind both BindDeferredCtorArgs overloads:
	trial-bind the actuals against the selected ctor (the same
	candidate/actuals pair MatchCtorAgainst scored), stamp the pending
	function references, and resolve the deferred arguments under the
	call node's scope. \p argsOwner owns the actual-argument children.
	Defined in ExprResolverNewCtor.cpp.
	*/
	bool BindCtorDeferredTail(SyntaxNode &argsOwner,
		const std::vector<SnExpression*> &actuals,
		const std::vector<SnExpression*> &deferredArgs, SnFunction *pCtor);

	/*
	Calculate the type "distance" from source type to target type.
	\return
	1) If the source type can be implicitly covert to target type:
	1.1)If both are scalar primitives (0.7.5): the registry ladder — same
	row 0, in-category/cross-sign containment widening the rank delta,
	integer→float a fixed rung above every widening, any scalar→string
	one rung above that (see ExprResolverCast.cpp).
	1.2)If the source type is primitive type, the target type is Object, it
	returns PRIMITIVE_TYPE_COUNT.
	1.3)If the source type and the target type are classes or interfaces, it
	returns the depth of inheritance.
	1.4)If the source type is enumerator and the target type is not enumerator,
	the source type will be convert to it primitive type firstly, and use the
	above rules to calculate the distance.
	2) If the source type can not be implicitly covert to target type
	(including the 0.7.5 explicit-only narrowings, TCK_Explicit), it
	returns	-1.
	*/
	int CalcTypeDistance(const SnField &source,
		const SnField &target) const;

	/*
	Create a cast expression and replace the exist expression by cast
	information.
	If no cast is needed or the source cannot be automatically cast to the 
	target type, nothing will be done.
	\param iSrcExpr The position where the original expression locates.
	\param castInfo The cast information.
	\return Return false if the source expression can not be automatically cast
	to the target type, else return true.
	*/
	bool FixupExprType(NodeIterator &iSrcExpr, TypeCastInfo &castInfo);

	/*
	2026-09-27 decomposition of the cast/binding resolution family
	(ExprResolverCast.cpp) — the reject/skip gates of FixupExprType and
	the named-arg arm of FixupParamTypesWithBindings. ConstantFitGate
	(0.7.5) runs the Java/C# constant-fit rule inside
	RejectIncompatibleCast; its verdicts leave the cast info untouched
	(NotApplicable), promote an in-range constant narrowing to TCK_Auto
	(Promoted) or log the out-of-range error (Rejected). The fit/lossy
	predicates themselves live in ExprResolverCastFit.hpp (pure
	functions, no resolver state). 2026-10-12: ComputeBindingDistance and
	its binding-distance helpers moved
	to ExprResolverBinding.cpp at the source-size guard.
	*/
	enum ConstantFitGateResult
	{
		CFG_NotApplicable,
		CFG_Promoted,
		CFG_Rejected
	};

	bool RejectIncompatibleCast(SnExpression &srcExpr, TypeCastInfo &castInfo);
	bool RejectArrayTokenCast(SnExpression &srcExpr, TypeCastInfo &castInfo);
	bool RejectNullLiteralCast(SnExpression &srcExpr, TypeCastInfo &castInfo);
	ConstantFitGateResult ConstantFitGate(SnExpression &srcExpr,
		TypeCastInfo &castInfo);
	bool SkipNullIdentityWrap(SnExpression &srcExpr, TypeCastInfo &castInfo);
	bool TryFixupNamedArgBinding(SyntaxNode &argsOwner, FormalBinding &b,
		TypeCastInfo &castInfo);
	//0.13.10 Task 5: the delegate-call constant-fit pre-pass (defined in
	//ExprResolverDelegate.cpp; free-function extraction would lose the
	//private gate access). rbRejected = an out-of-range constant was
	//already named by the gate. True = the argument is fully handled.
	bool ConstantFitPreWrap(SnInvokeExpr &invoke, SnExpression &arg,
		SnField *pFormal, size_t slot,
		const std::vector<uint8> &refFlags, bool &rbRejected);

	/*
	2026-09-27 decomposition of Access(SnBinaryExpr&)
	(ExprResolverBinary.cpp) — the compare-gate family, the logical
	int-operand check and the arithmetic branch. The Reject-prefixed
	helpers return true when they logged a rejection; the Check- and
	Resolve-prefixed helpers return true when resolution may continue.
	*/
	bool CheckCompareOperands(SnBinaryExpr &sn, SnBinaryExpr::Operator op);
	bool RejectStringNonStringMix(SnBinaryExpr &sn, NodeKind lk, NodeKind rk);
	bool RejectFuncHandleMisuse(SnBinaryExpr &sn, SnBinaryExpr::Operator op,
		SnField *L, SnField *R, bool lNull, bool rNull);
	bool RejectArrayIdentityMisuse(SnBinaryExpr &sn, SnBinaryExpr::Operator op,
		NodeKind lk, NodeKind rk, bool lNull, bool rNull);
	//v0.13.0 D2: struct ==/!= admits same-type struct pairs only.
	bool RejectStructCompareMisuse(SnBinaryExpr &sn, SnBinaryExpr::Operator op,
		SnField *L, SnField *R);
	//v0.13.0 review fix: every operator on a bare type-parameter
	//operand rejects by name (the shared body cannot know the kind).
	bool RejectTypeParamOperand(SnBinaryExpr &sn, SnBinaryExpr::Operator op);
	bool RejectBoolMisuse(SnBinaryExpr &sn, SnBinaryExpr::Operator op,
		NodeKind lk, NodeKind rk);
	//0.7.5 char gates: arithmetic on char is rejected (string concat
	//exempt); char compares only with char (code-point order).
	bool RejectCharArithmetic(SnBinaryExpr &sn, NodeKind lk, NodeKind rk);
	bool RejectCharMisuse(SnBinaryExpr &sn, SnBinaryExpr::Operator op,
		NodeKind lk, NodeKind rk);
	//0.7.5: registry-derived numeric promotion (spec §2.2). Returns the
	//smallest type that can implicitly receive BOTH operands, or null
	//when no implicit common type exists (int/long + ulong). Shared by
	//arithmetic result selection and compare-operand promotion.
	SnField *CommonNumericType(NodeKind lk, NodeKind rk);
	bool PromoteCompareOperands(SnBinaryExpr &sn, NodeKind lk, NodeKind rk,
		bool lNull, bool rNull);
	bool CheckLogicalBoolOperands(SnBinaryExpr &sn);
	//Compare/logical family admission: operand gates plus the bool
	//result row, the Access branch body split at the source-size guard.
	bool ResolveCompareOrLogical(SnBinaryExpr &sn, SnBinaryExpr::Operator op);
	bool ResolveArithmeticBinary(SnBinaryExpr &sn, SnBinaryExpr::Operator op);
	//v0.13.7 array-operator lowering (ExprResolverArrayOps.cpp): phase 1
	//classifies at resolution time (true = consumed — lowering shape or
	//a lowering-specific diagnostic) and binds the emission plan onto
	//the binary in place; the emitter lowers flagged nodes through the
	//standard invoke path. TryTensorBinaryAdmission owns the operator
	//filter and the string/null pre-gates, so Access keeps its dispatch
	//shape.
	bool TryTensorBinaryAdmission(SnBinaryExpr &sn);
	bool TryTensorBinaryShape(SnBinaryExpr &sn, SnBinaryExpr::Operator op);
	//Lowering helpers, same TU: the shared consumed-with-diagnostic
	//epilogue, the element-kind diagnostician, the import admission
	//gate, and the callee/plan binding split out of the classifier.
	void ConsumeInvalidTensorShape(SnBinaryExpr &sn);
	void LogNoArrayArithmetic(SnBinaryExpr &sn, const char *opName,
		const SnField *pArrElem);
	void LogTensorElemKindMismatch(SnBinaryExpr &sn, const char *opName,
		const SnField *pL, const SnField *pR);
	bool TensorImportAdmitted(SnBinaryExpr &sn, const char *opName);
	//v0.16.27: the factory hands the plan over already owned.
	std::unique_ptr<SnInvokeExpr> BuildTensorCallPlan(SnBinaryExpr &sn,
		const char *fnName, bool unary, bool scalarLeft);
	bool BindTensorCall(SnBinaryExpr &sn, SnBinaryExpr::Operator op,
		bool unary, bool lArr, bool rArr);
	//v0.14.21: the fancy-read lowering (ExprResolverFancyRead.cpp) —
	//the same channel shape as the binary lowering above, over the
	//subscript node: an array-valued item over an array base binds the
	//tensor.index.gather1d callee and plan onto the node (true = consumed).
	//The helpers, same TU: the unsupported-shape diagnostic ladder,
	//the detached plan build and resolve, and the callee/plan binding
	//— the source-size-guard split of the TryTensorBinary* family.
	//The plan argument arrives owned: a failed match unwinds the items
	//back and the local unique_ptr frees the plan; success moves it
	//into the subscript's TensorCallPlan slot.
	bool TryFancyReadLowering(SnSubscriptExpr &sn, SnField *arrayType);
	bool RejectUnsupportedFancyRead(SnSubscriptExpr &sn,
		SnExpression &item, SnField *arrayType);
	bool BuildFancyReadPlan(SnSubscriptExpr &sn, SnExpression &item,
		const std::vector<SnFunction*> &candidates);
	bool BindFancyReadInvoke(SnSubscriptExpr &sn,
		std::unique_ptr<SnInvokeExpr> upPlan,
		const std::vector<SnFunction*> &candidates);
	//Shared consumed-with-diagnostic epilogue (the binary lowering's
	//ConsumeInvalidTensorShape relocated).
	void ConsumeInvalidFancyRead(SnSubscriptExpr &sn);
	//0.9.9: `<<`/`>>` — the left operand's row decides the result; the
	//count must convert to that row implicitly (see
	//ExprResolverBinary.cpp for the full rationale).
	//Enum operands are rejected by arithmetic/shift/bitwise operators
	//(enums are distinct types); ordered comparisons and equality stay
	//legal. True = rejected (diagnostic logged). Implemented in
	//ExprResolverEnumOps.cpp.
	bool RejectEnumOperand(SnBinaryExpr &sn, SnBinaryExpr::Operator op);
	bool RejectArithmeticOperands(SnBinaryExpr &sn,
		SnBinaryExpr::Operator op);
	//v0.15.0.f2 H5: the compound-assignment gate reuses the same
	//enum-value judgment on one operand expression (no SnBinaryExpr is
	//built for `x op= v`). Implemented in ExprResolverEnumOps.cpp.
	bool IsEnumValueOperand(SnExpression *pExpr);
	bool ResolveShiftBinary(SnBinaryExpr &sn, SnBinaryExpr::Operator op);
	//0.9.10: the count-admission core of the shift family, shared by the
	//binary form (WrapShiftOperands) and the compound form
	//(StatementResolverAssign, through the ExprResolver forwarder below).
	//`iCount` positions the count expression in its parent's child list
	//(replaced in place by the carrier wrap, like FixupExprType). See
	//ExprResolverBinary.cpp for the full rationale.
	bool AdmitShiftCount(NodeIterator &iCount, SnField *pCarrier,
		const ISourceLocation *pLoc, const char *opName);
	bool WrapShiftOperands(SnBinaryExpr &sn, SnField* T_result,
		const char* opName);
	//v0.13.21 Task 6: the bitwise families' shared operand-wrap tail —
	//each listed child slot re-wrapped in place to the carrier row
	//(see ExprResolverBitwise.cpp).
	void WrapBitwiseOperand(SnBinaryExpr &sn, SnField* T_result,
		std::initializer_list<size_t> childSlots);
	SnField *SelectArithmeticResultType(SnBinaryExpr &sn,
		SnBinaryExpr::Operator op);
	//v0.13.7: bitwise family `&`/`^`/`|`/`~` — integer-only gate (same
	//policy as shift), then the arithmetic family's symmetric promotion
	//decides the carrier row; `~` uses the unary-promotion left-row rule
	//(see ExprResolverBitwise.cpp for the full rationale). ResolveBitwise
	//is the family entry Access() calls; it routes binary vs unary.
	bool ResolveBitwise(SnBinaryExpr &sn, SnBinaryExpr::Operator op);
	bool ResolveBitwiseBinary(SnBinaryExpr &sn, SnBinaryExpr::Operator op);
	bool ResolveBitNot(SnBinaryExpr &sn);

	/*
	2026-09-27 decomposition of the allocation resolution family
	(ExprResolverNew.cpp) — the ctor-binding of Access(SnNewExpr&) and
	the allocation binding of Access(SnNewArrayExpr&).
	*/
	void TryResolveBuiltinClassName(SnFieldExpr &fieldExpr);
	//Shared per-argument reject of the two ctor call forms (named / out
	//arguments — ctor calls stage arguments positionally). True =
	//rejected (diagnostic logged). Defined in ExprResolverNewCtor.cpp.
	bool RejectNonPositionalCtorArg(SnExpression &arg);
	//0.9.11 T6 (D10): the intrinsic arity table of the builtin/generic
	//classes (FileStream 2, the Exception family 1, List/Dict/generic 0,
	//Object 0) — their ctors live only in the CompiledClass, so a call
	//against them is arity-checked, never overload-matched. User classes
	//and structs answer false: their ctors are AST candidates.
	bool FindCtorParamRange(SnField *pTypeDecl,
		size_t &requiredArity, size_t &totalArity);
	//The legacy arity texts for the no-AST-candidate shapes (0.9.11 T6):
	//builtin/generic classes keep the intrinsic arity check via
	//FindCtorParamRange; a type with no constructor at all rejects only
	//when arguments were supplied (the legal bare-allocation shape).
	//Shared by SelectCtorForArgs. Defined in ExprResolverNewCtor.cpp.
	void LogLegacyCtorArity(SnField *pTypeDecl,
		const std::vector<SnExpression*> &actuals,
		const ISourceLocation *pLoc, const char *kindWord);
	//The overload match plus the two named mismatch outcomes (ambiguous /
	//no match), spelled with the caller's kind word ("struct"/"class")
	//and type name. Shared by SelectCtorForArgs and — via the
	//StatementResolveAccessor's m_ExprResolver — the super(...) parent-ctor
	//path (SelectSuperCtor), whose texts are byte-identical with
	//kindWord="class". Returns the selected ctor (the caller consumes the
	//binding); null after logging on a mismatch. \p argsOwner is the node
	//owning the actual-argument children, handed to MatchCtorAgainst for
	//the call-site argument conversion. Defined in ExprResolverNewCtor.cpp.
	SnFunction *MatchCtorOrLogMismatch(SyntaxNode &argsOwner,
		const std::vector<SnExpression*> &actuals,
		const std::vector<SnFunction*> &candidates,
		const ISourceLocation *pLoc, const char *kindWord,
		const std::string &typeName);
	//v0.13.13a D-2(a): the anchored mismatch text for a pending function
	//reference among the actuals — re-runs the silent trial bindings and,
	//where FuncRefBindingDistance rejected one, names the reference, the
	//formal and the ctor instead of the generic no-match text. True = the
	//named diagnostic fired. Defined in ExprResolverBinding.cpp (the
	//decision authority FuncRefBindingDistance lives there).
	bool MaybeLogCtorFuncRefMismatch(
		const std::vector<SnExpression*> &actuals,
		const std::vector<SnFunction*> &candidates,
		const ISourceLocation *pLoc, const std::string &typeName);
	//0.9.11 T6 (D10): selects the constructor a call binds to. Collects
	//the same-name candidate set (class Members() / struct Ctors()),
	//runs MatchCtorAgainst, and reports the catalog diagnostics on
	//ambiguity / no-match; the intrinsic-arity shapes keep the legacy
	//arity texts. Null = a diagnostic was logged (or the type has no
	//ctor and no arguments — the legal bare-allocation shape).
	//\p argsOwner is the node owning the actual-argument children, passed
	//through to MatchCtorAgainst for the call-site argument conversion.
	SnFunction *SelectCtorForArgs(SyntaxNode &argsOwner, SnField *pTypeDecl,
		const std::vector<SnExpression*> &actuals,
		const ISourceLocation *pLoc);
	//v0.13.13a: the shared ctor-call tail of the two invoke-based call
	//forms (bare `Foo(args)`, module-qualified `m.Foo(args)`): bind the
	//type onto the invoke (the kind decides the CtorStruct/CtorClass
	//slot), select the ctor for the resolved actuals, record it for
	//codegen, and bind the deferred arguments against it (D-2(a):
	//pending function references stamped, lambdas inferred). Returns
	//the selected ctor — null = the call is unbound (the selection
	//diagnostic is already logged); each caller wires its own receiver
	//slots around it. Defined in ExprResolverNewCtor.cpp.
	SnFunction *BindCtorSelection(SnInvokeExpr &invoke, SnField &type);
	//v0.13.13a D-2(b): the new-expression twin of BindCtorSelection —
	//reached from Access(SnNewExpr&) for `new T(args)` and the generic
	//instantiation `T<A>(args)`: the deferred shapes skip their own
	//resolution until the selected ctor's formals exist (their target
	//type only exists then), the actuals select the ctor (the class-name
	//child is not an actual), and the binding tail stamps them. A failed
	//argument resolution sweeps the deferred shapes for their own
	//diagnostics and leaves the call unbound. Defined in
	//ExprResolverNewCtor.cpp.
	void BindNewExprCtorSelection(SnNewExpr &sn, SnField &type);
	//Binds the resolved type declaration to the new-expression: classes keep
	//the Phase 13 func-type rejection, structs join directly (0.9.11 D2).
	//False = the diagnostic was logged and the caller must abort.
	bool BindNewExprType(SnNewExpr &sn, SnField &typeField);

	/*
	0.9.0 (Phase A): constructor calls without `new`. TryResolveCtorInvoke
	(bare `Foo(args)`) runs ONLY in the invoke-resolution failure branch —
	the function-overload lookup has already failed, so functions keep
	priority and existing calls cannot regress; a foreign same-name
	function keeps the visibility hint as the complete diagnosis.
	TryResolveQualifiedCtorInvoke (`shapes.Point(args)`) is the
	module-qualified twin, hooked into the module-qualified call path
	after its function lookup failed with no name-matched candidate.
	Both return true when the invoke is consumed (resolved as a ctor call,
	or rejected with a named diagnostic); false falls through to the
	caller's generic failure. ProbeCtorType resolves an unqualified name to a class
	or struct the way Access(SnNewExpr&) resolves its type name, but as a
	silent probe — a miss must not add a second diagnostic.
	*/
	bool TryResolveCtorInvoke(SnInvokeExpr &snInvoke);
	bool TryResolveQualifiedCtorInvoke(SnMemberExpr &snMember,
		SnInvokeExpr &invoke, const std::string &modulePath);
	//The qualified-ctor tail: type binding, ctor selection, member wiring
	//(0.9.12 D-new-7 Field()/EvalDataType split — see the definition).
	void BindQualifiedCtorTail(SnMemberExpr &snMember, SnInvokeExpr &invoke,
		SnField &type);
	//0.13.1c instantiation gate, shared by every creation path (new
	//expression, bare and module-qualified ctor invoke, class init
	//list): an abstract class allocates no object. Reports the first
	//obligation (outermost ancestor first). True = rejected (logged).
	bool RejectAbstractInstantiation(const SnClassDecl &cls,
		const ISourceLocation *pLoc);
	SnField *ProbeCtorType(const std::string &name,
		const ISourceLocation *pLoc);
	//TryResolveCtorInvoke's arms: the bare-generic reject (0.9.0; func
	//only since the phase-2 source-of-truth migration) and the
	//declared-generic target resolution (template → assign-published
	//instance). True/null = consumed (diagnostic logged).
	bool RejectBareGenericCtorInvoke(SnInvokeExpr &snInvoke);
	SnClassDecl *ResolveDeclaredGenericCtorTarget(SnInvokeExpr &snInvoke,
		SnClassDecl &tmpl);
	//v0.12.7: binds `Array(dims)` to the ArrayDynCtor form — exactly one
	//array-valued dims argument; the element type is the instance's type
	//argument. True = consumed (bound or a named diagnostic logged).
	bool BindArrayDynCtorInvoke(SnInvokeExpr &snInvoke, SnClassDecl &instance);
	//TryResolveCtorInvoke's Array-face arm (runs before the face gate).
	bool TryResolveArrayDynCtorInvoke(SnInvokeExpr &snInvoke,
		SnField *pTypeDecl);
	//v0.12.7 M1: the deferred-brace-argument pre-arm of the ctor fallback
	//gate — `Array([2, 3])` holds a bracket literal whose target can only
	//be the (known) int[] dims formal. True = every deferred argument is
	//resolved now (the gate may admit the ctor route); false = not the
	//Array dyn-ctor shape, or an argument failed to infer against int[]
	//(its own diagnostic already logged; rbSwept tells the caller the
	//failure-tail sweep must not re-accept the diagnosed arguments).
	bool TryInferArrayDimsDeferredArgs(SnInvokeExpr &snInvoke,
		const std::vector<SnExpression*> &deferredArgs,
		bool &rbSwept);
	//The LHS declared type published by the assign resolver for the
	//RHS invoke (`Channel<int> c = Channel(4);` ctor arm and the
	//0.13.1a Task 5 return-position inference arm both read it as the
	//expected type); null outside an assignment's RHS resolution.
	//Consumed (cleared) by ResolveDeclaredGenericCtorTarget; cleared
	//after RHS resolution otherwise.
	SnField *m_pAssignTargetHint = nullptr;

	//v0.13.21: the field whose declared type is being resolved by
	//ResolveDataTypes (NK_ClassField / NK_StructField only — formals
	//and returns stay null). The struct mint's open-position refusal
	//reads it to anchor the field-level diagnostic (spec D-2's
	//wording names the field); null everywhere else, so a mint from a
	//local, a formal or an expression takes the top-level wording.
	SnField *m_pFieldDeclContext = nullptr;

	//0.13.10: the lambda block body's back-channel (ILambdaBodyResolver
	//above). Set by the statement resolver at construction; null means
	//no statement pass owns this resolution (a named diagnostic fires).
	ILambdaBodyResolver *m_pLambdaBodyResolver = nullptr;

	//0.13.1a Task 5: the free-function sweep's last generic-inference
	//failure (reset at each sweep entry; retained for the named
	//diagnosis when nothing else binds either — LogInvokeFailure
	//consults it before the generic incompatibility report).
	SnFunction *m_pGenericInferFailFunc = nullptr;
	TypeArgInferenceOutcome m_genericInferFail;

	//v0.13.14 (T6): the explicit type-argument seed of the invoke being
	//matched — resolved once from the invoke's ExplicitTypeArgHead at
	//MatchInvokeAgainst entry (its convergence point), consumed by
	//ScoreInvokeCandidate's generic arm (arity check + InferTypeArgsForCall
	//pre-fill). Reset at the same entry (m_pGenericInferFailFunc's
	//discipline — a stale seed would bind T from the wrong call).
	std::vector<SnField*> m_explicitTypeArgs;
	//True when that head resolution failed — the head's own diagnostic
	//("Cannot resolve type argument" etc.) is complete, so LogInvokeFailure
	//early-returns on the flag (bAmbiguityAlreadyLogged's discipline).
	bool m_bGenericTypeHeadFailed = false;

	//Declared-generic machinery (`class Name<T, ...>`, registry in
	//GenericInstanceRegistry.h): create-or-fetch the synthetic
	//instantiation of tmpl for typeArgs, member signatures deep-copied
	//with placeholders substituted. The instantiation owns no compiled
	//records — they stay with the template row (dictionary model; the
	//backend's slot throats resolve record reads to it). Two-phase
	//construction: the shell is published in the instance cache BEFORE
	//the recursive completion/fill window, so a fixed-key
	//self-reference (Node<T> inside Node<T>) binds to the instance
	//being created; the creation entry carries the instantiation-depth
	//guard (kMaxGenericInstantiationDepth) for genuinely growing keys.
	//pUseLoc anchors the constraint refusal at the spelling site
	//(v0.13.21 Task 7; null from internal canonicalizations keeps the
	//declaration anchor).
	SnClassDecl* GetDeclaredGenericClassDecl(SnClassDecl& tmpl,
		const std::vector<SnField*>& typeArgs,
		const ISourceLocation* pUseLoc);
	//GetDeclaredGenericClassDecl's depth guard: true when the entry
	//must refuse (diagnostic logged once per template per build). The
	//key is node identity — the interface instantiation shares the guard.
	bool InstantiationDepthLimitReached(const SyntaxNode& tmpl);
	//GetDeclaredGenericClassDecl's fill window (the creation's second
	//phase): template completion, superclass refresh, the substituted
	//implements edges and the member-clone fill.
	void FillInstanceWindow(SnClassDecl& tmpl,
		const std::vector<SnField*>& typeArgs, SnClassDecl& inst);
	//FillInstanceWindow's implements-edge substitution: the template's
	//edges were resolved against its own placeholders, so an edge
	//`Wrapper<X>` must re-create against the instantiation's concrete
	//arguments (`Wrapper<string>` for Box<string>) — the canonical node
	//the use-site resolves to, keeping the pointer-identity class→
	//interface compatibility check meaningful. Bare (non-generic) edges
	//are module-global and copied directly.
	void FillInstanceImplementsEdges(SnClassDecl& tmpl,
		const std::vector<SnField*>& typeArgs, SnClassDecl& inst);
	//SubstitutedEdgeTypeArg moved to the public section (v0.13.19: the
	//constraint walk is its second consumer). Template-completion
	//preamble of the creation: signatures resolved and
	//the implicit Object superclass linked before any cloning (the
	//depth claim must span this — completing a self-referential
	//template re-enters the creation from here).
	void CompleteTemplateForInstantiation(SnClassDecl& tmpl);
	//Element-typed actuals of a member invoke on a declared-generic
	//receiver wrap against the type argument (Same/Box/Auto casts; the
	//template's placeholder-typed formals name the positions). Runs in
	//Access(SnMemberExpr) before the ordinary invoke binding — the
	//strict type distance would otherwise reject them.
	void WrapGenericElemArgs(SnFieldExpr *pInnerExpr);
	//0.13.1a: type-name-qualified static call into a generic template
	//row (Maker.pass(7)). Infers the type arguments from the actuals,
	//creates the instantiation, and leaves the resolution context on it —
	//the queued invoke binding then picks the substituted clone member.
	//Silent when the call is not the arm's shape (the ordinary binding
	//owns those with its own diagnostics).
	void TryInferTemplateRowStaticCall(SnInvokeExpr &invoke,
		SnClassDecl &tmpl);
	//0.13.1a Task 4 (D4): a generic FREE function's return type at one
	//call site — substitute the template row's return type expression
	//with the invoke's inferred arguments and re-type the invoke's value
	//slot (the row's own slot reads the placeholder). Silent for void
	//returns and shapes the substitution does not carry.
	void SubstituteInvokeReturnType(SnInvokeExpr &invoke, SnFunction &func);
	//GetDeclaredGenericClassDecl's member-fill loop: each member copy is
	//substituted then pushed into the early-published shell's member
	//list (owned by the instance from the push). False = a member shape
	//the instantiation cannot carry (diagnostic logged, fill stopped,
	//earlier copies stay owned by the shell).
	bool FillInstanceMembers(SnClassDecl& tmpl,
		const std::vector<SnField*>& typeArgs, SnClassDecl& inst);
	//0.13.1c: GetDeclaredGenericInterfaceDecl's member-fill loop, over
	//the same CloneGenericMember machinery: interface methods clone as
	//signature surfaces, constants clone their TYPE only (the folded
	//initializer stays with the template row). False = an unclonable
	//member shape (diagnostic logged, fill stopped).
	bool FillInterfaceInstanceMembers(SnInterfaceDecl& tmpl,
		const std::vector<SnField*>& typeArgs, SnInterfaceDecl& inst);
	//0.13.1c: the interface twin of GetDeclaredGenericClassDecl — the
	//created SnInterfaceDecl instantiation for typeArgs, member
	//signatures deep-copied with placeholders substituted, cached in
	//the registry's interface channel. Same two-phase
	//publish-then-fill contract and the same depth guard.
	//0.13.1c: the interface twin of GetDeclaredGenericClassDecl — the
	//same pUseLoc contract (the constraint refusal's spelling-site
	//anchor; null keeps the declaration anchor).
	SnInterfaceDecl* GetDeclaredGenericInterfaceDecl(SnInterfaceDecl& tmpl,
		const std::vector<SnField*>& typeArgs,
		const ISourceLocation* pUseLoc);
	//v0.13.21: the struct twin of the mint throat — the synthesized
	//SnStructDecl shell for typeArgs (per-instantiation layout), cached
	//in the registry's struct channel. Same two-phase publish-then-fill
	//contract and depth guard; the open-position gate fires at this
	//single throat (a struct row cannot close over a placeholder).
	//pUseLoc is the spelling site the top-level open refusal anchors at
	//(the field-level refusal anchors at the field the
	//m_pFieldDeclContext hint carries).
	SnStructDecl* GetDeclaredGenericStructDecl(SnStructDecl& tmpl,
		const std::vector<SnField*>& typeArgs,
		const ISourceLocation* pUseLoc);
	//GetDeclaredGenericStructDecl's fill window (the creation's second
	//phase): template completion, then the member-clone fill.
	void FillStructInstanceWindow(SnStructDecl& tmpl,
		const std::vector<SnField*>& typeArgs, SnStructDecl& inst);
	//The struct member-fill loop over the same CloneGenericMember
	//machinery (fields clone with substituted types; ctor signatures
	//clone like the class face). False = an unclonable member shape
	//(diagnostic logged, fill stopped).
	bool FillStructInstanceMembers(SnStructDecl& tmpl,
		const std::vector<SnField*>& typeArgs, SnStructDecl& inst);
	//The struct template's completion preamble (CompleteTemplate-
	//ForInstantiation's twin: signature resolution only — a struct has
	//no superclass or implements edges to complete).
	void CompleteStructTemplateForInstantiation(SnStructDecl& tmpl);
	//Deep-copy one resolved type expression from a template signature,
	//rebinding type-parameter placeholders to the instantiation's type
	//arguments. windowTemplate is the declaration whose parameters the
	//arguments substitute; a placeholder owned by any OTHER declaration
	//keeps its binding (BindSubstitutedLeaf). Null = a shape the
	//substitution does not carry (the creator rejects the member).
	SnFieldExpr* SubstituteTypeExpr(SnFieldExpr& srcType,
		const std::vector<SnField*>& typeArgs,
		const SyntaxNode& windowTemplate);
	//SubstituteTypeExpr's name-leaf arms' shared tail: bind the copy
	//from the source leaf — a placeholder OWNED BY THE WINDOW'S
	//TEMPLATE resolves to the instantiation's actual argument (any
	//other resolved leaf transfers its binding — ResolveFieldExprAs's
	//idempotence contract covers the transfer; an unresolved leaf stays
	//unresolved). v0.13.20 (spec R6): a placeholder owned by any OTHER
	//declaration — a method-own parameter seen by the owner-class
	//window; its argument arrives with the call's own-args row, the
	//later dispatch task — keeps its binding. The kept leaf's OWNER is
	//the TEMPLATE method node (the declaration that interned the
	//placeholder); the instance's member CLONE is not — CloneGenericMember
	//builds clones without the template's typeParamNames, so a clone
	//is never a generic declaration — and a method-own-args window must
	//pass that TEMPLATE node (OwningTemplateOfPlaceholder on the kept
	//leaf, RecordOwnerOfMember on the clone): passing the clone fails
	//the identity comparison and silently keeps R. The keep-binding
	//path still routes through ResolveFieldExprAs on purpose (the 8e-3
	//trap family: it (re)writes the node's EvalDataType alongside
	//Field()), so the clone's eval channel stays identical to the
	//template's for a kept leaf instead of drifting stale on the
	//copied node.
	void BindSubstitutedLeaf(SnFieldExpr& copy, const SnFieldExpr& srcLeaf,
		const std::vector<SnField*>& typeArgs,
		const SyntaxNode& windowTemplate);
	//SubstituteTypeExpr's array arm: substitute the element, re-intern
	//the token over it.
	SnFieldExpr* SubstituteArrayTypeExpr(SnArrayTypeExpr& arr,
		const std::vector<SnField*>& typeArgs,
		const SyntaxNode& windowTemplate);
	//SubstituteTypeExpr's nested-instantiation arm (`Future<T>`,
	//`List<T>`): substitute base and arguments, then resolve the copy.
	SnFieldExpr* SubstituteGenericTypeExpr(SnGenericTypeExpr& gen,
		const std::vector<SnField*>& typeArgs,
		const SyntaxNode& windowTemplate);
	//The resolved-copy tail of the arm above: the resolved source's
	//instance answers its template row (InstanceOf), and the copy
	//instantiates that row directly — the name probe would run in the
	//accessor's context, which a detached-instantiation receiver makes
	//a dead end (definition comment has the full contract).
	void SubstituteResolvedGenericType(SnGenericTypeExpr& copy,
		const SnGenericTypeExpr& src);
	//Deep-copy one constant-expression default for a member clone
	//(definition family in ExprResolverGenericDefaults.cpp).
	//Accessor member: the operator arm stamps EvalDataType and the
	//reference arms rebind through ResolveFieldExprAs — both need the
	//SnExpression friendship. Null = a shape the copy does not carry
	//(the call site reports the arity mismatch, as before defaults
	//carried over).
	SnExpression* CloneConstantDefaultExpr(SnExpression* pSrc);
	//Operator-tree arm: structural copy that keeps the source's
	//resolved type channel (the emit-time scalar cast keys off it).
	SnExpression* CloneOperatorDefault(SnBinaryExpr& src);
	//Constant-reference arm (an enum member, a formal, a field): copy
	//the name shape and transfer the binding — every default binding
	//names a template-row declaration node that lives through codegen.
	//Definition in ExprResolverGenericDefaults.cpp.
	SnExpression* CloneConstantReferenceDefault(SnFieldExpr& src);
	//Member arm of the reference arm (`Color.Red`, `p.x`): inner keeps
	//its own binding, outer is a recursive constant copy, and the
	//member expression itself carries the value binding.
	SnMemberExpr* CloneMemberReferenceDefault(SnMemberExpr& src);
	//Type-parameter placeholder binder for TryResolveBuiltinNameFallback:
	//walks the identifier's ancestors for an enclosing generic
	//declaration declaring this name as a type parameter; inside that
	//declaration's scope every reference to the parameter (field, param,
	//return, body) binds to the placeholder alike. v0.13.20: every
	//level falls through on a miss — generic or not, a level that does
	//not name the parameter never shadows, and the walk continues
	//outward (the same-name collision the blocking shape used to guard
	//against is impossible at the declaration contract,
	//CheckMethodTypeParamContracts family (a); distinct names stay
	//visible: `int pick<R>(K k, ...)` inside Pair<K, V> resolves both
	//tables). v0.13.20 in-version fix: a leaf whose own chain dead-ends
	//(a detached subtree — the rewritten call's ExplicitTypeArgHead is
	//owned out of the child list, so its argument leaves stop at the
	//head) falls back to the resolution context's chain: the head names
	//types by the caller's lexical scope
	//(ResolveExplicitHeadInCallerScope restores that context), so
	//`this.pick<T>` inside Box<T> binds the class's own parameter
	//exactly as an attached reference would.
	enum class TypeParamBindResult { NotApplicable, Bound };
	//The placeholder-binding walk's declaration-arm shared tail: the
	//declaration's parameter list either names this type (bind the
	//interned placeholder, Bound) or the walk continues outward
	//(NotApplicable). Class and interface arms share it verbatim.
	TypeParamBindResult BindTypeParamInDecl(
		const std::vector<std::string>& params, const std::string& name,
		SyntaxNode& tmpl, SnIdentifierExpr& idExpr);
	//One scope-chain node's bind attempt: a generic function, class, or
	//interface declaration naming the parameter binds the placeholder;
	//every other node (and every miss) is NotApplicable. Shared by the
	//identifier's own-chain walk and the resolution-context fallback.
	TypeParamBindResult TryBindTypeParamAtDeclaration(SyntaxNode& decl,
		const std::string& name, SnIdentifierExpr& idExpr);
	TypeParamBindResult BindTypeParamPlaceholderIfAny(
		SnIdentifierExpr& idExpr);

	/*
	2026-09-29 split of the collection-initializer resolution family
	(ExprResolverInitList.cpp, out of ExprResolverNew.cpp at the
	source-size guard) — the phases of Access(SnInitListExpr&): target
	determination, the class-form checks, the entry-form gates and the
	slot cast wraps.
	*/
	bool ResolveInitListTarget(SnInitListExpr &sn,
		SnField* &pTargetField, bool &bIsArray);
	//0.9.0: target-shape gate of Access(SnInitListExpr&) — only
	//collection targets lower (IsInitListTargetShape); array targets
	//skip the element-shape test. True = rejected (diagnostic logged,
	//node left unresolved).
	bool RejectNonCollectionInitTarget(SnInitListExpr &sn,
		SnField *pTargetField, bool bIsArray);
	//0.9.11 T7 (D6): array initializers use the bracket form; the brace
	//form is reserved for collection, struct, and class initializers.
	//True = rejected.
	bool RejectBraceArrayInitTarget(SnInitListExpr &sn, bool bIsArray);

	//Stage-2 ND: the rank>=2 rectangular-literal gate - non-empty top
	//level, nest depth == rank, equal row widths. True = rejected.
	bool RejectBadNDInitListShape(SnInitListExpr &sn,
		SnArrayTypeToken &token);
	bool RejectNDShapeLevel(SnInitListExpr &sn, uint8_t rank,
		uint8_t level, size_t &expectedWidth);
	//0.9.0: nested bare brace entries inherit the slot type they store
	//into — the element type for array/List/Dict targets, or the
	//addressed field's declared type for struct/class targets.
	void PropagateNestedInitListTargets(SnInitListExpr &sn,
		SnField *pTargetField, SnField *pElemType, bool bIsArray);

	//0.13.10: the phases of Access(SnLambdaExpr&) typing — the expected-
	//type channel (spec §3.2): target validation, the positional
	//parameter fill, and the two body arms. Definitions in
	//ExprResolverLambda.cpp.
	void TypeLambda(SnLambdaExpr &sn);
	//The positional parameter fill: a bare parameter takes the expected
	//type's positional argument; an explicit spelling resolves its type
	//token and must match position-for-position (no variance). Fills one
	//param descriptor per parameter. False = reported (diagnostic logged).
	bool FillLambdaParams(SnLambdaExpr &sn, SnClassDecl &funcDecl);
	//The expression body arm: resolve with the lambda as the scope base
	//(the param descriptors answer the body's name lookup), then
	//adjudicate the body's value against the expected return type.
	void ResolveLambdaExprBody(SnLambdaExpr &sn, SnField *pReturnType);
	//The block body arm: the back-channel walk plus the 「块体无return
	//即void」 check — a return-less block against a non-void return type
	//is a named error, never a silent garbage value.
	void ResolveLambdaBlockBodyChannel(SnLambdaExpr &sn, SnField *pReturnType);
	void CheckClassInitListForm(SnInitListExpr &sn, SnClassDecl *pClassDecl);
	//0.9.11 T6 (D10): select the zero-formal ctor for an init list —
	//the ctor-selection step of CheckClassInitListForm, split out for
	//size.
	void CheckClassCtorForInitList(SnInitListExpr &sn,
		SnClassDecl *pClassDecl);
	//0.10.10: the slot types the entries bind against (array element /
	//List value / Dict key+value; a null pair = per-field struct/class).
	InitListSlotTypes ResolveInitListSlotTypes(SnField *pTargetField,
		bool bIsArray);
	void BindInitListFuncRefs(SnInitListExpr &sn,
		const InitListSlotTypes &slots);
	//0.10.10: the merged entry-slot cast pass — value slots against the
	//slot type or the addressed field (struct/class), Dict key slots
	//against K.
	void ApplyInitListSlotCasts(SnInitListExpr &sn, SnField *pTargetField,
		const InitListSlotTypes &slots);
	//Stage-3 D3: the ND arm of the slot cast pass - every expression
	//entry adjudicates against the ROW token (one rank below target).
	void ApplyNDInitListRowCasts(SnInitListExpr &sn,
		SnArrayTypeToken &token, const InitListSlotTypes &slots);
	SnField *InitListEntryFieldType(SnField &targetDecl,
		const SnInitListExpr &sn, size_t entryIdx);
	//K1 Slice 9: channel initializers must be empty (send() is the only
	//insertion path). True = rejected.
	bool RejectNonEmptyChannelInit(SnInitListExpr &sn,
		SnField *pTargetField);
	//0.10.10: the entry key form must match the target shape (array and
	//List positional, Dict keyed, struct positional-or-field-name; the
	//class form is covered by CheckClassInitListForm). True = rejected;
	//the first offending entry logged its diagnostic.
	bool RejectInitListEntryKeyForm(SnInitListExpr &sn,
		SnField *pTargetField, bool bIsArray);
	//Target-shape phase of Access(SnInitListExpr&) (split out for size):
	//the form gates, then stamping the resolved type token and the
	//class-form ctor contract. True = rejected.
	bool PrepareInitListShape(SnInitListExpr &sn,
		SnField *pTargetField, bool bIsArray);

	/*
	2026-09-27 decomposition of the value resolution family
	(ExprResolverValues.cpp) — the string subscript (0.7.5 byte read) /
	container sugar of Access(SnSubscriptExpr&).
	*/
	//v0.16.21: the ONE judgment point for "the base never got a type"
	//(a failed signature leaves later parameters untyped). Logs the
	//base-kind diagnostic and returns true when pBaseType is null;
	//Access stops before any bind sees a null type.
	bool RejectTypeLessBase(SnSubscriptExpr &sn, SnField *pBaseType);
	bool ResolveStringSubscript(SnSubscriptExpr &sn, SnField *pBaseType);
	bool TryResolveContainerSubscript(SnSubscriptExpr &sn,
		SnField *pBaseType);
	//v0.12.7 extraction: bind the subscript's element type from the
	//base's array type (token element, or the Array<E> type argument).
	//False = the token's rank-arity diagnostic fired.
	bool BindSubscriptElemType(SnSubscriptExpr &sn, SnField *pBaseType);
	//v0.12.7 Task 11: count the slice axes of a subscript (a scalar axis
	//folds into the view offset; a slice axis survives in the result).
	size_t SliceAxisCount(const SnSubscriptExpr &sn) const;
	//v0.12.7 Task 11: bind the slice-result view type — an array token
	//of (element, slice-axis count). Returns false when the plain
	//element binding already diagnosed.
	bool BindSliceViewType(SnSubscriptExpr &sn);

	//0.9.0: consume the subscript as a sized array creation (`int[n]` /
	//`Foo[n]`) when the base identifier resolved as a TYPE; the index
	//child doubles as the size expression. True = consumed.
	bool TrySizedArrayCreation(SnSubscriptExpr &sn);
	//Stage-2: resolve every creation dimension (named/out forms and
	//unresolved dimensions consume the expression). Returns false when
	//a diagnostic already fired.
	bool ResolveCreationDims(SnSubscriptExpr &sn);
	//The dimension contract: resolves to an integer (enum masquerades
	//as Int32). False = the diagnostic fired and the expr is consumed.
	bool CheckCreationDim(SnExpression &dim);

	//0.9.0: expression-position alias support for the creation twins —
	//the pre-pass expands type positions only, so `P[n]` / `P(args)`
	//reach the resolver as bare identifiers. The subscript-base resolve
	//with the alias splice, the chain-following TU alias lookup (null =
	//the name addresses no alias), the splice itself, and the silent
	//class-or-struct probe behind an alias for the ctor-invoke twin. All
	//defined in ExprResolverAlias.cpp.
	bool ResolveArrayBase(SnSubscriptExpr &sn);
	SnFieldExpr *FindAliasTarget(const ISourceLocation *pLoc,
		const std::string &name);
	void TrySpliceAliasType(SnIdentifierExpr &idExpr);
	SnField *ProbeAliasType(const std::string &name,
		const ISourceLocation *pLoc);

	/*
	2026-09-27 decomposition of the type-node resolution family
	(ExprResolverTypes.cpp) — the type-argument collection of
	Access(SnGenericTypeExpr&) and the builtin-name fallback of
	Access(SnIdentifierExpr&).
	*/
	bool TryResolveGenericTypeArgs(SnGenericTypeExpr &genType,
		const std::string &baseName, std::vector<SnField*> &typeArgs,
		std::vector<uint8> &refFlags);
	//Access(SnGenericTypeExpr&)'s declared-template arm: the base's
	//template lookup (bare scope probe or the D1c module-anchored arm),
	//the miss diagnostics, and the per-family dispatch.
	bool TryResolveDeclaredGenericInstance(SnGenericTypeExpr &genType,
		const std::string &baseName);
	//The arm's interface face (0.13.1c): the probe answered a generic
	//interface declaration — arity check, create-and-bind.
	bool TryResolveDeclaredGenericInterfaceInstance(
		SnGenericTypeExpr &genType, const std::string &baseName,
		SnInterfaceDecl &tmpl);
	//The arm's class face: the probe answered a generic class
	//declaration — arity check, argument gates, create-and-bind with
	//the reference-formal warning (extracted for the source-size guard,
	//mirroring the interface face).
	bool TryResolveDeclaredGenericClassInstance(
		SnGenericTypeExpr &genType, const std::string &baseName,
		SnClassDecl &tmpl);
	//The arm's struct face (v0.13.21): the probe answered a generic
	//struct declaration — arity check, create-and-bind; the mint
	//throat's open-position gate carries the spec's refusals.
	bool TryResolveDeclaredGenericStructInstance(
		SnGenericTypeExpr &genType, const std::string &baseName,
		SnStructDecl &tmpl);
	//The arm's scope probe: a generic-declaration class or interface
	//under the unqualified name answers (node identity — the caller branches
	//on Kind()); a non-generic type is reported back for the miss
	//diagnostics. Null template with a null type = unknown name.
	SyntaxNode *FindDeclaredGenericTemplate(const std::string &baseName,
		SnField **ppNonGenericType);
	//v0.13.14 (D1c): the declared-template lookup's module-anchored
	//arm for a qualified base (lib.Box<int>) — the stub-side synthesis
	//of an imported instantiation and the qualified grammar's type
	//position (Task 5). Same contract as FindDeclaredGenericTemplate:
	//the generic template on a hit, a non-generic live type through
	//ppNonGenericType, null otherwise (diagnostic logged).
	SyntaxNode *FindModuleAnchoredGenericTemplate(
		SnGenericTypeExpr &genType, SnQualifiedTypeExpr &base,
		SnField **ppNonGenericType);
	//The arm's miss diagnostics: a live type that is not generic, a
	//value/function head collided with by the spelling shape rule, or
	//the plain unknown name (with the package hint). Always false.
	bool LogDeclaredGenericMiss(SnGenericTypeExpr &genType,
		const std::string &baseName, SnField *pNonGenericType);
	//D7 helper: probe the scope chain for a DECLARED generic template by
	//unqualified name and instantiate it with the given type arguments. Null =
	//no matching generic declaration in scope (silent — probe semantics
	//for the infer-site creators).
	SnClassDecl *FindDeclaredGenericInstance(const std::string &baseName,
		const std::vector<SnField*> &typeArgs);
	bool TryResolveBuiltinNameFallback(SnIdentifierExpr &idExpr,
		uint32_t curModule);
	//The value-position bare lookup of Access(SnIdentifierExpr&): the
	//ancestor walk with the bare-pool owner filter, then the optional
	//usings fallback. Null = not found (the caller reports it).
	SnField *FindBareValueField(SnIdentifierExpr &idExpr,
		uint32_t curModule);
	//v0.13.19 Task 4 (spec D-4): the field channel's constraint-target
	//side-lookup — the member-unlock arm of Access(SnIdentifierExpr&).
	//Definition in ExprResolverMemberFields.cpp.
	SnField *FindConstraintTargetField(const SnIdentifierExpr &idExpr);
	//v0.13.13b D-1: the cross-unit half of the module-variable bare arm
	//(FindBareValueField's usings branch): a module variable of a unit
	//whose bare name space the accessor shares — exact-imported or same
	//directory (the function-side IsBareVisible rule) — answers by bare
	//name, behind the same access admission the qualified arm applies.
	//Null = no bare-visible unit declares the name as a module variable.
	SnField *FindCrossUnitModuleVarField(const std::string &name,
		uint32_t curModule);
	//The post-found refinement of Access(SnIdentifierExpr&): the
	//0.13.13a type-parameter capture and the v0.13.13b D-1 module-variable
	//override over a type-declaration binding (definition in
	//ExprResolverTypes.cpp). Null = the name was fully handled (the
	//placeholder bound it); otherwise the field to bind — the module
	//variable when one shadows the same-spelled type declaration.
	SnField *RefineTypeDeclarationBinding(SnIdentifierExpr &idExpr,
		SnField *pField, uint32_t curModule);

	//Phase 4b: the namespace named by a qualified type is not imported
	//into the current TU — name the fix (mirrors
	//RejectUnimportedModuleCall).
	void RejectUnimportedQualifiedType(SnQualifiedTypeExpr &qtype,
		const std::string &nsPath);
	//v0.13.14 (D1c): the shared wording behind the miss — the generic
	//qualified-base arm judges a different node shape, same module
	//facts and import remedy.
	void RejectUnimportedModuleForType(const ISourceLocation *pLoc,
		const std::string &nsPath, const std::string &typeName);
	//D-29 rule 1's m12 tie at the declaration position: a middle segment
	//that names a type leaves module space, so the overshoot is named for
	//what it is. True = diagnosed.
	bool RejectQualifiedTypeThroughType(SnQualifiedTypeExpr &qtype,
		const std::vector<std::string> &moduleSegs) const;
	//Access(SnQualifiedTypeExpr&)'s tail: look the type up inside the
	//opened module and bind the qualified node to its declaration.
	void BindModuleQualifiedType(SnQualifiedTypeExpr &qtype,
		ModuleRegistry &reg, const std::string &nsPath,
		uint32_t curModule);

	/*
	2026-09-27 decomposition of the module-qualified resolution
	(ExprResolverStdLib.cpp): the phase chain of TryResolveModuleQualified
	(decline tests, the unimported reject, argument handling, callee
	matching and the shared finish).
	*/
	bool TryResolveModuleCallTarget(SnMemberExpr &snMember,
		SnInvokeExpr *&rpInvoke, std::string &rModulePath);
	//D-29 rule 1 (ruling 45): where the module path of a dotted name ends
	//— the longest prefix that is a known module (registered unit or
	//library module the symbol index knows), scanning every prefix length
	//instead of stopping at the first. Definitions beside
	//TryResolveModuleCallTarget for the source-size cap; shared by the
	//module-qualified call, the module type reference, the qualified member
	//value and the declaration position (ExprResolverTypes.cpp).
	bool LongestKnownModulePrefix(const std::vector<std::string> &segs,
		std::string &rPrefix, size_t &rTailStart) const;
	//D-29 rule 1's knowability, extended (0.13.12 Low 2, then the
	//package line): a module path is known when the build registered it,
	//the symbol index knows it, an effective library dir offers its
	//source, or an artifact answers for it (a unit file, or a package
	//member listing). The source and artifact arms keep a never-imported
	//third-party package claimable — folded onto an import remedy that
	//exists — instead of dying as a generic field error.
	bool KnowsLibraryModule(const std::string &name) const;
	//D-29 rule 1 (ruling 45), the m12 tie: true when a known module-path
	//prefix's next segment names a type declared in that module — the
	//type captures the chain wherever the anchor sits, at any depth, so
	//the module-claim routes decline and the type reading owns it. The
	//optional outs name the anchor (its module and the type segment) for
	//the declaration position's diagnostic. probeLimit bounds which
	//segments may capture; see the definition.
	bool TypeAnchorCapturesChain(const std::vector<std::string> &segs,
		size_t probeLimit, std::string *rpAnchorModule = nullptr,
		std::string *rpAnchorType = nullptr) const;
	//D-29 rule 3 (ruling 45): fold a chain that overshoots a known library
	//module onto that module, so an "is not imported" diagnostic only ever
	//suggests an import that exists; see the definition.
	std::string BlameModulePath(
		const std::vector<std::string> &segs) const;
	bool RejectUnimportedModuleCall(SnMemberExpr &snMember,
		const std::string &modulePath);
	bool TryResolveModuleQualifiedArgs(SnMemberExpr &snMember,
		SnInvokeExpr &invoke);
	bool ResolveModuleQualifiedCallee(SnMemberExpr &snMember,
		SnInvokeExpr &invoke, const std::string &modulePath);
	//K3 thread-package materialization's narrow arm: `thread.spawn(...)`
	//is the one shape a static prototype cannot express (func<T> delegate
	//→ Future<T>), so it keeps a dedicated try ahead of the
	//module-qualified fallback. Runs the same import admission first;
	//every other thread.* shape declines to TryResolveModuleQualified
	//(ExprResolverThreadNs.cpp). True = consumed; false = declined.
	bool TryResolveThreadSpawn(SnMemberExpr &snMember);
	//Static faces on builtin generic TYPE NAMES (Future.selectAny): the
	//type name as a call qualifier, no receiver — the intrinsic's
	//arguments stage from slot 0. Rides the head position right after
	//the spawn arm; (typeName, methodName) must hit the
	//BuiltinNames.h face table and no user binding may shadow the
	//qualifier name (m12 — a user local/field/type wins)
	//(ExprResolverStaticFace.cpp). True = consumed; false = declined.
	bool TryResolveBuiltinStaticFace(SnMemberExpr &snMember);
	//TryResolveBuiltinStaticFace's m12 probe: true when a user
	//local/field/type shadows the face's qualifier name — prelude-owned
	//type hits do not shadow (the declared generic templates are
	//prelude members every probe finds).
	bool UserDeclarationShadowsFace(const std::string &typeName);
	//TryResolveBuiltinStaticFace's bind tail (split for the 50-line
	//budget): caller-scope args, the wait-set shape check, then the
	//binding (outer → qualifier singleton, invoke resolved callee-less,
	//member result = int). Always consumes the member.
	bool BindStaticFaceCall(SnMemberExpr &snMember, SnInvokeExpr &invoke,
		const BuiltinStaticFace *pFace, const std::string &typeName);
	//TryResolveThreadSpawn's bind tail (split for the 50-line function
	//budget): caller-scope args, the typed func<T>→Future<T> arm, the
	//fixed match against the declared func<void> prototype. Always
	//consumes the member.
	bool BindThreadSpawnCall(SnMemberExpr &snMember, SnInvokeExpr &invoke,
		std::vector<SnFunction*> &candidates);
	//The narrow arm's typed half: a single-argument spawn whose argument
	//is a zero-parameter func<T> binds the delegate and wires the call
	//site's result type to Future<T> (T=void keeps the Thread face).
	//spawnDecl = the stdlib thread.n declaration the import inlined.
	//True = consumed (bound or diagnosed); false = not this arm's shape.
	bool TryBindTypedSpawn(SnMemberExpr &snMember, SnInvokeExpr &invoke,
		SnFunction &spawnDecl);
	//TryBindTypedSpawn's argument classification (50-line function
	//budget): one pass over the single spawn argument.
	enum class SpawnArgOutcome
	{
		Declined,   //not this arm's shape — the fixed path reports it
		Diagnosed,  //rejected with a logged error — the member is consumed
		Bound,      //rpT carries the delegate's return type node
	};
	SpawnArgOutcome ClassifyTypedSpawnArg(SnExpression &arg,
		SnField *&rpT);
	SpawnArgOutcome SpawnTFromBareRef(SnExpression &arg, SnField *&rpT);
	//Fixed-path spawn mismatch: name the actual contract when a bare
	//function reference failed the declared func<void> formal (the
	//generic pending-ref diagnostic would mislead). True = logged.
	bool ReportSpawnFuncRefFailure(SnMemberExpr &snMember,
		SnInvokeExpr &invoke, FindFuncResult res);
	//Post-match close-out half of ResolveModuleQualifiedCallee
	//(out-argument veto, invoke binding, member callee/result wiring);
	//split out of it for the 50-line function budget.
	bool BindQualifiedInvoke(SnMemberExpr &snMember,
		SnInvokeExpr &invoke, SnFunction &callee, FindFuncResult res,
		std::vector<FormalBinding> &bindings);
	//Failure arm of ResolveModuleQualifiedCallee (qualified-ctor fallback,
	//shared failure diagnostics, consumed close-out); same split.
	bool ReportQualifiedCalleeMiss(SnMemberExpr &snMember,
		SnInvokeExpr &invoke, FindFuncResult res, SnFunction *pCallee,
		bool bAmbiguous, const std::vector<SnFunction*> &candidates,
		const std::string &modulePath);
	//Package-call admission policy: the module-qualified path is a
	//binding-policy domain of its own — library formals admit per the
	//conversion matrix only (the generic binder's scalar/array→string
	//coercion candidacy is a user-function rule), with the io coercing
	//trio (print/write/eprint) as the documented exception accepting
	//string, scalars, arrays and function values. AdmitCoercingTrioArgs
	//wraps coercing non-string args in the implicit to-string conversion
	//in place (pre-match) and rejects class/interface/enum/struct
	//values; RejectPackageStringCoercion vetoes →string bindings
	//post-match on every other package call.
	bool AdmitCoercingTrioArgs(SnInvokeExpr &invoke);
	bool RejectPackageStringCoercion(SnInvokeExpr &invoke,
		const std::vector<FormalBinding> &bindings,
		const std::string &modulePath);
	//Access arm of ResolveModuleQualifiedCallee (0.13.8 item 5): a
	//foreign non-public namespace member consumes here with the
	//manifest wording (the bare path's family), keeping codegen out.
	//True = consumed, the caller returns false.
	bool RejectInaccessibleCallee(SnInvokeExpr &invoke,
		SnMemberExpr &snMember, SnFunction &callee);
	//Shared prologue of the qualified VALUE routes (the enum-constant
	//chain, the free-function value and the module type reference): the
	//dotted chain with the tip pushed back, then the m12 priority probe
	//(the leftmost local/field/type wins, as for calls). False =
	//declined, the generic path keeps the expression.
	bool RouteQualifiedValueChain(SnMemberExpr &snMember,
		std::vector<std::string> &segs);
	//The not-a-member wording shared by the qualified-type admission sites
	//(0.13.8 item 5): the literal lives in one place so the channels that
	//fold a foreign non-public type into not-found cannot drift apart.
	void LogModuleTypeNotFound(SyntaxNode &site, const std::string &typeName,
		const std::string &modulePath);
	//The type admission of the qualified VALUE routes (0.13.8 item 5):
	//the foreign non-public arm folds into not-found — the not-a-member
	//wording covers both shapes and the member consumes on the miss.
	//Null = reported and consumed; non-null = the admitted type.
	SnField *FindAdmittedModuleTypeOrReport(SnMemberExpr &snMember,
		const std::string &modulePath, const std::string &typeName);
	void FinishConsumedMember(SnMemberExpr &snMember);

	//D-29 rule 1 (ruling 45), Phase 5: package-qualified VALUE access
	//(`alib.Color.Green`, `json.JsonValue.MAX_DEPTH`) — the module path is the
	//longest known prefix and the tail must be exactly `Type.member`, with
	//every member kind resolved alike. The de-shelled tree has no namespace
	//node for the generic receiver route to anchor on, so the chain resolves
	//through the registry (FindModuleType). Calls keep
	//TryResolveModuleQualified; a chain whose tip is not a plain
	//identifier, and a member the type does not declare, decline and keep the
	//generic path.
	bool TryResolveQualifiedTypeValue(SnMemberExpr &snMember);

	//v0.13.25 B3: the member arm of TryResolveQualifiedTypeValue (the
	//50-line cap) — gate + bind, or a decline that is not terminal (the
	//note never fires on it).
	bool BindQualifiedTypeMember(SnMemberExpr &snMember, SnField *pType,
		const std::string &memberName);

	//v2.2: module-qualified free-function VALUE reference (`lib.seven`):
	//the tip names a function of an imported module and the chain
	//resolves as a pending function reference in the member channel
	//(bind sites shared with bound method references; signatures
	//serialize since the func TypeDesc grammar). Non-function tips
	//decline — the package-value path and the generic path keep them.
	bool TryResolveModuleFuncValue(SnMemberExpr &snMember);

	//v0.13.13b D-1: module-qualified module-variable VALUE reference
	//(`lib1g.counter`, read and write alike): binds the unit's holder
	//field through the registry (FindQualifiedModuleVar), behind the
	//import gate and the same cross-module access admission the function
	//arm uses. A coexisting same-name type in the tip does not capture
	//the chain (spec §3.6 name spaces); an unadmitted variable folds
	//into the not-a-member wording of the type-reference arm below.
	bool TryResolveModuleVarValue(SnMemberExpr &snMember);

	//v0.13.14 (T6 review F1): TryResolveModuleFuncValue's first-admitted
	//pick — with the tip-invoke type-arg filter (an explicit spelling
	//excludes plain candidates, the bare path's ScoreInvokeCandidate
	//removal), so a mixed export set binds the generic regardless of
	//export order.
	SnFunction *PickAdmittedModuleFunc(
		const std::vector<SnFunction*> &candidates,
		SnMemberExpr &snMember);

	//0.9.12 D4: module-qualified TYPE reference (`lib.Mix` in expression
	//position): binds the unit's type declaration through the registry so
	//the generic type-receiver path resolves the member or static call in
	//the type scope — the qualified spelling shares the stub record and
	//the diagnostics of the bare `Mix` form.
	bool TryResolveModuleTypeRef(SnMemberExpr &snMember);

	ISyntaxNodeVisitor *m_pVisitor;
	SyntaxNode *m_pContext;
	SnField *m_pAccessor;
	BuildEnvironment &m_Env;
};

//The helper class to resolve expressions.
class ExprResolver : public Flagable<uint8>
{
public:
	explicit ExprResolver(BuildEnvironment &env) : 
		m_Accessor(env), m_Visitor(m_Accessor, NVK_CustomTraverse)
	{
		m_Accessor.m_pVisitor = &m_Visitor;
	}

	bool Resolve(SnExpression &sn, SyntaxNode &context, SnField &accessor,
		ExprResolveFlagSet flags = ERF_None)
	{
		m_Accessor.m_pContext = &context;
		m_Accessor.m_pAccessor = &accessor;
		m_Accessor.Flags(flags);
		sn.Accept(m_Visitor);
		return sn.IsResolved();
	}

	//K3 task 4 / 0.13.1a Task 5: pass-through for the statement
	//resolver's assign-target hint (see
	//ExprResolveAccessor::m_pAssignTargetHint).
	void SetAssignTargetHint(SnField *pTarget)
	{
		m_Accessor.m_pAssignTargetHint = pTarget;
	}

	//0.13.10: pass-through for the lambda block body's back-channel —
	//the statement resolver wires itself at construction.
	void SetLambdaBodyResolver(ILambdaBodyResolver &resolver)
	{
		m_Accessor.m_pLambdaBodyResolver = &resolver;
	}

	//0.13.10 Task 5: the owning accessor for binding channels that need
	//the instantiation machinery (the inferred generic-static function
	//reference creates the instance through
	//ExprResolveAccessor::GetDeclaredGenericClassDecl).
	ExprResolveAccessor& Accessor()
	{
		return m_Accessor;
	}

	//Resolve the child data type nodes in a specified field.
	//\note The data types in expressions will not be resolved.
	bool ResolveDataTypes(SnField &, SnField &outerType);

	//v0.13.14 (T6 review F1): resolve an R10-1 detached import stub's
	//signature with the root as the lookup context. The stub's parent
	//chain ends at itself (detachment keeps it out of root's members),
	//so the ordinary children walk (outer = the function) dead-ends
	//before the bare pool and every named leaf of the signature misses;
	//resolving the return type and the child fields against the ROOT
	//gives them the same lookup an attached stub's signature gets.
	//Type-parameter leaves need no context: they bind through their own
	//parent chain (BindTypeParamPlaceholderIfAny), which never leaves
	//the stub.
	bool ResolveDetachedImportStub(SnFunction &stub, SnNamespace &root);

	/*
	Create a cast expression and replace the exist expression by cast
	information.
	If no cast is needed or the source cannot be automatically cast to the target
	type, nothing will be done.
	\param iSrcExpr The iterator reference where the original expression 
	locates.
		This reference will be replace with the inserted iterator to the newly
	created	cast expression.
	\param castInfo The cast information.
	\return Return false if the source expression can not be automatically cast
	to the target type, else return true.
	\note The replacement erases the source's list node, invalidating exactly
	that iterator. A caller looping over the same child list must NOT advance
	its own stale iterator afterwards — re-find the next target fresh (the
	TryFixupNamedArgBinding discipline) or resume from the replaced iterator
	(the binary-promotion callers). Advancing a stale std::list iterator walks
	into nodes other lists reuse and silently scrambles the tree.
	*/
	bool FixupExprType(NodeIterator &iSrcExpr, TypeCastInfo &castInfo)
	{
		return m_Accessor.FixupExprType(iSrcExpr, castInfo);
	}

	//0.9.10: statement-side entry of the shared shift count gate (the
	//compound `<<=`/`>>=` branch in StatementResolverAssign). Same
	//contract as the accessor member of the same name.
	bool AdmitShiftCount(NodeIterator &iCount, SnField *pCarrier,
		const ISourceLocation *pLoc, const char *opName)
	{
		return m_Accessor.AdmitShiftCount(iCount, pCarrier, pLoc, opName);
	}

	//v0.15.0.f2 H5: statement-side entry of the enum-operand judgment
	//(the compound-assignment gate). Same contract as the accessor
	//member of the same name.
	bool IsEnumValueOperand(SnExpression *pExpr)
	{
		return m_Accessor.IsEnumValueOperand(pExpr);
	}

	//0.9.11 T6 (D10): statement-side entry of the ctor overload match —
	//the super(...) selection in StatementResolverSuper. Same contract as
	//the accessor member of the same name; the match reads only the
	//resolved actuals and the candidate signatures, and wraps converted
	//arguments in place under \p argsOwner, so no Resolve() context is
	//required.
	SnFunction *MatchCtorAgainst(SyntaxNode &argsOwner,
		const std::vector<SnExpression*> &actuals,
		const std::vector<SnFunction*> &candidates, bool &rbAmbiguous)
	{
		return m_Accessor.MatchCtorAgainst(argsOwner, actuals, candidates,
			rbAmbiguous);
	}

	//Statement-side entry of the ctor overload match PLUS its two named
	//mismatch diagnostics — the super(...) selection in
	//StatementResolverSuper. Same contract as the accessor member of the
	//same name (kindWord="class" there); the match and its logging read
	//only the resolved actuals and the candidate signatures, and wrap
	//converted arguments in place under \p argsOwner, so no Resolve()
	//context is required.
	SnFunction *MatchCtorOrLogMismatch(SyntaxNode &argsOwner,
		const std::vector<SnExpression*> &actuals,
		const std::vector<SnFunction*> &candidates,
		const ISourceLocation *pLoc, const char *kindWord,
		const std::string &typeName)
	{
		return m_Accessor.MatchCtorOrLogMismatch(argsOwner, actuals,
			candidates, pLoc, kindWord, typeName);
	}

	void ResolveFieldExprAs(SnFieldExpr &expr, SnField *pField)
	{
		m_Accessor.ResolveFieldExprAs(expr, pField);
	}

	/*
	0.9.0 semantic restriction: does `name` resolve to a TYPE at `scope`?
	Types only — namespaces are deliberately excluded (the stdlib package
	names io/math/fs are common variable names; a local shadowing a
	namespace keeps working through the type-position guard). Mirrors the
	type-position predicate (FindTypeNameInAncestor + the builtin class
	names) so "spellable as a type here" and
	"usable as a variable name here" are exact complements. Shared with
	StatementResolver's variable-declaration gates.
	*/
	bool NamesVisibleType(const std::string &name, SyntaxNode &scope,
		const SnField &accessor)
	{
		return IsBuiltinClassName(name)
			|| m_Accessor.FindTypeNameInAncestor(name, scope, accessor,
				/*bIncludeNamespaces=*/false) != nullptr;
	}
	//D7 wrapper for the non-accessor resolvers (StatementResolverFlow's
	//foreach lowering): borrows the accessor's context slot for the
	//scope probe, then restores it.
	SnClassDecl *FindDeclaredGenericInstance(SyntaxNode &context,
		const std::string &baseName,
		const std::vector<SnField*> &typeArgs)
	{
		SyntaxNode *pSaved = m_Accessor.m_pContext;
		m_Accessor.m_pContext = &context;
		SnClassDecl *pInstance = m_Accessor.FindDeclaredGenericInstance(
			baseName, typeArgs);
		m_Accessor.m_pContext = pSaved;
		return pInstance;
	}
private:

	bool ResolveDataType(SnFieldExpr & typeExpr, SnField & outerType,
		SnField *pAccessor = nullptr);

	//v0.13.21: one non-function data field's declared-type resolution —
	//the field-context wrapper (the struct mint's open-position refusal
	//reads the hint for the field-level wording) + jagged rejection.
	//A member, not a file-static helper: it calls ResolveDataType and
	//reaches m_Accessor's field-context hint.
	bool ResolveDataFieldTypes(SnField & sn, SnField & outerType);

	bool ResolveChildFields(SnField & sn);
	ExprResolveAccessor m_Accessor;
	SyntaxNodeVisitor<ExprResolveAccessor> m_Visitor;
};

/*
Builtin-decls source of truth: the prelude-owned root declaration of a
builtin class name. Scans the merged root namespace for the class a
prelude package owns — never a user shadow, which sits ahead of the
prelude in the root and must not become other classes' base. Null = the
prelude has no such class. Definition in ExprResolverBuiltinClasses.cpp.
*/
SnClassDecl *FindPreludeClassDecl(const ModuleRegistry &reg,
	const std::string &name);

/*
Every class without a declared base inherits the prelude-declared
Object — the compile-time chain mirror of the backend's implicit-
inheritance wiring. Idempotent per class (both resolver passes call
it); the prelude Object itself is the one class that stays rootless.
Definition in ExprResolverBuiltinClasses.cpp.
*/
void EnsureImplicitObjectSuperclass(SnClassDecl &sn,
	const ModuleRegistry &reg);

/*
Face-holder classes (v0.12.2, spec D10): String/Array declare the
method faces of the string keyword and the array types. They have no
instances and no dispatch shapes, so they stay out of the class
hierarchy — no implicit Object base, not usable as a type or a base.
Identity, never unqualified name: a user's own same-name class is an ordinary
class and keeps the normal Object chain. The unqualified-name predicate lives
in BuiltinNames.h (shared with the mirror name-yield pass); this pair
needs registry identity. Definitions in ExprResolverBuiltinClasses.cpp.
*/
bool IsPreludeFaceClass(const ModuleRegistry &reg, const SnClassDecl &sn);

/*
The face-misuse gate shared by every type-position throat (declarations,
locals, loop vars, array elements, bases, construction). szWhat completes
"it cannot be …" ("used as a type", "extended", "constructed"). True =
the field is a prelude face class and the error was logged; the caller
then keeps the construct out of its bind.
*/
bool RejectPreludeFaceUse(class BuildEnvironment &env, SnField *pField,
	const ISourceLocation *pLoc, const char *szWhat);

/*
Resolution-exit tripwire (ExprResolverArrayOps.cpp; ModuleBuilder's
ResolveAll calls it on the merged tree): true aborts the build because
a tensor-flagged binary reached the exit without its bound callee/plan
— a holder missed the lowering swap. Partially failed trees pass: the
flagged residuals there are legal.
*/
bool TensorOpResolutionFailed(BuildEnvironment &env, SyntaxNode &root);

} //namespace nlang