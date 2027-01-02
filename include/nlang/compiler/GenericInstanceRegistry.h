/*---
GenericInstanceRegistry.h - declared-generic placeholder and
instantiation registry, scoped to one build.

Compile-time machinery for `class Name<T, ...>` declarations: the
template resolves its member signatures against interned placeholder
types (one per type parameter), and each `Name<Arg...>` use creates a
synthetic instantiation whose members are signature deep-copies with
placeholders substituted. All artifacts are compile-time only: the
instantiations never enter the syntax tree. The dictionary model keeps
one implementation per template — the compiled records stay with the
template row in its owning unit, and the backend's slot throats resolve
instantiation references to those records (same unit: table hit;
another unit: the standard import-slot path).

The registry is owned by ModuleRegistry — one instance per BUILD. A
process-global cache would be keyed by per-build values (raw tree
pointers, unit indices that restart at 0), so a second in-process
build would inherit the first build's entries: the unit-index
collision walks stale instances and corrupts the build (observed as a
silent exception in the in-process test harness). The registry also
owns every node it creates (placeholders and instantiations) and frees
them when the build ends.
---*/
#ifndef NLANG_COMPILER_GENERIC_INSTANCE_REGISTRY_H
#define NLANG_COMPILER_GENERIC_INSTANCE_REGISTRY_H

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace nlang
{

//0.13.1b: declaration-time cap on a generic declaration's type
//parameters. Ordinals are 0-based and travel one byte per descriptor
//table, whose top bit (bit 7) is the slot selector — the owning
//declaration's table vs the method's own (v0.13.20) — and whose top
//value (0xFF) stays the no-ordinal marker
//(SnTypeNameExpr::kNoTypeParamOrdinal). Each table therefore spans
//ordinals 0-126; the cap keeps every per-table ordinal in range.
constexpr size_t kMaxGenericTypeParams = 127;

class SnClassDecl;
class SnField;
class SnFunction;
class SnInterfaceDecl;
class SnStructDecl;
class SyntaxNode;

class GenericInstanceRegistry
{
public:
	//v0.16.27: declared and defined out-of-line — a make_unique caller
	//with only forward-declared pointee types must not instantiate the
	//implicit ctor's member-destruction cleanup (GCC does; MSVC defers).
	GenericInstanceRegistry();
	~GenericInstanceRegistry();

	//The template's placeholder for the type parameter `name` at
	//parameter position `position` (interned on first request; one node
	//per (template, parameter) pair). The template node is a generic
	//CLASS declaration or — 0.13.1a — a generic free FUNCTION
	//declaration; both create the same opaque placeholder node.
	SnField* PlaceholderFor(SyntaxNode& tmpl, const std::string& name,
		size_t position);

	//Is this field one of the interned type-parameter placeholders?
	bool IsPlaceholder(const SnField* pField) const;

	//The parameter position a placeholder stands for (an index into the
	//template's TypeParamNames()). Precondition: IsPlaceholder.
	size_t PlaceholderIndex(const SnField* pPlaceholder) const;

	//v0.13.19 Task 4: the template that interned this placeholder; null
	//when the field is not a placeholder. The resolution arm and the
	//backend read the owner's constraint list from here — the placeholder
	//node itself stays empty (unconstrained placeholders must remain
	//byte-identical, pinned by the err legs).
	SyntaxNode* OwningTemplateOfPlaceholder(
		const SnField* pPlaceholder) const;

	//v0.13.20 Task 8 review fix: the identity relation over resolved
	//type rows — the one comparison every same-shape pair question
	//consults (duplicate-declaration conflicts, the override bijection
	//via the TypeExprsIdentical seam). Two rows are identical when they
	//are the same node, or placeholders of the same table kind at the
	//same in-declaration ordinal, or instantiation shells of the same
	//template (declared shells: registered template row + identical
	//argument trees; builtin shells: base name + identical argument
	//trees), or array tokens with identical element rows. Everything
	//else — distinct concrete rows, a placeholder against a concrete
	//row — is different. Interning mints one node per type for
	//everything else, so structural comparison matters exactly where a
	//second same-shape declaration mints distinct nodes.
	bool TypeRowsIdentical(const SnField* pRowA, const SnField* pRowB) const;

	//v0.13.20 re-review fix: the size of a function's own type-parameter
	//table — direct from the declaration, or through the record-owning
	//template row for instantiation clones (clones drop the own names
	//with the rest of the declaration face). The full signature identity
	//(spec D-6) is the value surface PLUS this count, so the duplicate
	//gate reads it too: same value face with different own tables is a
	//legal overload family (the higher-arity member declines inference
	//unless every parameter is spelled), not a redefinition.
	size_t OwnTypeParamCountOf(const SnFunction& f) const;

	//The template a declared instantiation was created from; null when
	//the field is not a declared-generic instantiation.
	SnClassDecl* InstanceOf(const SnClassDecl* pInstance) const;

	//v0.12.3 dictionary model: the record-owning TEMPLATE member for an
	//instantiation's signature copy, recorded by the member fill at
	//clone time (the pair is known exactly there — a later mutation of
	//either member list cannot drift the mapping). Returns null for
	//anything that is not an instantiation member (plain classes own
	//their records). One authority for the clone-to-owner mapping: the
	//resolver keeps clones bound (every type read wants the substituted
	//surface) and the backend's slot throats resolve to the owner here
	//(every record read wants the template row).
	SnField* RecordOwnerOfMember(const SnField* pMember) const;

	//Record a freshly created instantiation. GetDeclaredGenericClassDecl
	//is the only creating site; this call publishes the instance in the
	//cache and links it to its template.
	void AdoptInstance(SnClassDecl* pInstance, const SnClassDecl* pTemplate,
		const std::vector<const SnField*>& typeArgs);

	//Record the clone-to-record-owner pair for one instantiation member
	//(called by the member fill right after the copy joins the shell).
	void AdoptMemberClone(SnField* pClone, const SnField* pSource);

	//The created instantiation a clone member belongs to, recorded by the
	//same fill-time pair point as AdoptMemberClone. The backend's static-
	//call arm reads it for the frame descriptor cell (a clone static's
	//cell is the instantiation's descriptor row); null for non-clones.
	SnClassDecl* InstantiationOfClone(const SnField* pMember) const;

	//0.13.1c Task 8: the interface twin of the clone-to-instantiation
	//pair. The backend's static-call arm consults it when a clone
	//static's frame descriptor names a generic INTERFACE instantiation
	//(the class channel answers class clones; the two never alias —
	//each adopt names its own kind).
	SnInterfaceDecl* InstantiationOfInterfaceClone(
		const SnField* pMember) const;
	void AdoptInterfaceCloneInstantiation(SnField* pClone,
		const SnInterfaceDecl* pInstance);

	//Record the clone-to-instantiation pair for one instantiation member
	//(called by the member fill right after the copy joins the shell).
	void AdoptCloneInstantiation(SnField* pClone,
		const SnClassDecl* pInstance);

	//The created instance for (template, type arguments), or null when
	//this combination has not been created yet.
	SnClassDecl* FindInstance(const SnClassDecl* pTemplate,
		const std::vector<const SnField*>& typeArgs) const;

	//Iterate every declared instantiation, in creation order. Compile-time
	//surfaces (diagnostics, tests) enumerate through this; the runtime
	//records never do — they live on the template rows.
	void ForEachInstance(
		const std::function<void(SnClassDecl&)>& visitor) const;

	//0.13.1c: the interface channel, parallel to the class maps. The
	//class paths keep their exact types and consumers; GetDeclared-
	//GenericInterfaceDecl is the only writer, via the same two-phase
	//publish-then-fill contract (AdoptInterfaceInstance before the
	//recursive fill window).
	SnInterfaceDecl* FindInterfaceInstance(
		const SnInterfaceDecl* pTemplate,
		const std::vector<const SnField*>& typeArgs) const;
	void AdoptInterfaceInstance(SnInterfaceDecl* pInstance,
		const SnInterfaceDecl* pTemplate,
		const std::vector<const SnField*>& typeArgs);
	//The interface template a created interface instantiation was created
	//from; null when the node is not one.
	SnInterfaceDecl* InstanceOfInterface(
		const SnInterfaceDecl* pInstance) const;

	//v0.13.21: the struct channel, parallel to the class maps. Struct
	//instantiations materialize layout (per-instantiation rows), so the
	//shells are first-class compile-time surfaces: RegisterStructs walks
	//them through ForEachStructInstance, and the two-key naming contract
	//resolves their template through InstanceOfStruct. GetDeclared-
	//GenericStructDecl is the only writer, via the same two-phase
	//publish-then-fill contract (AdoptStructInstance before the
	//recursive fill window; the adopt also stamps the shell's
	//InstantiatedFrom backlink, mirroring AdoptInstance).
	SnStructDecl* FindStructInstance(const SnStructDecl* pTemplate,
		const std::vector<const SnField*>& typeArgs) const;
	void AdoptStructInstance(SnStructDecl* pInstance,
		const SnStructDecl* pTemplate,
		const std::vector<const SnField*>& typeArgs);
	SnStructDecl* InstanceOfStruct(const SnStructDecl* pInstance) const;
	void ForEachStructInstance(
		const std::function<void(SnStructDecl&)>& visitor) const;

	//Concurrent-instantiation depth, the live instantiation chain: nested creations
	//fire synchronously inside BOTH phases of the creation window — the
	//template-completion preamble resolves member types and the member
	//cloning substitutes them — each nested creation through a freshly
	//constructed resolver, so the chain depth is registry state rather
	//than resolver state. Enter/Leave pair is called by the resolver's
	//RAII claim around the window; the depth guard at the creation entry
	//reads the value.
	int GenericInstantiationDepth() const { return m_iGenericInstantiationDepth; }
	void EnterInstantiationDepth() { ++m_iGenericInstantiationDepth; }
	void LeaveInstantiationDepth() { --m_iGenericInstantiationDepth; }

	//Depth-limit diagnostic bookkeeping: true on the FIRST guard trip
	//for this template — the caller logs the depth diagnostic then;
	//later trips of the same template family stay silent. One defect,
	//one diagnostic: the unwinding resolution arms retry the chain
	//(measured at 131071 guard trips for one six-line program), and
	//every retry of an already-reported family repeats the same
	//message. Presentation-only dedup — never gates a creation. Per-build
	//state. The key is node identity: the class and interface templates
	//dedup in one set (implicit upcast — no cast at call sites).
	bool MarkDepthLimitReported(const SyntaxNode* pTemplate)
	{
		return m_depthLimitReportedTmpls.insert(pTemplate).second;
	}

	//v0.13.19 (spec D-2/D-3): constraint-refusal diagnostic bookkeeping —
	//the MarkDepthLimitReported discipline applied to the argument-point
	//check (family and nominal constraints alike). A refused
	//instantiation never caches (the check sits before the two-phase
	//publish), so every later reference to the same (template,
	//arguments) re-trips the creation throat and would repeat the
	//identical named diagnostic. True on the FIRST refusal of this key
	//— the caller logs then; later trips stay silent.
	//Presentation-only dedup — never gates the refusal itself, which is
	//the null return either way. Per-build state; the key is node
	//identity, and the class and interface templates share the set
	//through implicit upcast (m_depthLimitReportedTmpls' doctrine).
	bool MarkConstraintRefusalReported(const SyntaxNode* pTemplate,
		const std::vector<const SnField*>& typeArgs)
	{
		return m_constraintRefusalReported.insert(
			ConstraintRefusalKey{pTemplate, typeArgs}).second;
	}

private:
	//Pointer-identity key: the template node plus the interned type-
	//argument fields (interned tokens keep identity per element type).
	//Templated on the template-node kind (0.13.1c): the class channel
	//keys on SnClassDecl, the interface channel on SnInterfaceDecl —
	//one comparison shape, no cross-kind pointer punning.
	template<typename T>
	struct InstanceKey
	{
		const T* pTemplate;
		std::vector<const SnField*> typeArgs;
		bool operator<(const InstanceKey& rhs) const
		{
			if (pTemplate != rhs.pTemplate)
				return pTemplate < rhs.pTemplate;
			if (typeArgs.size() != rhs.typeArgs.size())
				return typeArgs.size() < rhs.typeArgs.size();
			for (size_t i = 0; i < typeArgs.size(); ++i)
				if (typeArgs[i] != rhs.typeArgs[i])
					return typeArgs[i] < rhs.typeArgs[i];
			return false;
		}
	};
	struct PlaceholderKey
	{
		const SyntaxNode* pTemplate;
		std::string name;
		bool operator<(const PlaceholderKey& rhs) const
		{
			if (pTemplate != rhs.pTemplate)
				return pTemplate < rhs.pTemplate;
			return name < rhs.name;
		}
	};
	//v0.13.19: the constraint-refusal memo's key — the template node plus
	//the refused argument identity (InstanceKey's comparison shape,
	//SyntaxNode-typed so the class and interface channels share one
	//set).
	struct ConstraintRefusalKey
	{
		const SyntaxNode* pTemplate;
		std::vector<const SnField*> typeArgs;
		bool operator<(const ConstraintRefusalKey& rhs) const
		{
			if (pTemplate != rhs.pTemplate)
				return pTemplate < rhs.pTemplate;
			if (typeArgs.size() != rhs.typeArgs.size())
				return typeArgs.size() < rhs.typeArgs.size();
			for (size_t i = 0; i < typeArgs.size(); ++i)
				if (typeArgs[i] != rhs.typeArgs[i])
					return typeArgs[i] < rhs.typeArgs[i];
			return false;
		}
	};

	//v0.16.27: the four value-owning maps hold unique_ptr (the template
	//and mirror maps beside them stay borrowing).
	std::map<PlaceholderKey, std::unique_ptr<SnField>> m_placeholders;
	std::map<const SnField*, size_t> m_placeholderIndex;
	std::map<const SnField*, SyntaxNode*> m_placeholderTemplate;
	std::map<InstanceKey<SnClassDecl>, std::unique_ptr<SnClassDecl>> m_instances;
	std::map<const SnClassDecl*, const SnClassDecl*> m_instanceTemplate;
	//0.13.1c interface channel, parallel to the class maps (kept exact
	//so the class paths and their consumers stay untouched).
	std::map<InstanceKey<SnInterfaceDecl>, std::unique_ptr<SnInterfaceDecl>> m_ifaceInstances;
	std::map<const SnInterfaceDecl*, const SnInterfaceDecl*>
		m_ifaceInstanceTemplate;
	//v0.13.21 struct channel, same minimal-channel ruling.
	std::map<InstanceKey<SnStructDecl>, std::unique_ptr<SnStructDecl>> m_structInstances;
	std::map<const SnStructDecl*, const SnStructDecl*>
		m_structInstanceTemplate;
	std::map<const SnField*, const SnField*> m_memberRecordOwner;
	std::map<const SnField*, const SnClassDecl*> m_memberInstantiation;
	//0.13.1c Task 8: the interface twin of m_memberInstantiation (the
	//minimal-channel ruling — class paths keep their exact types).
	std::map<const SnField*, const SnInterfaceDecl*> m_ifaceCloneInstantiation;
	int m_iGenericInstantiationDepth = 0;
	std::set<const SyntaxNode*> m_depthLimitReportedTmpls;
	std::set<ConstraintRefusalKey> m_constraintRefusalReported;
};

} //namespace nlang

#endif //NLANG_COMPILER_GENERIC_INSTANCE_REGISTRY_H
