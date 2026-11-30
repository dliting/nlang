/*---
    StatementResolverTypes.cpp — 类型声明解析：struct/class/interface 成员遍历与 Exception 子类判定。
    从 StatementResolver.hpp 抽取（2026-09-26 后续轮次重构，零行为变化）。
---*/
#include "StatementResolver.h"
#include "FieldInitializerChecks.hpp"
#include "ConstAggregateSurface.hpp"
#include <nlang/compiler/SnExpressions.h>
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

namespace
{

//v0.12.4 D1 (user ruling 2026-10-31), both directions: const classes
//are extended by const classes only. A sealed base with a mutable
//subclass would need per-subclass seal bookkeeping; a const subclass
//of a mutable base is sealed in name only — the base's own
//constructors and methods keep writing the inherited fields. Object
//is the exempt hierarchy root: it declares no fields, and every const
//class reaches it. Fires on the first binding only (PreResolveClassBases
//re-runs with SuperClass still unbound; the != guard holds either way).
void CheckConstInheritance(BuildEnvironment &env, SnClassDecl &sn,
	SnClassDecl &super)
{
	if (super.IsConstAggregate()
		&& !sn.IsDeclaredConstAggregate()
		&& sn.SuperClass() != &super)
		env.Log(CLL_Error, sn.SuperName()->Location(),
			"The class \"%s\" extends the const class \"%s\": "
			"subclasses of a const class must be const too.",
			sn.Name().c_str(), super.Name().c_str());
	else if (sn.IsDeclaredConstAggregate()
		&& !super.IsConstAggregate()
		&& sn.SuperClass() != &super
		&& &super != FindPreludeClassDecl(env.Registry(), "Object"))
		env.Log(CLL_Error, sn.SuperName()->Location(),
			"The class \"%s\" extends the mutable class \"%s\": "
			"a const class may extend const classes only.",
			sn.Name().c_str(), super.Name().c_str());
}

} //namespace

//0.9.0 semantic restriction gate: a variable-style declaration — local,
//formal parameter, catch parameter, loop variable, or class/struct
//field — may not reuse the name of a type visible at that scope. The
//test is the exact complement of the type-position predicate
//(NamesVisibleType): a name spellable as a type here cannot name
//a variable here. This removes at the root the resolution ambiguity
//the TryRebindShadowedTypeName guard patches over; that guard stays
//for the value kinds still allowed to collide (enum members,
//functions in disjoint bare pools, namespaces).
void StatementResolveAccessor::RejectTypeNameVariable(
	const std::string &name, SyntaxNode &scope, const SnField &accessor,
	const ISourceLocation *pLoc)
{
	if (m_ExprResolver.NamesVisibleType(name, scope, accessor))
		m_Env.Log(CLL_Error, pLoc,
			"\"%s\" names a type; it cannot be used as a variable name.",
			name.c_str());
}

void StatementResolveAccessor::Access(SnStructDecl &sn)
{
	NLANG_ASSERT(m_pVisitor);
	for (auto &field : sn.Fields())
	{
		//0.9.12 D7 (D-new-2): a struct is a public data record — every
		//member is public. The bare default was already promoted to
		//FA_Public in OnAddedToParent, so anything left non-public was
		//spelled out and is a declaration error.
		if (field.AccessType() != FA_Public)
			m_Env.Log(CLL_Error, field.Location(),
				"The struct member \"%s\" must be public.",
				field.Name().c_str());
		//0.9.0 semantic restriction: struct field names may not reuse
		//visible type names.
		RejectTypeNameVariable(field.Name(), sn, sn, field.Location());
		//v0.12.6 D8 defense-in-depth: StructField takes no grammar flags,
		//so a flagged struct field is unparseable today — the check keeps
		//a future flag arm from silently admitting statics.
		if (field.ContainFlags(NF_Static))
			m_Env.Log(CLL_Error, field.Location(),
				"The struct type \"%s\" cannot declare static fields.",
				sn.Name().c_str());
		field.Type()->Accept(*m_pVisitor);
		//0.9.11 D4: the initializer's constant surface, checked once the
		//type expression resolved (the same shared surface as class
		//fields; the struct default itself is applied at allocation,
		//not by constructor injection).
		CheckFieldInitializer(m_Env, field);
		//v0.12.4 D6: the sealed surface of a const struct.
		if (sn.IsConstAggregate())
			CheckConstAggregateFieldSurface(m_Env, sn, "struct", field);
	}
	//0.9.11 D2: struct constructors. The member contract rejects plain
	//function members; the flag contract is shared with class through
	//IsCtorNameShape and fires from CheckCtorDeclarationContract when the
	//member resolves. Body scoping (this/super) reads the AST parent
	//chain, not a tracker member: m_pCurrClass stays null here, which is
	//exactly what rejects super(...) inside a struct constructor.
	for (auto &ctor : sn.Ctors())
	{
		CheckStructCtorContract(sn, ctor);
		ctor.Accept(*m_pVisitor);
	}
	sn.AddFlags(NF_Resolved);
}

