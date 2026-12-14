#ifdef NLANG_ENABLE_LLVM

#pragma once
#include "SnExtraTypes.h"
#include "VisitorBuilder.h"
#include "SyntaxTree.h"
#include <llvm/IR/Function.h>
#include <sstream>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

class DataGenerateAccessor : public SyntaxNodeBuildAccessor
{
	typedef SyntaxNodeBuildAccessor Super_;
public:
	explicit DataGenerateAccessor(BuildEnvironment &env) : Super_(env)
	{
	}

	void Access(SnNamespace &sn)
	{
		NLANG_ASSERT(m_pVisitor);
		for (auto &member : sn.Members())
			if (member.IsDataField() || CanBeFuncParent(member.Kind()))
				member.Accept(*m_pVisitor);
	}

	void Access(SnFunction &sn)
	{
		if (sn.IsImported())
		{
			//TODO: handle imported functions.
			NLANG_ASSERT(sn.MetaValue() || sn.IsExternal()); 
			return;
		}

		NLANG_ASSERT(!sn.MetaValue());

		//Build parameters.
		for (auto &param : sn.Params())
			param.Accept(*m_pVisitor);

		//Build meta function name.
		std::stringstream ss;
		ss << BuildPathName(sn);
		for (const auto &param : sn.Params())
			ss << '!' << param.Type()->MetaName();
		sn.MetaName(ss.str());

		//Build the return type.
		using namespace llvm;
		Type *pReturnType;
		if (!sn.ReturnType())
		{
			static auto s_pVoidType = Type::getVoidTy(m_Env.MetaContext());
			pReturnType = s_pVoidType;
		}
		else
			pReturnType = MetaTypeOf(*sn.ReturnType());

		NLANG_ASSERT(pReturnType);

		// Build the function type.
		std::vector<Type *> paramTypes(sn.Params().size());
		int i = 0;
		for (auto &param : sn.Params())
		{
			NLANG_ASSERT(param.MetaType());
			paramTypes[i] = param.MetaType();
			i++;
		}

		FunctionType *pFuncType =
			FunctionType::get(pReturnType, paramTypes, false);
		sn.m_pMetaType = pFuncType;

		//Create the function.
		auto linkType = GetFuncLinkType(sn);
		NLANG_ASSERT(m_Env.CurrMetaModule());
		Function *pMetaFunc = Function::Create(pFuncType, linkType,
			sn.MetaName(), m_Env.CurrMetaModule());

		//If pMetaFunc conflicted, there was something named 'sn.MetaName()'.
		NLANG_ASSERT(pMetaFunc->getName() == sn.MetaName());

		//If pMetaFunc already has a body, reject this.
		NLANG_ASSERT(pMetaFunc->empty());

		//Set parameter names.
		NLANG_ASSERT(pMetaFunc->arg_size() == sn.Params().size());
		auto iMetaParam = pMetaFunc->arg_begin();
		for (auto &param : sn.Params())
		{
			iMetaParam->setName(param.MetaName());
			param.m_pMetaValue = iMetaParam;
			++iMetaParam;
		}
		sn.m_pMetaValue = pMetaFunc;
	}

	void Access(SnFormalParam &sn)
	{
		sn.MetaName(sn.Name());
		NLANG_ASSERT(sn.Type());
		sn.m_pMetaType = MetaTypeOf(*sn.Type());
		//The meta value would be set by its parent function.
	}

	void Access(SyntaxNode &sn)
	{
		NLANG_ASSERT(false && "Not implemented.");
	}

	void Access(SnArrayTypeExpr &) {}

	//Phase 8e-1.5: `expr as T` introduces no data fields.
	void Access(SnAsExpr &) {}

	//v0.13.20: default(T) introduces no data fields.
	void Access(SnDefaultExpr &) {}

	//Phase 8e-3: `List<T>` introduces no data fields.
	void Access(SnGenericTypeExpr &) {}

	//Phase 4b: `ns.Type` introduces no data fields.
	void Access(SnQualifiedTypeExpr &) {}

	//Interface declarations have no data fields — only method signatures,
	//which are registered elsewhere. Skip.
	void Access(SnInterfaceDecl &) {}
private:
	static std::string BuildPathName(const SnField &sn)
	{
		std::stringstream ss;
		BuildPathName(ss, sn);
		return std::move(ss.str());
	}

	static void BuildPathName(std::stringstream &ss, const SnField &sn)
	{
		static const SyntaxNode *pRoot = TheAST().Root();
		if (&sn == pRoot)
			return;

		NLANG_ASSERT(sn.Parent() && sn.Parent()->IsField());
		auto pParent = static_cast<const SnField*>(sn.Parent());
		if (pParent != pRoot)
		{
			BuildPathName(ss, *static_cast<const SnField*>(pParent));
			ss << ".";
		}
		ss << sn.Name();
	}

	static llvm::GlobalValue::LinkageTypes GetFuncLinkType(SnFunction &sn)
	{
		using namespace llvm;
		if (sn.AccessType() == FA_Private)
		{
			if (sn.ContainFlags(NF_Static))
				return Function::InternalLinkage;
			return Function::PrivateLinkage;
		}
		return Function::ExternalLinkage;
	}

	llvm::Type *MetaTypeOf(SnNameExpr &typeExpr)
	{
		auto pField = typeExpr.Field();
		NLANG_ASSERT(pField && pField->IsTypeField());
		return pField->MetaType();
	}
};

class DataGenerator : public SyntaxNodeVisitorBuilder<DataGenerateAccessor>
{
	typedef SyntaxNodeVisitorBuilder<DataGenerateAccessor> Super_;
public:
	explicit DataGenerator(BuildEnvironment &env) :
		Super_(env, NVK_CustomTraverse)
	{
	}

	void Execute(SnNamespace &root)
	{
		root.Accept(m_Visitor);
	}
};

} //namespace nlang

#endif // NLANG_ENABLE_LLVM