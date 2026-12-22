/*--- ExprResolverTypes.cpp — 内建/泛型类型机器与类型位节点解析 ---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include "ModuleBuilderChecks.h"
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//ArrayTypeDepth / RejectInvalidTypeArg 位于 ExprResolverTypeArgs.cpp
//（2026-10-27 尺寸守卫触发的拆分）。

void ExprResolveAccessor::Access(SnArrayTypeExpr &arrTypeExpr)
{
	if (arrTypeExpr.IsResolved())
		return;

	auto *pElemType = arrTypeExpr.ElementType();
	NLANG_ASSERT(pElemType);
	pElemType->Accept(*m_pVisitor);
	if (!pElemType->IsResolved())
		return;
	//v0.12.2: the element is a type position too — a face-class elem
	//(String[]) is rejected before any token is interned over it.
	if (RejectPreludeFaceUse(m_Env, pElemType->Field(),
		pElemType->Location(), "used as a type"))
		return;

	//v0.12.3 dictionary model: T[] in a type position is a legal HANDLE
	//position — the token interns over the placeholder and the array
	//registration classifies the element as the type-parameter label
	//(one slot whatever the instantiation binds). Only array CREATION
	//over T stays rejected (the sized-declarator gate in
	//StatementResolverDecls: the element kind is unknowable until the
	//instantiation, the same family as new T[n]).

	//0.7.3 B: intern the array type token and bind the expression to
	//it — Field() and EvalDataType() become the token together
	//(ResolveFieldExprAs writes both channels). Declaration sites and
	//value sites then share one interned token per element type, and
	//the element masquerade is gone. Field/param/return types arrive
	//through ResolveDataTypes, and local/for/foreach type expressions
	//through ExprResolver::Resolve; sized declarators intern on the
	//declaration channel (RegisterLocalDeclarators).
	ResolveFieldExprAs(arrTypeExpr,
		m_Env.InternArrayTypeToken(pElemType->Field(), arrTypeExpr.Rank()));
}

//Phase 4b: a qualified type reference "ns.Type" (or "a.b.Type") in a type
//position. Mirrors the module-qualified CALL resolution: the namespace must
//be imported, then the type declaration is looked up inside that compiled-in
//unit and bound. An external .ncu exposes no source-level types in v1.
void ExprResolveAccessor::Access(SnQualifiedTypeExpr &qtype)
{
	if (qtype.IsResolved())
		return;

	const auto &segs = qtype.Segments();
	if (qtype.IsMalformed() || segs.size() < 2)
	{
		//A single-segment type uses SnNameExpr; a one-segment qualified
		//node, or a chain that is not identifiers (`a.b() v;`), is refused.
		m_Env.Log(CLL_Error, qtype.Location(),
			"Malformed qualified type reference.");
		return;
	}

	//D-29 rules 1 and 3 (ruling 45): the path before the type name ends at
	//the longest known module prefix, and a chain overshooting a known
	//library module is blamed on that module (see BlameModulePath).
	std::vector<std::string> moduleSegs(segs.begin(), segs.end() - 1);
	if (RejectQualifiedTypeThroughType(qtype, moduleSegs))
		return;
	const std::string nsPath = BlameModulePath(moduleSegs);
	auto &reg = m_Env.Registry();
	const uint32_t curModule = reg.OwnerOfContext(qtype);
	//Single-point import-gate policy (ModuleRegistry::ImportGateAllows):
	//stub-synthesized references (external owner) bypass the consumer
	//gate; source references must have the path in this TU's gate.
	if (!reg.ImportGateAllows(curModule, nsPath))
	{
		RejectUnimportedQualifiedType(qtype, nsPath);
		return;
	}

	BindModuleQualifiedType(qtype, reg, nsPath, curModule);
}

//Access(SnQualifiedTypeExpr&)'s tail. 0.13.8 item 5 (Task 4): the
//foreign non-public admission folds into not-found — the lookup arm
//already logs the exact not-a-member wording for both shapes. Both
//channels now go through LogModuleTypeNotFound, so the wording and the
//sub-module advice (spec D-9) stay one emitter's job.
void ExprResolveAccessor::BindModuleQualifiedType(
	SnQualifiedTypeExpr &qtype, ModuleRegistry &reg,
	const std::string &nsPath, uint32_t curModule)
{
	bool bDenied = false;
	SnField *pType = FindAdmittedModuleType(reg, nsPath, qtype.TypeName(),
		curModule, bDenied);
	if (pType == nullptr)
	{
		LogModuleTypeNotFound(qtype, qtype.TypeName(), nsPath);
		return;
	}

	ResolveFieldExprAs(qtype, pType);
}

//Phase 4b: the package named by a qualified type is not imported into
//the current TU — name the fix (mirrors RejectUnimportedModuleCall).
void ExprResolveAccessor::RejectUnimportedQualifiedType(
	SnQualifiedTypeExpr &qtype, const std::string &nsPath)
{
	RejectUnimportedModuleForType(qtype.Location(), nsPath,
		qtype.TypeName());
}

//v0.13.14 (D1c): the shared wording behind the qualified-type miss —
//the generic qualified-base arm (FindModuleAnchoredGenericTemplate)
//judges a different node shape, but the module-path facts and the
//import remedy are the same.
void ExprResolveAccessor::RejectUnimportedModuleForType(
	const ISourceLocation *pLoc, const std::string &nsPath,
	const std::string &typeName)
{
	//Single-segment: "Package" for a library package, "Module" for an
	//external .ncu; a dotted (nested) path is always a module.
	const char *pKind = "Module";
	if (nsPath.find('.') == std::string::npos
		&& KnowsLibraryModule(nsPath))
		pKind = "Package";
	m_Env.Log(CLL_Error, pLoc,
		"%s '%s' is not imported. Add 'import %s;' at the top of this "
		"file before using type '%s'.",
		pKind, nsPath.c_str(), nsPath.c_str(), typeName.c_str());
}

//Rule 1's m12 tie (ruling 45) reaches the declaration position as a hard
//boundary: a middle segment that names a type leaves module space — a
//type cannot be declared inside a type — so the overshoot is named for
//what it is instead of an import remedy for a path that is not a module
//(rule 3: every remedy must itself be applicable). True = diagnosed.
bool ExprResolveAccessor::RejectQualifiedTypeThroughType(
	SnQualifiedTypeExpr &qtype,
	const std::vector<std::string> &moduleSegs) const
{
	std::string anchorModule;
	std::string anchorType;
	if (!TypeAnchorCapturesChain(moduleSegs, moduleSegs.size(),
		&anchorModule, &anchorType))
		return false;
	m_Env.Log(CLL_Error, qtype.Location(),
		"'%s' is a type in module '%s'; a type name cannot be "
		"qualified through it.",
		anchorType.c_str(), anchorModule.c_str());
	return true;
}

//The not-found fallback of Access(SnIdentifierExpr&): a built-in class
//name (ByteStream, FileStream, Object, the Exception family) resolves
//to its singleton decl; anything else gets the generic not-resolved
//error plus the module visibility / module-path hints. True = resolved
//as a built-in; false = the diagnostics are logged.
bool ExprResolveAccessor::TryResolveBuiltinNameFallback(
	SnIdentifierExpr &idExpr, uint32_t curModule)
{
	//Builtin class names: ByteStream, FileStream, Object (Phase 8e-1).
	//Phase 9d: Exception hierarchy.
	//Synthesize a singleton SnClassDecl when the name is not found.
	const auto& name = idExpr.Name();
	if (IsBuiltinClassName(name))
	{
		ResolveFieldExprAs(idExpr, GetBuiltinClassDecl(
			m_Env.Registry(), name, idExpr.Location()));
		return true;
	}

	//Declared-generic machinery: a type parameter name inside its own
	//template binds to the interned placeholder.
	switch (BindTypeParamPlaceholderIfAny(idExpr))
	{
	case TypeParamBindResult::Bound:
		return true;
	case TypeParamBindResult::NotApplicable:
		break;
	}

	//Positioned: the IDE compile log navigates on the "(line, char)"
	//header a location renders, so a diagnostic without one is
	//unnavigable even when its message names the problem (0.13.1a:
	//this used to be the only unpositioned line in the fallback, and
	//suppressing the redundant return-check echo left nothing to
	//navigate for `return undefined_name;`).
	m_Env.Log(CLL_Error, idExpr.Location(),
		"Cannot resolve the field: %s.", idExpr.Name().c_str());
	//D10: a stamped stdlib class/function lives behind an import; a
	//package hit is the specific answer, so the generic function/
	//module-path guesses stay quiet.
	if (!MaybeLogPackageHint(idExpr.Name()))
	{
		//Module import visibility (F20): the name may only exist as a
		//function outside this TU's bare pool — name the owning module.
		MaybeLogVisibilityHint(idExpr.Name(), idExpr.Location(), curModule);
		//spec §6.2 last line: a module path sharing the name turns a bare
		//mystery into a named fix (import + qualification).
		MaybeLogModuleHint(idExpr.Name());
	}
	//v0.13.25 B3 (spec §2.2): a member identifier that missed inside a
	//type's scope is a type-qualified miss — the receiver derivation
	//no-ops for every instance shape.
	MaybeLogTypeMemberHint(idExpr);
	return false;
}

//0.9.10: a bare identifier resolving to a class field carries the
//implicit this.field meaning; a static method has no receiver, so the
//binding is rejected here (the explicit `this` form is gated in
//Access(SnThisExpr&)). True = rejected with its diagnostic.
namespace
{

//0.9.10 D3.4: the only legal reference to an interface constant is the
//qualified member form `I.NAME`, where the receiver names the interface
//that owns the field. Unqualified names would make the constant look like a
//function-local value and are rejected before the implicit-this gate
//can misreport the reference.
bool IsQualifiedInterfaceConstantAccess(const SnIdentifierExpr &idExpr,
	const SnField &field)
{
	auto *pOwner = field.Parent();
	auto *pParent = idExpr.Parent();
	if (!pOwner || !pParent || pParent->Kind() != NK_MemberExpr)
		return false;
	auto &member = static_cast<SnMemberExpr &>(*pParent);
	if (member.Inner() != &idExpr)
		return false;
	auto *pOuter = member.Outer();
	if (!pOuter || (pOuter->Kind() != NK_IdentifierExpr
		&& pOuter->Kind() != NK_MemberExpr))
		return false;
	return static_cast<SnFieldExpr *>(pOuter)->Field() == pOwner;
}

//0.13.13a (type-parameter name capture): the bare candidates a type
//parameter outranks by lexical shadowing — nodes that name a type. Value
//kinds (functions, fields, enum members) are not outranked: a type
//parameter names no value, so value-position bindings never change.
bool IsTypeDeclarationKind(NodeKind kind)
{
	return kind == NK_ClassDecl || kind == NK_InterfaceDecl
		|| kind == NK_StructDecl || kind == NK_EnumDecl;
}

} //namespace

SnField *ExprResolveAccessor::FindBareValueField(SnIdentifierExpr &idExpr,
	uint32_t curModule)
{
	//This is the BARE-POOL owner filter (IsBareVisible), not the import
	//gate — the gate policy lives in ModuleRegistry::ImportGateAllows.
	std::function<bool(SnField &)> bareFuncFilter =
		[this, curModule](SnField &field) -> bool
	{
		//No NK_Function pre-check: FindFieldInAncestor only invokes the
		//filter on function candidates in bare-pool scopes.
		return IsBareVisible(static_cast<SnFunction &>(field), curModule);
	};
	SnField *pField = FindFieldInAncestor(idExpr.Name(), *m_pContext,
		*m_pAccessor, Flags(), bareFuncFilter, idExpr.Location());
	//v0.13.13b D-1: a module variable of the accessor's own module answers
	//after the ancestor chain (a same-name local or parameter shadows it —
	//this arm only runs when the body scopes miss) and before the using-
	//list fallback (the module's own binding outranks a using alias). The
	//holder never enters the ancestor walk as a scope: its name is $mod_-
	//prefixed, so only this arm can reach its fields by bare name.
	if (!pField)
		pField = m_Env.Registry().FindModuleVarField(idExpr.Name(),
			curModule);
	//v0.13.13b D-1: the cross-unit bare arm sits between the own-unit arm
	//above and the using-alias fallback below — a module variable of a
	//bare-pool unit outranks a using alias exactly as the module's own
	//binding does, and the accessor's body scopes already missed the
	//name (the ancestor walk answers first). It runs on every flag
	//config: the statement flow resolves with ERF_None, so the arm must
	//not sit inside the using-fallback branch (a foreign module variable
	//would answer only for using-path heads — the twin of the own-unit
	//arm above, which is likewise unconditional).
	if (!pField)
		pField = FindCrossUnitModuleVarField(idExpr.Name(), curModule);
	if (!pField && ContainFlags(ERF_IgnoreUsings))
	{
		NLANG_ASSERT(idExpr.Usings());
		pField = FindFieldInUsings(idExpr.Name(), *idExpr.Usings(),
			*m_pAccessor);
	}
	return pField;
}

bool ExprResolveAccessor::RejectBareInterfaceConstant(
	SnIdentifierExpr &idExpr, SnField &field)
{
	if (!IsInterfaceConstantField(field)
		|| IsQualifiedInterfaceConstantAccess(idExpr, field))
		return false;
	auto *pOwner = static_cast<SnField *>(field.Parent());
	m_Env.Log(CLL_Error, idExpr.Location(),
		"\"%s\" is an interface constant: reference it as \"%s.%s\".",
		idExpr.Name().c_str(),
		pOwner ? pOwner->Name().c_str() : "",
		idExpr.Name().c_str());
	return true;
}

bool ExprResolveAccessor::RejectImplicitThisInStatic(SnIdentifierExpr &idExpr,
	SnField *pField)
{
	//v0.12.6: a static field carries no implicit this — the unqualified name
	//inside a static method is the class-qualified access in disguise.
	if (!pField || pField->Kind() != NK_ClassField
		|| pField->ContainFlags(NF_Static))
		return false;
	auto *pEnclosing = EnclosingFunction();
	if (!pEnclosing || !pEnclosing->ContainFlags(NF_Static))
		return false;
	m_Env.Log(CLL_Error, idExpr.Location(),
		"this is not available in a static method.");
	return true;
}

void ExprResolveAccessor::Access(SnIdentifierExpr &idExpr)
{
	if (idExpr.IsResolved())
	{
		if (!idExpr.PostResolveCheck(m_Env))
			idExpr.RemoveFlags(NF_Resolved);
		return;
	}

	//Module import visibility (D1/D7): the value-position bare pool spans
	//the current TU's directory too — foreign root/namespace function
	//candidates are skipped (ownerless symbols stay visible). curModule is
	//computed once and shared by the lookup filter and the hint below.
	const uint32_t curModule = m_Env.Registry().OwnerOfContext(*m_pContext);
	SnField *pField = FindBareValueField(idExpr, curModule);
	//v0.13.19 Task 4 (spec D-4): a constrained type-parameter receiver's
	//field name resolves against the constraint target's chain — the
	//side-lookup answers only after the plain walk missed, and an
	//unconstrained placeholder answers nothing there, so the not-found
	//fallback below stands unchanged (pinned byte-identical by the err
	//legs).
	if (!pField)
		pField = FindConstraintTargetField(idExpr);
	if (!pField)
	{
		TryResolveBuiltinNameFallback(idExpr, curModule);
		return;
	}

	pField = RefineTypeDeclarationBinding(idExpr, pField, curModule);
	if (!pField)
		return;

	//0.9.10 D3.4: interface constants are qualified-only. This runs
	//before the implicit-this gate, which would otherwise report the
	//bare constant read as a `this` use inside a static method.
	if (RejectBareInterfaceConstant(idExpr, *pField))
		return;

	if (RejectImplicitThisInStatic(idExpr, pField))
		return;

	if (!ApplyReceiverNamespaceFilter(idExpr, pField))
		return;

	ResolveFieldExprAs(idExpr, pField);
	BindArrayTypeToken(idExpr);
}

//The post-found refinement of Access(SnIdentifierExpr&), split out for
//the source-size guard; the two contracts keep their reasoning below.
//0.13.13a: type-parameter name capture. A found type-declaration
//candidate must still yield to an enclosing generic declaration's
//same-named type parameter: inside `class Dict<K,V>` — or a user
//`class Box<V>` — the parameter shadows the outer type, exactly as a
//parameter shadows an outer variable. The placeholder binder's
//contract (ExprResolver.h) covers every reference inside the
//template; the not-found fallback in Access already binds it, this
//arm closes the found path. A miss there is side-effect-free and
//keeps the global binding.
//v0.13.13b D-1: in value position a module variable outranks the
//same-spelled type declaration the bare chain answers with — the
//value position takes the value binding, the class keeps every type
//position (declaration types resolve through the type route, and a
//called `Marker()` rides the invoke route's ctor fallback: neither
//asks this function, so coexistence costs neither). The
//type-parameter capture above still outranks the variable: the
//template's own parameter is the closer binding, like a local. The
//class's static face reached bare (`Marker.tag()`) reads as member
//access on the variable when a variable shadows it — the honest
//no-such-member diagnosis beats silently splitting the same bare
//name across two kinds.
//Null return = the placeholder bound the name (the caller is done);
//otherwise the field to bind — the module variable when one shadows
//the type declaration, else the found declaration itself.
SnField *ExprResolveAccessor::RefineTypeDeclarationBinding(
	SnIdentifierExpr &idExpr, SnField *pField, uint32_t curModule)
{
	if (!IsTypeDeclarationKind(pField->Kind()))
		return pField;
	if (BindTypeParamPlaceholderIfAny(idExpr)
		== TypeParamBindResult::Bound)
		return nullptr;
	SnField *pVar = m_Env.Registry().FindModuleVarField(
		idExpr.Name(), curModule);
	if (pVar)
		return pVar;
	return pField;
}

//FindPreludeClassDecl / EnsureImplicitObjectSuperclass 位于
//ExprResolverBuiltinClasses.cpp（2026-10-27 尺寸守卫触发的拆分）。

void ExprResolveAccessor::Access(SnClassDecl &sn)
{
	//Builtin-decls source of truth: a baseless class inherits the
	//prelude-declared Object (both resolver passes call this — the
	//statement pass needs the chain live for virtual propagation).
	EnsureImplicitObjectSuperclass(sn, m_Env.Registry());
	//Resolve super class reference.
	if (sn.SuperName())
	{
		sn.SuperName()->Accept(*m_pVisitor);
		//One binding authority (face reject, cycle refusal, const and
		//enum checks): this pass binds first and the statement pass
		//re-binds idempotently — a duplicated inline binding here is
		//how a cycle could bypass the guard's throat.
		BindSuperclassIfClass(m_Env, sn);
	}
	//Resolve "implements I1, I2" names into SnInterfaceDecl* pointers.
	for (auto *pName : sn.ImplementsNames())
	{
		pName->Accept(*m_pVisitor);
		if (pName->IsResolved())
		{
			auto pField = pName->Field();
			if (pField && pField->Kind() == NK_InterfaceDecl)
				sn.AddImplements(static_cast<SnInterfaceDecl*>(pField));
			else
				m_Env.LogClassLevelDiag(pName, CLL_Error, pName->Location(),
					"\"%s\" is not an interface type.",
					pName->ToString().c_str());
		}
	}
	sn.AddFlags(NF_Resolved);
}

void ExprResolveAccessor::Access(SnInterfaceDecl &sn)
{
	//Interface method signatures have no bodies; type resolution mirrors
	//class methods (handled by StatementResolver walking the members).
	sn.AddFlags(NF_Resolved);
}

void ExprResolveAccessor::Access(SnClassField &sn)
{
	//Class field type resolution is handled by StatementResolver.
}

} //namespace nlang
