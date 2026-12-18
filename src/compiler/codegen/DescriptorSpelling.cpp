/*---
    DescriptorSpelling.cpp — 描述符表行生产：实例化静态行
    （DescriptorIndexFor）与typeName拼接记录行（CompositionIndexFor）。实参分类
    与规范拼写在编译器侧共享词汇（builder/TypeArgSpelling.*）；
    本文件负责编码与表去重，并记录描述符实参叶子的提供者依赖（Task 15：
    行拼写按限定链接键在加载侧对合并表解析，惰性种类的叶子必须经标准
    槽位解析器进入nlink合并集）。
---*/
#include "VmBackend.h"
#include <nlang/core/TypeArgSpelling.h>
#include <nlang/core/GenericInstDescriptor.h>
#include "builder/ModuleRegistry.h"
#include <nlang/compiler/TypeArgInference.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/Logger.h>
#include <nlang/core/CompiledModuleRecords.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SyntaxTree.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <string>
#include <vector>

namespace nlang
{

namespace
{
//Append one u16 in the composition record's little-endian wire order.
void AppendU16(std::vector<uint8_t>& out, uint16_t v)
{
	out.push_back(static_cast<uint8_t>(v & 0xFF));
	out.push_back(static_cast<uint8_t>(v >> 8));
}

void AppendLenPrefixed(std::vector<uint8_t>& out, uint8_t tag,
	const std::string& bytes)
{
	out.push_back(tag);
	AppendU16(out, static_cast<uint16_t>(bytes.size()));
	out.insert(out.end(), bytes.begin(), bytes.end());
}

//One argument's encoding (see DescriptorEntry): a placeholder spells
//ARG_THIS with its declared-parameter ordinal; an array wraps its
//element's encoding with the rank; a nested instantiation embeds a
//length-prefixed child composition record (its spelling field is the
//template's descriptor spelling — 0.13.8 item 8); a concrete leaf spells
//ARG_CONST with the complete leaf form.
void AppendArgComposition(std::vector<uint8_t>& out, const TypeArgDesc& arg)
{
	if (IsTypeParamArg(arg))
	{
		out.push_back(2);
		//v0.13.20 Task 5 (channel 3): the byte carries the slot selector
		//bit — ContextTypeArgOf routes the read to the frame's method-own
		//cell. Composition rows built inside a generic method body embed
		//method-own ordinals routed at mint time by the rowRef producer.
		out.push_back(TypeParamRoutedOrdinalOf(arg));
		return;
	}
	if (arg.resolvedKind == RTK_Array && !arg.nested.empty())
	{
		out.push_back(3);
		out.push_back(arg.rank);
		AppendArgComposition(out, arg.nested[0]);
		return;
	}
	if (!arg.nested.empty())
	{
		//Child composition: TEMPLATE_HEAD with the nested template's
		//descriptor spelling (the argument's spelling field), then its
		//arguments.
		std::vector<uint8_t> child;
		child.push_back(0);
		AppendU16(child, static_cast<uint16_t>(arg.spelling.size()));
		child.insert(child.end(), arg.spelling.begin(), arg.spelling.end());
		for (const auto& nestedArg : arg.nested)
			AppendArgComposition(child, nestedArg);
		out.push_back(4);
		AppendU16(out, static_cast<uint16_t>(child.size()));
		out.insert(out.end(), child.begin(), child.end());
		return;
	}
	AppendLenPrefixed(out, 1, arg.spelling);
}
} //namespace

//v0.13.16 Task 15: the provider-dependency recording for one descriptor
//argument tree. A descriptor row's spelling is resolved against the
//MERGED tables at load (ResolveLinkKeyLeaf), so a lazy-kind leaf
//(class/struct/enum) whose producer unit is not in the nlink merge set
//turns the load into "corrupt descriptor spelling: unresolved link key"
//- the compile phase never touches the leaf's module tables, because
//BuildTypeArgOf spells declared kinds from the AST alone. Slotting the
//leaves through the standard resolvers (the same machinery a field or
//signature type uses) appends the placeholder + import record, deduped
//against own rows and earlier placeholders, so only merge-set membership
//is added: the row itself stays rowless and its spelling is untouched.
//The structural walk mirrors BuildTypeArgOf's dispatch (TypeArgSpelling):
//an instantiation head slots through its template (ClassSlotFor recurses
//to the erasure row its head spelling resolves against), func types own
//no row of their own (the builtin template is own in every image; their
//signature leaves recurse), type parameters and keyword leaves own no
//table row at all, and arrays recurse into the element. Interface heads
//ride the eager import stubs (the zero-reference probe pinned that
//channel), so only their argument leaves recurse here.
void VmBackend::RecordDescriptorArgImports(SnField& arg) {
	switch (arg.Kind()) {
	case NK_StructDecl:
		StructSlotFor(static_cast<SnStructDecl&>(arg));
		return;
	case NK_EnumDecl:
		EnumSlotFor(static_cast<SnEnumDecl&>(arg));
		return;
	case NK_ClassDecl: {
		auto& cls = static_cast<SnClassDecl&>(arg);
		//Mirror ClassArgOf's dispatch order: the func face first, then
		//the type-parameter placeholder (no table row), then the class.
		if (cls.IsFuncType()) {
			for (SnField* pArg : cls.GenericTypeArgs())
				RecordDescriptorArgImports(*pArg);
			return;
		}
		if (cls.IsTypeParamPlaceholder())
			return;
		ClassSlotFor(cls);
		for (SnField* pArg : cls.GenericTypeArgs())
			RecordDescriptorArgImports(*pArg);
		return;
	}
	case NK_InterfaceDecl: {
		auto& iface = static_cast<SnInterfaceDecl&>(arg);
		for (SnField* pArg : iface.GenericTypeArgs())
			RecordDescriptorArgImports(*pArg);
		return;
	}
	case NK_ArrayTypeToken:
		RecordDescriptorArgImports(
			*static_cast<SnArrayTypeToken&>(arg).ElemTypeOf());
		return;
	default:
		return;
	}
}

//0.13.1c Task 8: the shared row core. Two row families, one per argument
//shape, deduped by their exact bytes:
//- composition record row (empty spelling) when an argument carries a type parameter
//  — composes against the executing frame's descriptor cell at runtime
//  (instance, static and free frames alike carry one);
//- interned static row keyed by the complete spelling otherwise.
uint16_t VmBackend::DescriptorRowIndexFor(const std::string& rowName,
	const std::vector<TypeArgDesc>& args)
{
	auto& table = m_compiledModule.descriptorTable;
	if (HasTypeParamArg(args))
	{
		std::vector<uint8_t> composition;
		composition.push_back(0);
		AppendU16(composition, static_cast<uint16_t>(rowName.size()));
		composition.insert(composition.end(), rowName.begin(), rowName.end());
		for (const auto& arg : args)
			AppendArgComposition(composition, arg);
		for (size_t i = 0; i < table.size(); ++i)
			if (table[i].composition == composition)
				return static_cast<uint16_t>(i);
		table.push_back({"", std::move(composition)});
		return static_cast<uint16_t>(table.size() - 1);
	}
	//Static row: key the row by spelling WITHOUT interning. The intern
	//pool is runtime-only; a compile-phase intern would seed it with
	//TypeArgDesc rowRefs of the compiling module, and the linked run's
	//spelling-keyed lookups would then receive that stale entry and
	//miswalk casts/serialization through compile-module rows.
	const std::string spelling = CanonicalSpelling(rowName, args);
	for (size_t i = 0; i < table.size(); ++i)
		if (table[i].spelling == spelling)
			return static_cast<uint16_t>(i);
	table.push_back({spelling, {}});
	return static_cast<uint16_t>(table.size() - 1);
}

//0.13.8 item 8: the row name is the DESCRIPTOR spelling — the
//package-qualified link identity (DescriptorSpellingOf), not the bare
//erasure name LinkKeyOf keeps for row keys. This is where top-level
//descriptor rows become package-distinct.
uint16_t VmBackend::DescriptorIndexFor(SnClassDecl& inst)
{
	if (!inst.IsGenericInstantiation())
		return kNoInstDescriptor;
	//Task 15: the row's argument leaves (and an imported template head)
	//must reach the merge set before the image is written.
	RecordDescriptorArgImports(inst);
	const std::vector<TypeArgDesc> args =
		BuildTypeArgsOf(*m_pRegistry, inst, EmissionDisplayScope());
	return DescriptorRowIndexFor(DescriptorSpellingOf(*m_pRegistry, inst),
		args);
}

//0.13.1c Task 8: the interface twin — a static call through a generic
//INTERFACE instantiation rides the interface's row (the created shell
//carries the same descriptor spelling/GenericTypeArgs identity the class
//creation does).
uint16_t VmBackend::DescriptorIndexFor(SnInterfaceDecl& inst)
{
	if (!inst.IsGenericInstantiation())
		return kNoInstDescriptor;
	//Task 15: the interface head rides the eager import stubs; only its
	//argument leaves need the recording (see RecordDescriptorArgImports).
	RecordDescriptorArgImports(inst);
	const std::vector<TypeArgDesc> args =
		BuildTypeArgsOf(*m_pRegistry, inst, EmissionDisplayScope());
	return DescriptorRowIndexFor(DescriptorSpellingOf(*m_pRegistry, inst),
		args);
}

//v0.13.21: the struct twin — a generic struct instantiation's row
//(the M-3 chain's OP_AllocStruct descIdx operand and the composition
//paths resolve through it). The shell carries the same descriptor
//spelling/GenericTypeArgs identity the class creation does; its
//argument leaves record through StructSlotFor (the shell head's own
//row) and the nested leaves recurse.
uint16_t VmBackend::DescriptorIndexFor(SnStructDecl& inst)
{
	if (!inst.IsGenericInstantiation())
		return kNoInstDescriptor;
	RecordDescriptorArgImports(inst);
	const std::vector<TypeArgDesc> args =
		BuildTypeArgsOf(*m_pRegistry, inst, EmissionDisplayScope());
	return DescriptorRowIndexFor(DescriptorSpellingOf(*m_pRegistry, inst),
		args);
}

//0.13.1a Task 4 (D4): a generic FREE-function call site's descriptor row
//— the inferred type arguments under the function's name, through the
//same two-family row core as DescriptorIndexFor (0.13.1c Task 8: the
//composition-record/comment rationale lives there).
uint16_t VmBackend::FreeCallDescriptorIndexFor(const std::string& funcName,
    const std::vector<SnField*>& typeArgs)
{
    //Task 15: the free-function head is referenced by the call site's
    //own function slot, so only the inferred argument leaves record.
    for (SnField* pArg : typeArgs)
        RecordDescriptorArgImports(*pArg);
    std::vector<TypeArgDesc> args;
    args.reserve(typeArgs.size());
    for (const SnField* pArg : typeArgs)
        args.push_back(BuildTypeArgOf(*m_pRegistry, *pArg,
            EmissionDisplayScope()));
    return DescriptorRowIndexFor(funcName, args);
}

//v0.13.1: the element instantiation's descriptor row for an array
//allocation — 0xFFFF unless the element type is a generic instantiation
//(the erased arrayTypes row cannot tell Box<int>[] from Box<string>[];
//the record's stamped element descriptor does). Bare type-parameter
//elements never reach here (the resolver rejects arrays of T).
//v0.13.16 Task 11 (D-4): the interface twin — an instantiated interface
//element stamps through the same row core (the DescriptorIndexFor
//interface overload), so the ArrayElemArgMatchesTarget stamp proof can
//admit it; a bare interface element has no arguments to compare and
//keeps kNoInstDescriptor.
uint16_t VmBackend::ElemDescriptorIndexFor(SnField* pElemType)
{
	if (pElemType && pElemType->Kind() == NK_ClassDecl)
		return DescriptorIndexFor(
			static_cast<SnClassDecl&>(*pElemType));
	if (pElemType && pElemType->Kind() == NK_InterfaceDecl)
		return DescriptorIndexFor(
			static_cast<SnInterfaceDecl&>(*pElemType));
	return kNoInstDescriptor;
}

//v0.13.1: composition record row for a typeName operand that contains a type
//parameter anywhere (the resolver folds concrete operands to a string
//instead — see Access(SnTypeNameExpr)). The row is one argument
//encoding: bare ARG_THIS, ARG_ARRAY (T[]), or an instantiation
//embedding one. Rows stay self-describing by leading tag — an argument
//encoding never starts with 0, so these never alias the instantiation
//rows and byte-identical rows still merge.
uint16_t VmBackend::CompositionIndexFor(SnField& operand)
{
	//Task 15: a composition row embeds its concrete leaves as ARG_CONST
	//spelling, so the load-side parse needs the same merge-set carrying.
	RecordDescriptorArgImports(operand);
	const TypeArgDesc arg =
		BuildTypeArgOf(*m_pRegistry, operand, EmissionDisplayScope());
	std::vector<uint8_t> composition;
	AppendArgComposition(composition, arg);
	auto& table = m_compiledModule.descriptorTable;
	for (size_t i = 0; i < table.size(); ++i)
		if (table[i].composition == composition)
			return static_cast<uint16_t>(i);
	table.push_back({"", std::move(composition)});
	return static_cast<uint16_t>(table.size() - 1);
}

//v0.13.1 D6: a placeholder type's declared parameter position — the
//ordinal the T operations (OP_Eq_T, OP_TypeArg_to_str) read from the
//receiver's instantiation descriptor. 0xFF (the no-ordinal sentinel,
//SnTypeNameExpr::kNoTypeParamOrdinal) when the type is not a
//placeholder; callers reach here only on resolver-admitted operands.
uint8_t VmBackend::TypeParamOrdinalOfType(const SnField& type)
{
	const TypeArgDesc arg = BuildTypeArgOf(*m_pRegistry, type);
	return IsTypeParamArg(arg)
		? static_cast<uint8_t>(TypeParamOrdinalOf(arg))
		: SnTypeNameExpr::kNoTypeParamOrdinal;
}

//v0.13.20 Task 5 (channel 1): the routed twin of the helper above —
//ordinal | slot bit, the form ContextTypeArgOf dispatches on. The T-op
//emit sites (binary/cast/arith/ref/capture families) call this; the
//wire/record ordinal surfaces (RegisterClass's T-field slot, Slots'
//ordinal bytes) keep the plain helper — method-own placeholders cannot
//reach them (fields are class-level), so their bytes never carry the
//bit by construction.
uint8_t VmBackend::TypeParamOrdinalEncodedOfType(const SnField& type)
{
	const TypeArgDesc arg =
		BuildTypeArgOf(*m_pRegistry, type, EmissionDisplayScope());
	return IsTypeParamArg(arg)
		? TypeParamRoutedOrdinalOf(arg)
		: SnTypeNameExpr::kNoTypeParamOrdinal;
}

//v0.13.20 Task 5 (display channel): the routed ordinal member above and
//the row producers consult this scope — a synthetic capture frame's
//current class, null everywhere else. Inside that frame the type reads
//index the display's composed row through the receiver-head channel,
//so the scope remaps the placeholder bytes to plain display positions.
const SnClassDecl* VmBackend::EmissionDisplayScope() const
{
	return InSyntheticCaptureFrame() ? m_pCurrClass : nullptr;
}

//The frame-ordinal flavor: the composed-row position `type` reads
//inside a synthetic capture frame, -1 otherwise (or when the type is
//outside the row). Every T-op emit site that needs the display channel
//consults this one lookup; a miss keeps the routed encoding, which
//fails loudly on the empty own cell rather than misreading a slot.
int VmBackend::DisplayFrameOrdinalOf(const SnField& type) const
{
	return InSyntheticCaptureFrame()
		? DisplayArgIndexOf(*m_pCurrClass, type) : -1;
}

//The wire-side twin: a display's own placeholder-typed member records
//its composed-row position (the instance's row IS that list), an
//ordinary class's keeps the template ordinal (its row indexes the
//owning template's parameter table).
uint16_t VmBackend::DisplayAwareFieldOrdinal(const SnClassDecl& described,
	const SnField& type)
{
	const int displayPos = DisplayArgIndexOf(described, type);
	return displayPos >= 0
		? static_cast<uint16_t>(displayPos)
		: static_cast<uint16_t>(TypeParamOrdinalOfType(type));
}

//v0.13.20 Task 5: the method-own descriptor row at an invoke. Keys on
//the callee's TEMPLATE ROW (TemplateRowOfCallCandidate maps the instance
//clone the resolver binds; a spelled or direct bind stays the
//declaration itself, and a non-generic member clone answers null). No
//own type parameters → kInstDescNone (the call operand costs nothing).
//The call-site-bound own arguments ride the invoke — spelled-preferred,
//inferred-filled at the MatchInvokeAgainst confluence — the same final
//list the generic free-function row mints from, so the re-route in
//EmitInvokeDispatch lands exactly the row the owner operand used to
//carry. Rows stay content-addressed with no callee identity (Task 3
//rationale in EmitMemberGenericMethodCall): a shared key cannot
//cross-wire calls.
uint16_t VmBackend::MethodOwnRowForInvoke(SnInvokeExpr& invoke,
	SnFunction& callee)
{
	SnFunction* pRow = TemplateRowOfCallCandidate(
		m_pRegistry->DeclaredGenerics(), callee);
	if (!pRow)
		pRow = &callee;
	if (pRow->TypeParamNames().empty())
		return kInstDescNone;
	NLANG_ASSERT(!invoke.InferredTypeArgs().empty());
	return FreeCallDescriptorIndexFor(
		DescriptorSpellingOf(*m_pRegistry, *pRow),
		invoke.InferredTypeArgs());
}

} //namespace nlang
