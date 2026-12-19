/*--- ExprResolverGenericUse.cpp — 泛型使用的解析：Name<Args> 引用的
    实参收集、实参域检查与合成func/声明模板的路由。
    从 ExprResolverTypes.cpp 抽取（文件规模守卫驱动的拆分，零行为变化）；
    查找落空诊断与比较读法营救再拆至 ExprResolverGenericMiss.cpp。
---*/
#include "ExprResolver.h"
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "ScriptLocation.h"
#include "ScriptParser.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "BuiltinNames.h"
#include "ModuleRegistry.h"
#include "ModuleBuilderChecks.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <memory>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//v0.13.9 phase 3: the func instantiation's & marks, same discipline as
//the out flags (expression-level NF_Ref, node-stored).
const std::vector<uint8>& GetGenericRefFlags(SnClassDecl* pClass)
{
	static const std::vector<uint8> s_empty;
	return pClass ? pClass->GenericRefFlags() : s_empty;
}

//Type arguments of a generic instantiation (List<T> → {T}, Dict<K,V> →
//{K,V}; empty otherwise). Every creation — synthetic AND declared — sets
//GenericTypeArgs on the node itself; the historical process-global side
//table (whose fallback branch no creation could ever miss) is gone with the
//per-build registry.
std::vector<SnField*> GetGenericTypeArgs(SnClassDecl* pClass)
{
	if (pClass && pClass->IsGenericInstantiation())
		return pClass->GenericTypeArgs();
	return {};
}

//v0.13.20 Task 4 fix round: the per-argument extraction/validation tail
//of TryResolveGenericTypeArgs (the size-guard split of the convergence
//point's loop body — the resolve step stays above, the reject comments
//move verbatim). True = the argument is appended to typeArgs/refFlags.
static bool TryExtractValidatedTypeArg(BuildEnvironment &env,
	SnFieldExpr *pTA, const std::string &baseName,
	std::vector<SnField*> &typeArgs, std::vector<uint8> &refFlags)
{
	auto *pField = pTA->Field();
	if (!pField)
	{
		env.LogClassLevelDiag(pTA, CLL_Error, pTA->Location(),
			"Type argument %s has no resolved field.",
			pTA->ToString().c_str());
		return false;
	}
	if (RejectInvalidTypeArg(env, pTA, baseName, typeArgs.empty()))
		return false;
	//v0.13.16 Task 5 (D-1): the `&` mark rides func spellings legally,
	//but a type-argument position cannot carry it — TypeArgDesc has no
	//ref bit, so a marked signature would equate with its by-value
	//twin. One throat for every arm (declared templates, synthetics,
	//invoke heads, imported-instantiation stubs).
	if (RejectRefParamTypeArg(env, pTA, baseName))
		return false;
	//v0.12.2 face gate: a type argument is a type position too —
	//face classes (`List<String>`) have no element layout. One
	//throat for every arm: the built-in generics, the declared
	//templates, and the Func creation all resolve through here.
	if (RejectPreludeFaceUse(env, pField, pTA->Location(),
		"used as a type"))
		return false;
	//0.7.3 B: the resolved field above IS the type identity — an
	//array-typed argument carries the interned SnArrayTypeToken
	//(same intern channel as declarations), so the key, the display
	//name and every consumer read array-ness off the token itself.
	typeArgs.push_back(pField);
	//v0.13.9 phase 3: the & mark rides the argument expression the
	//same way — func<int, int&> must key apart from func<int, int>.
	refFlags.push_back(pTA->ContainFlags(NF_Ref) ? 1 : 0);
	return true;
}

