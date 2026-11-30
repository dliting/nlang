/*---
    ExprResolverBuiltinClasses.cpp — 内建类单例机器（ByteStream/FileStream）
    与预置包类声明查找（FindPreludeClassDecl/EnsureImplicitObjectSuperclass，
    2026-10-27 尺寸守卫触发的拆分）。Object 随内建类真源化（Task 5）声明化
    退役：预置包声明经作用域链解析，无单例。
---*/
#include "ExprResolver.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include "InheritanceCycleGuard.hpp"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/core/Intrinsics.h>
#include <map>

namespace nlang
{

//Canonical SnClassDecl instances for built-in classes. These must be
//singletons WITHIN A BUILD so that CalcTypeDistance's pointer identity
//check works across all resolution sites (type names, new expressions,
//member calls); the singletons live in the build's
//SyntheticBuiltinRegistry (a process-global would keep pointers alive
//past the tree they were created against). Channel needs no stand-in:
//it exists only as Channel<T>, a generic instantiation created by
//GetGenericClassDecl. Mutex/Semaphore, Thread and Object lost their
//stand-ins to the builtin-decls migration — Object is declared in the
//stdlib/lang.n prelude, Mutex/Semaphore and Thread in the
//concurrency packages (stdlib/concurrent.n, stdlib/thread.n since the
//v0.12.3 import boundary).

//On-demand created decls (built-in classes, generic instantiations) take
//the caller's location when one exists. That location is polymorphic —
//a parser-created ScriptLocation for source nodes, the imported-module
//location for v1.12 stub nodes — so it must flow through the
//ISourceLocation interface (SyntaxNode clones whatever it receives).
//Punning it to ScriptLocation reads past the end of the smaller
//imported-location object.
const ISourceLocation& DeclLocation(const ISourceLocation* pLoc,
	ScriptLocation& fallback)
{
	return pLoc ? *pLoc : fallback;
}

//Precondition: name passes IsBuiltinClassName. Returns nullptr for any
//other name (defensive — callers skip resolution and the identifier
//surfaces as a normal unresolved-name error).
SnClassDecl* GetBuiltinClassDecl(ModuleRegistry& reg,
	const std::string& name, const ISourceLocation* pLoc)
{
	if (!IsBuiltinClassName(name))
		return nullptr;
	auto& synthetics = reg.SyntheticBuiltins();
	if (SnClassDecl* pExisting = synthetics.FindBuiltinClass(name))
		return pExisting;
	auto* pName = new std::string(name);
	auto* pMembers = new PtrList<SnField>();
	ScriptLocation fallback;
	auto* pClass = new SnClassDecl(pName, nullptr, pMembers,
		DeclLocation(pLoc, fallback));
	pClass->SetBuiltinClass();
	synthetics.AdoptBuiltinClass(name, pClass);
	return pClass;
}

SnClassDecl *FindPreludeClassDecl(const ModuleRegistry &reg,
	const std::string &name)
{
	SnNamespace *pRoot = TheAST().Root();
	if (!pRoot)
		return nullptr;
	auto range = pRoot->Members().NameDict().equal_range(name);
	for (auto iField = range.first; iField != range.second; ++iField)
	{
		SnField &member = *iField->second;
		if (member.Kind() != NK_ClassDecl)
			continue;
		const uint32_t owner = reg.OwnerOf(member);
		if (owner != ModuleRegistry::NO_OWNER && reg.IsPreludeModule(owner))
			return static_cast<SnClassDecl *>(&member);
	}
	return nullptr;
}

//Face-holder classes (v0.12.2, spec D10): String/Array declare the
//method faces of the string keyword and array types. They have no
//instances and no virtual dispatch shapes, so they stay out of the
//class hierarchy — no implicit Object base. This also keeps their
//equals/getHashCode/toString out of the virtual-contract bijection:
//PropagateVirtualOverrides matches by name + param COUNT, so a based
//String would collide with Object.equals(Object) (the
//ovsig_equals_mismatch probe pins that rejection for user classes).
//The unqualified-name predicate is inline in BuiltinNames.h.
bool IsPreludeFaceClass(const ModuleRegistry &reg, const SnClassDecl &sn)
{
	//v0.12.7: Array<E> instantiations are real types (the single array
	//type's generic spelling) — only the bare face name is gated. The
	//template declaration itself still trips the gate, so bare "Array"
	//keeps its actionable diagnostic.
	if (sn.IsGenericInstantiation())
		return false;
	return IsPreludeFaceClassName(sn.Name())
		&& &sn == FindPreludeClassDecl(reg, sn.Name());
}

//Usage hint completing "Use the … instead." for the face diagnostics.
static const char *FaceUsageHint(const std::string &faceName)
{
	return faceName == "String" ? "string keyword"
		: "array syntax (e.g. int[]) or Array<elem>";
}

//v0.12.2 face-misuse gate: one diagnostic shape for every position a
//prelude face class (String/Array) must not occupy — szWhat completes
//"it cannot be …" ("used as a type", "extended", "constructed").
//Prelude identity only: a user's own same-name class is a legal type
//and never trips this gate. True = the field is a face class and the
//error was logged (the caller keeps the construct out of the bind).
bool RejectPreludeFaceUse(BuildEnvironment &env, SnField *pField,
	const ISourceLocation *pLoc, const char *szWhat)
{
	if (!pField || pField->Kind() != NK_ClassDecl)
		return false;
	auto &clazz = static_cast<SnClassDecl &>(*pField);
	if (!IsPreludeFaceClass(env.Registry(), clazz))
		return false;
	env.Log(CLL_Error, pLoc,
		"\"%s\" is a builtin face class; it cannot be %s. Use the %s "
		"instead.", clazz.Name().c_str(), szWhat,
		FaceUsageHint(clazz.Name()));
	return true;
}

void EnsureImplicitObjectSuperclass(SnClassDecl &sn,
	const ModuleRegistry &reg)
{
	if (sn.SuperName() || sn.SuperClass())
		return;
	//Face classes stay rootless (spec D10) — identity check, so a user
	//class named String still gets Object like any other class.
	if (IsPreludeFaceClass(reg, sn))
		return;
	SnClassDecl *pObject = FindPreludeClassDecl(reg, "Object");
	if (!pObject || pObject == &sn)
		return;
	sn.SuperClass(pObject);
}

//v0.13.15 C2 ruling: a generic base's enum-typed argument is refused at
//the declaration. The wire's TypeDesc enum arm degrades to RTK_Int32
//with no index (CompiledModule has no enum name table), so the v2.27
//superclass edge cannot carry the enum's identity — a later
//`as Box<Color>` against such a base would compare "int" against
//"Color" and false-negative. The descriptor channel keeps enum names
//(BuildTypeArgOf), so non-base uses (List<Color>) stay legal; the
//refusal is scoped to the edge channel. Recursive: a nested
//instantiation's enum argument degrades the same way.
namespace
{
void ScanEnumBaseArg(BuildEnvironment &env, SnClassDecl &sn,
	SnClassDecl &inst)
{
	for (SnField *pArg : inst.GenericTypeArgs())
	{
		if (!pArg)
			continue;
		if (pArg->Kind() == NK_EnumDecl)
		{
			env.LogClassLevelDiag(sn.SuperName(), CLL_Error,
				sn.SuperName()->Location(),
				"The generic base \"%s\" cannot take the enum type "
				"argument \"%s\" (the superclass edge serializes enum "
				"arguments as int32, losing the name).",
				inst.Name().c_str(), pArg->Name().c_str());
			return;
		}
		if (pArg->Kind() == NK_ClassDecl
			&& static_cast<SnClassDecl*>(pArg)->IsGenericInstantiation())
			ScanEnumBaseArg(env, sn, *static_cast<SnClassDecl*>(pArg));
	}
}
} //namespace

void RejectEnumBaseArguments(BuildEnvironment &env, SnClassDecl &sn)
{
	SnClassDecl *pSuper = sn.SuperClass();
	if (pSuper && pSuper->IsGenericInstantiation() && sn.SuperName())
		ScanEnumBaseArg(env, sn, *pSuper);
}

//v0.12.4 D1 (user ruling 2026-10-31), both directions: const classes
//are extended by const classes only. A sealed base with a mutable
//subclass would need per-subclass seal bookkeeping; a const subclass
//of a mutable base is sealed in name only — the base's own
//constructors and methods keep writing the inherited fields. Object
//is the exempt hierarchy root: it declares no fields, and every const
//class reaches it. Fires on the first binding only (the != guard
//holds either way — later re-bindings skip).
namespace
{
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

//The resolved SuperName's shared binding contract — the expression
//pass (ExprResolveAccessor::Access), the class pass (ResolveClassBases)
//and the generic-instantiation completion (CompleteTemplateForInstantiation,
//which can fire ahead of the class pass) are its three callers; one
//authority so the face reject, the cycle refusal, the const-inheritance
//check and the enum-argument refusal cannot drift between binding
//sites. Face bases are rejected — the class stays baseless (faces own
//no instances or dispatch shapes to inherit).
void BindSuperclassIfClass(BuildEnvironment &env, SnClassDecl &sn)
{
	if (!sn.SuperName()->IsResolved())
		return;
	auto pSuperField = sn.SuperName()->Field();
	if (pSuperField && pSuperField->Kind() == NK_ClassDecl
		&& RejectPreludeFaceUse(env, pSuperField,
			sn.SuperName()->Location(), "extended"))
	{
	}
	else if (pSuperField && pSuperField->Kind() == NK_ClassDecl)
	{
		auto *pSuperDecl = static_cast<SnClassDecl*>(pSuperField);
		//v0.13.15: cycle refusal is part of the BINDING contract, not a
		//post-resolution check — the resolution phase's chain-walking
		//consumers (static-init need memo, dispatch search, base-name
		//resolution itself) run before any checks pass and hang or
		//overflow on a cyclic SuperClass link. Refusing the edge here
		//keeps the bound graph acyclic at every moment (the invariant
		//all ~20 chain walkers rely on); the checks pass re-verifies as
		//a backstop. Both callers of this contract (the class pass and
		//the generic completion) get the guard — the template-level
		//mutual shapes refuse here first, which also starves the
		//instantiation cascade its re-drive.
		std::vector<SnClassDecl*> cyclePath;
		if (BaseEdgeClosesCycle(env, sn, pSuperDecl, cyclePath))
		{
			env.LogClassLevelDiag(sn.SuperName(), CLL_Error,
				sn.SuperName()->Location(),
				"Circular class inheritance: %s.",
				FoldCyclePathToTemplates(env, cyclePath).c_str());
			return;
		}
		CheckConstInheritance(env, sn, *pSuperDecl);
		sn.SuperClass(pSuperDecl);
		//v0.13.15 C2: the wire-side enum degrade makes enum base
		//arguments unspellable at a cast site — refuse them at the
		//binding (the memoized diag keeps every re-binding pass to
		//one report).
		RejectEnumBaseArguments(env, sn);
	}
	else
		env.LogClassLevelDiag(sn.SuperName(), CLL_Error,
			sn.SuperName()->Location(),
			"\"%s\" is not a class type.", sn.SuperName()->ToString().c_str());
}

//--- static faces on builtin generic type names --------------------------------

//The shared resolver/backend face table (Future.selectAny today). The
//resolver's arm gates and arity-checks from these rows; the backend's
//emission reads the intrinsic id from the SAME row and never evaluates
//the qualifier — one row, one identity, no duplicated dispatch. The
//binding table (BindingTable.cpp) derives its static-face binding rows
//from this table too, so a second face lands in exactly one
//hand-maintained place.
static const BuiltinStaticFace s_Faces[] = {
	{"thread", kBuiltinFutureTypeName, "selectAny",
		INTR_Future_SelectAny, 1},
};

//Every face row (the derivation input for the binding table's
//static-face rows).
const BuiltinStaticFace* BuiltinStaticFaces(size_t& count)
{
	count = sizeof(s_Faces) / sizeof(s_Faces[0]);
	return s_Faces;
}

const BuiltinStaticFace* FindBuiltinStaticFace(const std::string& typeName,
	const std::string& methodName)
{
	for (const auto& face : s_Faces)
		if (typeName == face.typeName && methodName == face.methodName)
			return &face;
	return nullptr;
}

//The face qualifier singletons (one per face type name), created like
//GetBuiltinClassDecl's singletons above — SetBuiltinClass marks them
//synthetic — but deliberately OUTSIDE IsBuiltinClassName: bare `Future`
//must stay rejected in every type position (a generic type needs
//arguments). The decl exists solely as the outer identifier's binding
//so the tree resolves fully; pointer identity against it is the
//codegen marker (the backend never emits the qualifier as a value).
//Per-build singletons (the build's SyntheticBuiltinRegistry) — the
//pointer identity they exist for only means anything within one build.
SnClassDecl* BuiltinStaticFaceClassDecl(ModuleRegistry& reg,
	const std::string& typeName)
{
	auto& synthetics = reg.SyntheticBuiltins();
	if (SnClassDecl* pExisting = synthetics.FindFaceClass(typeName))
		return pExisting;
	auto* pName = new std::string(typeName);
	auto* pMembers = new PtrList<SnField>();
	ScriptLocation fallback;
	auto* pClass = new SnClassDecl(pName, nullptr, pMembers,
		DeclLocation(nullptr, fallback));
	pClass->SetBuiltinClass();
	synthetics.AdoptFaceClass(typeName, pClass);
	return pClass;
}

//Non-creating probe: null until the resolver created this type name's
//qualifier (codegen's pointer-identity check consults it).
SnClassDecl* FindBuiltinStaticFaceClassDecl(const ModuleRegistry& reg,
	const std::string& typeName)
{
	return reg.SyntheticBuiltins().FindFaceClass(typeName);
}
} //namespace nlang
