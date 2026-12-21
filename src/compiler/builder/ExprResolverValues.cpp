/*---
    ExprResolverValues.cpp — 值位节点解析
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
#include "ModuleRegistry.h"
#include <nlang/core/TypeArgSpelling.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//v0.13.9 phase 3: the & no-op classification (see ExprResolver.h).
//Identity reference types carry reference semantics already — objects,
//interfaces, and arrays (the interned token covers both bracket and
//Array<E> spellings; container instantiations are class decls). Every
//other type binds a reference with real aliasing semantics.
bool IsRefNoOpType(const SnField *pTypeField)
{
	if (!pTypeField)
		return false;
	const NodeKind kind = pTypeField->Kind();
	return kind == NK_ClassDecl || kind == NK_InterfaceDecl
		|| kind == NK_ArrayTypeToken;
}

//v0.13.9 phase 3: the shared type-argument bypass assert (see
//ExprResolver.h).
void AssertNoRefTypeArgs(const std::vector<SnField *> &typeArgs)
{
	for (auto *pArg : typeArgs)
		NLANG_ASSERT(!pArg || !pArg->ContainFlags(NF_Ref));
}

void ExprResolveAccessor::Access(SnLiteralExpr &sn)
{
	NLANG_ASSERT(sn.IsResolved());
}

//Access(SnNameExpr&)'s bare-generic guard: a generic declaration used
//bare is not a type — only its instantiations are (Box<int>, never bare
//Box). The ctor-call path probes class names separately (ProbeCtorType),
//so construction is unaffected. True = rejected (diagnostic logged).
bool ExprResolveAccessor::RejectBareGenericTypeUse(
	SnFieldExpr &fieldExpr, const ISourceLocation *pLoc)
{
	auto *pBareType = fieldExpr.Field();
	if (!pBareType)
		return false;
	//v0.13.14 (defect 7b): the interface family arm — a bare generic
	//interface name used as a type silently passed before this arm
	//(only NK_ClassDecl was checked); the same spelling rule applies,
	//with the diagnostic naming the interface family.
	if (pBareType->Kind() == NK_InterfaceDecl)
	{
		if (!static_cast<SnInterfaceDecl*>(pBareType)
				->IsGenericDeclaration())
			return false;
		m_Env.LogClassLevelDiag(&fieldExpr, CLL_Error, pLoc,
			"The interface \"%s\" is a generic declaration; provide "
			"type arguments (like %s<int>) at every use.",
			pBareType->Name().c_str(), pBareType->Name().c_str());
		return true;
	}
	if (pBareType->Kind() != NK_ClassDecl
		|| !static_cast<SnClassDecl*>(pBareType)->IsGenericDeclaration())
		return false;
	m_Env.LogClassLevelDiag(&fieldExpr, CLL_Error, pLoc,
		"The class \"%s\" is a generic declaration; provide type "
		"arguments (like %s<int>) at every use.",
		pBareType->Name().c_str(), pBareType->Name().c_str());
	return true;
}

void ExprResolveAccessor::Access(SnNameExpr &nameExpr)
{
	if (nameExpr.IsResolved())
	{
		return;
	}

	auto pFieldExpr = nameExpr.Expr();
	NLANG_ASSERT(pFieldExpr);
	pFieldExpr->Accept(*m_pVisitor);

	//Builtin class names: ByteStream, FileStream (the synthesized
	//singletons — see ExprResolverBuiltinClasses.cpp); every other name
	//the AST namespace owns resolved through the inner walk above.
	if (!pFieldExpr->IsResolved())
	{
		const auto& name = pFieldExpr->ToString();
		if (IsBuiltinClassName(name))
		{
			ResolveFieldExprAs(*pFieldExpr,
				GetBuiltinClassDecl(m_Env.Registry(),
				name, pFieldExpr->Location()));
		}
	}

	if (!pFieldExpr->IsResolved())
		return;

	if (RejectBareGenericTypeUse(*pFieldExpr, nameExpr.Location()))
		return;

	//0.9.x shadow guard: every grammar site that builds an SnNameExpr is
	//a TYPE position, so a value binding in the inner resolution must be
	//exchanged for a type/namespace one before the final bind.
	if (!IsTypeOrNamespaceBinding(pFieldExpr->Field())
		&& !TryRebindShadowedTypeName(nameExpr, *pFieldExpr))
	{
		return;  //the named reject is already logged
	}

	ResolveFieldExprAs(nameExpr, pFieldExpr->Field());
}

//0.9.x: the shadow guard of Access(SnNameExpr&) — the inner identifier
//resolved to a value binding (local, param, class field, function, enum
//member). Re-walk the scope chain accepting type/namespace bindings only
//(FindTypeNameInAncestor), then fall back to the builtin class names
//exactly like the no-shadow path; on a hit the inner identifier is
//rebound so the pair carries one consistent binding. Generic bases
//(List/Dict) never get here: the generic resolver reads its base name
//by string, so they are immune to shadowing at this node.
//\return true when the name is now bound to a type/namespace; false
//after logging the named miss.
bool ExprResolveAccessor::TryRebindShadowedTypeName(SnNameExpr &nameExpr,
	SnFieldExpr &fieldExpr)
{
	const auto& name = fieldExpr.ToString();
	SnField *pField = FindTypeNameInAncestor(name, *m_pContext,
		*m_pAccessor);
	if (!pField && IsBuiltinClassName(name))
	{
		pField = GetBuiltinClassDecl(
			m_Env.Registry(), name, nameExpr.Location());
	}
	if (!pField)
	{
		m_Env.Log(CLL_Error, nameExpr.Location(),
			"\"%s\" does not name a type.", name.c_str());
		return false;
	}
	fieldExpr.RemoveFlags(NF_Resolved);
	ResolveFieldExprAs(fieldExpr, pField);
	return true;
}

//Phase 9c: SnNamedArgExpr resolver. The name is consumed by TryBindArgs
//when matching formals; here we only need to resolve the inner expression
//and propagate its EvalDataType / resolved flag so the parent invoke can
//type-check the binding.
void ExprResolveAccessor::Access(SnNamedArgExpr &sn)
{
	NLANG_ASSERT(!sn.IsResolved());
	auto *pInner = sn.Inner();
	NLANG_ASSERT(pInner);
	pInner->Accept(*m_pVisitor);
	if (!pInner->IsResolved())
		return;
	sn.EvalDataType(pInner->EvalDataType());
	sn.AddFlags(NF_Resolved);
}

//v0.13.9 phase 4: the out argument marker is retired. The resolver
//shrank to the single migration diagnostic — the inner-identifier
//shape gates (plain local, non-const, non-static) are subsumed: the
//marker itself is the error, and reference formals bind every legal
//lvalue shape directly (spec §3.9). The node stays unresolved so the
//surrounding invoke degrades through its own failure path.
void ExprResolveAccessor::Access(SnOutArgExpr &sn)
{
	NLANG_ASSERT(!sn.IsResolved());
	auto *pInner = sn.Inner();
	NLANG_ASSERT(pInner);
	m_Env.Log(CLL_Error, sn.Location(),
		"the out argument marker is retired; pass \"%s\" to a "
		"reference formal instead.",
		pInner->ToString().c_str());
}

void ExprResolveAccessor::Access(SnCastExpr &sn)
{
}

//Phase 8e-1.5: resolve `expr as T` runtime-checked cast.
//Valid kinds: TCK_Same (no-op), TCK_Box (primitive→Object), TCK_Unbox
//(Object→primitive), TCK_Downcast (ancestor→subclass), TCK_Explicit
//(0.7.5 narrowing scalar conversion, e.g. float→int) and, since 0.13.11,
//TCK_Auto for a scalar pair (the implicit widenings, spelled explicitly).
//Other kinds → compile error.
void ExprResolveAccessor::Access(SnAsExpr &sn)
{
	NLANG_ASSERT(!sn.IsResolved());

	//Resolve operand first (its EvalDataType is needed for cast computation).
	sn.Operand()->Accept(*m_pVisitor);
	if (!sn.Operand()->IsResolved())
		return;

	auto *pSrcType = sn.Operand()->EvalDataType();
	if (!pSrcType)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"Cannot resolve types for `as` expression.");
		return;
	}

	auto *pTgtType = ResolveAsCastTarget(sn);
	if (!pTgtType)
		return;

	//v0.14.31: `expr is Type` yields bool — the test's own gate (see
	//ExprResolverIsTest.cpp).
	if (sn.IsTypeTest())
	{ ResolveIsTypeTest(sn, pSrcType, pTgtType); return; }

	if (RejectAsArrayOperand(sn))
		return;

	TypeCastInfo castInfo(pSrcType, pTgtType);
	auto kind = castInfo.Kind();

	if (ResolveAsCastKind(sn, pSrcType, pTgtType, kind))
		return;

	sn.SetResolved(pTgtType, kind);
	//EvalDataType must be the target type itself (SnInt32 for `as int`,
	//SnClassDecl for `as Foo`). Calling pTgtType->EvalDataType() would
	//yield SnType::Instance() (the type-of-type) since type-name fields
	//like SnInt32 are SnBuiltinDataType whose EvalDataType() is SnType,
	//and downstream cast checks would fail with TCK_None.
	sn.EvalDataType(pTgtType);
	//`null as T` is still the null literal semantically: propagate the
	//flag so downstream gates (the null-identity skip in FixupExprType,
	//the boxing guard family) see through the cast wrapper. ContainFlags
	//is a flat bit test — wrapper nodes do not inherit child flags.
	if (sn.Operand()->ContainFlags(NF_NullLiteral))
		sn.AddFlags(NF_NullLiteral);
}

//2026-10-29 decomposition of Access(SnAsExpr&): the target side —
//resolve the target type name, then its type-position gate. Returns the
//target field, or nullptr when unresolved or rejected (diagnostic
//logged for the resolved-and-rejected case).
SnField* ExprResolveAccessor::ResolveAsCastTarget(SnAsExpr &sn)
{
	sn.TargetType()->Accept(*m_pVisitor);
	if (!sn.TargetType()->IsResolved())
		return nullptr;
	auto *pTgtType = sn.TargetType()->Field();
	if (!pTgtType)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"Cannot resolve types for `as` expression.");
		return nullptr;
	}
	//v0.13.1 D6: a cast to a type parameter reads the runtime kind
	//(OP_As_TypeParam) — the CastInfo classification admits the identity
	//source (T as T, the same-placeholder rule) and the Object downcast;
	//every other source keeps the generic invalid-cast rejection.
	//0.13.1a: static and free generic bodies carry a descriptor cell
	//(receiver head, caller forward, or call-site row), so the former
	//instance-context rule is gone; a null cell degrades to the named
	//runtime error.
	//v0.12.2 face gate: a face class (`o as Array`) has no runtime
	//shape to cast to.
	if (RejectPreludeFaceUse(m_Env, pTgtType, sn.TargetType()->Location(),
		"used as a type"))
		return nullptr;
	return pTgtType;
}

//2026-09-26 decomposition of Access(SnAsExpr&): the 0.7.2 array-operand
//guard as its own named phase. Returns true after logging the rejection.
//v0.12.7: an array target is legal now — the boundary rank check IS the
//array spelling of `as` (the annotated token; the generic spelling is
//unannotated and adds nothing). Every other target keeps the named
//rejection: no legal form exists for an array operand (string is an
//assignment-only coercion — call toString()).
bool ExprResolveAccessor::RejectAsArrayOperand(SnAsExpr &sn)
{
	if (!sn.Operand()->IsArrayValued())
		return false;
	auto* pTgt = sn.TargetType()->Field();
	if (pTgt && (pTgt->Kind() == NK_ArrayTypeToken
		|| ArrayInstantiationElem(pTgt)))
		return false;
	m_Env.Log(CLL_Error, sn.Location(),
		"Invalid cast \"%s as %s\": the cast operand is an array.",
		sn.Operand()->ToString().c_str(),
		sn.TargetType()->ToString().c_str());
	return true;
}

//0.13.11 split of ResolveAsCastKind: the two `as` verdicts the operand and
//target shapes decide on their own, before the conversion-matrix verdict is
//consulted. Returns true when the expression is consumed.
bool ExprResolveAccessor::TryResolveAsShapeCase(SnAsExpr &sn,
	SnField *pSrcType, SnField *pTgtType)
{
	//v0.12.7: `null as T[]` is the typed null — the null bridge gives
	//TCK_Auto, which the cast-kind gate rejects; admit as TCK_Same (the
	//boundary check passes null through).
	if (sn.Operand()->ContainFlags(NF_NullLiteral)
		&& (pTgtType->Kind() == NK_ArrayTypeToken
			|| ArrayInstantiationElem(pTgtType)))
	{
		sn.SetResolved(pTgtType, TCK_Same);
		sn.EvalDataType(pTgtType);
		return true;
	}

	//Phase 13: `f as string` renders the handle ("func <name>"). Class→
	//string is normally an assignment-only coercion (TCK_Auto is rejected
	//for `as`); function handles get an explicit branch so all four
	//conversion paths agree (codegen emits OP_Func_to_str).
	if (pSrcType->Kind() == NK_ClassDecl && pTgtType->Kind() == NK_String
		&& static_cast<SnClassDecl*>(pSrcType)->IsFuncType())
	{
		sn.SetResolved(pTgtType, TCK_Auto);
		sn.EvalDataType(pTgtType);
		return true;
	}
	return false;
}

//2026-09-26 decomposition of Access(SnAsExpr&): the cast-kind
//adjudication middle. Returns true when the expression is consumed —
//resolved as a shape-decided verdict, or rejected with a named diagnostic
//(TCK_None / the implicit-conversion kinds that `as` does not spell);
//false means the caller finishes the binding, i.e. the kind is
//Same/Box/Unbox/Downcast/Explicit or the 0.13.11 scalar-pair TCK_Auto.
bool ExprResolveAccessor::ResolveAsCastKind(SnAsExpr &sn, SnField *pSrcType,
	SnField *pTgtType, TypeCastKind kind)
{
	if (TryResolveAsShapeCase(sn, pSrcType, pTgtType))
		return true;

	if (kind == TCK_None)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"Invalid cast: `%s as %s` is not allowed.",
			pSrcType->ToString().c_str(),
			pTgtType->ToString().c_str());
		return true;
	}

	//0.13.11: `as` also spells a conversion the language admits implicitly
	//(`longValue as double`, `intValue as long`) — the bare form warns on
	//the pairs that lose precision, and `as` is how the programmer records
	//that the loss is intended. Restricted to scalar pairs (after the enum
	//collapse) so the other TCK_Auto edges — the →string coercions and the
	//null bridge — keep their existing rejection.
	const bool scalarAuto = kind == TCK_Auto
		&& IsScalarCastPair(pSrcType->Kind(), pTgtType->Kind());

	//TCK_Dynamic and any remaining TCK_Auto/TCK_None-shaped verdict are not
	//allowed via `as`. Valid: TCK_Same/Box/Unbox/Downcast, TCK_Explicit
	//(0.7.5 narrowing scalars, the operator's purpose) and `scalarAuto`.
	if (!scalarAuto && kind != TCK_Same && kind != TCK_Box
		&& kind != TCK_Unbox && kind != TCK_Downcast
		&& kind != TCK_Explicit)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"`as` cannot perform implicit conversion `%s` → `%s`.",
			pSrcType->ToString().c_str(),
			pTgtType->ToString().c_str());
		return true;
	}
	return false;
}

//Subscript-expression resolution (Access(SnSubscriptExpr&) plus the
//string/container/sized-creation helpers) lives in
//ExprResolverSubscript.cpp (0.9.11 T2 split, 500-line source guard).

//0.9.10: nearest enclosing function of the current resolution context —
//the static-method gates inspect its NF_Static flag.
SnFunction *ExprResolveAccessor::EnclosingFunction() const
{
	for (auto *pContext = m_pContext; pContext;
		pContext = pContext->Parent())
		if (pContext->Kind() == NK_Function)
			return static_cast<SnFunction*>(pContext);
	return nullptr;
}

void ExprResolveAccessor::Access(SnThisExpr &sn)
{
	NLANG_ASSERT(!sn.IsResolved());

	//0.9.10: a static method has no receiver — `this` (and the bare-field
	//implicit form gated in Access(SnIdentifierExpr)) is meaningless there.
	auto *pEnclosing = EnclosingFunction();
	if (pEnclosing && pEnclosing->ContainFlags(NF_Static))
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"this is not available in a static method.");
		return;
	}

	auto pContext = m_pContext;
	while (pContext)
	{
		if (pContext->Kind() == NK_Function)
		{
			auto pParent = pContext->Parent();
			if (pParent && pParent->Kind() == NK_ClassDecl)
			{
				auto pClassDecl = static_cast<SnClassDecl*>(pParent);
				sn.EvalDataType(pClassDecl);
				sn.AddFlags(NF_Resolved);
				return;
			}
			//0.9.11 D2: struct constructors. `this` is the struct value
			//being constructed — the decl types like a class decl does.
			if (pParent && pParent->Kind() == NK_StructDecl)
			{
				sn.EvalDataType(static_cast<SnStructDecl*>(pParent));
				sn.AddFlags(NF_Resolved);
				return;
			}
			//Phase 12: enum methods. `this` is the enum value — the decl
			//masquerades as Int32 at runtime (SnEnumDecl::EvalDataType),
			//so arithmetic and switch on `this` work unchanged.
			if (pParent && pParent->Kind() == NK_EnumDecl)
			{
				sn.EvalDataType(static_cast<SnEnumDecl*>(pParent));
				sn.AddFlags(NF_Resolved);
				return;
			}
		}
		pContext = pContext->Parent();
	}
	m_Env.Log(CLL_Error, sn.Location(),
		"'this' can only be used inside a class, struct, or enum method.");
}

//v0.13.1 D4, 0.13.1a: typeName(Type). The operand resolves through the
//ordinary type path; a concrete type folds to its canonical name (a
//constant string), while a type-parameter operand — bare or nested in
//an instantiation — reads the executing frame's descriptor cell at run
//time (instance frames carry the receiver's head descriptor; static and
//free frames carry the call-site's or the caller's).
void ExprResolveAccessor::Access(SnTypeNameExpr &sn)
{
	NLANG_ASSERT(!sn.IsResolved());

	sn.TypeRef()->Accept(*m_pVisitor);
	if (!sn.TypeRef()->IsResolved())
		return;
	SnField *pType = sn.TypeRef()->Field();
	if (!pType)
	{
		m_Env.Log(CLL_Error, sn.Location(),
			"typeName operand did not resolve to a type.");
		return;
	}
	const TypeArgDesc arg = BuildTypeArgOf(m_Env.Registry(), *pType);
	const bool bNeedsContext = IsTypeParamArg(arg)
		|| (!arg.nested.empty() && HasTypeParamArg(arg.nested));
	if (bNeedsContext)
	{
		if (IsTypeParamArg(arg))
			//v0.13.20 Task 5 (channel 2): the stored byte is the routed
			//form (ordinal | slot bit) — OP_TypeNameArg reads it through
			//ContextTypeArgOf, which dispatches the frame cell on the
			//bit. The routed values stay under the 0xFF sentinel.
			sn.SetTypeParamOrdinal(TypeParamRoutedOrdinalOf(arg));
		//Type-parameter-argument instantiations keep the resolved decl
		//for the emission-side composition-record registration.
	}
	else
	{
		//Concrete: fold to the canonical name — a compile-time
		//constant string.
		sn.SetFoldedSpelling(CanonicalArgSpelling(arg));
	}
	sn.EvalDataType(SnBuiltinDataType::InstanceOf(NK_String));
	sn.AddFlags(NF_Resolved);
}

} //namespace nlang
