#pragma once
#include "BuildEnvironment.h"
#include "SyntaxNodeVisitor.h"
#include "SnArrayTypeToken.h"
#include "CastInfo.h"
#include "ExprResolver.h"
#include "SnStatements.h"
#include "SnData.h"
#include <utility>
#include <vector>

namespace nlang
{

class StatementResolveAccessor : public ILambdaBodyResolver
{
public:
	explicit StatementResolveAccessor(BuildEnvironment &env);

	//0.13.10: the lambda block body's back-channel (ILambdaBodyResolver)
	//— the expression accessor hands the lambda's block over during
	//typing; the walk resolves its statements like any paragraph body
	//(the params answer through the lambda's FindField on the parent
	//chain).
	void ResolveLambdaBlockBody(SnLambdaExpr &lambda) override;

	//--- Phase 12 Step 1: switch family model (D1/D2) ----------------------
	//Switch discriminants and labels come in three families: int (including
	//enum values), float, string. Enum member references masquerade as
	//NK_Int32 (SnEnumMember::EvalDataType), and enum-typed variables carry
	//NK_EnumDecl — both map to Int, making enum and int labels one family.
	//Nested here because SwitchLabelKey keys on it; the kind→family mapper
	//is a file-static helper in StatementResolverSwitch.cpp (sole consumer).
	enum class SwitchFamily { None, Int, Float, String };

	//--- Phase 12 Step 1: switch family gating (D1/D2/D8) ---------------
	//D8 duplicate detection: only FOLDABLE labels (literals and enum
	//member references) are keyed — anything else (calls, variables,
	//computed expressions) is left to runtime first-match-wins.
	struct SwitchLabelKey
	{
		SwitchFamily	family = SwitchFamily::None;
		//0.7.5: long/ulong labels carry their full 64-bit key (int
		//labels zero-extend into it — one comparison domain for the
		//whole Int family).
		int64_t		intValue = 0;
		double		floatValue = 0.0;
		std::string	stringValue;
	};

	static bool ExtractSwitchLabelKey(SnExpression& label,
		SwitchLabelKey& key);
	void CheckDuplicateCaseLabels(SnSwitchStmt& sn);
	void CheckSwitchLabelFitsDiscriminant(SnExpression& label,
		NodeKind condKind);
	void Visitor(ISyntaxNodeVisitor *pVisitor);