void StatementResolveAccessor::Access(SnStructField &sn)
{
}

//The SuperName arm of ResolveClassBases: the resolved field binds as
//the superclass unless it is a rejected face use or not a class.
namespace
{
void BindSuperclassIfClass(BuildEnvironment &env, SnClassDecl &sn)
{
	if (!sn.SuperName()->IsResolved())
		return;
	auto pSuperField = sn.SuperName()->Field();
	if (pSuperField && pSuperField->Kind() == NK_ClassDecl
		&& RejectPreludeFaceUse(env, pSuperField,
			sn.SuperName()->Location(), "extended"))
	{
		//v0.12.2: face bases are rejected — the class stays
		//baseless (faces own no instances or dispatch shapes
		//to inherit).
	}
	else if (pSuperField && pSuperField->Kind() == NK_ClassDecl)
	{
		auto *pSuperDecl = static_cast<SnClassDecl*>(pSuperField);
		//v0.12.4 D1 (user ruling 2026-10-31): const classes are
		//extended by const classes only — a mixed hierarchy
		//(sealed base, mutable subclass) would need per-subclass
		//seal bookkeeping later. PreResolveClassBases re-runs this
		//binding in order, so the diagnostic fires on the first
		//binding only (SuperClass is still unbound then).
		CheckConstInheritance(env, sn, *pSuperDecl);
		sn.SuperClass(pSuperDecl);
		//v0.13.15 C2: the wire-side enum degrade makes enum base
		//arguments unspellable at a cast site — refuse them at the
		//binding (the memoized diag keeps the re-binding passes to
		//one report).
		RejectEnumBaseArguments(env, sn);
	}
	else
		env.LogClassLevelDiag(sn.SuperName(), CLL_Error,
			sn.SuperName()->Location(),
			"\"%s\" is not a class type.", sn.SuperName()->ToString().c_str());
}
} //namespace

