/*---
    TypeArgSpelling.cpp — TypeArgSpelling.h契约的AST半：实参分类与
    VM行键（LinkKeyOf）；规范拼写CanonicalArgSpelling与类型参数可
    组合性判定HasTypeParamArg两个AST无关函数拆迁同目录
    CanonicalArgSpelling.cpp。行键规则随0.12.3字典模型与0.12.6预置
    成员裁定演进，自Register.cpp整块迁入（2026-11-09层界收正：解析器
    与后端共用一份分类；编译器库不得引用虚拟机库公共头——依赖方向是虚拟机库
    消费编译器AST，所需类型种类常量取自运行时层）。
---*/
#include <nlang/core/TypeArgSpelling.h>
#include <nlang/core/GenericInstDescriptor.h>
#include "ModuleRegistry.h"
#include <nlang/compiler/GenericInstanceRegistry.h>
#include <nlang/compiler/TypeArgInference.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/RuntimeTypeCodes.h>
#include <nlang/runtime/StackDump.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace nlang
{

//--- VM row keys -------------------------------------------------------

bool IsTypeMember(const SyntaxNode& node) {
    const SyntaxNode* pParent = node.Parent();
    return pParent && (pParent->Kind() == NK_ClassDecl
        || pParent->Kind() == NK_StructDecl
        || pParent->Kind() == NK_InterfaceDecl
        || pParent->Kind() == NK_EnumDecl);
}

namespace
{
std::string QualifiedName(const ModuleRegistry& reg, const SnField& field);

//Enclosure-qualified key of an enum or interface-static method:
//"<unit>.<Type>.<method>" ("lib.Color.rank", "lib.I.twice"; a nested
//type walks out as "lib.Outer.Inner.rank"). Phase 6 §2 D-ruling
//(2026-10-02): enum methods never dispatch by name — direct calls use
//function-table indices — so a bare "rank" cannot disambiguate two
//same-named methods of different enums in one unit. 0.9.10 D5: interface
//statics take the same shape — a bare key would collide with namespace-
//level functions of the same name, and the cross-unit import resolves
//through the ordinary namespace branch by construction.
std::string EnclosureMethodKey(const ModuleRegistry& reg, const SnField& method) {
    std::vector<const SnField*> enclosure;   //owning enum first, then outer types
    const SyntaxNode* p = method.Parent();
    while (p && (p->Kind() == NK_EnumDecl || p->Kind() == NK_ClassDecl
        || p->Kind() == NK_StructDecl || p->Kind() == NK_InterfaceDecl)) {
        enclosure.push_back(static_cast<const SnField*>(p));
        p = p->Parent();
    }
    //The outermost type's parent is a namespace, so its key comes from
    //the registry branch of QualifiedName; inner types append unqualified names.
    std::string key = QualifiedName(reg, *enclosure.back());
    for (auto it = enclosure.rbegin() + 1; it != enclosure.rend(); ++it) {
        key += '.';
        key += (*it)->Name();
    }
    key += '.';
    key += method.Name();
    return key;
}

//Canonical VM key of a declaration: "<package>.<name>", or the unqualified name
//when the node carries no owner tag. The package comes from the compile-
//time registry (path-derived), NOT from an AST namespace walk — a walk can
//only name a unit that literally wrote `namespace <path>`, and project
//members hang off the root, so every project key would stay bare.
//A CLASS/INSTANCE METHOD always keeps an unqualified name, even when its owning
//type is package-nested: methods dispatch by name through their receiver
//(VmExecutor::FindMethodByName compares the unqualified name), so a package
//prefix would make every lookup fail. The enclosure-qualified faces
//(EnclosureMethodKey above — enum methods and interface statics) never
//dispatch by name through a receiver, so nothing loses by the prefix,
//while same-named members of different types stay distinct keys.
//A synthetic generic instantiation keeps its ERASED builtin key ("List"
//for List<int>): the backing CompiledClass is registered once under the
//base name, and the instantiation node is ownerless, so the registry
//would otherwise degrade to its display name ("List<int>") — not a key.
//Exported as LinkKeyOf (TypeArgSpelling.h). TWO-KEY CONTRACT (0.13.8
//item 8): the row-key space and the descriptor-identity space each have
//ONE producer and the two functions must never cross — this function is
//the sole source of row keys and VM table keys (VmBackend::KeyOf is its
//codegen-side spelling); DescriptorSpellingOf below is the sole source
//of descriptor rows and intern keys. They AGREE on prelude/root-package/
//ownerless members (both bare) and on non-generic package members (both
//qualified); they deliberately DIVERGE on generic templates and
//instantiations, where the row stays erased (one shared row per
//template, v0.12.3 dictionary model) while the descriptor spelling
//carries the qualified link identity (a.Pipe<int> vs b.Pipe<int>).
//v0.13.21: a struct instantiation's ROW key — the template's qualified
//key closed over the shell's argument trees by the canonical no-space
//join (CanonicalSpelling, the descriptor space's own joiner: one
//joiner, no drift). An unadopted shell cannot arise (AdoptStructInstance
//runs at mint) and degrades to the base name like the builtin face.
//Extracted from QualifiedName for the source-size cap.
std::string StructInstantiationKey(const ModuleRegistry& reg,
    const SnStructDecl& st) {
    const SnStructDecl* pTemplate =
        reg.DeclaredGenerics().InstanceOfStruct(&st);
    if (pTemplate == nullptr)
        return st.BaseName();
    return CanonicalSpelling(reg.QualifiedName(*pTemplate),
        BuildTypeArgsOf(reg, st));
}

std::string QualifiedName(const ModuleRegistry& reg, const SnField& field) {
    if (field.Kind() == NK_ClassDecl) {
        auto& cls = static_cast<const SnClassDecl&>(field);
        //v0.12.3 dictionary model: the erasure key is the UNQUALIFIED name for
        //the template row and every instantiation alike — the template
        //registers the one shared CompiledClass and ClassSlotFor looks
        //it up by the unqualified name from both node shapes (a package
        //prefix would split the two spellings).
        if (cls.IsGenericInstantiation() || cls.IsGenericDeclaration())
            return cls.BaseName();
    }
    //v0.13.21: a struct instantiation is a first-class ROW (per-
    //instantiation layout): its key carries the instantiation identity
    //(StructInstantiationKey above); the template row keys like every
    //plain struct. Descriptor rows key the other space — the two-key
    //contract's struct faces.
    if (field.Kind() == NK_StructDecl) {
        auto& st = static_cast<const SnStructDecl&>(field);
        if (st.IsGenericInstantiation())
            return StructInstantiationKey(reg, st);
    }
    if (IsTypeMember(field)) {
        if (field.Parent()->Kind() == NK_EnumDecl)
            return EnclosureMethodKey(reg, field);
        //0.9.10 D5: an interface static takes the qualified key; the
        //abstract instance members keep unqualified names (they register no
        //function record at all).
        if (field.Parent()->Kind() == NK_InterfaceDecl
            && field.ContainFlags(NF_Static))
            return EnclosureMethodKey(reg, field);
        return field.Name();
    }
    //Prelude top-level members key bare (builtin-decls source-of-truth
    //design §6.7): the records land in every image and must spell
    //exactly what bare user code resolves — "Exception", not "lang.Exception".
    if (reg.IsPreludeModule(reg.OwnerOf(field)))
        return field.Name();
    return reg.QualifiedName(field);
}
} //namespace

std::string LinkKeyOf(const ModuleRegistry& reg, const SnField& field) {
    return QualifiedName(reg, field);
}

namespace
{
//The shared bare-or-qualified arm of the descriptor identity: the
//member's own package dotted with its name. Bare for prelude members
//and ownerless nodes; every OWNED member spells its registry module
//path. That path is what makes the spelling resolvable at runtime: the
//linked module's plain-class keys ARE these module-qualified names
//(KeyOf/LinkKeyOf), so a leaf argument hits its class row exactly; a
//generic template's spelling is qualified but its table row stays the
//v0.12.3 erasure-bare name, and the runtime resolves that shape through
//the unique-suffix bridge (FindClassBareOrUniqueSuffix). Producer and
//consumer images converge on the same module path (the one
//SymbolImport.modulePath carries) — imports, inline library TUs and
//project units alike. Unlike QualifiedName this space has no
//generic-erasure arm — see DescriptorSpellingOf.
std::string PackageQualifiedName(const ModuleRegistry& reg,
    const SnField& field) {
    if (reg.IsPreludeModule(reg.OwnerOf(field)))
        return field.Name();
    const std::string package = reg.PackageOf(field);
    if (package.empty())
        return field.Name();
    return package + '.' + field.Name();
}
} //namespace

std::string DescriptorSpellingOf(const ModuleRegistry& reg,
    const SnField& field) {
    //A declared instantiation's synthetic node carries no owner tag, so
    //the package comes from the TEMPLATE it was created from. A builtin
    //instantiation (List<int>) has no declared template — InstanceOf
    //answers null and the spelling stays bare, matching the erasure key.
    if (field.Kind() == NK_ClassDecl) {
        auto& cls = static_cast<const SnClassDecl&>(field);
        if (cls.IsGenericInstantiation()) {
            const SnClassDecl* pTemplate =
                reg.DeclaredGenerics().InstanceOf(&cls);
            if (pTemplate == nullptr)
                return cls.BaseName();
            return PackageQualifiedName(reg, *pTemplate);
        }
    }
    else if (field.Kind() == NK_InterfaceDecl) {
        auto& iface = static_cast<const SnInterfaceDecl&>(field);
        if (iface.IsGenericInstantiation()) {
            const SnInterfaceDecl* pTemplate =
                reg.DeclaredGenerics().InstanceOfInterface(&iface);
            if (pTemplate == nullptr)
                return iface.BaseName();
            return PackageQualifiedName(reg, *pTemplate);
        }
    }
    //v0.13.21: the struct shell arm — the descriptor identity takes the
    //TEMPLATE's package (the shell node is ownerless), and the
    //arguments ride the descriptor argument list the caller builds
    //(BuildTypeArgsOf's struct overload). The template declaration
    //falls through to the plain qualified spelling, exactly like the
    //class face.
    else if (field.Kind() == NK_StructDecl) {
        auto& st = static_cast<const SnStructDecl&>(field);
        if (st.IsGenericInstantiation()) {
            const SnStructDecl* pTemplate =
                reg.DeclaredGenerics().InstanceOfStruct(&st);
            if (pTemplate == nullptr)
                return st.BaseName();
            return PackageQualifiedName(reg, *pTemplate);
        }
    }
    return PackageQualifiedName(reg, field);
}

//--- AST-side argument classification -----------------------------------

namespace
{
//v0.13.16 Task 8 (D-1): the func-typed argument — the resolver builds a
//synthesized builtin face class for every func<...> spelling, so the
//kind is the native RTK_Func and the argument tree rides `nested` in
//the func spelling order (return first, then parameters — MakeFuncType's
//argument order). The as-T comparison arm is the single site that
//adapts that order to the record side's declaration order (TypeDesc.h's
//RTK_Func wire arm). rowRef keeps the producer's -1 default exactly
//like a plain class argument (rev-t6 F-3): the registry has no merged
//func table — functions are not classes and the erased rows live in
//the linked module's function table — so a row number is not a
//compile-side fact; the load side parses the "func" template head as
//the rowless keyword builtin with the same native kind.
TypeArgDesc FuncArgOf(const ModuleRegistry& reg,
	const SnClassDecl& cls, const SnClassDecl* pDisplay)
{
	TypeArgDesc desc;
	desc.spelling = DescriptorSpellingOf(reg, cls);
	desc.resolvedKind = RTK_Func;
	desc.nested = BuildTypeArgsOf(reg, cls, pDisplay);
	return desc;
}

//Class-typed argument — a func face class routes to its native arm
//first (FuncArgOf above; the resolver synthesizes func<...> as a
//class-shaped node, so the func spelling funnels through this class
//dispatch), then three shapes: a type-parameter placeholder
//(position-encoded, runtime-composable; the spelling is the parameter
//name — diagnostic surface only, canonical keys never contain it, the
//composition-record path replaces the argument at runtime), a nested instantiation
//(descriptor spelling per the two-key contract, the argument tree
//rides `nested`), or an ordinary class/interface (descriptor spelling
//likewise; rows are
//per-module and remap at link time, so the runtime resolves by name,
//not row).
TypeArgDesc ClassArgOf(const ModuleRegistry& reg,
	const SnClassDecl& cls, const SnClassDecl* pDisplay)
{
	TypeArgDesc desc;
	if (cls.IsFuncType())
		return FuncArgOf(reg, cls, pDisplay);
	if (cls.IsTypeParamPlaceholder())
	{
		const size_t ordinal =
			reg.DeclaredGenerics().PlaceholderIndex(&cls);
		desc.spelling = cls.Name();
		desc.resolvedKind = RTK_TypeParam;
		//v0.13.20 Task 5 (display channel): inside a synthetic capture
		//frame (or over a display class's own members) the placeholder
		//reads the display's composed row through the receiver-head
		//channel — plain display position, no slot bit, because the
		//frame's method-own cell is always empty there.
		if (pDisplay)
		{
			const int displayPos = DisplayArgIndexOf(*pDisplay, cls);
			if (displayPos >= 0)
			{
				desc.rowRef = TypeParamArgRowRefFor(displayPos, false);
				return desc;
			}
		}
		//v0.13.20 Task 5: the slot bit is written once here — the single
		//producer, where the owning template identity is known. Every
		//runtime ordinal channel renders it through the routed accessor;
		//the plain accessors mask it out for the wire/record surfaces.
		desc.rowRef = TypeParamArgRowRefFor(static_cast<int32_t>(ordinal),
			PlaceholderRidesOwnSlot(reg.DeclaredGenerics(), cls));
		return desc;
	}
	if (cls.IsGenericInstantiation())
	{
		desc.spelling = DescriptorSpellingOf(reg, cls);
		desc.resolvedKind = RTK_Class;
		desc.nested = BuildTypeArgsOf(reg, cls, pDisplay);
		return desc;
	}
	desc.spelling = DescriptorSpellingOf(reg, cls);
	desc.resolvedKind = RTK_Class;
	return desc;
}

//Interface-typed argument (0.13.1c Task 8): a nested instantiation of a
//generic interface walks its argument tree (descriptor spelling per the
//two-key contract); a plain interface spells its descriptor spelling.
//This also retires the "?" degrade interface arguments used to hit,
//whose spellings collided in the intern keys of distinct interfaces.
//v0.13.16 Task 6: the kind is the native RTK_Interface. The rowRef
//keeps the producer's -1 default exactly like a plain class argument —
//rows are a load-side fact (the loader resolves the row through the
//merged interfaces table; a compile-side row number would not survive
//the nlink remap anyway).
TypeArgDesc InterfaceArgOf(const ModuleRegistry& reg,
	const SnInterfaceDecl& iface, const SnClassDecl* pDisplay)
{
	TypeArgDesc desc;
	if (iface.IsGenericInstantiation())
	{
		desc.spelling = DescriptorSpellingOf(reg, iface);
		desc.resolvedKind = RTK_Interface;
		desc.nested = BuildTypeArgsOf(reg, iface, pDisplay);
		return desc;
	}
	desc.spelling = DescriptorSpellingOf(reg, iface);
	desc.resolvedKind = RTK_Interface;
	return desc;
}

//Struct-typed argument (v0.13.21): an instantiation spells its
//descriptor identity with the argument tree riding `nested` (the class
//instantiation arm's contract); a plain struct keeps the link key. The
//CanonicalArgSpelling wrap at the consumers renders the full
//"Pair<int,string>" form from the tree. Extracted from BuildTypeArgOf
//for the source-size cap.
TypeArgDesc StructArgOf(const ModuleRegistry& reg, const SnStructDecl& st)
{
	TypeArgDesc desc;
	desc.resolvedKind = RTK_Struct;
	if (st.IsGenericInstantiation())
	{
		desc.spelling = DescriptorSpellingOf(reg, st);
		desc.nested = BuildTypeArgsOf(reg, st);
		return desc;
	}
	desc.spelling = LinkKeyOf(reg, st);
	return desc;
}

//Array-typed argument: the element argument is spelled first, then wrapped
//in the bracket spelling of its rank. The wrap takes the element's
//CANONICAL form, not its raw spelling field (v0.13.16 Task 11, D-1): an
//instantiation element's spelling field is only the template head (the
//argument tree rides `nested`), so the raw field would drop the arguments
//and forge a bare-leaf key ("Caster<Box[]>") the honest shape could never
//match — or, worse, one a wrong shape could. Scalar and bare declared
//elements have no nested tree, so their keys are byte-identical before and
//after. The element descriptor rides `nested` for the dispatch paths,
//which read RTK_Array plus the rank.
TypeArgDesc ArrayArgOf(const ModuleRegistry& reg,
	const SnArrayTypeToken& token, const SnClassDecl* pDisplay)
{
	TypeArgDesc desc;
	TypeArgDesc elem = BuildTypeArgOf(reg, *token.ElemTypeOf(), pDisplay);
	desc.spelling =
		ArrayArgSpelling(CanonicalArgSpelling(elem), token.Rank());
	desc.resolvedKind = RTK_Array;
	desc.rank = token.Rank();
	desc.nested.push_back(std::move(elem));
	return desc;
}
} //namespace

//v0.13.20 Task 5: the slot predicate for the dual-slot frame dispatch —
//a placeholder whose interning template is a FUNCTION (a method's own
//table, or a generic free function's owner-less re-routed table) reads
//the frame's method-own descriptor cell; owner class/interface tables
//keep the owner cell. The rowRef producer below and the boundary-box
//channel key on this one test; routed bytes reach ContextTypeArgOf,
//which routes the read with the same bit.
bool PlaceholderRidesOwnSlot(const GenericInstanceRegistry& generics,
    const SnField& type)
{
    if (!generics.IsPlaceholder(&type))
        return false;
    SyntaxNode* pTmpl = generics.OwningTemplateOfPlaceholder(&type);
    return pTmpl && pTmpl->Kind() == NK_Function;
}

//v0.13.20 Task 5 (display channel): the position a placeholder occupies
//in a synthesized display class's composed instantiation row. Inside a
//synthetic capture frame the frame's own cell is always empty — the
//display instance's head is the row every type-parameter read must
//index, so the ordinal surfaces remap through this scan instead of
//the routed template encoding. Placeholders are interned per (template,
//name), so pointer identity is the position test; the NF_Generated gate
//is exact because capture analysis is the only producer of generated
//classes carrying placeholder-composed instantiation rows.
int DisplayArgIndexOf(const SnClassDecl& display, const SnField& type)
{
    if (!display.ContainFlags(NF_Generated)
        || !display.IsGenericInstantiation()
        || type.Kind() != NK_ClassDecl
        || !static_cast<const SnClassDecl&>(type).IsTypeParamPlaceholder())
        return -1;
    const auto& args = display.GenericTypeArgs();
    for (size_t i = 0; i < args.size(); ++i)
        if (args[i] == &type)
            return static_cast<int>(i);
    return -1;
}

TypeArgDesc BuildTypeArgOf(const ModuleRegistry& reg, const SnField& arg,
	const SnClassDecl* pDisplay)
{
	TypeArgDesc desc;
	//Keyword-named leaves (the 12 scalars, `string`, `void`): the shared
	//vocabulary table gives the canonical keyword and the RTK the dispatch
	//paths read. `void` lives in the return slot of a `func` argument, so
	//this arm is what spells it — the old fall-through to the "?" degrade
	//below emitted an intern key the load-side parser could not resolve.
	if (const TypeLeafKeyword* pLeaf = FindTypeLeafKeyword(arg.Kind()))
	{
		desc.spelling = pLeaf->keyword;
		desc.resolvedKind = pLeaf->rtk;
		return desc;
	}
	switch (arg.Kind())
	{
	case NK_StructDecl:
		return StructArgOf(reg, static_cast<const SnStructDecl&>(arg));
	//Enums are int32 at runtime (spec §4); the spelling keeps the enum
	//name for typeName.
	case NK_EnumDecl:
		desc.spelling = LinkKeyOf(reg, arg);
		desc.resolvedKind = RTK_Int32;
		return desc;
	case NK_ArrayTypeToken:
		return ArrayArgOf(reg, static_cast<const SnArrayTypeToken&>(arg),
			pDisplay);
	case NK_ClassDecl:
		return ClassArgOf(reg, static_cast<const SnClassDecl&>(arg),
			pDisplay);
	case NK_InterfaceDecl:
		return InterfaceArgOf(reg,
			static_cast<const SnInterfaceDecl&>(arg), pDisplay);
	default:
		//No kind the resolver can place in a type-argument position lands
		//here: the keyword leaves are spelled by the vocabulary table above,
		//the declared types by their link keys, and arrays/instantiations/
		//placeholders by their own arms. The old "?" degrade looked harmless
		//but forged an intern key the parser could not resolve, so the whole
		//image was refused as corrupt; failing here names the missing arm
		//instead of moving the failure to load time.
		NLANG_ASSERT(false && "type-argument kind has no spelling");
		throw std::logic_error("cannot spell the type argument of node kind "
			+ std::to_string(static_cast<int>(arg.Kind())));
	}
}

//The three instantiation faces share one walk: each argument node
//classifies through BuildTypeArgOf in declaration order (collapsed from
//three identical bodies for the source-size cap).
template <class INST_T>
static std::vector<TypeArgDesc> BuildArgsOf(const ModuleRegistry& reg,
	const INST_T& inst, const SnClassDecl* pDisplay)
{
	std::vector<TypeArgDesc> args;
	args.reserve(inst.GenericTypeArgs().size());
	for (const SnField* pArg : inst.GenericTypeArgs())
		args.push_back(BuildTypeArgOf(reg, *pArg, pDisplay));
	return args;
}

std::vector<TypeArgDesc> BuildTypeArgsOf(const ModuleRegistry& reg,
	const SnClassDecl& inst, const SnClassDecl* pDisplay)
{ return BuildArgsOf(reg, inst, pDisplay); }

std::vector<TypeArgDesc> BuildTypeArgsOf(const ModuleRegistry& reg,
	const SnInterfaceDecl& inst, const SnClassDecl* pDisplay)
{ return BuildArgsOf(reg, inst, pDisplay); }

//v0.13.21: the struct shell twin — the synthesized struct row's
//argument list (row keys and descriptor rows both render through it).
std::vector<TypeArgDesc> BuildTypeArgsOf(const ModuleRegistry& reg,
	const SnStructDecl& inst, const SnClassDecl* pDisplay)
{ return BuildArgsOf(reg, inst, pDisplay); }

} //namespace nlang