	//0.13.13a Task 9: pins the program/library identity of the current
	//compilation before any default-value check runs — a merged root
	//with an entry candidate is a program (lambda defaults stay local
	//and legal); one without is an importable library, whose authors
	//get the producer-side reject (CheckDefaultLambdaExport). Mirrors
	//VmBackend::CollectEntryCandidates. Definition in
	//StatementResolverDeclDefaults.cpp.
	void MarkEntryPresence(SnNamespace &root);

private:
	//Named decomposition phases shared across the per-concern TUs.
	SnParagraph *FindEnclosingParagraph(SyntaxNode *pNode);
	void CheckBoolCondition(SnExpression &cond, const char *what);
	void CheckFunctionNativeFormals(SnFunction &sn,
		std::vector<SnFormalParam*> &formals);
	void ResolveFunctionFormals(SnFunction &sn,
		std::vector<SnFormalParam*> &formals);
	//v0.13.9 phase 3 split: the default-value contract for one formal
	//(resolution + the checks below). Definition in
	//StatementResolverDeclDefaults.cpp.
	void ResolveFormalDefault(SnFunction &sn,
		std::vector<SnFormalParam*> &formals, size_t i);
	void CheckDefaultForwardRefs(std::vector<SnFormalParam*> &formals,
		size_t i);
	void CheckDefaultTypeCompat(SnFormalParam *param);
	//0.13.1a Task 5: a type-parameter-typed formal on a generic
	//declaration rejects a default value (same line as the
	//class-template T-initializer rule: without a constraint no
	//meaningful T initial value exists). True = rejected; the caller
	//skips the remaining default checks for that formal.
	bool RejectTypeParamDefault(SnFunction &fn, SnFormalParam &param);
	//P3 review: a ctor default cannot reference `this` (explicitly or
	//through a bare field) — defaults evaluate at the call site, outside
	//the object under construction. No-op for non-ctor functions.
	void CheckCtorDefaultThisRefs(SnFunction &sn, SnFormalParam &param);
	//0.13.13a Task 9: a library compilation (no entry candidate, see
	//MarkEntryPresence) rejects a lambda default on an importable
	//declaration at the producer — the cross-module wire carries no
	//closure, so every consumer would hit the RTK_Unfoldable reject at
	//its own use site (ruling B: graded fallback keeps the same-module
	//tier). The wording splits by cause: a lambda that reaches 'this'
	//or an instance member gets the capture sentence, any other lambda
	//the scope sentence. Definition in StatementResolverDeclDefaults.cpp.
	void CheckDefaultLambdaExport(SnFunction &sn, SnFormalParam &param);
	//Runs the two host-shape guards over one default: the ctor-instance
	//rule (D-5) plus the library-scope lambda rule (Task 9). The caller
	//owns the resolved/non-imported predicates; the entry-candidate flag
	//is consulted inside.
	void CheckFormalDefaultHosts(SnFunction &sn, SnFormalParam &param);
	//0.7.5 constant-fit arm of the check above: an explicit-only
	//default must be an in-range constant (assignment-side rule).
	void CheckDefaultConstantFit(SnFormalParam *param,
		SnField *pFormalType);
	//Explicit-value arm of AssignEnumMemberValues: resolve + fold the
	//member's value expression and apply the non-negative invariant.
	bool TryAssignExplicitEnumValue(SnEnumMember &member, SnEnumDecl &sn,
		int32_t &nextValue);
	void RejectIllegalEnumMethod(SnFunction &method);
	//0.9.0 semantic restriction: a variable declaration — local, formal
	//parameter, catch parameter, loop variable, class/struct field — may
	//not reuse the name of a type visible at that scope (see
	//ExprResolver::NamesVisibleType). Logs only; the caller proceeds.
	void RejectTypeNameVariable(const std::string &name, SyntaxNode &scope,
		const SnField &accessor, const ISourceLocation *pLoc);
	void RejectConstWithoutInit(SnLocalDeclStmt &sn);
	//v0.13.9 phase 3: the &-declarator shape contract — a reference
	//binding rides the '=' continuation only; constructor continuations,
	//sized-array declarators and bare declarations name their own
	//diagnostics. True = rejected (the caller stops). Definition in
	//StatementResolverRef.cpp.
	bool RejectRefDeclaratorShapes(SnLocalDeclStmt &sn);
	//v0.13.9 phase 3: the &-binding judgment for one resolved
	//initializer. Identity types are no-op marks; constBinding marks
	//a const T& declaration (Task 9). Definition in
	//StatementResolverRef.cpp.
	bool RejectRefBindTarget(SnExpression &expr, SnField *pTypeField,
		const ISourceLocation *pLoc, bool constBinding = false);
	//v0.13.9 phase 3 Task 4: promotion marking for an accepted &-binding
	//— scalar/enum/string local and formal targets get NF_Promoted so
	//codegen compiles their storage as one stable boxed record.
	//Definition in StatementResolverRef.cpp.
	void MarkPromotedBindTarget(SnExpression &expr);
	//v0.13.9 phase 3: the position family of the &-binding judgment
	//(the out-argument template: identifier/member/subscript) — member
	//and identifier targets run the shared storage gates, subscript
	//binds elements and rejects slices. True = rejected. Definition in
	//StatementResolverRef.cpp.
	bool RejectRefBindPosition(SnExpression &expr,
		const ISourceLocation *pLoc);
	//v0.13.9 phase 3: the storage gates shared by the identifier and
	//member arms of RejectRefBindTarget AND by RejectRefReturnTarget
	//(enum members, const/static slots). True = rejected. Definition in
	//StatementResolverRef.cpp.
	bool RejectRefTargetStorage(SnField *pField,
		const ISourceLocation *pLoc);
	//v0.13.9 phase 3: the binding-only gate — the target must not
	//itself be a reference (a binding aliases storage, not a binding
	//slot). A reference formal MAY be returned, so this gate is not
	//part of the shared storage check. True = rejected. Definition in
	//StatementResolverRef.cpp.
	bool RejectRefTargetIsReference(SnField *pField,
		const ISourceLocation *pLoc);
	//True = the declaration is the unbraced body of a control-flow
	//statement (a child of the control node, not of the paragraph); the
	//decomposition anchor would silently misplace its AssignStmts, so
	//the caller rejects. Definition in StatementResolverDecls.cpp.
	bool RejectUnbracedControlFlowDecl(SnLocalDeclStmt &sn,
		SnParagraph *pParagraph);
	//v0.12.6 D8/D11: static-local placement contract (top-level and
	//generic-class rejections) and the local static-constant
	//initializer requirement. Definitions in
	//StatementResolverDeclStatic.cpp.
	void RejectStaticLocalPlacement(SnLocalDeclStmt &sn);
	void RejectStaticConstLocalInit(SnLocalDeclStmt &sn);
	void RejectStaticLocalTypeContract(SnLocalDeclStmt &sn);
	SnAssignStmt *BuildLocalInitAssign(SnLocalDeclStmt &sn,
		SnLocalDeclStmt::LocalDecl &decl);
	//0.9.0: build `name = new Type(args)` for a `Type name(args)`
	//declarator. Null = rejected (generic instantiation).
	SnAssignStmt *BuildCtorInitAssign(SnLocalDeclStmt &sn,
		SnLocalDeclStmt::LocalDecl &decl);
	//0.9.0: consume a `Type name(args)` declarator — build the
	//decomposition assign (BuildCtorInitAssign), insert it at iInsert
	//and resolve it; the emptied ctor-arg container is deleted either
	//way so the consumed slots never reach codegen.
	void SynthesizeCtorInitDeclarator(SnLocalDeclStmt &sn,
		SnLocalDeclStmt::LocalDecl &decl, SnParagraph &paragraph,
		NodeIterator iInsert);
	//0.9.0: consume a sized declarator `Type name[n]` (+ optional
	//`[...]` partial init) — build the creation assign plus one
	//subscript assign per entry, insert at iInsert and resolve. The
	//payload slots are dropped on both success and rejection.
	void SynthesizeSizedArrayDeclarator(SnLocalDeclStmt &sn,
		SnLocalDeclStmt::LocalDecl &decl, SnParagraph &paragraph,
		NodeIterator iInsert, SnField *pSizedElemField);
	//v0.13.9 phase 3 split: resolve one init declarator's decomposition
	//(build, insert, resolve) and judge the &-binding against the
	//resolved initializer. Definition in StatementResolverDecls.cpp.
	void ResolveInitDeclarator(SnLocalDeclStmt &sn,
		SnLocalDeclStmt::LocalDecl &decl, SnParagraph &paragraph,
		NodeIterator iInsert, SnField *pTypeField);
	//0.9.0: build the decomposition of a sized declarator
	//`Type name[n]` (+ optional `[...]` partial init): one creation
	//assign plus one subscript-store statement per initializer entry.
	//Empty = rejected (nothing detached); non-empty = the payload slots
	//of the declarator were consumed and must not be re-read.
	std::vector<SnStatement *> BuildSizedArrayDeclAssigns(
		SnLocalDeclStmt &sn, SnLocalDeclStmt::LocalDecl &decl,
		SnField *pSizedElemField);
	//0.9.0/0.10.7: sized-declarator typing for `T name[n]` — rejects
	//the jagged `int[] a[3]` spelling and returns the captured element
	//field for the creation synthesis (null = no sized declarator, or
	//the declaration was rejected). 0.10.7 D2: the statement type is
	//never re-bound; per-declarator array-ness rides
	//LocalDecl::bArrayType instead.
	SnField *BindSizedArrayDeclType(SnLocalDeclStmt &sn);
	void RegisterLocalDeclarators(SnLocalDeclStmt &sn,
		SnParagraph &paragraph, SnField *pTypeField, bool bIsArray,
		SnField *pSizedElemField);
	//0.10.7 D2: create and register one declarator's local — a size
	//payload types only its own declarator (the interned array token
	//is that declarator's field); a head-array statement types every
	//declarator. The array flag feeds bare [...] inference and member
	//receivers; LocalDecl::bArrayType carries the slot kind to codegen
	//past the consumed payload.
	SnLocalVar *CreateDeclaratorLocal(SnLocalDeclStmt::LocalDecl &decl,
		const ISourceLocation &loc, SnParagraph &paragraph,
		SnField *pTypeField, bool bIsArray, SnField *pSizedArrayField);
	//0.13.10 Task 9: descriptor half of the factory — create + publish
	//+ array flags, no map registration. The for-init path swaps its
	//loop-scoped heads into the paragraph map itself.
	SnLocalVar *CreateLocalDescriptor(SnLocalDeclStmt::LocalDecl &decl,
		const ISourceLocation &loc, SnField *pTypeField, bool bIsArray,
		SnField *pSizedArrayField);
	void ResolveClassBases(SnClassDecl &sn);
	void PropagateVirtualOverrides(SnClassDecl &sn);
	//Access(SnClassDecl&)'s class-field pass (the 0.12.6 D1 static
	//contract, the 0.9.0/0.13.13b D-1 type-name coexistence rule and
	//the 0.12.4 D6 sealed surface), split out for the source-size
	//guard. Definition in StatementResolverTypes.cpp.
	void ResolveClassFields(SnClassDecl &sn);
	bool TryBindStatementFuncRef(SnExpression &expr,
		SnField *pExpectedType);
	bool TryGetAssignTargetType(SnExpression &left,
		SnField* &pTargetType);
	bool TryGetAssignSourceType(SnExpression &right,
		SnField *pTargetType, SnField* &pSourceType);
	void RejectConstStoreTarget(SnExpression &left,
		const ISourceLocation *pLoc);
	//Task 9: the const-receiver arm of RejectConstStoreTarget's member
	//branch. Definition in StatementResolverStoreGates.cpp.
	void RejectConstReceiverMemberStore(SnMemberExpr &left,
		SnField *pMemberField, const ISourceLocation *pLoc);
	//v0.12.4 D3/D4: the const-aggregate field-store gate shared by both
	//arms of RejectConstStoreTarget. A member (not a free helper) because
	//the ctor exemption needs the private IsConstructorFunction.
	//Definition in StatementResolverStoreGates.cpp.
	bool IsSealedFieldWrite(SnExpression &left, SnField &field);
	//v0.12.4 D4: the sealed-store diagnostic ("is immutable"). Definition
	//in StatementResolverStoreGates.cpp.
	void RejectSealedFieldStore(SnField &field,
		const ISourceLocation *pLoc);
	void RejectMethodCallStoreTarget(SnExpression &left,
		const ISourceLocation *pLoc);
	//0.9.0: the subscript-store statement has no SnSubscriptExpr node to
	//carry the creation annotation, so its TYPE base (`int[3] = v`) is
	//recognized here. True = rejected (the caller stops).
	bool RejectCreationStoreTarget(SnExpression &base,
		const ISourceLocation *pLoc);
	//0.8.4/0.9.0: the compound-assign subscript LHS gates (string base,
	//creation twin via the NewArrayElem annotation). True = rejected.
	bool RejectCompoundSubscriptTarget(SnExpression &left,
		const ISourceLocation *pLoc);
	//v0.13.7: array-involved compound assignment is rejected by name —
	//array arithmetic lowers AS a tensor call on the plain binary form,
	//and the compound emitter's kind dispatch has no array arm (the
	//operand row would masquerade as its element carrier). The expanded
	//form `a = a + b` takes the lowering. The string target keeps its
	//pre-existing `s += arr` toString-coercion surface. True = rejected.
	bool RejectArrayCompoundAssign(SnCompoundAssignStmt &sn,
		const SnField *pTargetType, const SnField *pSourceType);
	//v0.13.9 phase ②: struct-involved compound assignment is rejected
	//by name — structs have no arithmetic operators (the expanded
	//binary form is already rejected at the cast ladder), so an
	//in-place compound arm has no coherent semantics; without the gate
	//the emitter would run int-typed ops on the record's handle cells.
	//True = rejected.
	bool RejectStructCompoundAssign(SnCompoundAssignStmt &sn,
		const SnField *pTargetType, const SnField *pSourceType);
	//The type-admission prologue of Access(SnCompoundAssignStmt&) —
	//target/source rows plus the array-involved compound gate. False =
	//resolved-by-rejection. Definition in StatementResolverCompound.cpp.
	bool AdmitCompoundOperandTypes(SnCompoundAssignStmt &sn,
		SnField* &pTargetType, SnField* &pSourceType);
	bool FinishInitListAssign(SnAssignStmt &sn);
	void FinishAssignTypeCheck(SnAssignStmt &sn);
	//0.9.10: the shift branch of Access(SnCompoundAssignStmt&) — the
	//integer-operand gate plus the shared count gate (AdmitShiftCount)
	//with the LHS's declared row as the carrier. Definition in
	//StatementResolverCompound.cpp.
	void FinishCompoundShift(SnCompoundAssignStmt &sn, SnField &targetType);
	//v0.13.7: the bitwise compound gate (&=/|=/^=) — pass-through for
	//the other operators, integer-only operand check for the bitwise
	//family. Definition in StatementResolverCompound.cpp.
	bool CheckCompoundBitwiseTarget(SnCompoundAssignStmt &sn,
		SnField &targetType);
	//Shared tail of Access(SnReturnStmt&): the return-position func-ref
	//binding and the cast fixup against the declared return type. False
	//when the binding failed (diagnostic logged).
	bool FinishReturnExpr(SnFunction &outerFunc, SnReturnStmt &sn);
	//v0.13.9 phase 3: &-typed returns must return storage that outlives
	//the call — a local's record survives (GC) but writes land in an
	//orphan, and const/static slots take no aliasing at all. True =
	//rejected. Definition in StatementResolverRef.cpp.
	bool RejectRefReturnTarget(SnFunction &outerFunc, SnExpression &expr,
		const ISourceLocation *pLoc);
	//0.9.11 D1: constructor declaration-shape predicates. IsCtorNameShape
	//= a member function of a class or struct whose name equals the type
	//name, regardless of flags — the declaration contract must also
	//adjudicate the static/virtual/const spellings the no-return
	//productions admit. IsConstructorFunction = the same shape restricted
	//to instance members (ctor-slot semantics; a same-name static lives
	//in the static namespace, 0.9.10 D2.4). Definitions in
	//StatementResolverDeclCtor.cpp.
	static bool IsCtorNameShape(SnFunction &sn);
	static bool IsConstructorFunction(SnFunction &sn);
	//0.9.11 D1: the constructor declaration contract (no return type, no
	//static/virtual/const flags) plus the missing-return-type diagnostic
	//for plain class members. Logs all diagnostics; never mutates the AST.
	//Definition in StatementResolverDeclCtor.cpp.
	void CheckCtorDeclarationContract(SnFunction &sn);
	//Phase 9c: the parameter-count sanity ceiling at declaration time —
	//the VM frame layout sizes callParamBase dynamically per caller, so
	//kMaxFuncParams only caps unreasonably large frames. Definition in
	//StatementResolverDecls.cpp.
	void CheckFunctionParamCeiling(SnFunction &sn);
	//v0.13.0 D5: the modifier contract — NF_Const has no meaning on a
	//function (functions are not rebindable; const-aggregates are a type
	//concept). Names the rule for every created function (public spellings,
	//class members, semi declarations); the bare top-level spellings are
	//named by the grammar's TopItem diagnostic arms. Definition in
	//StatementResolverDecls.cpp.
	void CheckFunctionModifierContract(SnFunction &sn);
	//0.9.11 D2: the struct member contract — a struct declares fields and
	//constructors only, and a struct constructor must not carry static/
	//virtual/const. Logs all diagnostics; never mutates the AST. Definition
	//in StatementResolverDeclCtor.cpp.
	void CheckStructCtorContract(SnStructDecl &owner, SnFunction &sn);
	//0.9.11 D9: inject one `this.<field> = <cloned literal>;` per field
	//initializer into one constructor, at the fixed anchor after a leading
	//super() call (or at body start). A member (not a free helper) because
	//Node::InsertChild is protected and reached through the SyntaxNode
	//friendship. Definition in ClassFieldInitializerInjection.cpp.
	void InjectIntoCtor(SnFunction &ctor,
		const std::vector<SnClassField *> &initFields);
	//0.9.11 D9: collect the class's user constructors (instance members
	//named after the class); false = a generated constructor marks an
	//already-injected class. Needs the private IsConstructorFunction.
	bool CollectUserCtors(SnClassDecl &sn,
		std::vector<SnFunction *> &ctors);
	//0.9.11 D9: phase-1 check for one constructor (native/bodyless
	//rejection, super-first rule with initializers present); emits the
	//diagnostic and returns false on rejection.
	bool ValidateCtorForFieldInit(SnFunction &ctor);
	void PropagateInitListTarget(SnAssignStmt &sn);
	//K3 task 4: publish the declared LHS type for the bare ctor-invoke
	//arm when the RHS is a bare invoke (ResolveDeclaredGenericCtorTarget).
	void PropagateAssignTargetHint(SnAssignStmt &sn);
	bool TryBindSubscriptStoreFuncRef(SnSubscriptAssignStmt &sn);
	//v0.14.2/0.14.8: the tensor assignment lowerings — the fancy-index
	//form lowers to tensor.index.scatterInto, the slice-carrying form to
	//tensor.index.assignInto over the slice view. True = consumed (the tensor
	//body bound; the plain store paths skip). Defined in
	//StatementResolverTensorAssign.cpp.
	bool TryTensorScatterInto(SnSubscriptAssignStmt &sn);
	bool TryTensorSliceAssign(SnSubscriptAssignStmt &sn);
	//v0.14.17: the mixed form — a slice item alongside an array-valued
	//(fancy) item — cannot lower to a view write (the array handle
	//would fold into a scalar axis offset, a silent miswrite). Named
	//rejection before any lowering; true = the statement is consumed.
	bool RejectMixedFancySlice(SnSubscriptAssignStmt &sn);
	//v0.14.21: the store-side admission ladder — an array-valued
	//subscript item the scatter lowering did not take (multi-item mix,
	//non-int32 cells, non-numeric base, or no tensor import) is named
	//and rejected instead of reaching the plain store, which reads the
	//item array's handle as the integer position (a silent mis-store).
	//True = the statement is consumed. The diagnostic ladder body
	//(entry gate already found the array-valued item) is split out at
	//the source-size guard.
	bool RejectUnsupportedFancyStore(SnSubscriptAssignStmt &sn);
	bool LogUnsupportedFancyStore(SnSubscriptAssignStmt &sn,
		SnExpression &item);
	//The store-sugar channel as one short-circuit chain (slice assign
	//→ scatter → unsupported-fancy reject), the first consumer to take
	//the statement wins; Access keeps its dispatch shape.
	bool TryTensorStoreSugar(SnSubscriptAssignStmt &sn);
	//v0.14.17: the tensor compound form — a slice-carrying l-value
	//over a numeric tensor array — lowers to the read/op/assignInto
	//invoke sequence (one evaluation per base and item). True = the
	//statement is consumed.
	bool TryTensorCompound(SnCompoundAssignStmt &sn);
	//v0.14.17: the tensor-compound route — a candidate skips the old
	//slice rejection (the lowering runs once the value resolves); a
	//non-candidate keeps the plain gate. True = the statement is
	//consumed.
	bool RouteTensorCompoundCandidate(SnCompoundAssignStmt &sn);
	bool ResolveSliceAssignView(SnSubscriptAssignStmt &sn,
		SnExpression *&pView);
	bool LowerTensorSliceAssign(SnSubscriptAssignStmt &sn);
	bool ResolveSubscriptAssignOperands(SnSubscriptAssignStmt &sn);
	bool RejectStringBase(SnExpression &base, const ISourceLocation *pLoc);
	void ApplyArrayElementStoreCast(SnSubscriptAssignStmt &sn);
	void ApplyContainerStoreCasts(SnSubscriptAssignStmt &sn);
	//A plain subscript store requires an array/List/Dict base; true =
	//rejected (diagnostic logged, statement resolved).
	bool RejectNonSubscriptStoreBase(SnSubscriptAssignStmt &sn);
	//Void-store diagnostic of Access(SnSubscriptAssignStmt&). Logs only —
	//the statement still finishes.
	void LogVoidSubscriptStoreValue(SnSubscriptAssignStmt &sn);
	void CheckForeachSource(SnForeachStmt &sn);
	void MatchForeachElemType(SnForeachStmt &sn, SnField *pVarField);
	//v0.13.9 phase 3 split: the foreach loop-var swap into the enclosing
	//paragraph. 0.13.10 Task 9 (loop-scoped heads): returns the binding
	//the variable displaced — the caller restores it once the loop's
	//subtree resolves. Definition in StatementResolverFlow.cpp.
	SnField *RegisterForeachLoopVar(SnForeachStmt &sn, SnParagraph &paragraph,
		SnField *pVarField);
	//Foreach var-type resolution (phase 1 of the foreach walk, split for
	//the source-size guard). Definition in StatementResolverFlow.cpp.
	SnField *ResolveForeachVarType(SnForeachStmt &sn);
	//v0.13.9 phase 3: a & loop variable aliases the iteration element;
	//Dict keys and string code points are materialized copies, so their
	//& loops name their own diagnostics. Definition in
	//StatementResolverRef.cpp.
	void RejectRefForeachSource(SnForeachStmt &sn);
	//0.13.10 Task 9 (loop-scoped heads): resolves the for-init declaration
	//with its heads swapped into the enclosing paragraph map; returns the
	//bindings the swap displaced for Access(SnForStmt&) to restore.
	std::vector<std::pair<std::string, SnField*>> ResolveForInitDecl(
		SnForStmt &sn);
	//0.13.10 Task 9 (loop-scoped heads): one for-init declarator — the
	//head's descriptor, its swap into the enclosing paragraph map, and
	//the decomposed init assign registered in InitExtras. Returns the
	//binding the swap displaced (an empty name marks a rejected
	//declarator — nothing was swapped). Definition in
	//StatementResolverFlow.cpp.
	std::pair<std::string, SnField*> ResolveOneForInitHead(SnForStmt &sn,
		SnLocalDeclStmt &decl, SnLocalDeclStmt::LocalDecl &d,
		SnParagraph &paragraph, SnField *pTypeField, bool bIsArray);
	SnAssignStmt *BuildForInitAssign(SnLocalDeclStmt &decl,
		SnLocalDeclStmt::LocalDecl &d, SnParagraph *pParagraph);
	static bool ExtractEnumMemberLabel(SnExpression& label,
		SwitchLabelKey& key);
	static bool ExtractLiteralLabel(SnLiteralExpr& lit, SwitchLabelKey& key);
	void ResolveSuperCallArgs(SnSuperCallStmt &sn);
	//0.9.11 T6 (D10): the parent ctor a super(...) call binds to — the
	//overload match over the parent's same-name non-static members, with
	//the builtin-parent intrinsic arity path kept. Null = builtin parent
	//or a logged rejection; a bare super() on a parent without ctors is
	//the legal no-op shape and also answers null.
	SnFunction *SelectSuperCtor(SnSuperCallStmt &sn, SnClassDecl *pParent);

public:

