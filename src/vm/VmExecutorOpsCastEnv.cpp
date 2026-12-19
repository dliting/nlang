/*---
    VmExecutorOpsCastEnv.cpp — the threaded substitution environment for
    generic-base identity (v0.13.15 C2, spec D-E). A subclass of a
    generic instantiation carries no construction descriptor, so its
    instantiation identity lives in the v2.27 superclass edge: the leaf
    row's bindings seed from the operand's own descriptor, each edge
    rebinds the row it enters with the accumulated environment
    substituted in, and the anchor row's bindings compare against the
    cast target's arguments. Shared primitive for the cast tail
    (OP_CheckCast) and the serializer's T-field arm (D-E2).
---*/
#include "VmExecutor.h"
#include <nlang/core/CompiledModule.h>
#include <nlang/core/TypeArgSpelling.h>
#include <nlang/core/TypeDesc.h>
#include <nlang/runtime/BuiltinGenericNames.h>
#include <stdexcept>

namespace nlang
{
//Substitute one argument against a binding environment: a parameter leaf
//reads its ordinal's binding, a nested tree substitutes recursively,
//everything else passes through. An open position with no binding (or
//an open binding) is the corrupt-state raise the spec narrows to — the
//compiler refuses every shape that could reach one (open leaf without a
//descriptor, open edge above a plain base). v0.13.15 Task 11: promoted
//from a file-local helper to the shared member — the func-record
//signature check substitutes erased T leaves through the record's own
//instantiation descriptor (same leaf step, different env source).
TypeArgDesc VmExecutor::SubstituteTypeArg(const TypeArgDesc& arg,
                                         const std::vector<TypeArgDesc>& env)
{
    if (IsTypeParamArg(arg))
    {
        const int32_t ordinal = TypeParamOrdinalOf(arg);
        if (ordinal < 0
            || static_cast<size_t>(ordinal) >= env.size()
            || IsTypeParamArg(env[static_cast<size_t>(ordinal)]))
            throw std::runtime_error(
                "NLang VM: generic base argument does not resolve");
        return env[static_cast<size_t>(ordinal)];
    }
    TypeArgDesc out = arg;
    for (TypeArgDesc& nested : out.nested)
        nested = SubstituteTypeArg(nested, env);
    return out;
}

namespace
{

//Leaf-name rendering of one argument for the user-facing cast message.
//Array arguments spell complete ("int[]") — the nested element is
//dispatch structure, never part of the render (CanonicalArgSpelling's
//same rule); instantiation heads descend into their arguments.
std::string LeafArgSpelling(const TypeArgDesc& arg)
{
    if (arg.resolvedKind == RTK_Array || arg.nested.empty())
        return LeafNameOfKey(arg.spelling);
    std::string spelling = LeafNameOfKey(arg.spelling);
    spelling += "<";
    for (size_t i = 0; i < arg.nested.size(); ++i)
    {
        if (i)
            spelling += ",";
        spelling += LeafArgSpelling(arg.nested[i]);
    }
    spelling += ">";
    return spelling;
}
} //namespace

//Leaf-name rendering of an instantiation for the user-facing cast
//message: the row-check arm spells leaves (LeafNameOfKey — the class
//table keys are package-qualified link identities), so the
//instantiation tail matches — "Box<Cat>", not "mod.Box<mod.Cat>"
//(the module prefix is the scratch module name at best, unstable in
//pinned expectations and noise for the reader either way).
std::string VmExecutor::LeafSpellingOfArgs(
    const std::string& templateName,
    const std::vector<TypeArgDesc>& args)
{
    std::string spelling = LeafNameOfKey(templateName);
    if (args.empty())
        return spelling;
    spelling += "<";
    for (size_t i = 0; i < args.size(); ++i)
    {
        if (i)
            spelling += ",";
        spelling += LeafArgSpelling(args[i]);
    }
    spelling += ">";
    return spelling;
}

//See VmExecutor.h.
void VmExecutor::CheckCastLeafAnchor(const GenericInstDescriptor& target,
                                     const GenericInstDescriptor* leaf)
{
    //The erasure model gives same-named generic templates of different
    //packages ONE shared class row (D8.4 — the proj_generic_cross_unit
    //family), so when the leaf row IS the anchor the row says nothing
    //and the leaf descriptor's qualified head spelling is the
    //distinguishing fact. Canonical spellings are unique per identity
    //(the intern-key property), so the string compare is the old
    //descriptor-pointer compare in string form. A leaf without a
    //descriptor passes through — the D6 rule ClassInstantiationMatches
    //keeps for a bare as-position binding and at this leaf anchor
    //(v0.13.16 Task 10 narrowed the instantiated-binding case to the
    //environment proof).
    if (leaf && leaf->Spelling() != target.Spelling())
        RaiseNlangException(m_invalidCastExcClassIdx, std::string(
            "NLang VM: invalid cast - expected `")
            + target.Spelling() + "`, got `"
            + leaf->Spelling() + "`");
}

//See VmExecutor.h. A composed target is concrete — the composition
//record substitutes the frame's bound arguments before the comparison
//runs — so an open leaf on the target side cannot reach here.
bool VmExecutor::BoundArgsMatch(const std::vector<TypeArgDesc>& targetArgs,
                                const std::vector<TypeArgDesc>& bindings) const
{
    if (targetArgs.size() != bindings.size())
        return false;
    for (size_t i = 0; i < targetArgs.size(); ++i)
        if (CanonicalArgSpelling(targetArgs[i])
            != CanonicalArgSpelling(bindings[i]))
            return false;
    return true;
}

//One wire TypeDesc argument's runtime form: keyword leaves and the
//placeholder through the shared vocabulary encodings, everything else
//through the link-key arm below.
TypeArgDesc VmExecutor::EdgeArgToTypeArg(const TypeDesc& td) const
{
    TypeArgDesc out;
    if (td.kind == RTK_TypeParam)
    {
        //The placeholder's spelling is diagnostic-only; substitution
        //replaces the leaf wholesale, so the canonical key never sees it.
        out.rowRef = kTypeParamArgBase
            - static_cast<int32_t>(td.typeParamOrdinal);
        out.resolvedKind = RTK_TypeParam;
        return out;
    }
    for (const TypeLeafKeyword& row : kTypeLeafKeywords)
        if (row.rtk == td.kind)
        {
            out.spelling = row.keyword;
            out.resolvedKind = row.rtk;
            return out;
        }
    return EdgeArgLinkKeyToTypeArg(td);
}

//The link-key arm: a thin dispatcher over the per-kind helpers below.
//Declared leaves spell their row key (the row key IS the descriptor
//spelling — the two-key contract's producer side); an RTK_Int32 edge
//argument spells "int"; an RTK_Enum leaf spells its enumKeys row name
//and resolves as the erased int32 matching the binding-side arm
//(v0.13.16 D-3 identity/value split: the identity rides the spelling
//— the loader-side ResolveLinkKeyLeaf enum arm builds the same pair
//for bound instantiations — while the value layer keeps the int32
//erasure). Nested instantiations, arrays, func signatures, builtin
//containers and the depth-cap degrade each convert through their own
//arm (v0.13.16 Task 9); anything else is a kind no base-argument
//position admits.
TypeArgDesc VmExecutor::EdgeArgLinkKeyToTypeArg(const TypeDesc& td) const
{
    switch (td.kind)
    {
        case RTK_Struct:
            return EdgeRowArgOf(m_currModule->structs[td.typeIdx].name,
                                RTK_Struct, td.typeIdx);
        case RTK_Interface:
            return EdgeRowArgOf(
                m_currModule->interfaces[td.typeIdx].name,
                RTK_Interface, td.typeIdx);
        case RTK_Class:
            return EdgeRowArgOf(m_currModule->classes[td.typeIdx].name,
                                RTK_Class, td.typeIdx);
        case RTK_Enum:
            return EdgeRowArgOf(m_currModule->enumKeys[td.typeIdx],
                                RTK_Int32, td.typeIdx);
        case RTK_GenericClassInst:
        case RTK_GenericInterfaceInst:
        //v0.13.21 Task 9 (NCU 2.35): the struct family of the
        //instantiation leaves — a func signature over a generic struct
        //instantiation composes its spelling from the carried head and
        //the template anchor, the same channel as the class/interface
        //families.
        case RTK_GenericClassStructInst:
            return EdgeInstArgOf(td);
        case RTK_Array:
            return EdgeArrayArgOf(td);
        case RTK_Func:
            return EdgeFuncArgOf(td);
        case RTK_List:
        case RTK_Dict:
            return EdgeContainerArgOf(td);
        case RTK_NonSerialized:
            return EdgeNonSerializedArgOf();
        default:
            throw std::runtime_error(
                "NLang VM: generic base edge argument kind is not expressible");
    }
}

//A table-row leaf: see VmExecutor.h.
TypeArgDesc VmExecutor::EdgeRowArgOf(const std::string& name,
                                     uint8_t kind, int32_t row) const
{
    TypeArgDesc out;
    out.spelling = name;
    out.resolvedKind = kind;
    out.rowRef = row;
    return out;
}

//A nested instantiation head: see VmExecutor.h.
TypeArgDesc VmExecutor::EdgeInstArgOf(const TypeDesc& td) const
{
    TypeArgDesc out;
    //v2.32: the wire arm carries the qualified head spelling — the
    //class rows are deliberately erasure-bare (two-key contract), so
    //the row name cannot rebuild the descriptor key. Reading the
    //carried spelling puts the edge side in the loader's vocabulary;
    //interface rows were already qualified, so their behavior is
    //unchanged (spelling == row name there).
    out.spelling = td.headSpelling;
    //v0.13.21 Task 9 (NCU 2.35): the struct family resolves as its
    //storage identity (RTK_Struct) — the rowRef names the template
    //row, the same lazy-kind link the other families carry.
    if (td.kind == RTK_GenericClassInst)
        out.resolvedKind = RTK_Class;
    else if (td.kind == RTK_GenericInterfaceInst)
        out.resolvedKind = RTK_Interface;
    else
        out.resolvedKind = RTK_Struct;
    out.rowRef = td.typeIdx;
    for (const TypeDesc& arg : td.elems)
        out.nested.push_back(EdgeArgToTypeArg(arg));
    return out;
}

//An array argument: see VmExecutor.h.
TypeArgDesc VmExecutor::EdgeArrayArgOf(const TypeDesc& td) const
{
    TypeArgDesc elem = EdgeArgToTypeArg(td.elems.at(0));
    TypeArgDesc out;
    out.spelling = ArrayArgSpelling(CanonicalArgSpelling(elem), td.rank);
    out.resolvedKind = RTK_Array;
    out.rank = td.rank;
    out.nested.push_back(std::move(elem));
    return out;
}

//A func type argument: see VmExecutor.h. The wire carries params in
//declaration order with the return last (TypeDesc.h's RTK_Func arm),
//so the return rides elems.back() into the FIRST nested slot.
TypeArgDesc VmExecutor::EdgeFuncArgOf(const TypeDesc& td) const
{
    if (td.elems.empty())
        throw std::runtime_error(
            "NLang VM: func edge argument carries no return slot");
    TypeArgDesc out;
    out.spelling = kBuiltinFuncTypeName;
    out.resolvedKind = RTK_Func;
    out.nested.push_back(EdgeArgToTypeArg(td.elems.back()));
    for (size_t i = 0; i + 1 < td.elems.size(); ++i)
        out.nested.push_back(EdgeArgToTypeArg(td.elems[i]));
    return out;
}

//A builtin container instantiation: see VmExecutor.h.
TypeArgDesc VmExecutor::EdgeContainerArgOf(const TypeDesc& td) const
{
    TypeArgDesc out;
    out.spelling = td.kind == RTK_List
        ? kBuiltinListTypeName : kBuiltinDictTypeName;
    out.resolvedKind = RTK_Class;
    out.rowRef = m_currModule->FindClassBareOrUniqueSuffix(out.spelling);
    for (const TypeDesc& arg : td.elems)
        out.nested.push_back(EdgeArgToTypeArg(arg));
    return out;
}

//The depth cap's sentinel: see VmExecutor.h.
TypeArgDesc VmExecutor::EdgeNonSerializedArgOf() const
{
    TypeArgDesc out;
    out.spelling = "?";
    out.resolvedKind = RTK_NonSerialized;
    return out;
}

//The traversal proper: walk the erased chain from the leaf upward,
//threading one environment. A row without an edge clears the bindings
//(nothing flows across a plain base); a row with an edge substitutes its
//argument subtree through the current bindings to produce the entering
//row's environment. The anchor row is on the erased chain by
//construction (the row check passed), so falling off the end is corrupt.
bool VmExecutor::ResolveGenericEnvironment(int32_t operandClassIdx,
    const std::vector<TypeArgDesc>& leafBindings,
    uint16_t targetClassIdx, std::vector<TypeArgDesc>& outBindings)
{
    std::vector<TypeArgDesc> env = leafBindings;
    int32_t cur = operandClassIdx;
    while (cur >= 0
        && static_cast<size_t>(cur) < m_currModule->classes.size())
    {
        const CompiledClass& row = m_currModule->classes[
            static_cast<size_t>(cur)];
        if (cur == static_cast<int32_t>(targetClassIdx))
        {
            outBindings = std::move(env);
            return true;
        }
        if (row.superClassEdge.elems.empty()
            && row.superClassEdge.kind == RTK_NonSerialized)
        {
            //Plain base (or the root's empty desc): the parameter
            //bindings stop here — a generic row above a plain base has
            //unresolvable parameters, and SubstituteArg raises if an
            //edge above still reads one.
            env.clear();
        }
        else
        {
            std::vector<TypeArgDesc> nextEnv;
            nextEnv.reserve(row.superClassEdge.elems.size());
            for (const TypeDesc& arg : row.superClassEdge.elems)
                nextEnv.push_back(
                    SubstituteTypeArg(EdgeArgToTypeArg(arg), env));
            env = std::move(nextEnv);
        }
        cur = row.superClassIdx;
    }
    return false;
}

//One T field's argument for the serializer (D-E2): the ordinal rides
//the DECLARING row's parameter namespace (the layout view copies the
//field entry verbatim from the row that declared it), while the
//receiver's bindings live in its own descriptor and its chain's
//superclass edges. The threaded substitution environment maps one into
//the other — the same traversal the cast site runs, ending at the
//declaring row instead of a cast anchor. False = the receiver's row
//cannot reach the declaring row (corrupt module), or the resolved
//bindings carry no position for the ordinal (the receiver's
//instantiation argument is missing — the historical loud failure for a
//descriptor-less closed form).
bool VmExecutor::ResolveTFieldArg(int32_t operandClassIdx,
    const std::vector<TypeArgDesc>& leafBindings, uint16_t declaringRowIdx,
    uint16_t ordinal, TypeArgDesc& outArg)
{
    std::vector<TypeArgDesc> bindings;
    if (!ResolveGenericEnvironment(operandClassIdx, leafBindings,
            declaringRowIdx, bindings))
        return false;
    if (ordinal >= bindings.size())
        return false;
    outArg = bindings[ordinal];
    return true;
}
} //namespace nlang
