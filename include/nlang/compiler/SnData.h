#pragma once
#include "SyntaxNode.h"
#include "SnExpressions.h"
#include "SnStatements.h"
#include <nlang/runtime/RnData.h>
#include <nlang/core/TypeDesc.h>
#include <memory>
#include <vector>

//Foreword declarations.
#ifdef NLANG_ENABLE_LLVM
namespace llvm
{
	class Function;
} //namespace llvm
#endif

namespace nlang
{

class SnClassField;

//Phase 9c: sanity ceiling on a function's formal parameter count.
//
//The VM frame layout now sizes callParamBase dynamically per caller
//(based on the maximum callee formal count seen in the caller's body),
//so there is no fixed 8-slot cap. This constant serves as a sanity
//ceiling to prevent unreasonably large frames. Exceeding it is a
//declaration-time error in StatementResolver.Access(SnFunction).
static constexpr size_t kMaxFuncParams = 64;

//The base class of data field syntax nodes.
class NLANG_COMPILER_API SnDataField : public SnField
{
	friend class DataGenerateAccessor;
	typedef SnField Super_;
public:
	//Construct from a parser.
	SnDataField(NodeKind k, FieldAccessType at, NodeBits flags,
		SnFieldExpr *pType, std::string *pName, SnExpression *pDefault,
		const ISourceLocation &loc);

	//Construct from an runtime type.
	explicit SnDataField(RnDataField &);

	~SnDataField() override;

	//Get the value type of the parameter.
	SnFieldExpr *Type() const
	{
		return m_pType;
	}

	//SnField: the declared type expression (the Type() slot).
	SnFieldExpr *DeclaredTypeExpr() const override
	{
		return m_pType;
	}

	//Get the expression of the default value.
	SnExpression *Value() const
	{
		return m_pValue;
	}

	SnField *FindField(const std::string& sName) const override;

	SnField *EvalDataType() const override;

	bool IsArrayType() const override;

	std::string ToString() const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;
protected:
	ImmutableNodeList *ChildrenPtr() const override;
private:
	void Init();
	SnFieldExpr *m_pType;
	SnExpression *m_pValue;
	std::unique_ptr<ImmutableNodeList> m_upChildren;
};

//The syntax node of a formal parameter of a function.
class NLANG_COMPILER_API SnFormalParam : public SnDataField
{
	typedef SnDataField Super_;
public:
	typedef RnFormalParam RuntimeType;
public:
	//Construct from a parser.
	SnFormalParam(NodeBits flags, SnFieldExpr *pType, std::string *pName,
		SnExpression *pDefault,	const ISourceLocation &loc);

	//Construct from an import module.
	explicit SnFormalParam(RnFormalParam &);

	//Keep the identifier span separate from the diagnostic anchor at the type.
	void SetNameLocation(const ISourceLocation &loc) { m_upNameLocation = loc.Clone(); }
	const ISourceLocation *NameLocation() const { return m_upNameLocation.get(); }

	//Capture promotion (0.13.10): the display-class field this formal was
	//copied into, or null when the formal keeps frame storage.
	SnClassField *DisplayField() const
	{
		return m_pDisplayField;
	}

	void SetDisplayField(SnClassField *pField)
	{
		m_pDisplayField = pField;
	}

