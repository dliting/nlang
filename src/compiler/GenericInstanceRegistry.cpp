/*--- GenericInstanceRegistry.cpp — 声明泛型实例注册表的实现：占位符
    供给、实例缓存与按单元分桶（类契约见公共头文件）。
    从 ExprResolverGenericInstantiation.cpp 抽取（文件规模守卫驱动的拆分，零行为
    变化）。
---*/
#include "SnExtraTypes.h"
#include "SnMisc.h"
#include "SnData.h"
#include "ScriptLocation.h"
#include "SnArrayTypeToken.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <cassert>
#include <nlang/runtime/StackDump.h>

namespace nlang
{

GenericInstanceRegistry::~GenericInstanceRegistry()
{
	//The registry owns every node it created. Instances and placeholders
	//are detached from any tree, so nothing else frees them.
	for (auto& kv : m_instances)
		delete kv.second;
	for (auto& kv : m_ifaceInstances)
		delete kv.second;
	for (auto& kv : m_structInstances)
		delete kv.second;
	for (auto& kv : m_placeholders)
		delete kv.second;
}

SnField* GenericInstanceRegistry::PlaceholderFor(SyntaxNode& tmpl,
	const std::string& name, size_t position)
{
	const PlaceholderKey key{&tmpl, name};
	auto it = m_placeholders.find(key);
	if (it != m_placeholders.end())
		return it->second;
	//An opaque class-typed node: every type-binding site accepts it and
	//nothing dereferences into it (members never reference placeholders).
	//The node flag marks it for the backend's context-free kind
	//classification (RTK_TypeParam); the index map below remains the
	//substitution-side position lookup.
	auto* pName = new std::string(name);
	auto* pPlaceholder = new SnClassDecl(pName, nullptr,
		new PtrList<SnField>(), *tmpl.Location());
	pPlaceholder->SetTypeParamPlaceholder();
	m_placeholders[key] = pPlaceholder;
	m_placeholderIndex[pPlaceholder] = position;
	m_placeholderTemplate[pPlaceholder] = &tmpl;
	return pPlaceholder;
}

bool GenericInstanceRegistry::IsPlaceholder(const SnField* pField) const
{
	return pField && m_placeholderIndex.count(pField) > 0;
}

size_t GenericInstanceRegistry::PlaceholderIndex(
	const SnField* pPlaceholder) const
{
	auto it = m_placeholderIndex.find(pPlaceholder);
	NLANG_ASSERT(it != m_placeholderIndex.end());
	return it->second;
}

SyntaxNode* GenericInstanceRegistry::OwningTemplateOfPlaceholder(
	const SnField* pPlaceholder) const
{
	auto it = m_placeholderTemplate.find(pPlaceholder);
	return it != m_placeholderTemplate.end() ? it->second : nullptr;
}

namespace {

//Element-wise recursion for the instantiation arms: same arity, then
//the identity relation on every argument row.
bool ArgumentRowsIdentical(const GenericInstanceRegistry &reg,
	const std::vector<SnField*> &argsA, const std::vector<SnField*> &argsB)
{
	if (argsA.size() != argsB.size())
		return false;
	for (size_t i = 0; i < argsA.size(); ++i)
		if (!reg.TypeRowsIdentical(argsA[i], argsB[i]))
			return false;
	return true;
}

//Class-row arm of the identity relation: instantiation shells only.
//Declared shells answer by registered template row; builtin shells
//(not adopted — SyntheticBuiltinRegistry owns them) by base name. A
//declared/builtin mix has no equal template, so it falls out at the
//template compare; plain classes are never equal here (distinct
//pointers, and the shell check keeps them out of the name arm).
bool ClassShellRowsIdentical(const GenericInstanceRegistry &reg,
	const SnClassDecl &clsA, const SnClassDecl &clsB)
{
	if (!clsA.IsGenericInstantiation() || !clsB.IsGenericInstantiation())
		return false;
	//The shell's intern key carries the type arguments' reference
	//marks alongside the base name (func<int,int> vs func<int,int&>:
	//same types, distinct keys — the marks are part of the func
	//value shape). Declared shells carry no marks (their &-ness rides
	//the cloned member signatures), so the compare is uniform.
	if (clsA.GenericRefFlags() != clsB.GenericRefFlags())
		return false;
	const SnClassDecl *pTmplA = reg.InstanceOf(&clsA);
	const SnClassDecl *pTmplB = reg.InstanceOf(&clsB);
	if (pTmplA != pTmplB)
		return false;
	if (pTmplA)
		return ArgumentRowsIdentical(reg, clsA.GenericTypeArgs(),
			clsB.GenericTypeArgs());
	return clsA.BaseName() == clsB.BaseName()
		&& ArgumentRowsIdentical(reg, clsA.GenericTypeArgs(),
			clsB.GenericTypeArgs());
}

//Interface-row arm of the identity relation: instantiation shells only,
//by registered template row + argument trees (the class arm's shape on
//the interface channel). Both rows must be ADOPTED shells — the null
//template side never compares equal, so a hypothetical un-adopted
//synthetic channel cannot merge distinct templates with equal args
//(latent hazard tightened in the re-review round).
bool IfaceShellRowsIdentical(const GenericInstanceRegistry &reg,
	const SnInterfaceDecl &ifA, const SnInterfaceDecl &ifB)
{
	if (!ifA.IsGenericInstantiation() || !ifB.IsGenericInstantiation())
		return false;
	const SnInterfaceDecl *pTmplA = reg.InstanceOfInterface(&ifA);
	if (!pTmplA || pTmplA != reg.InstanceOfInterface(&ifB))
		return false;
	return ArgumentRowsIdentical(reg, ifA.GenericTypeArgs(),
		ifB.GenericTypeArgs());
}

} //namespace

//Interning mints one node per type for keyword/struct/enum rows, plain
//classes and same-key shells, so the pointer fast path decides those;
//the structural arms exist exactly for the shapes a second same-shape
//declaration mints distinct nodes for — placeholder pairs (interned
//per declaring method/class) and shells keyed on those placeholders.
bool GenericInstanceRegistry::TypeRowsIdentical(
	const SnField *pRowA, const SnField *pRowB) const
{
	if (pRowA == pRowB)
		return true;
	if (!pRowA || !pRowB)
		return false;
	const bool bPlaceA = IsPlaceholder(pRowA);
	const bool bPlaceB = IsPlaceholder(pRowB);
	if (bPlaceA || bPlaceB)
	{
		//A placeholder against a concrete row is never identical; the
		//pair compares by table kind + in-declaration ordinal.
		if (!bPlaceA || !bPlaceB)
			return false;
		return OwningTemplateOfPlaceholder(pRowA)->Kind()
				== OwningTemplateOfPlaceholder(pRowB)->Kind()
			&& PlaceholderIndex(pRowA) == PlaceholderIndex(pRowB);
	}
	switch (pRowA->Kind())
	{
	case NK_ClassDecl:
		return pRowB->Kind() == NK_ClassDecl
			&& ClassShellRowsIdentical(*this,
				static_cast<const SnClassDecl &>(*pRowA),
				static_cast<const SnClassDecl &>(*pRowB));
	case NK_InterfaceDecl:
		return pRowB->Kind() == NK_InterfaceDecl
			&& IfaceShellRowsIdentical(*this,
				static_cast<const SnInterfaceDecl &>(*pRowA),
				static_cast<const SnInterfaceDecl &>(*pRowB));
	case NK_ArrayTypeToken:
		if (pRowB->Kind() != NK_ArrayTypeToken)
			return false;
	{
		//Rank rides the token (T[] vs T[,] are distinct types — the
		//stdlib mean family overloads on it), so the element recursion
		//only runs for same-rank pairs.
		const auto &tokA = static_cast<const SnArrayTypeToken &>(*pRowA);
		const auto &tokB = static_cast<const SnArrayTypeToken &>(*pRowB);
		if (tokA.Rank() != tokB.Rank())
			return false;
		return TypeRowsIdentical(tokA.ElemTypeOf(), tokB.ElemTypeOf());
	}
	default:
		//Keyword/struct/enum rows and plain classes: interned per
		//type — distinct pointers are distinct types.
		return false;
	}
}

//The own type-parameter count of one function, resolved through the
//record-owning template row for instantiation clones (the copy drops
//the own names). The single authority: the seam's free function
//delegates here, and the duplicate gate reads it through
//SnFunction::ConflictedWith.
size_t GenericInstanceRegistry::OwnTypeParamCountOf(
	const SnFunction &f) const
{
	if (!f.TypeParamNames().empty())
		return f.TypeParamNames().size();
	auto *pOwner = RecordOwnerOfMember(&f);
	if (pOwner && pOwner->Kind() == NK_Function)
		return static_cast<const SnFunction*>(pOwner)
			->TypeParamNames().size();
	return 0;
}

SnClassDecl* GenericInstanceRegistry::InstanceOf(
	const SnClassDecl* pInstance) const
{
	auto it = m_instanceTemplate.find(pInstance);
	return it != m_instanceTemplate.end()
		? const_cast<SnClassDecl*>(it->second) : nullptr;
}

SnField* GenericInstanceRegistry::RecordOwnerOfMember(
	const SnField* pMember) const
{
	//Fill-time map lookup (AdoptMemberClone): the pair was recorded
	//when the copy joined the shell, so later member-list mutations on
	//either side cannot drift the mapping. Non-const like InstanceOf:
	//the registry creates and owns these nodes, and record consumers
	//need the owning pointer.
	auto it = m_memberRecordOwner.find(pMember);
	return it != m_memberRecordOwner.end()
		? const_cast<SnField*>(it->second) : nullptr;
}

void GenericInstanceRegistry::AdoptInstance(SnClassDecl* pInstance,
	const SnClassDecl* pTemplate,
	const std::vector<const SnField*>& typeArgs)
{
	InstanceKey<SnClassDecl> key{pTemplate, typeArgs};
	m_instances[key] = pInstance;
	m_instanceTemplate[pInstance] = pTemplate;
	//Node-side mirror of m_instanceTemplate: the visibility folds read it
	//from the record with no registry handle. const_cast like InstanceOf —
	//the registry owns both records.
	pInstance->InstantiatedFrom(const_cast<SnClassDecl*>(pTemplate));
}

void GenericInstanceRegistry::AdoptMemberClone(SnField* pClone,
	const SnField* pSource)
{
	m_memberRecordOwner[pClone] = pSource;
}

SnClassDecl* GenericInstanceRegistry::InstantiationOfClone(
	const SnField* pMember) const
{
	auto it = m_memberInstantiation.find(pMember);
	return it != m_memberInstantiation.end()
		? const_cast<SnClassDecl*>(it->second) : nullptr;
}

void GenericInstanceRegistry::AdoptCloneInstantiation(SnField* pClone,
	const SnClassDecl* pInstance)
{
	m_memberInstantiation[pClone] = pInstance;
}

SnInterfaceDecl* GenericInstanceRegistry::InstantiationOfInterfaceClone(
	const SnField* pMember) const
{
	auto it = m_ifaceCloneInstantiation.find(pMember);
	return it != m_ifaceCloneInstantiation.end()
		? const_cast<SnInterfaceDecl*>(it->second) : nullptr;
}

void GenericInstanceRegistry::AdoptInterfaceCloneInstantiation(
	SnField* pClone, const SnInterfaceDecl* pInstance)
{
	m_ifaceCloneInstantiation[pClone] = pInstance;
}

SnClassDecl* GenericInstanceRegistry::FindInstance(
	const SnClassDecl* pTemplate,
	const std::vector<const SnField*>& typeArgs) const
{
	auto it = m_instances.find(InstanceKey<SnClassDecl>{pTemplate, typeArgs});
	return it != m_instances.end() ? it->second : nullptr;
}

void GenericInstanceRegistry::ForEachInstance(
	const std::function<void(SnClassDecl&)>& visitor) const
{
	for (const auto& kv : m_instances)
		visitor(*kv.second);
}

SnInterfaceDecl* GenericInstanceRegistry::FindInterfaceInstance(
	const SnInterfaceDecl* pTemplate,
	const std::vector<const SnField*>& typeArgs) const
{
	auto it = m_ifaceInstances.find(
		InstanceKey<SnInterfaceDecl>{pTemplate, typeArgs});
	return it != m_ifaceInstances.end() ? it->second : nullptr;
}

void GenericInstanceRegistry::AdoptInterfaceInstance(
	SnInterfaceDecl* pInstance, const SnInterfaceDecl* pTemplate,
	const std::vector<const SnField*>& typeArgs)
{
	InstanceKey<SnInterfaceDecl> key{pTemplate, typeArgs};
	m_ifaceInstances[key] = pInstance;
	m_ifaceInstanceTemplate[pInstance] = pTemplate;
	pInstance->InstantiatedFrom(const_cast<SnInterfaceDecl*>(pTemplate));
}

SnInterfaceDecl* GenericInstanceRegistry::InstanceOfInterface(
	const SnInterfaceDecl* pInstance) const
{
	auto it = m_ifaceInstanceTemplate.find(pInstance);
	return it != m_ifaceInstanceTemplate.end()
		? const_cast<SnInterfaceDecl*>(it->second) : nullptr;
}

SnStructDecl* GenericInstanceRegistry::FindStructInstance(
	const SnStructDecl* pTemplate,
	const std::vector<const SnField*>& typeArgs) const
{
	auto it = m_structInstances.find(
		InstanceKey<SnStructDecl>{pTemplate, typeArgs});
	return it != m_structInstances.end() ? it->second : nullptr;
}

void GenericInstanceRegistry::AdoptStructInstance(SnStructDecl* pInstance,
	const SnStructDecl* pTemplate,
	const std::vector<const SnField*>& typeArgs)
{
	InstanceKey<SnStructDecl> key{pTemplate, typeArgs};
	m_structInstances[key] = pInstance;
	m_structInstanceTemplate[pInstance] = pTemplate;
	//Node-side mirror of m_structInstanceTemplate (AdoptInstance's
	//doctrine): the naming contract's QualifiedName arm reads the
	//backlink from the record with no registry handle.
	pInstance->InstantiatedFrom(const_cast<SnStructDecl*>(pTemplate));
}

SnStructDecl* GenericInstanceRegistry::InstanceOfStruct(
	const SnStructDecl* pInstance) const
{
	auto it = m_structInstanceTemplate.find(pInstance);
	return it != m_structInstanceTemplate.end()
		? const_cast<SnStructDecl*>(it->second) : nullptr;
}

void GenericInstanceRegistry::ForEachStructInstance(
	const std::function<void(SnStructDecl&)>& visitor) const
{
	for (const auto& kv : m_structInstances)
		visitor(*kv.second);
}

} //namespace nlang