	//Pre-pass entry (forward-reference fix): resolve one class's
	//extends/implements before any function body is visited, so an upcast in
	//an earlier-merged consumer TU still sees the inheritance chain.
	void ResolveClassBaseNow(SnClassDecl &sn) { ResolveClassBases(sn); }

	//0.9.11 D9 pre-pass entry: apply one class's field initializers —
	//validate every constructor (native/bodyless rejection, super-position
	//rule), then inject fresh `this.<field> = <clone>;` statements or
	//synthesize the public zero-arg constructor. Runs before the document-
	//order traversal so a constructor call site written before the class
	//declaration still sees the synthesized member. Definition in
	//ClassFieldInitializerInjection.cpp.
	void InjectClassFieldInitializers(SnClassDecl &sn);

	//v0.13.13b D-3 pre-pass entries: rewrite foldable member refs
	//(enum members, self-folding static consts) in one class's instance-
	//field / one struct's field initializers into plain literals, before
	//constructor injection clones them. Definition in
	//MemberRefInitializerFold.cpp.
	void FoldMemberRefInitializers(SnClassDecl &sn);
	void FoldMemberRefInitializers(SnStructDecl &sn);

	//v0.12.6 D12 pre-pass entry: diagnose a static-field initializer that
	//directly references a later-declared static of the same class (bare
	//or Class.member spelling) — the read would observe the not-yet-stored
	//slot. Logs only; never mutates the AST. Definition in
	//StaticInitSynthesis.cpp.
	void CheckStaticForwardRefs(SnClassDecl &sn);