//Type-argument collection of Access(SnGenericTypeExpr&): resolves each
//argument in the caller's scope and gathers the canonical fields plus
//the parallel reference marks. False = a diagnostic is
//logged (unresolvable argument, argument without a field, or the
//reject gate above).
bool ExprResolveAccessor::TryResolveGenericTypeArgs(
	SnGenericTypeExpr &genType, const std::string &baseName,
	std::vector<SnField*> &typeArgs, std::vector<uint8> &refFlags)
{
	for (auto *pTA : genType.TypeArgs())
	{
		if (!pTA) continue;
		//v0.13.20 Task 4 fix round (review F1): the member-receiver
		//carve-out (Access(SnMemberExpr)'s ResolveExplicitHeadInCallerScope)
		//may have already resolved this argument in the caller's scope —
		//the argument carve-out's twin. Skip only the Accept: extraction
		//and validation still run HERE. The type-expression Access
		//entries early-return on IsResolved (idempotent), but a repeat
		//Accept is still avoided: explicit over implicit, and
		//Access(SnIdentifierExpr)'s resolved path re-runs PostResolveCheck
		//and can strip the flag, so a second visit is not guaranteed to
		//be a no-op. This remains the convergence point of every call
		//path.
		if (!pTA->IsResolved())
			pTA->Accept(*m_pVisitor);
		if (!pTA->IsResolved())
		{
			m_Env.LogClassLevelDiag(pTA, CLL_Error, pTA->Location(),
				"Cannot resolve type argument %s.",
				pTA->ToString().c_str());
			return false;
		}
		if (!TryExtractValidatedTypeArg(m_Env, pTA, baseName, typeArgs,
				refFlags))
			return false;
	}
	return true;
}

//The declared-template arm's scope probe: a generic-declaration class
//or interface (0.13.1c) under the unqualified name answers; a TYPE that is
//not a generic declaration is reported back for the miss diagnostics;
//anything else (including no name at all) leaves both outputs null.
SyntaxNode *ExprResolveAccessor::FindDeclaredGenericTemplate(
	const std::string &baseName, SnField **ppNonGenericType)
{
	*ppNonGenericType = nullptr;
	if (!m_pContext)
		return nullptr;
	auto *pProbed = FindTypeNameInAncestor(baseName, *m_pContext,
		*m_pAccessor, false);
	if (pProbed && pProbed->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl*>(pProbed)->IsGenericDeclaration())
		return static_cast<SnClassDecl*>(pProbed);
	if (pProbed && pProbed->Kind() == NK_InterfaceDecl
		&& static_cast<SnInterfaceDecl*>(pProbed)->IsGenericDeclaration())
		return static_cast<SnInterfaceDecl*>(pProbed);
	//v0.13.21: the struct declaration face joins the probe (the caller
	//branches on Kind()).
	if (pProbed && pProbed->Kind() == NK_StructDecl
		&& static_cast<SnStructDecl*>(pProbed)->IsGenericDeclaration())
		return static_cast<SnStructDecl*>(pProbed);
	*ppNonGenericType = pProbed;
	return nullptr;
}

//v0.13.14 (D1c): the declared-template lookup's module-anchored arm —
//a qualified base (lib.Box<int>) never runs the local scope probe, so
//a same-named consumer template cannot shadow the import. Mirrors
//Access(SnQualifiedTypeExpr)'s head: the longest known module prefix
//(BlameModulePath), the single-point import gate (a stub-synthesized
//node's owner is the external module, so the import's own spelling
//bypasses the consumer gate), and the admitted-module lookup. A hit
//that is not a generic declaration flows back through the same miss
//channel as the scope probe (ppNonGenericType), keeping the "not
//generic" wording one.
SyntaxNode *ExprResolveAccessor::FindModuleAnchoredGenericTemplate(
	SnGenericTypeExpr &genType, SnQualifiedTypeExpr &base,
	SnField **ppNonGenericType)
{
	*ppNonGenericType = nullptr;
	const auto &segs = base.Segments();
	if (base.IsMalformed() || segs.size() < 2)
	{
		m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
			"Malformed qualified type reference.");
		return nullptr;
	}
	std::vector<std::string> moduleSegs(segs.begin(), segs.end() - 1);
	if (RejectQualifiedTypeThroughType(base, moduleSegs))
		return nullptr;
	const std::string nsPath = BlameModulePath(moduleSegs);
	auto &reg = m_Env.Registry();
	const uint32_t curModule = reg.OwnerOfContext(genType);
	if (!reg.ImportGateAllows(curModule, nsPath))
	{
		RejectUnimportedModuleForType(genType.Location(), nsPath,
			base.TypeName());
		return nullptr;
	}
	bool bDenied = false;
	SnField *pType = FindAdmittedModuleType(reg, nsPath, base.TypeName(),
		curModule, bDenied);
	if (pType == nullptr)
	{
		m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
			"Type '%s' is not a member of package '%s'.",
			base.TypeName().c_str(), nsPath.c_str());
		return nullptr;
	}
	if (pType->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl*>(pType)->IsGenericDeclaration())
		return static_cast<SnClassDecl*>(pType);
	if (pType->Kind() == NK_InterfaceDecl
		&& static_cast<SnInterfaceDecl*>(pType)->IsGenericDeclaration())
		return static_cast<SnInterfaceDecl*>(pType);
	//v0.13.21: the struct declaration face joins the module-anchored
	//arm (the scope probe's contract verbatim).
	if (pType->Kind() == NK_StructDecl
		&& static_cast<SnStructDecl*>(pType)->IsGenericDeclaration())
		return static_cast<SnStructDecl*>(pType);
	*ppNonGenericType = pType;
	return nullptr;
}