//Resolve super class reference using ExprResolver (not the
//StatementResolver visitor, which lacks Access(SnNameExpr&)), then
//resolve "implements I1, I2" names into SnInterfaceDecl* pointers.
void StatementResolveAccessor::ResolveClassBases(SnClassDecl &sn)
{
	if (sn.SuperName())
	{
		m_ExprResolver.Resolve(*sn.SuperName(), sn, sn, ERF_None);
		BindSuperclassIfClass(m_Env, sn);
	}
	for (auto *pName : sn.ImplementsNames())
	{
		m_ExprResolver.Resolve(*pName, sn, sn, ERF_None);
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
}

//A method that overrides a parent virtual method
//is also virtual (implicit virtual propagation).
//Check both name and parameter count to avoid false matches.
void StatementResolveAccessor::PropagateVirtualOverrides(SnClassDecl &sn)
{
	auto *pSuper = sn.SuperClass();
	if (!pSuper)
		return;
	for (auto &field : sn.Members())
	{
		if (field.Kind() != NK_Function)
			continue;
		if (field.ContainFlags(NF_Virtual))
			continue;
		auto &childFunc = static_cast<SnFunction&>(field);
		auto *pAncestor = pSuper;
		while (pAncestor)
		{
			auto *pParentMethod = pAncestor->FindField(field.Name());
			if (pParentMethod && pParentMethod->Kind() == NK_Function
				&& pParentMethod->ContainFlags(NF_Virtual))
			{
				auto &parentFunc = static_cast<SnFunction&>(*pParentMethod);
				if (childFunc.Params().size() == parentFunc.Params().size())
				{
					field.AddFlags(NF_Virtual);
					break;
				}
			}
			pAncestor = pAncestor->SuperClass();
		}
	}
}

//v0.12.6 D1: class static-field declaration contract. The legal flag
//sets are NF_Static and NF_Static|NF_Const (NodeFlagsNonEmpty yields
//only const/static/virtual/native); a static constant needs its
//initializer (the declaration IS the initializer — no zero-default
//form); a declared generic class carries no static fields (D8: one
//shared implementation serves every instantiation, so per-class state
//has no home).
static void CheckClassFieldStaticContract(BuildEnvironment &env,
	SnClassDecl &owner, SnField &field)
{
	const bool bStatic = field.ContainFlags(NF_Static);
	const bool bConst = field.ContainFlags(NF_Const);
	if ((bStatic || bConst)
		&& (field.ContainFlags(NF_Virtual) || field.ContainFlags(NF_Native)
			|| (bConst && !bStatic)))
	{
		env.Log(CLL_Error, field.Location(),
			"The class field \"%s\" must be static or static const.",
			field.Name().c_str());
		return;
	}
	if (bStatic && bConst && field.Kind() == NK_ClassField
		&& !static_cast<SnClassField &>(field).Initializer())
	{
		env.Log(CLL_Error, field.Location(),
			"The static constant \"%s\" must have an initializer.",
			field.Name().c_str());
		return;
	}
	if (bStatic && owner.IsGenericDeclaration())
		env.Log(CLL_Error, field.Location(),
			"The generic class \"%s\" cannot declare static fields.",
			owner.Name().c_str());
}

//0.13.1c: the abstract members' declaration contract, over every own
//method. The grammar creates NF_Abstract | NF_Virtual for every bodyless
//non-native class method; this pass rejects the combinations that
//cannot dispatch. The native+abstract pair is unspellable since the
//grammar exemption — the assert documents that invariant for future
//grammar arms. Per-method conflicts:
//static (static members dispatch directly, there is no instance slot)
//and constructor spelling (a constructor is an allocation step, not a
//dispatch target).
static void CheckClassAbstractContracts(BuildEnvironment &env,
	SnClassDecl &owner)
{
	for (auto &field : owner.Members())
	{
		if (field.Kind() != NK_Function
			|| !field.ContainFlags(NF_Abstract))
			continue;
		auto &func = static_cast<SnFunction&>(field);
		NLANG_ASSERT(!func.ContainFlags(NF_Native));
		if (func.ContainFlags(NF_Static))
		{
			env.Log(CLL_Error, func.Location(),
				"The static method \"%s\" cannot be abstract: static "
				"members dispatch directly.",
				func.Name().c_str());
			continue;
		}
		if (!func.ReturnType() && func.Name() == owner.Name())
			env.Log(CLL_Error, func.Location(),
				"The constructor of \"%s\" cannot be abstract.",
				owner.Name().c_str());
	}
}

void StatementResolveAccessor::Access(SnClassDecl &sn)
{
	NLANG_ASSERT(m_pVisitor);
	//Builtin-decls source of truth: the implicit Object chain must be
	//live before PropagateVirtualOverrides walks the ancestors.
	EnsureImplicitObjectSuperclass(sn, m_Env.Registry());
	ResolveClassBases(sn);
	PropagateVirtualOverrides(sn);
	//0.13.1c: abstract declaration contracts. Imported stubs passed the
	//contract at the producer. Runs before member resolution so the
	//conflict diagnostics precede any body work.
	if (!sn.IsImported())
		CheckClassAbstractContracts(m_Env, sn);
	ResolveClassFields(sn);
	//Resolve method bodies. Phase 9d-2: track the enclosing class so
	//super(...) statements can validate against it.
	m_pCurrClass = &sn;
	for (auto &field : sn.Members())
	{
		if (field.Kind() == NK_Function)
			field.Accept(*m_pVisitor);
	}
	m_pCurrClass = nullptr;
	sn.AddFlags(NF_Resolved);
}

//Access(SnClassDecl&)'s class-field pass, split out for the source-size
//guard; every per-field check keeps its contract comment at its arm.
void StatementResolveAccessor::ResolveClassFields(SnClassDecl &sn)
{
	for (auto &field : sn.Members())
	{
		if (field.Kind() == NK_ClassField)
		{
			//v0.12.6 D1: the static-field contract runs where the owning
			//class is in hand (the generic ban needs it). Imported stubs
			//passed the contract at the producer. Intersect (any of the
			//two bits), not Contain: ContainFlags is the all-bits test,
			//and `static virtual int x;` carries no NF_Const to satisfy it.
			if (!sn.IsImported()
				&& field.IntersectFlags(NF_Static | NF_Const))
				CheckClassFieldStaticContract(m_Env, sn, field);
			//0.9.0 semantic restriction: class field names may not
			//reuse visible type names. v0.13.13b D-1 exempts module
			//variables (holder fields): a module variable coexists with
			//a same-spelled visible type name — the value binding does
			//not shadow the type binding; type and value positions
			//resolve by context (spec D-1, manual §3.6).
			if (!field.ContainFlags(NF_ModuleVar))
				RejectTypeNameVariable(field.Name(), sn, sn,
					field.Location());
			field.Accept(*m_pVisitor);
			//v0.12.4 D6: the sealed surface of a const class. Runs after
			//the field's type resolved (the Accept dispatch above).
			if (sn.IsConstAggregate())
				CheckConstAggregateFieldSurface(m_Env, sn, "class", field);
		}
	}
}

void StatementResolveAccessor::Access(SnClassField &sn)
{
	NLANG_ASSERT(m_pVisitor);
	if (sn.Type())
		sn.Type()->Accept(*m_pVisitor);
	//v0.12.6 D1: a static field's initializer is lazy runtime code (D2),
	//not a compile-time instance default — the constant-surface check
	//does not apply; the synthesized $staticInit store type-checks it
	//through the ordinary assignment machinery. The exception is the
	//foldable static const (v0.12.6 Task 7): its initializer folds at
	//compile time with no runtime store, and StaticConstFoldsAtCompileTime
	//asserts the declaration check rejects what the fold surface rejects
	//(the null×string sentinel) — so the check must actually run here.
	if (sn.ContainFlags(NF_Static))
	{
		if (StaticConstFoldsAtCompileTime(sn))
			CheckConstantValueSurface(m_Env, sn, sn.Initializer(),
				*sn.EvalDataType(), "constant");
		return;
	}
	//0.9.11 D4: the field's type expression resolved in the earlier
	//ResolveDataTypes pass, so the initializer's constant surface is
	//checkable here. Interface constants never reach this arm (the
	//interface decl arm walks only functions); their contract checks
	//the same surface through CheckInterfaceConstantContract.
	CheckFieldInitializer(m_Env, sn);
}

//Phase 9d: walk the SuperClass chain of t (if any). Returns true if any
//ancestor class is named "Exception" (case-sensitive). Also returns true
//when t itself is "Exception".
bool StatementResolveAccessor::IsExceptionSubclass(SnField *t)
{
	if (!t)
		return false;
	//Catch types are always class-typed (resolved by SnClassDecl).
	auto pClass = dynamic_cast<SnClassDecl*>(t);
	if (!pClass)
		return false;
	SnClassDecl *cur = pClass;
	while (cur) {
		if (cur->Name() == "Exception")
			return true;
		cur = cur->SuperClass();
	}
	return false;
}

} //namespace nlang