	//Accept a visitor using the Visitor design pattern.
	void Accept(ISyntaxNodeVisitor&) override;
private:
	std::unique_ptr<ISourceLocation> m_upNameLocation;
	SnClassField *m_pDisplayField = nullptr;
};

//v0.13.19 (spec D-1/D-4): TypeParamConstraintKind/TypeParamConstraintFamily
//— the constraint position's category and family bytes — live in
//nlang/core/TypeDesc.h (single definition: their values are the wire
//block's bytes, and the module records read them without a compiler
//include).

//One type parameter's constraint as the AST carries it (v0.13.19 spec
//D-1): at most one constraint per parameter, spelled inline at the
//declaration (`class Sum<T: number>`). A nominal constraint's target
//expression (a class or interface name — bare, qualified or
//instantiated) is owned by the parent declaration's children list,
//exactly like the implements names; pTarget is a view, never a second
//owner. pTargetDecl is the RESOLVED view of that expression (the class
//or interface declaration the name binds to, an instantiated spelling
//binding to its canonical instantiation node) — a resolution-side view
//filled once by ResolveTypeParamConstraintTargets and consumed by the
//argument-point nominal checks; the wire rebuilds it from the TypeDesc
//block, never from this pointer.
struct SnTypeConstraint
{
	TypeParamConstraintKind kind = TypeParamConstraintKind::None;
	TypeParamConstraintFamily family = TypeParamConstraintFamily::Number;
	SnFieldExpr *pTarget = nullptr;
	SnField *pTargetDecl = nullptr;
	//One bind attempt per target, ever: set when the declaration-side
	//binding first tries this target (whether it refused the face or
	//the name never resolved), so the creation throats' eager re-binds
	//skip it instead of repeating the identical refusal once per
	//distinct instantiation key. A failed first attempt never becomes
	//resolvable later (top-level names all register before any body
	//pass resolves), so the marker cannot freeze a legitimate forward
	//reference — those bind on the first attempt. The splice arms
	//reset it with the fresh target expression.
	bool bBindAttempted = false;
};

//v0.13.21 (D-5): one type parameter's constraint conjunction — the
//'&'-spelled list at the declaration. Every entry checks
//independently at the instantiation point; the wire stays
//single-valued per parameter until NCU 2.35 (Task 9).
using SnTypeConstraintList = std::vector<SnTypeConstraint>;

//A syntax node of function declaration.
class NLANG_COMPILER_API SnFunction : public SnCompoundField
{
	friend class DataGenerateAccessor;
	typedef SnCompoundField Super_;
public:
	typedef ChildFieldList<SnFormalParam> ParamList;
	typedef RnFunction RuntimeType;
public:
	//Create from parsing information.
	SnFunction(FieldAccessType, NodeBits flags, SnFieldExpr *pReturnType,
		std::string *pName, UniquePtrList<SnFormalParam> upParams,
		const ISourceLocation &loc);

	//Create from an existing meta function.
	explicit SnFunction(RnFunction &);

	//Get the return type of this function.
	SnFieldExpr *ReturnType() const
	{
		return m_pReturnType;
	}

	//Get the parameters.
	//@{
	const ParamList &Params() const
	{
		return *m_upParams;
	}

	ParamList &Params()
	{
		return *m_upParams;
	}
	//@}

	using ContractList = std::vector<std::unique_ptr<SnAssertStmt>>;
	const ContractList &Contracts() const { return m_contracts; }
	void SetContracts(ContractList clauses) { m_contracts = std::move(clauses); }

	//Set the statements.
	void Body(SnParagraph *pBody)
	{
		ResetChild(m_pBody, pBody);
	}

	//Get the statements in this function.
	SnParagraph *Body() const
	{
		return m_pBody;
	}

	//Is the return type not "void"?
	bool HasReturn() const
	{
		return m_pReturnType != nullptr;
	}

	//0.13.1a: generic free function declaration — the type parameter
	//names written on the declaration (`T identity<T>(T v)`). Empty for
	//ordinary functions; the names scope the body and drive call-site
	//type-argument inference (the inference walker reads the function's
	//own formals). Mirrors SnClassDecl's declaration-side generic state.
	bool IsGenericDeclaration() const { return !m_typeParamNames.empty(); }
	const std::vector<std::string>& TypeParamNames() const
	{ return m_typeParamNames; }
	void SetTypeParamNames(std::vector<std::string> names)
	{ m_typeParamNames = std::move(names); }

	//v0.14.32: an imported stub's producer-side parameter descriptors.
	//The AST is rebuilt from a degraded type expression (NonSerialized
	//leaves become int32), so registration reads this vector instead for
	//signature identity; empty for source-declared functions.
	const std::vector<ParamTypeDesc>& ImportedParamTypeDescs() const
	{ return m_importedParamTypeDescs; }
	void SetImportedParamTypeDescs(std::vector<ParamTypeDesc> descs)
	{ m_importedParamTypeDescs = std::move(descs); }