//The declared-template arm's miss diagnostics (LogDeclaredGenericMiss,
//the value-head arm, the comparison rescue) live in
//ExprResolverGenericMiss.cpp (the file-size guard split).

//The declared-template arm's interface face (`interface I<T>` +
//`I<Args>`): implements entries and every expression-position use share
//the one Access throat, so the implements clause binds the INSTANTIATED
//interface and the completeness check reads substituted signatures.
//False = a diagnostic is logged.
bool ExprResolveAccessor::TryResolveDeclaredGenericInterfaceInstance(
	SnGenericTypeExpr &genType, const std::string &baseName,
	SnInterfaceDecl &tmpl)
{
	const size_t expected = tmpl.TypeParamNames().size();
	if (genType.TypeArgs().size() != expected)
	{
		m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
			"The generic interface \"%s\" expects %zu type "
			"argument(s), but got %zu.",
			baseName.c_str(), expected, genType.TypeArgs().size());
		return false;
	}
	std::vector<SnField*> typeArgs;
	std::vector<uint8> refFlags;
	//No multi-slot gate here: an interface carries no value storage —
	//its T-typed members are signature positions only, so every
	//argument kind is a legal substitution.
	if (!TryResolveGenericTypeArgs(genType, baseName, typeArgs, refFlags))
		return false;
	auto *pInstance = GetDeclaredGenericInterfaceDecl(tmpl, typeArgs,
		genType.Location());
	if (!pInstance)
		return false;
	ResolveFieldExprAs(genType, pInstance);
	return true;
}

//Access(SnGenericTypeExpr&)'s declared-template arm, class face: the
//template row's parameter list checks the arity, the instantiation is
//created (cached) and bound, and the reference-formal warning fires
//per spelling site. False = a diagnostic is logged.
bool ExprResolveAccessor::TryResolveDeclaredGenericClassInstance(
	SnGenericTypeExpr &genType, const std::string &baseName,
	SnClassDecl &tmpl)
{
	const size_t expected = tmpl.TypeParamNames().size();
	if (genType.TypeArgs().size() != expected)
	{
		m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
			"The generic class \"%s\" expects %zu type argument(s), "
			"but got %zu.",
			baseName.c_str(), expected, genType.TypeArgs().size());
		return false;
	}
	std::vector<SnField*> typeArgs;
	std::vector<uint8> refFlags;
	if (!TryResolveGenericTypeArgs(genType, baseName, typeArgs, refFlags))
		return false;
	//v0.13.13a D-2(b): no shape rejection here anymore. v0.12.3 rejected
	//multi-slot type arguments (function values) for user templates;
	//v0.13.0 D3 admitted structs through the deep copy every boundary
	//(call formals, local binds, field stores, foreach) runs through the
	//substituted type, and D-2 admits function values the same way — a
	//function value lands in one handle slot like any class value.
	auto *pInstance = GetDeclaredGenericClassDecl(tmpl, typeArgs,
		genType.Location());
	if (!pInstance)
		return false;
	//D9 fork warning: a template member writing through a T& formal is
	//only visible to the caller when T binds a by-slot-copy type; for
	//identity types the write reaches the local formal alone. One
	//warning per spelling site (this resolver pass runs once per site).
	WarnIdentityRefFormals(m_Env, tmpl, typeArgs, genType.Location());
	ResolveFieldExprAs(genType, pInstance);
	return true;
}

