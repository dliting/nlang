/*---
    builder/MemberRefInitializerFold.cpp — v0.13.13b D-3：把成员引用折叠进
    实例字段初始化器。预通道在构造器注入克隆初始化器之前，把
    `Type name = C.X;` 改写成字面量形态——X 限枚举成员或自身可折叠的
    static const 字段（StaticConstFoldsAtCompileTime），使注入通道、声明
    检查与后端默认值三条消费者只见文法字面量形态。解析全程静默（不发
    消费点日志），镜像表达式通道的 scope 链、using 表、模块前缀与准入
    规则；唯一可发的诊断是 CheckFieldInitializer 报告位的访问拒绝文案
    （found-but-denied 与消费点同族，不造新句，Ruling ③）。
---*/
#include "StatementResolver.h"
#include "FieldInitializerChecks.hpp"
#include "ExprResolver.h"
#include <algorithm>
#include <vector>

namespace nlang
{

namespace
{

//Unwraps an initializer expression into its dot-separated identifier
//chain (outermost segment first). Only the pure all-identifier member
//shape folds: `this.x`, call receivers, subscripts and everything else
//keep the constant-expression diagnostic.
bool CollectIdentifierChain(const SnExpression *pExpr,
	std::vector<std::string> &rSegs)
{
	while (pExpr && pExpr->Kind() == NK_MemberExpr)
	{
		const auto &member = static_cast<const SnMemberExpr &>(*pExpr);
		const SnExpression *pInner = member.Inner();
		if (!pInner || pInner->Kind() != NK_IdentifierExpr)
			return false;
		rSegs.push_back(
			static_cast<const SnIdentifierExpr &>(*pInner).Name());
		pExpr = member.Outer();
	}
	if (!pExpr || pExpr->Kind() != NK_IdentifierExpr)
		return false;
	rSegs.push_back(static_cast<const SnIdentifierExpr &>(*pExpr).Name());
	std::reverse(rSegs.begin(), rSegs.end());
	return true;
}

//A qualified chain's head names a scope: a type or namespace declaration.
//Value bindings (fields, functions) are not fold receivers.
bool IsScopeDeclKind(const SnField &field)
{
	switch (field.Kind())
	{
	case NK_ClassDecl:
	case NK_StructDecl:
	case NK_InterfaceDecl:
	case NK_EnumDecl:
	case NK_Namespace:
		return true;
	default:
		return false;
	}
}

//Fold eligibility of a resolved member: an enum member carries its value
//directly (SnEnumMember::Value); a static const field must pass the same
//predicate every other "folded" consumer uses, which also rejects the
//instance-field and non-foldable-constant shapes.
bool IsFoldableTargetMember(SnField *pMember)
{
	if (!pMember)
		return false;
	if (pMember->Kind() == NK_EnumMember)
		return true;
	if (pMember->Kind() == NK_ClassField)
		return StaticConstFoldsAtCompileTime(
			static_cast<SnClassField &>(*pMember));
	return false;
}

//Rebuilds the constant target as a fresh literal node: the enum member's
//int32 value at the use site, or the static const's own initializer cloned
//through the grammar's literal shape (the same CloneConstantInitializer
//the constructor injection uses; its null arm yields the zero sentinel).
SnExpression *BuildTargetLiteral(SnField &member, const ISourceLocation &loc)
{
	if (member.Kind() == NK_EnumMember)
		return new SnLiteralExpr(*RnInt32::Instance(),
			static_cast<SnEnumMember &>(member).Value(), loc);
	return CloneConstantInitializer(
		static_cast<SnClassField &>(member).Initializer());
}

//The unscoped-enum spill at one scope (v0.12.6 doctrine: a scope's child
//enums answer after its own members miss; imported stubs stay out). An
//ambiguous same-name spill never folds — the real channel diagnoses that
//collision at the consumer, and silently taking one side is what it
//refuses to do.
SnField *FindEnumMemberSpillAt(BuildEnvironment &env, SyntaxNode &scope,
	const std::string &name, const SnField &accessor, bool &rbDenied)
{
	SnField *pHit = nullptr;
	for (auto &node : scope.Children())
	{
		if (node.Kind() != NK_EnumDecl)
			continue;
		auto &decl = static_cast<SnEnumDecl &>(node);
		if (decl.IsImported())
			continue;
		SnField *pMember = decl.FindField(name);
		if (!pMember)
			continue;
		if (!AccessAdmitted(env.Registry(), *pMember, accessor))
		{
			rbDenied = true;
			continue;
		}
		if (pHit)
			return nullptr;	//ambiguous: no silent choice
		pHit = pMember;
	}
	return pHit;
}

//Bare-name walk over the scope chain (mirrors FindFieldInAncestor: a
//denied hit is a miss that keeps walking; the enum spill answers after
//each scope's own miss). bStopShadow: an admitted but non-foldable
//binding owns the name — the real channel binds it, so neither an outer
//constant may answer nor an earlier denial become the diagnostic.
SnField *WalkBareName(BuildEnvironment &env, SyntaxNode &scope,
	const std::string &name, const SnField &accessor, bool &rbDenied,
	bool &bStopShadow)
{
	SnField *pField = scope.FindField(name);
	if (pField)
	{
		if (AccessAdmitted(env.Registry(), *pField, accessor))
		{
			if (IsFoldableTargetMember(pField))
				return pField;
			bStopShadow = true;
			return nullptr;
		}
		rbDenied = true;
	}
	else
	{
		SnField *pSpill = FindEnumMemberSpillAt(env, scope, name,
			accessor, rbDenied);
		if (pSpill)
			return pSpill;
	}
	auto *pParent = scope.Parent();
	if (pParent)
		return WalkBareName(env, *pParent, name, accessor, rbDenied,
			bStopShadow);
	return nullptr;
}

//The using-list fallback (mirrors FindFieldInUsings: resolved usings only,
//first admitted hit answers).
SnField *FindInUsings(BuildEnvironment &env, const UsingList &usings,
	const std::string &name, const SnField &accessor, bool &rbDenied)
{
	for (auto pUsing : usings)
	{
		if (!pUsing->IsResolved())
			continue;
		auto pNamespace = pUsing->Namespace();
		NLANG_ASSERT(pNamespace);
		SnField *pField = pNamespace->FindField(name);
		if (!pField)
			continue;
		if (!AccessAdmitted(env.Registry(), *pField, accessor))
		{
			rbDenied = true;
			continue;
		}
		return pField;
	}
	return nullptr;
}

//The constructor-as-qualifier rebind (the expression channel's
//RebindCtorShadowedQualifier, mirrored): inside its own class body the
//class name binds to the same-named constructor as a value, but in a
//member-expr qualifier that shadow is never the intent — a constructor-
//shaped binding rebinds to the owning type.
SnField *QualifierHeadAsScope(SnField *pBound)
{
	if (!pBound)
		return nullptr;
	if (IsScopeDeclKind(*pBound))
		return pBound;
	if (pBound->Kind() != NK_Function)
		return nullptr;
	auto *pOwner = pBound->Parent();
	if (!pOwner)
		return nullptr;
	if (pOwner->Kind() == NK_ClassDecl
		&& static_cast<SnClassDecl *>(pOwner)->Name() == pBound->Name())
		return static_cast<SnField *>(pOwner);
	if (pOwner->Kind() == NK_StructDecl
		&& static_cast<SnStructDecl *>(pOwner)->Name() == pBound->Name())
		return static_cast<SnField *>(pOwner);
	return nullptr;
}

//A qualified chain's head: the scope-chain walk runs the same binding
//rules as the bare-name value channel (a denied hit reads as a miss and
//keeps walking), with the qualifier reading on top: a scope declaration
//or a constructor-shaped binding answers (ctor = owning type), any other
//value binding owns the name and stops (bStopShadow — the real channel
//takes it as a data receiver, so the chain is not a qualified member
//access and the constant-expression diagnostic is the honest report).
SnField *WalkScopeHead(BuildEnvironment &env, SyntaxNode &scope,
	const std::string &name, const SnField &accessor, bool &rbDenied,
	bool &bStopShadow)
{
	SnField *pField = scope.FindField(name);
	if (pField && AccessAdmitted(env.Registry(), *pField, accessor))
	{
		SnField *pScope = QualifierHeadAsScope(pField);
		if (pScope)
			return pScope;
		bStopShadow = true;
		return nullptr;
	}
	if (pField)
		rbDenied = true;
	auto *pParent = scope.Parent();
	if (pParent)
		return WalkScopeHead(env, *pParent, name, accessor, rbDenied,
			bStopShadow);
	return nullptr;
}

//Longest-known-module-prefix membership, the free-standing mirror of
//ExprResolveAccessor::LongestKnownModulePrefix + KnowsLibraryModule
//(registered units or library modules the build can name).
bool IsKnownModulePath(BuildEnvironment &env, const std::string &prefix)
{
	return env.Registry().IsKnownModule(prefix)
		|| env.IsLibraryPackage(prefix)
		|| env.HasLibrarySource(prefix)
		|| env.ArtifactKnowability(prefix);
}

//The module-qualified form `lib.Type.member`: the longest known module
//prefix anchors the type and the remainder must be exactly one member
//hop. A known prefix whose type segment misses keeps scanning shorter
//prefixes; a foreign non-public type reads as denied (the
//FindAdmittedModuleType protocol).
SnField *ResolveModuleChain(BuildEnvironment &env, const SnField &accessor,
	const std::vector<std::string> &segs, bool &rbDenied)
{
	auto &reg = env.Registry();
	for (size_t len = segs.size() - 1; len >= 1; --len)
	{
		const std::string prefix = JoinDots(std::vector<std::string>(
			segs.begin(), segs.begin() + len));
		if (!IsKnownModulePath(env, prefix))
			continue;
		bool bTypeDenied = false;
		SnField *pType = FindAdmittedModuleType(reg, prefix, segs[len],
			reg.OwnerOfContext(accessor), bTypeDenied);
		if (bTypeDenied)
		{
			rbDenied = true;
			return nullptr;
		}
		if (!pType)
			continue;
		if (len + 1 != segs.size() - 1)
			return nullptr;	//deeper than Type.member: no fold
		SnField *pMember = pType->FindField(segs.back());
		if (!pMember)
			return nullptr;
		if (!AccessAdmitted(reg, *pMember, accessor))
		{
			rbDenied = true;
			return nullptr;
		}
		return IsFoldableTargetMember(pMember) ? pMember : nullptr;
	}
	return nullptr;
}

//The scope-qualified form `Type.member` / `ns.Type.member`: the head
//resolves through the owner's scope chain (using-list fallback), the
//middle segments hop through direct member lookups of scopes, and the
//tail must name a foldable member.
SnField *ResolveScopeChain(BuildEnvironment &env, SyntaxNode &owner,
	const SnField &accessor, const std::vector<std::string> &segs,
	bool &rbDenied)
{
	bool bStopShadow = false;
	SnField *pScope = WalkScopeHead(env, owner, segs[0], accessor, rbDenied,
		bStopShadow);
	if (!pScope && !bStopShadow)
	{
		//The using-list fallback (same tail the bare-name channel runs
		//after the walk). A denied miss does not stop it — the head walk
		//treats denials as misses, and a later admitted hit answers.
		const UsingList *pUsings = owner.Usings();
		if (pUsings)
		{
			SnField *pFound = FindInUsings(env, *pUsings, segs[0],
				accessor, rbDenied);
			pScope = QualifierHeadAsScope(pFound);
			if (pFound && !pScope)
				bStopShadow = true;	//owning value binding
		}
	}
	if (!pScope)
		return nullptr;
	for (size_t i = 1; i + 1 < segs.size(); ++i)
	{
		SnField *pNext = pScope->FindField(segs[i]);
		if (!pNext || !IsScopeDeclKind(*pNext)
			|| !AccessAdmitted(env.Registry(), *pNext, accessor))
			return nullptr;
		pScope = pNext;
	}
	SnField *pMember = pScope->FindField(segs.back());
	if (!pMember)
		return nullptr;
	if (!AccessAdmitted(env.Registry(), *pMember, accessor))
	{
		rbDenied = true;
		return nullptr;
	}
	return IsFoldableTargetMember(pMember) ? pMember : nullptr;
}

// Bare-name spelling: walk the enclosing scopes outward, then fall back
// to the using list. An owned non-foldable binding outranks an earlier
// denial: the real channel binds it, so the constant-expression
// diagnostic is the honest report, not the access one.
SnField *ResolveBareRef(BuildEnvironment &env, SyntaxNode &owner,
	SnField &accessor, const std::string &name, bool &denied,
	bool &rbAccessDenied)
{
	bool bStopShadow = false;
	SnField *pTarget = WalkBareName(env, owner, name, accessor, denied,
		bStopShadow);
	if (!pTarget && !bStopShadow)
	{
		const UsingList *pUsings = owner.Usings();
		if (pUsings)
		{
			SnField *pFound = FindInUsings(env, *pUsings, name, accessor,
				denied);
			if (pFound)
			{
				if (IsFoldableTargetMember(pFound))
					pTarget = pFound;
				else
					bStopShadow = true;	//owning value binding
			}
		}
	}
	if (!pTarget && denied && !bStopShadow)
		rbAccessDenied = true;
	return pTarget;
}

} //anonymous namespace

//v0.13.13b D-3 fold engine (declaration and silence/report contract in
//FieldInitializerChecks.hpp). The owner declaration doubles as the
//accessor: the scope-chain start and the AllowAccess geometry's point of
//origin, exactly as the expression channel treats a class member's
//enclosing declaration.
SnExpression *FoldMemberRefInitializer(BuildEnvironment &env,
	SyntaxNode &owner, SnExpression *pInit, bool bMayReport,
	bool &rbAccessDenied)
{
	rbAccessDenied = false;
	std::vector<std::string> segs;
	if (!CollectIdentifierChain(pInit, segs))
		return nullptr;
	auto *pAccessor = dynamic_cast<SnField *>(&owner);
	NLANG_ASSERT(pAccessor);
	bool denied = false;
	SnField *pTarget = nullptr;
	if (segs.size() == 1)
		pTarget = ResolveBareRef(env, owner, *pAccessor, segs[0], denied,
			rbAccessDenied);
	else
	{
		pTarget = ResolveModuleChain(env, *pAccessor, segs, denied);
		if (!pTarget && !denied)
			pTarget = ResolveScopeChain(env, owner, *pAccessor, segs,
				denied);
		if (!pTarget && denied)
			rbAccessDenied = true;
	}
	if (rbAccessDenied && bMayReport)
		env.Log(CLL_Error, pInit->Location(),
			"Cannot resolve the field: %s.", segs.back().c_str());
	if (!pTarget)
		return nullptr;
	return BuildTargetLiteral(*pTarget, *pInit->Location());
}

//v0.13.13b D-3 pre-pass entry (declaration in StatementResolver.h):
//rewrite foldable member refs in one class's instance-field initializers.
//Static fields stay out — their initializers are $staticInit runtime code
//(v0.12.6 D1) and foldable static consts already reach their slot through
//StaticConstFoldsAtCompileTime; interface members never reach this walker
//(interface constants keep the runtime channel, StatementResolverInterface).
void StatementResolveAccessor::FoldMemberRefInitializers(SnClassDecl &sn)
{
	for (auto &member : sn.Members())
	{
		if (member.Kind() != NK_ClassField)
			continue;
		auto &field = static_cast<SnClassField &>(member);
		if (field.ContainFlags(NF_Static))
			continue;
		SnExpression *pInit = field.Initializer();
		if (!pInit)
			continue;
		bool bDenied = false;
		SnExpression *pFolded = FoldMemberRefInitializer(m_Env, sn, pInit,
			false, bDenied);
		if (pFolded)
			field.ReplaceChildNode(pInit, pFolded);
	}
}

//v0.13.13b D-3 pre-pass entry: the same fold for one struct's fields (the
//struct default materializes at allocation time; the fold keeps that
//materializer on the literal path).
void StatementResolveAccessor::FoldMemberRefInitializers(SnStructDecl &sn)
{
	for (auto &field : sn.Fields())
	{
		SnExpression *pInit = field.Initializer();
		if (!pInit)
			continue;
		bool bDenied = false;
		SnExpression *pFolded = FoldMemberRefInitializer(m_Env, sn, pInit,
			false, bDenied);
		if (pFolded)
			field.ReplaceChildNode(pInit, pFolded);
	}
}

} //namespace nlang