	//v0.13.19 (D-1), v0.13.21 conjunction (D-5): the constraints of the
	//type parameters, index-aligned with TypeParamNames() (names[i] <->
	//constraints[i]); constraints[i] is the parameter's '&' list, each
	//entry checking independently at the instantiation point. Carried
	//from the grammar; the family constraints are read at the free-
	//function call's inference completion
	//(TypeParamConstraintChecks.cpp, Task 2).
	const std::vector<SnTypeConstraintList>& TypeParamConstraints() const
	{ return m_typeParamConstraints; }
	//The resolution side binds the nominal targets' pTargetDecl views
	//in place (ResolveTypeParamConstraintTargets).
	std::vector<SnTypeConstraintList>& TypeParamConstraints()
	{ return m_typeParamConstraints; }
	void SetTypeParamConstraints(
		std::vector<SnTypeConstraintList> constraints);

	//Does this function have an implementation a call can run? True when
	//it carries a body (source), the native flag (a host-table binding),
	//or the imported flag (a foreign unit's registration). A body-less,
	//non-native, non-imported declaration — the abstract shape a class or
	//struct member takes from a trailing ';' — has nothing to run. This is
	//the single definition of the constructor-registration predicate: the
	//backend's VmBackend::IsRegisteredCtor delegates here and the
	//resolver's constructor-candidate filter (ExprResolverNew.cpp) calls
	//it, so the two layers never diverge — a divergent filter splits the
	//frame-walker claim from the codegen claim (see VmBackend.h).
	//v0.12.3 dictionary model: a generic instantiation's member is a
	//signature copy of its template member — the implementation lives on
	//the template row, so the copy counts as implemented (the only
	//readers that can see copies are candidate collectors; every binder
	//rebinds to the record-owning template member afterwards).
	//Out-of-line: the instantiation parentage test needs SnClassDecl,
	//declared in SnMisc.h (SnData.h only forward-sees syntax nodes).
	bool HasImplementation() const;

#ifdef NLANG_ENABLE_LLVM
	llvm::Function *MetaFunc() const;
#endif

	SnField *FindField(const std::string& sName) const override;

	//Accept a visitor using the Visitor design pattern.
	void Accept(ISyntaxNodeVisitor &v) override;

	std::string ToString() const override;

	bool ConflictedWith(const SnField &other,
		const GenericInstanceRegistry &generics) const override;

	bool ReplaceChildNode(SyntaxNode*, SyntaxNode*) override;

	virtual SnField *EvalDataType() const override;

	//Phase 8e-3: marks a synthetic method on a built-in generic class
	//(e.g. List<int>.Add). When true, VmBackend emits OP_Box before
	//OP_CallMethod for primitive-typed arguments — the runtime side
	//operates on Object/heap-idx storage (erasure model).
	bool m_bErasedGeneric = false;
	//0.10.14: the callee's index in the PRODUCER's own function table,
	//created onto every function stub (all creation sites pass it). The
	//namespace branch of the cross-unit slot record (free functions,
	//interface statics, enum methods) carries it as
	//SymbolImport::ownerOrdinal so nlink single-selects the record
	//instead of scanning by name+arity — the same authority+recheck
	//model as class/struct member ordinals. 0xFFFF = not created from a
	//producer table index (own declarations, or a producer table
	//beyond the 16-bit index space).
	uint16_t m_iProducerFuncIdx = 0xFFFF;
private:
	void Init();
	SnFieldExpr *m_pReturnType;
	std::unique_ptr<ParamList> m_upParams;
	ContractList m_contracts;
	SnParagraph *m_pBody;
	std::vector<std::string> m_typeParamNames;
	std::vector<ParamTypeDesc> m_importedParamTypeDescs;
	std::vector<SnTypeConstraintList> m_typeParamConstraints;
};

} //namespace nlang