	//v0.13.14 (T6) pre-pass entry: run the generic-receiver CALL rewrite
	//probe on one misread construction (see
	//ExprResolveAccessor::MaybeRewriteGenericFunctionCall).
	void RewriteGenericFunctionCallNow(SnNewExpr &sn)
	{
		m_ExprResolver.Accessor().MaybeRewriteGenericFunctionCall(sn);
	}

	void Access(SnNamespace &sn);
	void Access(SnFunction &sn);
	void Access(SnField &sn);
	void Access(SnReturnStmt &sn);
	void Access(SnExpression &sn);
	void Access(SnLocalDeclStmt &sn);
	void Access(SnAssignStmt &sn);
	void Access(SnIfStmt &sn);
	void Access(SnWhileStmt &sn);
	void Access(SnDoStmt &sn);
	void Access(SnForStmt &sn);
	void Access(SnForeachStmt &sn);
	void Access(SnBreakStmt &sn);
	void Access(SnContinueStmt &sn);
	void Access(SnSwitchStmt &sn);
	void Access(SnCaseClause &sn);
	void Access(SnParagraph &sn);
	void Access(SnEnumDecl &sn);
	void AssignEnumMemberValues(SnEnumDecl &sn);
	void Access(SnEnumMember &sn);
	void Access(SnStructDecl &sn);
	//v0.13.21: one struct declaration's member walk — the per-field
	//contract checks plus the field type/initializer resolution.
	//Extracted from Access(SnStructDecl&) for the source-size cap.
	void ResolveStructMembers(SnStructDecl &sn);
	void Access(SnStructField &sn);
	void Access(SnClassDecl &sn);
	void Access(SnClassField &sn);
	void Access(SnNewExpr &sn);
	void Access(SnInvokeStmt &sn);
	void Access(SnCompoundAssignStmt &sn);
	void CheckContract(SnAssertStmt &clause);
    void CheckInvariant(SnClassDecl &owner, SnAssertStmt &clause);
	void Access(SnAssertStmt &sn);
	void Access(SnTryStmt &sn);
	void Access(SnCatchClause &sn);
	void Access(SnThrowStmt &sn);
	void Access(SnDeferStmt &sn);
	void Access(SnSuperCallStmt &sn);
	//v0.17.1: two roots — throwable operands must be Exception or a
	//subclass; catch types accept the wider Throwable root (so
	//`catch (Cancelled)` and `catch (Throwable)` are expressible).
	bool IsThrowableSubclass(SnField *t);
	bool IsExceptionSubclass(SnField *t);
	//v0.13.23 D-5: least common ancestor of two catch rows along the
	//substituted SuperClass chain — the compiler ruling shared by the
	//catch-alternative binding, the Task 6 emission and Task 7 matching.
	//nullptr = the rows share no chain (already-diagnosed rejected arm).
	SnField *CommonAncestorOf(SnField *a, SnField *b);
	//v0.13.23 Task 3: the catch-clause resolution pipeline, split into its
	//four responsibilities (the Access(SnCatchClause&) body reads as the
	//ordered steps and each guard stays under the source-size cap).
	//GateCatchTypeArms resolves every listed arm and runs the per-arm
	//generic/Exception gates; CheckCatchDeadArms rejects duplicate and
	//covered alternatives; CatchBindingRow folds the listed rows to the
	//binding's least common ancestor; RegisterCatchVariable scopes and
	//publishes the catch var typed by that row.
	void GateCatchTypeArms(SnCatchClause &sn);
	void CheckCatchDeadArms(SnCatchClause &sn);
	SnField *CatchBindingRow(SnCatchClause &sn);
	void RegisterCatchVariable(SnCatchClause &sn, SnField *pBindType);
	void Access(SnSubscriptAssignStmt &sn);
	//v0.12.7 Task 11: resolve the subscript store's indices; a slice
	//index rejects the statement ("slice assignment is not supported
	//yet"). True = a diagnostic fired.
	bool ResolveStoreIndices(SnSubscriptAssignStmt &sn);
	void Access(SnThisExpr &sn);
	void Access(SnArrayTypeExpr &);

