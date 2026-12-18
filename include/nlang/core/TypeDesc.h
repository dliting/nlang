/*-----------------------------------------------------------------------------
	TypeDesc.h
	Recursive runtime-type descriptors (.ncu v1.12) — the true formal /
	return / field types a consumer needs to rebuild imported declarations.
-----------------------------------------------------------------------------*/

#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace nlang
{

class SnField;
struct CompiledModule;
class ModuleRegistry;

//Descriptor-only runtime type kinds. They never appear in the legacy
//fieldTypeKinds / returnTypeKind bytes, only inside TypeDesc — defined
//here because CompiledModule.h includes this header (the shared RTK_
//family lives next to those byte fields there). 0xFB stays clear of the
//0xFC/0xFD/0xFE default-value sentinels.
static constexpr uint8_t RTK_List          = 8;
static constexpr uint8_t RTK_Dict          = 9;
static constexpr uint8_t RTK_NonSerialized = 0xFB;

//v0.13.16 (D-3wire): the enum identity kind for TypeDesc leaves lives
//in RuntimeTypeCodes.h (RTK_Enum = 29, after RTK_GenericInterfaceInst)
//since v0.13.21 Task 8 — like RTK_Interface it splits identity from
//storage and is a wire-visible kind, so the runtime-layer RTK charter
//owns it; the ordered constraint family set consumes it too. A
//descriptor names the enumKeys row, while every storage-tier byte
//(fieldTypeKinds, locals, record headers) keeps the erased RTK_Int32.

//v0.13.19 (spec D-1/D-4): the category of one type parameter's
//constraint. The values are the wire block's category bytes (0 none /
//1 nominal / 2 family) so the module serializer casts without a
//mapping table. Single definition — the AST side (SnData.h) and the
//module records include it from here; a second definition would drift.
enum class TypeParamConstraintKind : uint8_t
{
	None = 0,
	Nominal = 1,
	Family = 2
};

//The built-in kind-family vocabulary of the constraint position (spec
//D-3): number = the ten numeric kinds, ordered = number plus char and
//string. The values are the wire block's family bytes (0/1).
enum class TypeParamConstraintFamily : uint8_t
{
	Number = 0,
	Ordered = 1
};


//Formal-parameter descriptor flags (AST-side marks the stub rebuild
//re-stamps so the consumer's call-site checks bind): PTDF_Ref — `T&`
//(NF_Ref on the formal and its type node); PTDF_Const — `const T&`
//(NF_Const on the formal, Task 9's read-only reference form).
static constexpr uint8_t PTDF_Ref   = 0x02;
static constexpr uint8_t PTDF_Const = 0x04;

//Defensive bounds shared by the writer and the reader. Generic nesting
//(List<List<...>>) is open-ended in the language, so BOTH sides enforce
//the depth cap: the reader rejects deeper modules, and BuildTypeDesc
//degrades a container that would nest past the cap to NonSerialized —
//what ncc writes always loads. Every nesting level adds at least one
//byte, so the depth cap alone bounds a well-formed prefix's size.
static constexpr size_t kMaxTypeDescDepth = 8;
//v0.13.9 Task 12 (D14): sentinel interface count for
//ValidateTypeDescIndices — a host-built module without an interfaces
//table skips the RTK_Interface bounds check (no table to bound against).
static constexpr size_t kNoInterfaceCount =
	static_cast<size_t>(-1);
//v0.13.16 (D-3wire): same sentinel doctrine for the enumKeys table —
//an absent table skips the RTK_Enum bounds check; an EMPTY table (size
//0, what ModuleLoader passes) is a real table and bounds normally.
static constexpr size_t kNoEnumCount =
	static_cast<size_t>(-1);
static constexpr size_t kMaxTypeDescBytes = 4096;

//Per-function formal descriptor count bound (reader-side input check;
//the writer's count comes from the AST, which the frame layout already
//caps far below this).
static constexpr size_t kMaxParamDescCount = 256;

//One recursive runtime-type descriptor. Wire form (AppendTypeDescBytes):
//  u8 kind
//  RTK_Struct / RTK_Class : u16 typeIdx (index into the module's
//                           structs / classes table)
//  RTK_Interface          : u16 typeIdx (index into the module's
//                           interfaces table — the identity tier,
//                           same u16 family as struct/class/enum)
//  RTK_Enum (v2.30)       : u16 typeIdx (index into the module's
//                           enumKeys table — a new arm, not extra bytes
//                           on the scalar arm, which is a "kind byte
//                           only" positional contract)
//  RTK_Array              : 1 nested element descriptor, then u8 rank
//  RTK_List               : 1 nested T descriptor
//  RTK_Dict               : 2 nested K, V descriptors
//  RTK_Func               : u8 paramCount, then paramCount+1 nested
//                           descriptors (params in declaration order,
//                           return last; the return is RTK_Void for a
//                           void signature), each followed by its u8
//                           qualifier flags (PTDF_Ref — the & marks
//                           inside a signature, v2.21).
//  RTK_TypeParam          : u8 typeParamOrdinal (the declared parameter
//                           position; the consumer stub names the leaf
//                           from the owning row's typeParamNames)
//  RTK_GenericClassInst /
//  RTK_GenericInterfaceInst (v2.24) /
//  RTK_GenericClassStructInst (v2.35):
//                           u16 template-row index (classes /
//                           interfaces / structs table per family),
//                           then u8
//                           argument count, then u16 spelling-length +
//                           that many head-spelling bytes (v2.32 — the
//                           qualified head spelling in the descriptor
//                           vocabulary; the class rows are erasure-bare
//                           by the two-key contract, so the row alone
//                           cannot rebuild it), then that many nested
//                           argument descriptors. The count rides the
//                           wire because the parser is wire-only — it
//                           has no table context to derive it from
//                           (RTK_Func's paramCount precedent).
//  every scalar kind (RTK_Int32/RTK_Float plus RTK_Byte..RTK_Char) /
//  RTK_String / RTK_Boxed / RTK_Void / RTK_NonSerialized : kind byte only
//RTK_NonSerialized is the "type present but not expressible" sentinel
//(defensive lookup misses, depth-cap escapes; interface types stopped
//degrading here when the identity tier made them a native wire kind) —
//consumers degrade to the int32 placeholder for those, matching the
//pre-v1.12 stub behavior.
struct TypeDesc
{
	uint8_t kind = RTK_NonSerialized;
	uint16_t typeIdx = 0xFFFF;
	//Array arm only: 0 = unannotated (Array<E> spelling, v0.12.7),
	//1 = T[], 2 = T[,] (kMaxArrayRank cap on the wire); every other
	//kind keeps the default and ignores the byte.
	uint8_t rank = 1;
	//RTK_TypeParam arm only: the declared parameter position
	//(0xFF = none — the defensive default for a label without a slot).
	uint8_t typeParamOrdinal = 0xFF;
	std::vector<TypeDesc> elems;
	//RTK_Func arm only: the qualifier flags of each element (params in
	//declaration order, return last — parallel to elems). PTDF_Ref for a
	//`T&` position; a signature without qualifiers keeps the vector
	//empty (wire readers then read all-zero flag bytes, v2.21).
	std::vector<uint8_t> elemFlags;
	//RTK_GenericClassInst / RTK_GenericInterfaceInst /
	//RTK_GenericClassStructInst arm only (v2.32):
	//the qualified head spelling in the descriptor vocabulary (e.g.
	//"pkg.Box") — deliberately NOT the erasure-bare row key (the
	//two-key contract keeps row keys bare, so the row name cannot
	//rebuild it). The cast edge converter reads it to speak the
	//loader's spelling. Empty on every other kind and on the
	//depth-cap degrade; the loader refuses an instantiation arm
	//whose carried spelling is empty (a producer always writes one).
	std::string headSpelling;
};

//Per-formal descriptor: the parameter's type plus its serialized flags.
struct ParamTypeDesc
{
	TypeDesc type;
	uint8_t flags = 0;  //PTDF_*
};

//v2.33 (v0.13.19 Task 8): one type parameter's constraint as the module
//record carries it — the wire form of SnTypeConstraint minus the AST
//views. Dense and index-aligned with the owning row's typeParamNames
//when non-empty (entry i names parameter i); the wire block writes one
//u8 entry count first, so a row may carry NO block (member function
//records name the OWNER's parameters and keep an empty vector — the
//owner row's block is the authority). Nominal entries carry the target
//descriptor; Family entries the family byte; None entries neither.
struct TypeParamConstraintDesc
{
	TypeParamConstraintKind kind = TypeParamConstraintKind::None;
	TypeParamConstraintFamily family = TypeParamConstraintFamily::Number;
	TypeDesc target;   //Nominal only; empty desc otherwise
};

//v2.35 (v0.13.21 Task 9): one template row's constraint block — one
//conjunction LIST per declared parameter, dense and index-aligned with
//the row's typeParamNames when non-empty (entry i is parameter i's
//'&'-spelled constraints). The wire block writes one u8 entry count,
//then per parameter a u8 conjunction count and that many
//TypeParamConstraintDesc records.
using TypeParamConstraintLists =
	std::vector<std::vector<TypeParamConstraintDesc>>;

//Append the wire form of td to out. Throws std::runtime_error on an
//arity violation (a container kind without its nested descriptors) —
//that is an upstream construction bug, not a serialization choice.
void AppendTypeDescBytes(std::vector<uint8_t>& out, const TypeDesc& td);

//Parse one descriptor from a byte buffer; the whole buffer must be
//consumed. Throws std::runtime_error on truncation, an unknown kind,
//over-deep nesting, or trailing bytes.
TypeDesc ParseTypeDescBytes(const uint8_t* pData, size_t size);

//Assert that every RTK_Struct / RTK_Class / RTK_Interface / RTK_Enum
//index lands inside the module's tables. Function records are parsed
//before the tables are, so this runs as a post-load pass. Throws
//std::runtime_error on violation. interfaceCount defaults to
//kNoInterfaceCount and enumCount to kNoEnumCount (skip those bounds
//checks — host-built modules may have no table).
void ValidateTypeDescIndices(const TypeDesc& td, size_t structCount,
	size_t classCount,
	size_t interfaceCount = kNoInterfaceCount,
	size_t enumCount = kNoEnumCount);

//Rewrite struct/class/interface table indices from producer numbering to
//consumer numbering (import merge). The merge maps are total over each
//kind's producer indices (every producer index gets a dedup-or-push
//entry), so a miss is an upstream construction bug — .at() makes it loud
//instead of silently keeping a stale index that can alias a wrong type.
//The interface and enum maps may be empty (no interface- or enum-typed
//leaves in the unit) — those leaves are remapped only when a map is
//provided.
void RemapTypeDesc(TypeDesc& td,
	const std::unordered_map<uint32_t, uint32_t>& structMap,
	const std::unordered_map<uint32_t, uint32_t>& classMap,
	const std::unordered_map<uint32_t, uint32_t>& interfaceMap
		= {},
	const std::unordered_map<uint32_t, uint32_t>& enumMap
		= {});

//Leaf-slot resolution for the named struct/class arms of BuildTypeDesc
//(phase 6 per-unit codegen): each callback slots one leaf into the
//module under construction — an own entry lookup or, for a cross-unit
//leaf, a fresh import placeholder. The callbacks own the table spelling
//and the own-miss policy (VmBackend's SlotFor family throws: an own
//declaration missing from its unit's table is a registration-order bug).
struct TypeLeafSlots
{
	std::function<uint32_t(SnField&)> structSlotOf;
	//v0.13.21 Task 9 (NCU 2.35): the struct instantiation leaf's
	//template-row anchor (the signature tier's slot — StructSlotFor
	//stays the storage tier's closed-row anchor). Required whenever a
	//struct-instantiation leaf is built; a null callback throws
	//writer-side like the head-spelling guard.
	std::function<uint32_t(SnField&)> structTemplateSlotOf;
	std::function<uint32_t(SnField&)> classSlotOf;
	//v0.13.9 Task 12 (D14): the interfaces-table row for an interface
	//leaf (the identity tier — same SlotFor doctrine as struct/class).
	std::function<uint32_t(SnField&)> interfaceSlotOf;
	//v0.13.16 (D-3wire): the enumKeys row for an enum leaf (the identity
	//tier — same SlotFor doctrine; VmBackend::EnumSlotFor already owns
	//the own-unit lookup and the cross-unit FindEnum dedup).
	std::function<uint32_t(SnField&)> enumSlotOf;
	//v0.13.1 D7: a placeholder leaf's declared parameter position (the
	//registry-interned ordinal). Optional — a null callback yields the
	//0xFF no-ordinal default (host tests build partial resolvers).
	std::function<uint8_t(SnField&)> typeParamOrdinalOf;
	//v0.13.16 (M-1): the qualified head spelling for a generic
	//instantiation's descriptor arm (the descriptor vocabulary — the
	//row keys stay erasure-bare by the two-key contract). Required
	//whenever a generic-instantiation arm is built; a null callback
	//throws writer-side rather than emitting an empty spelling the
	//loader would refuse.
	std::function<std::string(SnField&)> genericHeadSpellingOf;
};

//Build the descriptor for one resolved type (a declaration field or an
//interned array token; never a raw syntactic expression). Kinds without
//a wire form or nested past kMaxTypeDescDepth degrade to
//RTK_NonSerialized; func signatures serialize as RTK_Func; struct,
//class, interface and enum leaves resolve through slots. Defined in
//src/core/TypeDesc.cpp — core-internal, the include face forbids
//compiler headers there.
TypeDesc BuildTypeDesc(SnField* pType, const TypeLeafSlots& slots,
	size_t depth = 0);

} //namespace nlang