//Access(SnGenericTypeExpr&)'s declared-template arm, struct face
//(v0.13.21): the template row's parameter list checks the arity, the
//synthesized shell is created (cached) and bound. The open-position
//refusal lives in the mint throat (spec D-2 — a struct row cannot
//close over a placeholder). False = a diagnostic is logged.
bool ExprResolveAccessor::TryResolveDeclaredGenericStructInstance(
	SnGenericTypeExpr &genType, const std::string &baseName,
	SnStructDecl &tmpl)
{
	const size_t expected = tmpl.TypeParamNames().size();
	if (genType.TypeArgs().size() != expected)
	{
		m_Env.LogClassLevelDiag(&genType, CLL_Error, genType.Location(),
			"The generic struct \"%s\" expects %zu type "
			"argument(s), but got %zu.",
			baseName.c_str(), expected, genType.TypeArgs().size());
		return false;
	}
	std::vector<SnField*> typeArgs;
	std::vector<uint8> refFlags;
	if (!TryResolveGenericTypeArgs(genType, baseName, typeArgs, refFlags))
		return false;
	auto *pInstance = GetDeclaredGenericStructDecl(tmpl, typeArgs,
		genType.Location());
	if (!pInstance)
		return false;
	//D9 fork warning, struct twin: a ctor formal written through T&
	//warns the same identity-binding fork the class face names.
	WarnIdentityRefFormals(m_Env, tmpl, typeArgs, genType.Location());
	ResolveFieldExprAs(genType, pInstance);
	return true;
}

//Access(SnGenericTypeExpr&)'s declared-template arm (`class Box<T>` +
//`Box<int>`): the base must name a generic-declaration class or
//interface in scope; the lookup runs bare or module-anchored, the miss
//diagnoses every other answer, and the per-family body checks arity
//and creates the instantiation. False = a diagnostic is logged.
bool ExprResolveAccessor::TryResolveDeclaredGenericInstance(
	SnGenericTypeExpr &genType, const std::string &baseName)
{
	//Every answer other than a declared generic template is diagnosed
	//by the miss path.
	SnField *pNonGenericType = nullptr;
	SyntaxNode *pTemplate = nullptr;
	//v0.13.14 (D1c): a qualified base (lib.Box<int>) is the
	//module-anchored spelling — the stub-side synthesis of an imported
	//instantiation and the qualified grammar's type position (Task 5).
	//The bare spelling keeps the scope probe.
	if (genType.Base()->Kind() == NK_QualifiedTypeExpr)
		pTemplate = FindModuleAnchoredGenericTemplate(genType,
			*static_cast<SnQualifiedTypeExpr*>(genType.Base()),
			&pNonGenericType);
	else
		pTemplate = FindDeclaredGenericTemplate(baseName,
			&pNonGenericType);
	if (!pTemplate)
		return LogDeclaredGenericMiss(genType, baseName, pNonGenericType);
	if (pTemplate->Kind() == NK_InterfaceDecl)
		return TryResolveDeclaredGenericInterfaceInstance(genType,
			baseName, *static_cast<SnInterfaceDecl*>(pTemplate));
	//v0.13.21: the struct face — arity check and the mint (the
	//open-position gate lives in the throat).
	if (pTemplate->Kind() == NK_StructDecl)
		return TryResolveDeclaredGenericStructInstance(genType, baseName,
			*static_cast<SnStructDecl*>(pTemplate));
	return TryResolveDeclaredGenericClassInstance(genType, baseName,
		*static_cast<SnClassDecl*>(pTemplate));
}

void ExprResolveAccessor::Access(SnGenericTypeExpr &genType)
{
	if (genType.IsResolved())
		return;

	auto *pBase = genType.Base();
	NLANG_ASSERT(pBase);
	std::string baseName = pBase->ToString();
	//D4 routing split: only func creates synthetically now — the four
	//generic prelude names resolve through their declared templates
	//(Promise precedent). IsBuiltinGenericTypeName remains the
	//SCANNER's flag set only.
	if (baseName != kBuiltinFuncTypeName)
	{
		TryResolveDeclaredGenericInstance(genType, baseName);
		return;
	}

	std::vector<SnField*> typeArgs;
	std::vector<uint8> refFlags;
	if (!TryResolveGenericTypeArgs(genType, baseName, typeArgs, refFlags))
		return;

	auto *pSynClass =
		GetGenericClassDecl(m_Env.Registry(), baseName,
			typeArgs, refFlags, pBase->Location());
	if (!pSynClass)
	{
		m_Env.Log(CLL_Error, genType.Location(),
			"Generic instantiation %s<...> is not supported in this phase.",
			baseName.c_str());
		return;
	}

	ResolveFieldExprAs(genType, pSynClass);
}