	//Note: SnAsExpr intentionally has NO Access() override here — it falls
	//through to Access(SnExpression&) which delegates to ExprResolver,
	//which calls ExprResolveAccessor.Access(SnAsExpr&). Providing an empty
	//stub would shadow the catch-all and skip resolution entirely.

	void Access(SnInterfaceDecl &sn);
	void Access(SyntaxNode &sn);

private:
	BuildEnvironment &m_Env;
	ISyntaxNodeVisitor *m_pVisitor;
	//0.13.13a Task 9: entry-presence flag consumed by
	//CheckDefaultLambdaExport (fail-safe true: an accessor that was
	//never marked simply never rejects). Refreshed by
	//MarkEntryPresence at the top of every Resolve.
	bool m_bCompilationHasEntry = true;
	SnField *m_pCurrType;
	SnClassDecl *m_pCurrClass = nullptr;
	bool m_inFinallyBody = false;
	//v0.9.1: nesting depth of breakable constructs (loops + switch,
	//validates break) and of loops only (validates continue). Zero at
	//function-body level — a top-level break/continue reaches codegen's
	//empty loop stack, whose guard makes it a silent no-op in Release
	//(assertion in Debug); reject here instead.
	int m_breakableDepth = 0;
	int m_loopDepth = 0;
	//v0.9.1 scope guard for the two depth counters above (top-level
	//break/continue rejection). A loop bumps both depths (break +
	//continue are valid); a switch bumps only the breakable depth
	//(continue passes through to the enclosing loop). Nested here so
	//every per-concern TU of this class shares one guard; holds across
	//every exit path of the statement walk.
	struct FlowDepthGuard
	{
		FlowDepthGuard(int& breakable, int& loop)
			: m_breakable(breakable), m_pLoop(&loop)
		{ m_breakable += 1; *m_pLoop += 1; }
		explicit FlowDepthGuard(int& breakable)
			: m_breakable(breakable), m_pLoop(nullptr)
		{ m_breakable += 1; }
		~FlowDepthGuard()
		{
			m_breakable -= 1;
			if (m_pLoop)
				*m_pLoop -= 1;
		}
		FlowDepthGuard(const FlowDepthGuard&) = delete;
		FlowDepthGuard& operator=(const FlowDepthGuard&) = delete;
	private:
		int& m_breakable;
		int* m_pLoop;
	};
	ExprResolver m_ExprResolver;

