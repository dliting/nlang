/*-----------------------------------------------------------------------------
	ncomp/intf/SnTypes.h
	This file define the interface of data type syntax nodes in an nlang AST.
-----------------------------------------------------------------------------*/

#pragma once
#include "SyntaxNode.h"
#include <nlang/runtime/Flagable.h>
#include <nlang/runtime/RnTypes.h>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

//The syntax node of a primitive type in nlang.
class NLANG_COMPILER_API SnBuiltinDataType: public SnField
{
	typedef SnField Super_;
public:
	static SnBuiltinDataType  *InstanceOf(NodeKind builtinKind);

	std::string ToString() const override;

	SnField *FindField(const std::string& sName) const override;

	bool AllowPublicAccess(const SnField &accessor) const override;

	virtual SnField *EvalDataType() const override;
protected:
	ImmutableNodeList *ChildrenPtr() const override;

	explicit SnBuiltinDataType(RnBuiltinDataType &rtti);
};

template<class RTTI_T, class FIELD_T>
class SnBuiltinDataTypeT : public SnBuiltinDataType
{
	typedef SnBuiltinDataType Super_;
	friend class TreeBuildVisitorImpl;
public:
	typedef				RTTI_T				ImportInfo;
	typedef typename	ImportInfo::CppType		CppType;
	static const		NodeKind			s_Kind = ImportInfo::s_Kind;
protected:
	//v0.16.29: the per-class s_pInstance/Instance() guard is deleted
	//(design §1.3) — mirror uniqueness is the tree registry's own
	//find==end assert (SyntaxTree::RegNode), one mirror per tree per
	//RTTI; callers fetch mirrors through the current tree's reverse
	//lookup (SyntaxTree::Current().FindNodeT<FIELD_T>).
	SnBuiltinDataTypeT() : Super_(*ImportInfo::Instance())
	{
	}
};

class NLANG_COMPILER_API SnInt32 : public SnBuiltinDataTypeT<RnInt32, SnInt32>
{
public:
	//Accept a visitor using the Visitor design pattern.
	void Accept(ISyntaxNodeVisitor &) override;
};

class NLANG_COMPILER_API SnFloat : public SnBuiltinDataTypeT<RnFloat, SnFloat>
{
public:
	//Accept a visitor using the Visitor design pattern.
	void Accept(ISyntaxNodeVisitor &) override;
};

class NLANG_COMPILER_API SnString : public SnBuiltinDataTypeT<RnString, SnString>
{
public:
	//Accept a visitor using the Visitor design pattern.
	void Accept(ISyntaxNodeVisitor &) override;
};

//Compiler-side mirror of the ten registry-generated scalar carriers.
//Required by: ImportedNodeBuilder's Access(RnBuiltinDataType&) switch
//(new Sn##T() walks BUILTIN_TYPE_NODE_DECL — a missing class is a hard
//compile break), SnIdentifierExpr(builtinKind) -> SnBuiltinDataType::
//InstanceOf and SnLiteralExpr::EvalByRTTI -> TheAST().FindNode.
#define DECL_SCALAR_SN_TYPE(CLASS, KW, WIDTH, CARRIER, CAT, RANK)            \
class NLANG_COMPILER_API Sn##CLASS                                           \
    : public SnBuiltinDataTypeT<Rn##CLASS, Sn##CLASS>                        \
{                                                                            \
public:                                                                      \
    void Accept(ISyntaxNodeVisitor &) override;                              \
};

SCALAR_PRIMITIVE_NEW_DECL(DECL_SCALAR_SN_TYPE)

class NLANG_COMPILER_API SnType : public SnBuiltinDataTypeT<RnType, SnType>
{
public:
	//Accept a visitor using the Visitor design pattern.
	void Accept(ISyntaxNodeVisitor &) override;
};

//The syntax node of the void type. Void only appears as the return slot
//of func<...> (Phase 13); no value of this type exists.
class NLANG_COMPILER_API SnVoid : public SnBuiltinDataTypeT<RnVoid, SnVoid>
{
public:
	//Accept a visitor using the Visitor design pattern.
	void Accept(ISyntaxNodeVisitor &) override;
};
} //namespace nlang
