/*---
    ExprResolverNew.cpp — 分配表达式解析（new/new[]；初始化列表见
    ExprResolverInitList.cpp；构造器选择见 ExprResolverNewCtor.cpp）
    从 ExprResolver.cpp 抽取（2026-09-26 可维护性重构，零行为变化）。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnArrayTypeToken.h"
#include "ScriptLocation.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/compiler/GenericInstanceRegistry.h>
#include "ModuleRegistry.h"
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//Builtin class names: ByteStream, FileStream, Object.
//Phase 9d: Exception hierarchy.
//These don't exist in the AST namespace, so the name won't resolve
//through the normal path. Use the singleton SnClassDecl.
void ExprResolveAccessor::TryResolveBuiltinClassName(
	SnFieldExpr &fieldExpr)
{
	if (fieldExpr.IsResolved())
		return;
	const auto& name = fieldExpr.ToString();
	if (IsBuiltinClassName(name))
		ResolveFieldExprAs(fieldExpr,
			GetBuiltinClassDecl(m_Env.Registry(),
				name, fieldExpr.Location()));
}

//0.13.1c instantiation gate (see ExprResolver.h): an abstract class
//allocates no object; the first obligation (outermost ancestor first)
//names the fix. Created generic instantiations carry the template's
//abstract members and share its superclass, so the same query covers
//them. The flags the walk reads are grammar-time, so the answer is
//independent of class resolution order.
bool ExprResolveAccessor::RejectAbstractInstantiation(
	const SnClassDecl &cls, const ISourceLocation *pLoc)
{
	std::vector<const SnFunction*> abstractObligations;
	cls.CollectAbstractObligations(abstractObligations,
		&m_Env.Registry().DeclaredGenerics());
	if (abstractObligations.empty())
		return false;
	m_Env.Log(CLL_Error, pLoc,
		"Cannot instantiate the abstract class \"%s\": the abstract "
		"method \"%s\" has no implementation.",
		cls.Name().c_str(),
		abstractObligations.front()->Name().c_str());
	return true;
}

//Binds the resolved type declaration to the new-expression. Classes keep
//the Phase 13 func-type rejection (func values come only from function or
//method references, never by-name construction); structs join directly
//(0.9.11 D2). False = the diagnostic was logged, abort resolution.
bool ExprResolveAccessor::BindNewExprType(SnNewExpr &sn, SnField &typeField)
{
	if (typeField.Kind() == NK_ClassDecl)
	{
		auto pClassDecl = static_cast<SnClassDecl*>(&typeField);
		if (IsGenericClassDecl(pClassDecl)
			&& pClassDecl->BaseName() == kBuiltinFuncTypeName)
		{
			m_Env.Log(CLL_Error, sn.Location(),
				"func types cannot be constructed by name; bind a "
				"function or method reference");
			return false;
		}
		//Thread used to gate by-name construction here as a synthesized
		//builtin; as a declared class its empty ctor surface says it all
		//(with-args rejects on the no-constructor arm, the zero-arg form
		//is the legal bare-allocation shape). Mutex/Channel stay
		//constructible (their handles own the resource).
		if (RejectAbstractInstantiation(*pClassDecl, sn.Location()))
			return false;
		sn.ClassDecl(pClassDecl);
	}
	else
	{
		sn.StructDecl(static_cast<SnStructDecl*>(&typeField));
	}
	return true;
}

void ExprResolveAccessor::Access(SnNewExpr &sn)
{
	NLANG_ASSERT(!sn.IsResolved());

	auto pClassName = sn.ClassName();
	NLANG_ASSERT(pClassName);
	pClassName->Accept(*m_pVisitor);
	TryResolveBuiltinClassName(*pClassName);

	if (!pClassName->IsResolved())
		return;

	auto pTypeField = pClassName->Field();
	//0.9.11 D2: struct types join classes on the new-expression path (the
	//direct-init `S name(args);` spelling decomposes into one of these).
	if (!pTypeField
		|| (pTypeField->Kind() != NK_ClassDecl
			&& pTypeField->Kind() != NK_StructDecl))
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"\"%s\" is not a class or struct type.",
			pClassName->ToString().c_str());
		return;
	}

	if (!BindNewExprType(sn, *pTypeField))
		return;
	sn.EvalDataType(pTypeField);
	sn.AddFlags(NF_Resolved);

	//0.9.11 T6: the arguments resolve before the ctor is selected — the
	//overload match reads their types. v0.13.13a D-2(b): the deferred-
	//shape skip, the selection and the binding tail live in the
	//new-expression twin of BindCtorSelection (ResolveExpressionList
	//skips the already-resolved class-name child, so Args() stays
	//safe here).
	BindNewExprCtorSelection(sn, *pTypeField);
}

void ExprResolveAccessor::Access(SnNewArrayExpr &sn)
{
	NLANG_ASSERT(!sn.IsResolved());

	//Resolve element type name.
	auto pElemType = sn.ElementType();
	NLANG_ASSERT(pElemType);
	if (pElemType->IsArrayType())
	{
		//Resolve nested element type for array-of-arrays (future extension).
		m_Env.Log(CLL_Error, sn.Location(),
			"Multi-dimensional arrays are not supported.");
		return;
	}
	pElemType->Accept(*m_pVisitor);
	if (!pElemType->IsResolved())
		return;

	auto pElemField = pElemType->Field();
	if (!pElemField)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"\"%s\" is not a valid array element type.",
			pElemType->ToString().c_str());
		return;
	}

	//Resolve size expression with direct Accept (SnExpressionList wrapping is broken).
	sn.Size()->Accept(*m_pVisitor);
	if (!sn.Size()->IsResolved())
		return;

	//EvalDataType briefly stores the element type, then BindArrayTypeToken
	//overwrites it with the interned array token (the array-valued
	//property). Codegen's array registration reads the AST element type
	//expression, not this slot.
	sn.EvalDataType(pElemField);
	sn.AddFlags(NF_Resolved);
	BindArrayTypeToken(sn);
}

//0.9.0 (Phase A): resolve an unqualified name to a class or struct the way
//Access(SnNewExpr&) resolves its type name (builtin table first, then
//the scope chain), but as a silent probe — a miss must not add a second
//diagnostic next to the caller's own failure text. Null = the name does
//not address a constructible type (the caller falls through to its
//generic failure). 0.9.11 D2: structs join classes as targets.
SnField *ExprResolveAccessor::ProbeCtorType(const std::string &name,
	const ISourceLocation *pLoc)
{
	if (IsBuiltinClassName(name))
		return GetBuiltinClassDecl(m_Env.Registry(), name, pLoc);
	//0.9.12 D-new-6: a ctor-call position names a *type*, so the scope
	//walk must skip value hits instead of stopping at the first one —
	//inside the class the name is shadowed by its own constructor
	//member, and FindFieldInAncestor would return that member, fail
	//the kind check and answer null (the class could never be built
	//from its own methods). FindTypeNameInAncestor keeps walking past
	//the ctor member to the type binding.
	auto *pField = FindTypeNameInAncestor(name, *m_pContext, *m_pAccessor,
		false);
	if (pField && (pField->Kind() == NK_ClassDecl
		|| pField->Kind() == NK_StructDecl))
	{
		return pField;
	}
	//0.9.0: `P(args)` with `using P = Point;` — the invoke callee sits in
	//expression position, where the alias pre-pass never expands; probe
	//the TU alias table last. Silent on a miss: the caller owns the
	//generic failure text.
	return ProbeAliasType(name, pLoc);
}

//TryResolveCtorInvoke's no-class arm, and the module-qualified twin's
//reject (TryResolveQualifiedCtorInvoke): a builtin generic name is
//rejected with the fix-naming diagnostic. Since the phase-2
//source-of-truth migration List/Dict/Channel/Future are declared
//templates the probe resolves (a user class of the same name shadows
//them and constructs too) — only func still reaches the bare arm (no
//declaration can ever exist). True = consumed.
bool ExprResolveAccessor::RejectBareGenericCtorInvoke(
	SnInvokeExpr &snInvoke)
{
	if (!IsBuiltinGenericTypeName(snInvoke.CalleeName()))
		return false;
	m_Env.Log(CLL_Error, snInvoke.Location(),
		"generic class \"%s\" cannot be constructed by bare name; "
		"use [] or {} with a typed declaration",
		snInvoke.CalleeName().c_str());
	return true;
}

//TryResolveCtorInvoke's declared-generic arm: the probe names the
//TEMPLATE; the instance comes from the assign-published target type
//(`Box<int> b = Box();` — the same channel the builtin Channel ctor
//uses). Null = rejected with the named diagnostic (consumed).
SnClassDecl *ExprResolveAccessor::ResolveDeclaredGenericCtorTarget(
	SnInvokeExpr &snInvoke, SnClassDecl &tmpl)
{
	auto *pTarget = m_pAssignTargetHint;
	m_pAssignTargetHint = nullptr;
	auto *pTargetType = pTarget ? pTarget->EvalDataType() : nullptr;
	auto *pInstance = (pTargetType
		&& pTargetType->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl*>(pTargetType)->IsGenericInstantiation()
		&& m_Env.Registry().DeclaredGenerics().InstanceOf(
			static_cast<SnClassDecl*>(pTargetType)) == &tmpl)
		? static_cast<SnClassDecl*>(pTargetType) : nullptr;
	if (!pInstance)
	{
		m_Env.Log(CLL_Error, snInvoke.Location(),
			"generic class \"%s\" cannot be constructed by bare "
			"name; declare a typed target like %s<...> v = %s();",
			tmpl.Name().c_str(), tmpl.Name().c_str(),
			tmpl.Name().c_str());
	}
	return pInstance;
}

namespace
{

//The bare-name rejection's instantiation spelling ("Pair<K, V>") — the
//template name with its parameter names, comma-space joined (the
//frozen D-4 wording quotes it as the fix).
std::string GenericStructInstantiationSpelling(const SnStructDecl &st)
{
	std::string spelling = st.Name();
	spelling += "<";
	const auto &params = st.TypeParamNames();
	for (size_t i = 0; i < params.size(); ++i)
	{
		if (i)
			spelling += ", ";
		spelling += params[i];
	}
	spelling += ">";
	return spelling;
}

} //namespace

//v0.13.21 (spec D-4): the shared bare-name generic-struct rejection of
//the bare and module-qualified ctor invoke paths — layout is
//per-instantiation, so the instantiation spelling is the only
//admission and the bare name is rejected with the fix. True (with the
//diagnostic logged) when `type` is a generic struct template.
static bool RejectBareGenericStructCtor(BuildEnvironment &env,
	SnField &type, const ISourceLocation *pLoc)
{
	if (type.Kind() != NK_StructDecl
		|| !static_cast<SnStructDecl&>(type).IsGenericDeclaration())
		return false;
	auto &st = static_cast<SnStructDecl&>(type);
	env.Log(CLL_Error, pLoc,
		"generic struct \"%s\" cannot be constructed by bare "
		"name; spell the instantiation: %s(...)",
		st.Name().c_str(),
		GenericStructInstantiationSpelling(st).c_str());
	return true;
}

//Bare `Foo(args)` without new: bind the invoke as a constructor call.
//Runs ONLY in the invoke-resolution failure branch (functions keep
//priority), with the arguments already resolved. True = consumed —
//resolved as a ctor call, or rejected through the shared selection
//diagnostics; false = the name addresses no class, the caller reports
//its own generic failure.
bool ExprResolveAccessor::TryResolveCtorInvoke(SnInvokeExpr &snInvoke)
{
	auto *pTypeDecl = ProbeCtorType(snInvoke.CalleeName(),
		snInvoke.Location());
	if (!pTypeDecl)
		return RejectBareGenericCtorInvoke(snInvoke);
	//v0.12.7: the Array face's dynamic-rank ctor runs BEFORE the face
	//gate (see the helper — success binds, failure is consumed).
	if (TryResolveArrayDynCtorInvoke(snInvoke, pTypeDecl))
		return true;
	//v0.12.2: face classes cannot be constructed — consume with the
	//error so codegen never sees a face-typed allocation.
	if (RejectPreludeFaceUse(m_Env, pTypeDecl, snInvoke.Location(),
		"constructed"))
		return true;
	//Declared-generic construction: swap the template for the
	//assign-published instance; the ordinary ctor tail binds it.
	if (pTypeDecl->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl*>(pTypeDecl)->IsGenericDeclaration())
	{
		auto *pInstance = ResolveDeclaredGenericCtorTarget(snInvoke,
			static_cast<SnClassDecl&>(*pTypeDecl));
		if (!pInstance)
			return true;
		pTypeDecl = pInstance;
	}
	//v0.13.21 (spec D-4): a generic struct has no assign-published
	//target channel — the shared rejection answers with the fix.
	if (RejectBareGenericStructCtor(m_Env, *pTypeDecl, snInvoke.Location()))
		return true;
	//0.13.1c: the bare-ctor spelling gates like the new-expression path.
	if (pTypeDecl->Kind() == NK_ClassDecl
		&& RejectAbstractInstantiation(
			static_cast<SnClassDecl&>(*pTypeDecl), snInvoke.Location()))
		return true;
	//Type binding, kind-decided ctor slot, selection and the deferred-
	//argument binding live in the shared tail (BindCtorSelection).
	BindCtorSelection(snInvoke, *pTypeDecl);
	return true;
}

//The shared tail of TryResolveQualifiedCtorInvoke (and its struct twin):
//run the shared BindCtorSelection tail, then wire the member (0.9.12
//D-new-7: Field() answers "what was called" — bind the selected
//constructor so the invoke-receiver classifier sees a value-producing
//call here, not a type name. EvalDataType answers "what it produces" and
//stays the type. On failed selection (the diagnostic is already logged)
//keep the type binding — SnFieldExpr::IsDataExpr dereferences Field()
//unconditionally).
void ExprResolveAccessor::BindQualifiedCtorTail(SnMemberExpr &snMember,
	SnInvokeExpr &invoke, SnField &type)
{
	auto *pCtor = BindCtorSelection(invoke, type);
	snMember.m_pField = pCtor ? pCtor : &type;
	snMember.EvalDataType(&type);
}

//Module-qualified `shapes.Point(args)` without new: the module table has
//no function of the name and the type table does. Member wiring mirrors
//BindQualifiedInvoke (direct field/type slots; the caller closes the
//member out). 0.9.11 D2: structs join classes as ctor targets.
bool ExprResolveAccessor::TryResolveQualifiedCtorInvoke(SnMemberExpr &snMember,
	SnInvokeExpr &invoke, const std::string &modulePath)
{
	//0.13.8 item 5 (Task 4): admission denial reports the not-a-member
	//wording — falling through would re-advertise the private type.
	bool bDenied = false;
	auto *pType = FindAdmittedModuleType(m_Env.Registry(), modulePath,
		invoke.CalleeName(), m_Env.Registry().OwnerOfContext(invoke),
		bDenied);
	if (bDenied)
	{
		LogModuleTypeNotFound(invoke, invoke.CalleeName(), modulePath);
		return true;
	}
	if (!pType
		|| (pType->Kind() != NK_ClassDecl && pType->Kind() != NK_StructDecl))
	{
		//0.9.0: the qualified twin of the bare-name reject (the same
		//shared rejection — builtin generics own no module declaration
		//(FindModuleType scans unit-owned AST members only), so without
		//this check `shapes.List()` would fall through to the generic
		//function-not-found text; an imported class named List is legal
		//and must construct). Consuming with the logged error mirrors
		//RejectUnimportedModuleCall — the caller's FinishConsumedMember
		//flags the member; codegen stays out.
		return RejectBareGenericCtorInvoke(invoke);
	}
	//0.13.1c: the module-qualified spelling gates like the bare form.
	if (pType->Kind() == NK_ClassDecl
		&& RejectAbstractInstantiation(static_cast<SnClassDecl&>(*pType),
			invoke.Location()))
		return true;
	//v0.13.21: the qualified twin of the bare struct rejection — the
	//module-qualified spelling names the template row, and the
	//instantiation spelling is the only admission.
	if (RejectBareGenericStructCtor(m_Env, *pType, invoke.Location()))
		return true;
	BindQualifiedCtorTail(snMember, invoke, *pType);
	return true;
}

} //namespace nlang