	//0.13.10: the lambda whose block body is being walked — return
	//statements check against its stamped return type instead of the
	//enclosing function's (save/restore in ResolveLambdaBlockBody, so
	//nested lambdas stack).
	SnLambdaExpr *m_pCurrLambda = nullptr;
	//One return statement's lambda-context handling (the function path's
	//mirror: bare/value/void checks against the stamped return type).
	void ResolveLambdaReturn(SnReturnStmt &sn, SnLambdaExpr &lambda);
	//0.9.11 D1: a value return against a return-type-less function — a
	//constructor gets its own wording, anything else the generic void
	//reject (defined in StatementResolverReturn.cpp).
	void RejectValueReturnWithoutType(SnFunction &outerFunc,
		SnExpression &resultExpr);
};

class StatementResolver
{
public:
	explicit StatementResolver(BuildEnvironment &env);

	static void PreAssignEnumMemberValues(Node& node,
		StatementResolveAccessor& accessor);

	//Pre-pass: resolve every class's extends/implements before the
	//document-order traversal visits any function body (forward-reference
	//fix for upcasts across the user/library TU merge order).
	static void PreResolveClassBases(Node& node,
		StatementResolveAccessor& accessor);

	//Pre-pass (0.9.11 D9): inject class field-initializer assignments and
	//synthesize zero-arg constructors before the document-order traversal,
	//so a constructor call site written before the class declaration still
	//sees the synthesized member (same forward-reference discipline as
	//PreResolveClassBases; idempotent on already-injected classes).
	static void PreInjectClassFieldInitializers(Node& node,
		StatementResolveAccessor& accessor);

