/*---
    ExprResolverGenericRewrite.cpp — v0.13.14 (T6): the generic-receiver
    CALL rewrite. A QualifiedGenericReceiver constructor shape
    (`wide<int>(7)`, `lib.identity<int>(7)`) parses as an SnNewExpr whose
    class name is an SnGenericTypeExpr; when the head names an admitted
    generic free function at that site, the node becomes the invoke the
    user wrote, carrying the whole detached head (ExplicitTypeArgHead).
    The probe runs from the StatementResolver pre-pass — outside the
    walk — so it derives its context from the tree itself; see the
    header note on MaybeRewriteGenericFunctionCall for the
    locals-invisible ruling.
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnExpressions.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "ModuleRegistry.h"
#include <algorithm>
#include <string>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

namespace
{

//The nearest enclosing function — the probe's accessor context (the
//same node Access(SnFunction&) sets m_pAccessor to during the walk).
//Null outside any function body: a class field initializer's ORIGINAL
//keeps today's path; the injected ctor clones (the earlier pre-pass)
//do get rewritten, matching resolution which only resolves the clones.
SnFunction *NearestFunctionAncestor(SyntaxNode &node)
{
	for (auto *pNode = &node; pNode; pNode = pNode->Parent())
		if (pNode->Kind() == NK_Function)
			return static_cast<SnFunction *>(pNode);
	return nullptr;
}

//The shared surgery: detach the generic head FIRST (the children list
//then holds exactly the constructor arguments — Args() is a view over
//all children with the class name last), detach every argument into
//the owning list, and build the invoke that names the call. The
//emptied SnNewExpr shell is the CALLER's to replace — its destructor
//is empty and the dangling m_pClassName slot dies with it.
SnInvokeExpr *BuildInvokeFromGenericReceiver(SnNewExpr &newExpr,
	const std::string &calleeName)
{
	auto *pGenType = static_cast<SnGenericTypeExpr *>(
		newExpr.DetachChild(newExpr.ClassName()));
	NLANG_ASSERT(pGenType);
	std::vector<SnExpression *> argPtrs;
	for (auto &arg : newExpr.Args())
		argPtrs.push_back(&arg);
	UniquePtrList<SnExpression> upArgs;
	for (auto *pArg : argPtrs)
		upArgs.Add(static_cast<SnExpression *>(
			newExpr.DetachChild(pArg)));
	auto *pInvoke = new SnInvokeExpr(new std::string(calleeName),
		std::move(upArgs), *newExpr.Location());
	pInvoke->SetExplicitTypeArgHead(pGenType);
	return pInvoke;
}

} //namespace

bool ExprResolveAccessor::MaybeRewriteGenericFunctionCall(
	SnNewExpr &newExpr)
{
	//Only the QualifiedGenericReceiver constructor arm captures span
	//text — the discriminator that separates the call shape from every
	//other SnNewExpr (genuine constructions included: their heads name
	//types, and the probes below decline on exactly that).
	if (newExpr.SpanText().empty())
		return false;
	auto *pClassName = newExpr.ClassName();
	if (!pClassName || pClassName->Kind() != NK_GenericTypeExpr)
		return false;
	auto &genType = static_cast<SnGenericTypeExpr &>(*pClassName);
	auto *pBase = genType.Base();
	if (!pBase)
		return false;
	auto *pAccessor = NearestFunctionAncestor(newExpr);
	if (!pAccessor)
		return false;
	//The probe replaces the node in its parent — no parent, no surgery.
	if (!newExpr.Parent())
		return false;
	const uint32_t curModule = m_Env.Registry().OwnerOfContext(newExpr);
	if (pBase->Kind() == NK_QualifiedTypeExpr)
		return MaybeRewriteQualifiedGenericCall(newExpr,
			static_cast<SnQualifiedTypeExpr &>(*pBase), *pAccessor,
			curModule);
	//v0.13.20 Task 4: the `this.` receiver keeps its MemberExpr as
	//the call base (the grammar's MakeCallReceiverChainBase). The
	//in-version instantiated-receiver fix keeps the same shape with a
	//GenericTypeExpr tail; the tail kind decides which reconstruction
	//owns the call.
	if (pBase->Kind() == NK_MemberExpr)
	{
		auto &receiverChain = static_cast<SnMemberExpr &>(*pBase);
		auto *pReceiver = receiverChain.Outer();
		if (pReceiver && pReceiver->Kind() == NK_GenericTypeExpr)
			return MaybeRewriteInstantiatedReceiverGenericCall(newExpr,
				receiverChain);
		return MaybeRewriteThisGenericCall(newExpr, receiverChain,
			*pAccessor);
	}
	return MaybeRewriteBareGenericCall(newExpr, genType, *pAccessor,
		curModule);
}

//The bare-form probe's admission scan (review F1): per scope the
//same-name entry SET decides — an admitted generic function admits the
//rewrite; any other admitted entry of that scope (a type, a non-generic
//function, a value) declines it, nearest-scope-wins like the value
//lookup (the inner scope's type keeps the construction reading);
//entries that exist but are all invisible (the bare-pool filter) or
//inaccessible keep the walk walking, FindFieldInAncestor's
//fall-through contract. The unscoped-enum spill runs after the direct
//members miss, as it does there — an enum member is never a generic
//function, so a spill hit declines.
SnFunction *ExprResolveAccessor::FindAdmittedGenericFunctionInAncestor(
	const std::string &sName, SyntaxNode &startParent,
	const SnField &accessor, uint32_t curModule)
{
	for (auto *pScope = &startParent; pScope; pScope = pScope->Parent())
	{
		if (CanBeFuncParentEx(pScope->Kind()))
		{
			auto &parentField = *static_cast<SnFunctionParentField *>(
				pScope);
			bool bAnyAdmitted = false;
			SnFunction *pGeneric = ScanAdmittedGenericInScope(parentField,
				sName, IsBarePoolScope(*pScope), accessor, curModule,
				bAnyAdmitted);
			if (pGeneric)
				return pGeneric;
			if (bAnyAdmitted)
				return nullptr;
		}
		//The unscoped-enum spill answers for the scope after its own
		//members miss (FindFieldInAncestor runs this on every scope).
		if (FindEnumMemberSpill(*pScope, sName, accessor, nullptr))
			return nullptr;
	}
	return nullptr;
}

//The per-scope entry-set scan of the walk above: scan the WHOLE set
//before deciding — within one scope an admitted generic function admits
//even when plain overloads sit beside it (the post-rewrite invoke
//collects the full set, and the explicit spelling excludes the plain
//candidates); only a scope with admitted entries and NO generic declines
//(nearest-scope-wins, the value lookup's discipline — the inner scope's
//type keeps the construction reading).
SnFunction *ExprResolveAccessor::ScanAdmittedGenericInScope(
	const SnFunctionParentField &parentField, const std::string &sName,
	bool bBarePool, const SnField &accessor, uint32_t curModule,
	bool &rbAnyAdmitted)
{
	rbAnyAdmitted = false;
	auto range = parentField.Members().NameDict().equal_range(sName);
	for (auto iField = range.first; iField != range.second; ++iField)
	{
		auto *pField = iField->second;
		const bool bAdmitted = AccessAdmitted(m_Env.Registry(), *pField,
			accessor)
			&& !(bBarePool && pField->Kind() == NK_Function
				&& !IsBareVisible(static_cast<SnFunction &>(*pField),
					curModule));
		if (!bAdmitted)
			continue;
		rbAnyAdmitted = true;
		if (pField->Kind() == NK_Function
			&& static_cast<SnFunction *>(pField)->IsGenericDeclaration())
			return static_cast<SnFunction *>(pField);
	}
	return nullptr;
}

//Bare form (`wide<int>(7)`): the post-rewrite invoke collects the full
//same-name overload set from every function-parent scope along the
//chain, so the admission scan mirrors exactly that (any admitted
//generic function in the set rewrites; a nearest-scope non-generic
//entry, type or value declines — the construction reading and the
//value shadows stay theirs). Local variables are invisible to this
//walk by design (they register during the walk); the post-rewrite
//invoke follows the language's value-first shadowing semantics.
bool ExprResolveAccessor::MaybeRewriteBareGenericCall(SnNewExpr &newExpr,
	SnGenericTypeExpr &genType, SnFunction &accessor, uint32_t curModule)
{
	const std::string baseName = genType.Base()->ToString();
	if (!FindAdmittedGenericFunctionInAncestor(baseName, *newExpr.Parent(),
			accessor, curModule))
		return false;
	auto *pInvoke = BuildInvokeFromGenericReceiver(newExpr, baseName);
	newExpr.Parent()->ReplaceChildNode(&newExpr, pInvoke);
	return true;
}

//v0.13.20 Task 4: the member-receiver rewrites' shared tail — the
//qualified segments rebuild as the member chain the user wrote
//(segments[0] anchors it, the callee-named invoke closes it), the
//spelled head riding the invoke. A value receiver and a class-name
//receiver produce the same shape: the walk's value-first semantics
//decides the binding (an instance method on a value, a static on a
//class name), so no pre-pass knowledge of the first segment is needed
//— the rewrite only asserts the construction reading is impossible.
SnMemberExpr *ExprResolveAccessor::BuildReceiverChainCall(
	SnNewExpr &newExpr, const std::vector<std::string> &segments,
	const std::string &calleeName, const ISourceLocation &loc)
{
	//v0.16.27 pattern B: hold the rebuilt invoke and each chain link
	//uniquely until the member-expression ctor adopts them.
	auto upInvoke = std::unique_ptr<SnInvokeExpr>(
		BuildInvokeFromGenericReceiver(newExpr, calleeName));
	auto upChain = std::unique_ptr<SnExpression>(
		new SnIdentifierExpr(new std::string(segments[0]), loc));
	for (size_t k = 1; k + 1 < segments.size(); ++k)
		upChain = std::make_unique<SnMemberExpr>(upChain.release(),
			new SnIdentifierExpr(new std::string(segments[k]), loc),
			loc);
	return new SnMemberExpr(upChain.release(), upInvoke.release(),
		loc);
}

//v0.13.20 Task 4: the `this.` receiver form (`this.pick<int>(7)`) —
//the grammar kept the MemberExpr as the call base
//(MakeCallReceiverChainBase), so the head names a method of the
//accessor's enclosing class. Admission: the enclosing class's member
//table holds a generic declaration method of that name (the
//post-rewrite invoke collects the full same-name set, so a legal
//mixed overload set admits too). The this node transfers to the
//rebuilt chain; the emptied receiver chain rides the invoke's head
//like every other head base (the head is a typed slot, never walked).
//v0.13.20 in-version fix: explicit method type arguments on an
//instantiated type-name receiver (`Tag<float>.echo<int>(5)`,
//`Pair<int,string>.echo<R>(v)`). The scanner and grammar already
//build the complete constructor-shaped call, but flattening the
//receiver chain as a qualified type erased its method-call boundary.
//MakeCallReceiverChainBase now keeps the chain when its tail is a
//SnGenericTypeExpr. This structural shape is unambiguous (nested
//types are not a receiver-call alternative): detach the instantiated
//receiver, rebuild a named member invoke from the chain's identifier,
//and carry the whole generic head as ExplicitTypeArgHead. The ordinary
//member resolver then owns static-namespace selection, access,
//overload resolution and the "takes no type arguments" diagnostic
//for a non-generic member — no duplicate semantic admission logic.
bool ExprResolveAccessor::MaybeRewriteInstantiatedReceiverGenericCall(
	SnNewExpr &newExpr, SnMemberExpr &receiverChain)
{
	auto *pInner = receiverChain.Inner();
	auto *pReceiver = receiverChain.Outer();
	if (!pInner || pInner->Kind() != NK_IdentifierExpr
		|| !pReceiver || pReceiver->Kind() != NK_GenericTypeExpr)
		return false;
	const std::string methodName =
		static_cast<SnIdentifierExpr *>(pInner)->Name();
	//Same surgery order as the this-receiver arm: the receiver leaves
	//the chain before the generic head detaches from the new-expression;
	//the head keeps the emptied chain as its typed, never-walked base.
	pReceiver = receiverChain.DetachChild(pReceiver);
	//The this-arm's twin: DetachChild's contract guarantees the same
	//node back; the assert keeps the invariant visible at the surgery
	//site (a wrong-owner detach asserts inside DetachChild itself).
	NLANG_ASSERT(pReceiver && pReceiver->Kind() == NK_GenericTypeExpr);
	auto *pInvoke = BuildInvokeFromGenericReceiver(newExpr, methodName);
	auto *pMember = new SnMemberExpr(pReceiver, pInvoke,
		*receiverChain.Location());
	newExpr.Parent()->ReplaceChildNode(&newExpr, pMember);
	return true;
}

bool ExprResolveAccessor::MaybeRewriteThisGenericCall(SnNewExpr &newExpr,
	SnMemberExpr &receiverChain, SnFunction &accessor)
{
	auto *pInner = receiverChain.Inner();
	if (!pInner || pInner->Kind() != NK_IdentifierExpr)
		return false;
	const std::string methodName =
		static_cast<SnIdentifierExpr *>(pInner)->Name();
	auto *pOwner = accessor.Parent();
	if (!pOwner || pOwner->Kind() != NK_ClassDecl)
		return false;
	bool bGeneric = false;
	for (auto &member : static_cast<SnClassDecl *>(pOwner)->Members())
		if (member.Kind() == NK_Function && member.Name() == methodName
			&& static_cast<SnFunction &>(member).IsGenericDeclaration())
		{
			bGeneric = true;
			break;
		}
	if (!bGeneric)
		return false;
	//The this node must leave the receiver chain BEFORE the head
	//detaches the chain from the new-expression (the chain then rides
	//the invoke's head, where its remaining inner slot dies unused).
	auto *pThis = receiverChain.DetachChild(receiverChain.Outer());
	NLANG_ASSERT(pThis && pThis->Kind() == NK_ThisExpr);
	auto *pInvoke = BuildInvokeFromGenericReceiver(newExpr, methodName);
	auto *pMember = new SnMemberExpr(pThis, pInvoke,
		*receiverChain.Location());
	newExpr.Parent()->ReplaceChildNode(&newExpr, pMember);
	return true;
}

//Qualified form (`lib.identity<int>(7)`): gate order mirrors
//TryResolveModuleFuncValue — module functions exist, some candidate is
//a generic declaration, the import gate admits the path, and access
//admits the candidate. The rewrite rebuilds the native member chain
//(`lib.identity(7)` parses as MemberExpr(Ident(lib), Invoke(identity)))
//with the invoke as inner and the head riding it.
//v0.13.20 Task 4: the receiver forms (`b.pick<int>(3)`,
//`Box.echo<int>(5)`) share the qualified tree shape, so the arm gained
//a construction-impossible dispatch: a first segment that is no known
//module can never reach the qualified-construction reading (the
//two-segment construction shape is module-qualified only — nested
//classes do not parse), so the shape rewrites as the member call and
//the walk's value-first semantics binds it. A KNOWN module keeps the
//constructor-read-first order (spec D-2): the miss stays a decline
//and the construction reading owns the diagnostic.
bool ExprResolveAccessor::MaybeRewriteQualifiedGenericCall(
	SnNewExpr &newExpr, SnQualifiedTypeExpr &qualifiedBase,
	SnFunction &accessor, uint32_t curModule)
{
	auto &reg = m_Env.Registry();
	//A malformed chain (empty segments) can never name a module —
	//decline before any indexed access below; today's path owns the
	//diagnostic.
	if (qualifiedBase.IsMalformed())
		return false;
	const std::string modulePath = qualifiedBase.NamespacePath();
	if (!reg.IsKnownModule(modulePath))
	{
		auto *pMember = BuildReceiverChainCall(newExpr,
			qualifiedBase.Segments(), qualifiedBase.TypeName(),
			*qualifiedBase.Location());
		newExpr.Parent()->ReplaceChildNode(&newExpr, pMember);
		return true;
	}
	auto candidates = reg.ModuleFunctions(modulePath,
		qualifiedBase.TypeName());
	if (candidates.empty() || !reg.ImportGateAllows(curModule, modulePath))
		return false;
	bool bGenericHead = false;
	for (auto *pCandidate : candidates)
		if (pCandidate->IsGenericDeclaration()
			&& AccessAdmitted(reg, *pCandidate, accessor))
		{
			bGenericHead = true;
			break;
		}
	if (!bGenericHead)
		return false;
	auto *pMember = BuildReceiverChainCall(newExpr, qualifiedBase.Segments(),
		qualifiedBase.TypeName(), *qualifiedBase.Location());
	newExpr.Parent()->ReplaceChildNode(&newExpr, pMember);
	return true;
}

//v0.13.14 (T6): ScoreInvokeCandidate's generic arm — the
//explicit-spelling arity gate before inference, then the call-site
//inference itself; a miss retains the record the named diagnosis
//consumes (m_pGenericInferFailFunc / m_genericInferFail). Named
//arguments decline (the ordinary path reports them). v0.13.20 Task 3:
//the two surfaces split — candidate is the UNIFICATION surface (the
//instance clone the caller addressed; a free function is its own),
//row the ARITY/names/window identity (the declaration that interned
//the method's placeholders; the clone carries no typeParamNames, so
//the arity gate and the retained record key on the row, and the
//inference's bindings table sizes from it).
bool ExprResolveAccessor::ScoreGenericCandidate(
	const GenericInstanceRegistry &generics, SnInvokeExpr &invoke,
	SnFunction &candidate, SnFunction &row,
	const std::vector<SnExpression*> &actuals,
	std::vector<SnField*> &outTypeArgs)
{
	if (HasNamedArgument(invoke))
		return false;
	//v0.13.14 (T6): an explicit spelling's count gates the generic
	//arm BEFORE inference — a spelled count disagreeing with the
	//declaration declines with the arity detail retained for the
	//named diagnosis (the class/interface arity text's function
	//mirror).
	if (!m_explicitTypeArgs.empty()
		&& m_explicitTypeArgs.size() != TemplateTypeParamArity(row))
	{
		m_pGenericInferFailFunc = &row;
		m_genericInferFail = TypeArgInferenceOutcome();
		m_genericInferFail.result = TypeArgInferenceResult::ArityMismatch;
		m_genericInferFail.spelledTypeArgCount = m_explicitTypeArgs.size();
		return false;
	}
	//The hint is the declared FIELD (the local/outlet); its type
	//is the unification actual — the same unwrap the declared-
	//generic ctor arm does.
	auto *pExpectedType = m_pAssignTargetHint
		? m_pAssignTargetHint->EvalDataType() : nullptr;
	SpelledSeedFits spelledSeedFits = BuildSpelledSeedFits();
	auto outcome = InferTypeArgsForCall(generics, candidate, actuals,
		pExpectedType,
		m_explicitTypeArgs.empty() ? nullptr : &m_explicitTypeArgs,
		&row,
		m_explicitTypeArgs.empty() ? nullptr : &spelledSeedFits);
	if (outcome.result != TypeArgInferenceResult::Bound)
	{
		m_pGenericInferFailFunc = &row;
		m_genericInferFail = std::move(outcome);
		return false;
	}
	outTypeArgs = std::move(outcome.bindings);
	return true;
}

//v0.13.20 Task 4: the spelled-seed applicability predicate — the
//ordinary per-argument distance check, so a spelled parameter's
//disagreeing actual binds exactly like the plain (non-generic)
//surface would bind it (the constant-fit literal admits; a
//non-convertible actual keeps the named conflict). The seeds are
//the accessor's own m_explicitTypeArgs entries, so the const
//cast below only re-widens what the caller already holds
//mutable — the distance core predates const-correctness.
SpelledSeedFits ExprResolveAccessor::BuildSpelledSeedFits() const
{
	SpelledSeedFits spelledSeedFits;
	if (!m_explicitTypeArgs.empty())
		spelledSeedFits = [this](SnExpression &caller,
			const SnField &seed) {
			auto *pSrcType = caller.EvalDataType();
			return pSrcType
				&& TypedBindingDistance(caller, *pSrcType,
					const_cast<SnField &>(seed)) >= 0;
		};
	return spelledSeedFits;
}

} //namespace nlang
