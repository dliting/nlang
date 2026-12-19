/*--- ExprResolverTypeParamBind.cpp — the type-parameter placeholder
    binder: the scope-chain walk that resolves a type-parameter name to
    its enclosing declaration's interned placeholder. Split from
    ExprResolverGenericInstantiation.cpp (source-size guard; zero
    behavior change). v0.13.20 in-version fix lives here: the walk
    gained the resolution-context fallback for detached subtrees.
---*/
#include "ExprResolver.h"
#include "SnData.h"
#include "SyntaxTree.h"
#include "BuildEnvironment.h"
#include "ModuleRegistry.h"
#include <nlang/runtime/RnTypes.h>
#include <algorithm>
#include <vector>

namespace nlang
{

ExprResolveAccessor::TypeParamBindResult
ExprResolveAccessor::BindTypeParamInDecl(
	const std::vector<std::string>& params, const std::string& name,
	SyntaxNode& tmpl, SnIdentifierExpr& idExpr)
{
	const auto paramIt = std::find(params.begin(), params.end(), name);
	if (paramIt == params.end())
		return TypeParamBindResult::NotApplicable;
	auto* pPlaceholder = m_Env.Registry().DeclaredGenerics()
		.PlaceholderFor(tmpl, name,
			static_cast<size_t>(paramIt - params.begin()));
	ResolveFieldExprAs(idExpr, pPlaceholder);
	return TypeParamBindResult::Bound;
}

//One scope-chain node's bind attempt: a generic function, class, or
//interface declaration naming the parameter binds the placeholder;
//every other node (and every miss) is NotApplicable. Shared by the
//identifier's own-chain walk and the resolution-context fallback.
//0.13.1a: a generic FREE function's type parameter; v0.13.20: a
//generic MEMBER method's own list as well. 0.13.1c: a type parameter
//of a generic INTERFACE declaration (interface T references are
//signature positions only — members, formals, constant types; the
//placeholder binds exactly like the class arm's, no storage kind is
//ever asked of it). Every level falls through on a miss — generic or
//not, a level that does not name the parameter never shadows (the
//declaration-contract basis and the distinct-names shape live on the
//declaration comment).
ExprResolveAccessor::TypeParamBindResult
ExprResolveAccessor::TryBindTypeParamAtDeclaration(SyntaxNode& decl,
	const std::string& name, SnIdentifierExpr& idExpr)
{
	switch (decl.Kind())
	{
	case NK_Function:
	{
		auto& fn = static_cast<SnFunction&>(decl);
		return fn.IsGenericDeclaration()
			? BindTypeParamInDecl(fn.TypeParamNames(), name, fn, idExpr)
			: TypeParamBindResult::NotApplicable;
	}
	case NK_ClassDecl:
		//Every T-typed member is one value slot (scalars inline in the
		//low half, heap kinds as handles), so the single shared template
		//layout holds for every instantiation — T fields bind to the
		//placeholder like any other T reference.
	{
		auto& cls = static_cast<SnClassDecl&>(decl);
		return cls.IsGenericDeclaration()
			? BindTypeParamInDecl(cls.TypeParamNames(), name, cls, idExpr)
			: TypeParamBindResult::NotApplicable;
	}
	case NK_InterfaceDecl:
	{
		auto& iface = static_cast<SnInterfaceDecl&>(decl);
		return iface.IsGenericDeclaration()
			? BindTypeParamInDecl(iface.TypeParamNames(), name, iface,
				idExpr)
			: TypeParamBindResult::NotApplicable;
	}
	case NK_StructDecl:
		//v0.13.21: a generic STRUCT declaration's type parameter binds
		//the placeholder exactly like the class arm's — the struct's
		//field types are T references until instantiation mints a
		//concrete row; no storage kind is ever asked of the placeholder.
	{
		auto& strct = static_cast<SnStructDecl&>(decl);
		return strct.IsGenericDeclaration()
			? BindTypeParamInDecl(strct.TypeParamNames(), name, strct,
				idExpr)
			: TypeParamBindResult::NotApplicable;
	}
	default:
		return TypeParamBindResult::NotApplicable;
	}
}

ExprResolveAccessor::TypeParamBindResult
ExprResolveAccessor::BindTypeParamPlaceholderIfAny(SnIdentifierExpr& idExpr)
{
	const std::string& name = idExpr.Name();
	for (SyntaxNode* p = idExpr.Parent(); p; p = p->Parent())
	{
		if (TryBindTypeParamAtDeclaration(*p, name, idExpr)
			== TypeParamBindResult::Bound)
			return TypeParamBindResult::Bound;
	}
	//v0.13.20 in-version fix: the fallback for a detached subtree —
	//the rewritten call's ExplicitTypeArgHead owns its argument leaves
	//out of the child list (no parent link from the head to the
	//invoke), so the own-chain walk above stops at the head and never
	//reaches the enclosing declarations. The resolution context names
	//the caller's lexical scope (ResolveExplicitHeadInCallerScope
	//restores it before resolving head arguments), so walking it binds
	//the caller's enclosing parameters: `this.pick<T>` inside Box<T>
	//binds the class's own T. Attached leaves reach the same nodes
	//through their own chain first, so this walk only ever re-treads
	//a suffix that already missed — no binding changes for them.
	for (SyntaxNode* p = m_pContext; p; p = p->Parent())
	{
		if (TryBindTypeParamAtDeclaration(*p, name, idExpr)
			== TypeParamBindResult::Bound)
			return TypeParamBindResult::Bound;
	}
	return TypeParamBindResult::NotApplicable;
}

} //namespace nlang