	//Pre-pass (v0.12.6 D2/D4): synthesize each needing class's
	//"$staticInit" static member (initializer assignments moved into a
	//function body) before the document-order traversal, which then
	//resolves it like any static method. Runs after PreResolveClassBases
	//— the need test walks the super chain.
	static void PreSynthesizeStaticInitializers(Node& node,
		StatementResolveAccessor& accessor);

	//Pre-pass (v0.13.13b D-3): rewrite foldable member refs in class and
	//struct field initializers into plain literals, before
	//PreInjectClassFieldInitializers clones them — every downstream
	//consumer (injection, declaration checks, backend defaults) then sees
	//the grammar's literal shape. Runs after the enum-member values and
	//static-const folds it reads are settled.
	static void PreFoldMemberRefInitializers(Node& node,
		StatementResolveAccessor& accessor);

	//Pre-pass (v0.13.14 T6): rewrite every misread generic-receiver call
	//(`wide<int>(7)` parses as a construction whose class name is the
	//generic head) into the invoke the user wrote, before the document-
	//order traversal resolves anything. POST-order, unlike the pre-passes
	//above: a nested misread inside an argument must be rewritten first,
	//because the outer rewrite detaches and re-homes the argument nodes —
	//walking the old shell's children after that would read freed nodes.
	//Runs after PreInjectClassFieldInitializers so injected ctor clones
	//are rewritten like hand-written bodies.
	static void PreRewriteGenericFunctionCalls(Node& node,
		StatementResolveAccessor& accessor);

	void Resolve(SnNamespace &root);
private:
	StatementResolveAccessor m_Accessor;
};

} //namespace nlang