//0.13.1a Task 4 (D4): the call-site value type of a generic free
//function — the template row's return type expression substituted with
//the invoke's inferred arguments, per the established convention (the
//value slot reads the return type expr's resolved Field, exactly what
//SnFunction::EvalDataType yields). The substituted copy is transient:
//the substitution binds its leaves, and the resolved field it yields is
//tree/registry-owned, so the invoke's slot outlives the copy.
//No Access() re-entry here: the copy's static type is the base
//SnFieldExpr, so an Access call static-dispatches to the defaulted
//accessor and asserts regardless of the dynamic kind (the Task 4
//Debug-only crash). Every SubstituteTypeExpr arm already owns the
//copy's resolution — a resolved source leaf resolves the copy via
//ResolveFieldExprAs/token interning/an explicit Access on the precise
//SnGenericTypeExpr static type, and an unresolved source leaf stays
//unresolved on purpose (the template row's own diagnostic already
//fired; re-resolving the name at the call site would consult the
//wrong scope).
void ExprResolveAccessor::SubstituteInvokeReturnType(
	SnInvokeExpr& invoke, SnFunction& func)
{
	if (!func.HasReturn() || !func.ReturnType())
		return;
	std::unique_ptr<SnFieldExpr> pRetCopy(
		SubstituteTypeExpr(*func.ReturnType(),
			invoke.InferredTypeArgs(), func));
	if (!pRetCopy)
		return;
	if (pRetCopy->IsResolved())
		invoke.EvalDataType(pRetCopy->Field());
}

//v0.13.20 Task 3: the resolved-copy tail of SubstituteGenericTypeExpr
//(its twin context is the free-function arm above — a call-site
//substitution never re-derives identity from scope). The source's
//resolution already fixed the template identity, so the copy
//instantiates THAT row directly: the resolved instance answers its
//template (InstanceOf / InstanceOfInterface) and the per-family body
//re-runs on the copy's own substituted arguments. The name probe
//(Access) runs in the ACCESSOR'S context, and the substitute can fire
//in a detached one — a member-call receiver's EvalDataType is a
//detached instantiation (registry-owned, no parent chain), so a
//method's `List<R>` return re-substituted at the call site probed
//"List" from the instance and died "Cannot resolve the type" though
//the row was in plain sight at the declaration. Bind-at-declaration
//semantics — the identity travels with the substitution (javac's
//member-copy model). A resolved source whose field is not a declared
//instantiation (the func synthetic) keeps the probe; its creation
//sites always sit on a live scope chain.
void ExprResolveAccessor::SubstituteResolvedGenericType(
	SnGenericTypeExpr& copy, const SnGenericTypeExpr& src)
{
	auto* pSrcField = src.Field();
	if (!pSrcField)
	{
		Access(copy);
		return;
	}
	auto& generics = m_Env.Registry().DeclaredGenerics();
	const std::string baseName = src.Base()->ToString();
	if (pSrcField->Kind() == NK_ClassDecl)
	{
		auto* pRow = generics.InstanceOf(
			static_cast<SnClassDecl*>(pSrcField));
		if (pRow)
		{
			TryResolveDeclaredGenericClassInstance(copy, baseName, *pRow);
			return;
		}
	}
	else if (pSrcField->Kind() == NK_InterfaceDecl)
	{
		auto* pRow = generics.InstanceOfInterface(
			static_cast<SnInterfaceDecl*>(pSrcField));
		if (pRow)
		{
			TryResolveDeclaredGenericInterfaceInstance(copy, baseName,
				*pRow);
			return;
		}
	}
	//v0.13.21: the struct shell arm — the copy instantiates the
	//SOURCE shell's template row directly (the class arm's contract;
	//a struct W<T> member cloning Box<T> re-mints Box<int> against
	//the instantiation's own arguments).
	else if (pSrcField->Kind() == NK_StructDecl)
	{
		auto* pRow = generics.InstanceOfStruct(
			static_cast<SnStructDecl*>(pSrcField));
		if (pRow)
		{
			TryResolveDeclaredGenericStructInstance(copy, baseName,
				*pRow);
			return;
		}
	}
	Access(copy);
}

} //namespace nlang
