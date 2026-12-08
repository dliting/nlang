/*---
    VmExecutorSerInstDesc.h — instantiation-aware serialization bits
    (v0.13.1 D3): the class-ref head (table key + descriptor spelling)
    and the T-field dispatch through the receiver's descriptor. Split
    from VmExecutorSer.h for the file-size guard; same header-template
    shape — definitions live here because instantiation happens in the
    consuming TUs; include VmExecutorSer.h (which includes this file
    after the array templates) rather than this one directly.
---*/
#pragma once
#include "VmExecutor.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <cstring>

namespace nlang {

//A descriptor interned from a foreign spelling can carry the
//unresolved-leaf rowRef -1 (the head's same-template leaf check cannot
//catch a same-leaf unknown template); the typed-table walks below must
//take the loud corrupt-stream failure, never an index through the
//65535 wrap.
inline void ThrowIfTypeArgRowOutOfRange(const TypeArgDesc& arg,
    size_t tableSize, const char* what)
{
    if (arg.rowRef >= 0
        && static_cast<size_t>(arg.rowRef) < tableSize)
        return;
    throw std::runtime_error(std::string("NLang VM: ") + what
        + " type-argument row out of range ("
        + std::to_string(arg.rowRef) + ")");
}

//The refusal arms both T-field payload dispatchers share. The func arm
//follows Phase 13 doctrine: a func record references module code and
//has no serializable byte form — the same loud refusal the func-field
//arms take (a silent skip desynchronizes the stream); Task 8's native
//func arguments land here. When a func TYPE ever needs to travel, the
//wire form is TypeDesc's RTK_Func arm: nested params first, return last
//— the reverse of the descriptor spelling func<R, P1..Pn>. The unknown
//kind arm: the T field's argument model binds the concrete families the
//dispatchers route to, so anything else is a corrupt descriptor.
[[noreturn]] inline void ThrowTypeArgFuncUnsupported(const char* what)
{
    throw std::runtime_error(std::string("NLang VM: ") + what
        + " does not support func type-argument fields");
}

[[noreturn]] inline void ThrowTypeArgKindUnsupported(uint8_t kind,
    const char* what)
{
    throw std::runtime_error(std::string("NLang VM: ") + what
        + " unsupported type-argument kind ("
        + std::to_string(kind) + ")");
}

//The class-ref head: the stream key (the erased class-row name) plus
//the instantiation descriptor as its canonical name. The flag byte
//keeps non-instantiation objects at one byte; pre-0.13.1 streams carry
//no flag and only same-version streams interconvert (no backward
//compatibility). The spelling is the intern key — the read side
//rebuilds the argument tree through InternDescriptorFromSpelling so
//kind dispatch (casts, typeName, equality, T fields) survives the
//round trip.
template<typename Writer>
void VmExecutor::WriteClassRefHead(const std::string& className,
    const GenericInstDescriptor* instDesc, Writer&& write)
{
    uint32_t nameLen = static_cast<uint32_t>(className.size());
    write(reinterpret_cast<const uint8_t*>(&nameLen), 4);
    write(reinterpret_cast<const uint8_t*>(className.data()), nameLen);
    uint8_t descFlag = instDesc ? 1 : 0;
    write(&descFlag, 1);
    if (!instDesc)
        return;
    const std::string& spelling = instDesc->Spelling();
    uint32_t spellingLen = static_cast<uint32_t>(spelling.size());
    write(reinterpret_cast<const uint8_t*>(&spellingLen), 4);
    write(reinterpret_cast<const uint8_t*>(spelling.data()), spellingLen);
}

template<typename Reader>
void VmExecutor::ReadClassRefHead(Reader&& read, std::string& classNameOut,
    GenericInstDescriptor*& instDescOut, const CompiledModule& module)
{
    uint32_t nameLen;
    read(reinterpret_cast<uint8_t*>(&nameLen), 4);
    if (static_cast<size_t>(nameLen) > MAX_STRING_LENGTH)
        throw std::runtime_error(
            "NLang VM: ReadStruct class name length exceeds cap ("
            + std::to_string(nameLen) + " > "
            + std::to_string(MAX_STRING_LENGTH) + ")");
    classNameOut.assign(nameLen, '\0');
    if (nameLen > 0)
        read(reinterpret_cast<uint8_t*>(&classNameOut[0]), nameLen);

    instDescOut = nullptr;
    uint8_t descFlag;
    read(&descFlag, 1);
    if (descFlag == 0)
        return;
    if (descFlag != 1)
        throw std::runtime_error(
            "NLang VM: ReadStruct unknown descriptor flag");
    uint32_t spellingLen;
    read(reinterpret_cast<uint8_t*>(&spellingLen), 4);
    if (static_cast<size_t>(spellingLen) > MAX_STRING_LENGTH)
        throw std::runtime_error(
            "NLang VM: ReadStruct descriptor spelling length exceeds cap ("
            + std::to_string(spellingLen) + " > "
            + std::to_string(MAX_STRING_LENGTH) + ")");
    std::string spelling(static_cast<size_t>(spellingLen), '\0');
    if (spellingLen > 0)
        read(reinterpret_cast<uint8_t*>(&spelling[0]), spellingLen);
    instDescOut = InternDescriptorFromSpelling(spelling, module);
    //A descriptor naming another template under this row is a corrupt
    //stream — the loud failure every malformed head takes. 0.13.8 item
    //8: the descriptor's template is the qualified link identity
    //("pkg.Cell") while the stream's row name is the v0.12.3 erasure
    //key ("Cell") — the same-template test compares leaf names.
    if (LeafNameOfKey(instDescOut->TemplateName())
        != LeafNameOfKey(classNameOut))
        throw std::runtime_error(
            "NLang VM: ReadStruct descriptor template mismatch: "
            + spelling + " under " + classNameOut);
}

//The T-field arms: a type-parameter field's runtime kind comes from the
//argument its ordinal binds at the DECLARING row's parameter namespace
//(v0.13.15 D-E2) — the receiver's own descriptor seeds the substitution
//environment and the superclass edges rebind it row by row up to the
//declaring row (ResolveTFieldArg). Before the generic-base feature the
//declaring row WAS the receiver's row, so reading the receiver's
//descriptor positionally worked; a subclass of an instantiation breaks
//that identity (a closed-form receiver carries no descriptor at all, a
//misordered open base maps the declaring row's ordinals onto the wrong
//positions). The value representation is the argument kind's own —
//inline scalar cells, a string handle, struct/class/array heap indices
//— the same conservative domains the GC root scan routes for
//RTK_TypeParam slots. The per-kind payload switches live in the
//tail-helper templates below (one write, one read, mirroring each
//other arm by arm).
//The per-kind write helpers the dispatcher below routes to (the guard's
//per-arm split): the string and array arms stay inline in the
//dispatcher — each is one call into the shared ser functions.
template<typename Writer>
void VmExecutor::WriteTypeArgScalar(const TypeArgDesc& arg,
    const std::vector<int32_t>& slot, size_t cellOffset, Writer&& write)
{
    const int primRow = ScalarPrimIndexOfRtk(arg.resolvedKind);
    uint8_t bytes[8];
    std::memcpy(bytes, &slot[cellOffset], kScalarPrims[primRow].slotWidth);
    write(bytes, kScalarPrims[primRow].slotWidth);
}

template<typename Writer, typename StreamState>
void VmExecutor::WriteTypeArgStruct(const TypeArgDesc& arg,
    const std::vector<int32_t>& slot, size_t cellOffset,
    Writer&& write, StreamState& st, int depth)
{
    ThrowIfTypeArgRowOutOfRange(arg, m_currModule->structs.size(),
        "WriteObject");
    SerializeStructFields(slot[cellOffset],
        static_cast<uint16_t>(arg.rowRef),
        std::forward<Writer>(write), st, depth);
}

//The class arm's recursion — the interface arm shares it: the field's
//value is the implementor object, so the implementor writes its own
//head (row name + descriptor) and the read side re-checks membership
//against the bound face row; the face itself never travels the stream.
template<typename Writer, typename StreamState>
void VmExecutor::WriteTypeArgClass(int32_t heapIdx,
    Writer&& write, StreamState& st, int depth)
{
    //Recursion: the nested object writes its own head, descriptor
    //included, so nested instantiations carry their arguments too.
    SerializeClassFields(heapIdx, std::forward<Writer>(write), st, depth);
}

template<typename Writer, typename StreamState>
void VmExecutor::WriteTypeArgPayload(const TypeArgDesc& arg,
    const std::vector<int32_t>& slot, size_t cellOffset,
    Writer&& write, StreamState& st, int depth)
{
    if (ScalarPrimIndexOfRtk(arg.resolvedKind) >= 0)
    {
        WriteTypeArgScalar(arg, slot, cellOffset,
            std::forward<Writer>(write));
    }
    else if (arg.resolvedKind == RTK_String)
    {
        WriteStringBody(StrVal(slot[cellOffset]),
            std::forward<Writer>(write));
    }
    else if (arg.resolvedKind == RTK_Struct)
    {
        WriteTypeArgStruct(arg, slot, cellOffset,
            std::forward<Writer>(write), st, depth);
    }
    else if (arg.resolvedKind == RTK_Class
        || arg.resolvedKind == RTK_Interface)
    {
        WriteTypeArgClass(slot[cellOffset],
            std::forward<Writer>(write), st, depth);
    }
    else if (arg.resolvedKind == RTK_Array)
    {
        SerializeArrayRecord(slot[cellOffset],
            std::forward<Writer>(write), st, depth);
    }
    else if (arg.resolvedKind == RTK_Func)
    {
        ThrowTypeArgFuncUnsupported("WriteObject");
    }
    else
    {
        ThrowTypeArgKindUnsupported(arg.resolvedKind, "WriteObject");
    }
}

template<typename Writer, typename StreamState>
void VmExecutor::SerializeTypeArgField(int32_t heapIdx, uint16_t ordinal,
    uint16_t declaringRowIdx, const std::vector<int32_t>& slot,
    size_t cellOffset, Writer&& write, StreamState& st, int depth)
{
    const GenericInstDescriptor* instDesc = InstDescriptorOf(heapIdx);
    TypeArgDesc arg;
    if (!ResolveTFieldArg(slot[0],
            instDesc ? instDesc->TypeArgs()
                     : std::vector<TypeArgDesc>{},
            declaringRowIdx, ordinal, arg))
        throw std::runtime_error(
            "NLang VM: WriteObject T field without its instantiation argument");
    WriteTypeArgPayload(arg, slot, cellOffset,
        std::forward<Writer>(write), st, depth);
}

//The per-kind read helpers the dispatcher below routes to, mirroring
//the write helpers arm by arm (the read interface arm is where the
//bound face's membership walk lives — the write side has no such arm
//because the implementor's own head already carries everything).
template<typename Reader>
void VmExecutor::ReadTypeArgScalar(const TypeArgDesc& arg, int32_t heapIdx,
    size_t cellOffset, Reader&& read)
{
    const int primRow = ScalarPrimIndexOfRtk(arg.resolvedKind);
    uint8_t bytes[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    read(bytes, kScalarPrims[primRow].slotWidth);
    std::memcpy(&m_structHeap[static_cast<size_t>(heapIdx)][cellOffset],
        bytes, kScalarPrims[primRow].slotWidth);
}

template<typename Reader, typename StreamState>
void VmExecutor::ReadTypeArgStruct(const TypeArgDesc& arg, int32_t heapIdx,
    size_t cellOffset, Reader&& read, StreamState& st, int depth)
{
    int32_t innerHeapIdx = AllocStructOnHeap(
        static_cast<uint16_t>(arg.rowRef));
    m_structHeap[static_cast<size_t>(heapIdx)][cellOffset] = innerHeapIdx;
    DeserializeStructFields(innerHeapIdx, static_cast<uint16_t>(arg.rowRef),
        std::forward<Reader>(read), st, depth);
}

template<typename Reader, typename StreamState>
void VmExecutor::ReadTypeArgClass(const TypeArgDesc& arg, int32_t heapIdx,
    size_t cellOffset, Reader&& read, StreamState& st, int depth)
{
    ThrowIfTypeArgRowOutOfRange(arg, m_currModule->classes.size(),
        "ReadStruct");
    int32_t childHeapIdx = 0;
    DeserializeClassFields(static_cast<uint16_t>(arg.rowRef),
        childHeapIdx, std::forward<Reader>(read), st, depth);
    m_structHeap[static_cast<size_t>(heapIdx)][cellOffset] = childHeapIdx;
}

//v0.13.16 Task 6: the implementor object reads by its own head under
//the bound face's row — DeserializeClassFields' interface mode runs the
//membership walk instead of the subclass walk. The face row indexes the
//interfaces table, so it cannot double as the declared class row of the
//arm above.
template<typename Reader, typename StreamState>
void VmExecutor::ReadTypeArgInterface(const TypeArgDesc& arg,
    int32_t heapIdx, size_t cellOffset, Reader&& read, StreamState& st,
    int depth)
{
    ThrowIfTypeArgRowOutOfRange(arg, m_currModule->interfaces.size(),
        "ReadStruct");
    int32_t childHeapIdx = 0;
    DeserializeClassFields(static_cast<uint16_t>(arg.rowRef),
        childHeapIdx, std::forward<Reader>(read), st, depth,
        /*declaredRowIsInterface=*/true);
    m_structHeap[static_cast<size_t>(heapIdx)][cellOffset] = childHeapIdx;
}

template<typename Reader, typename StreamState>
void VmExecutor::ReadTypeArgPayload(const TypeArgDesc& arg, int32_t heapIdx,
    size_t cellOffset, Reader&& read, StreamState& st, int depth)
{
    if (ScalarPrimIndexOfRtk(arg.resolvedKind) >= 0)
    {
        ReadTypeArgScalar(arg, heapIdx, cellOffset,
            std::forward<Reader>(read));
    }
    else if (arg.resolvedKind == RTK_String)
    {
        m_structHeap[static_cast<size_t>(heapIdx)][cellOffset] =
            ReadStringBody(std::forward<Reader>(read));
    }
    else if (arg.resolvedKind == RTK_Struct)
    {
        ReadTypeArgStruct(arg, heapIdx, cellOffset,
            std::forward<Reader>(read), st, depth);
    }
    else if (arg.resolvedKind == RTK_Class)
    {
        ReadTypeArgClass(arg, heapIdx, cellOffset,
            std::forward<Reader>(read), st, depth);
    }
    else if (arg.resolvedKind == RTK_Interface)
    {
        ReadTypeArgInterface(arg, heapIdx, cellOffset,
            std::forward<Reader>(read), st, depth);
    }
    else if (arg.resolvedKind == RTK_Array)
    {
        m_structHeap[static_cast<size_t>(heapIdx)][cellOffset] =
            DeserializeArrayRecord(std::forward<Reader>(read), st, depth);
    }
    else if (arg.resolvedKind == RTK_Func)
    {
        ThrowTypeArgFuncUnsupported("ReadStruct");
    }
    else
    {
        ThrowTypeArgKindUnsupported(arg.resolvedKind, "ReadStruct");
    }
}

template<typename Reader, typename StreamState>
void VmExecutor::DeserializeTypeArgField(int32_t heapIdx, uint16_t ordinal,
    uint16_t declaringRowIdx, size_t cellOffset, Reader&& read,
    StreamState& st, int depth)
{
    const auto* instDesc = InstDescriptorOf(heapIdx);
    TypeArgDesc arg;
    if (!ResolveTFieldArg(m_structHeap[static_cast<size_t>(heapIdx)][0],
            instDesc ? instDesc->TypeArgs()
                     : std::vector<TypeArgDesc>{},
            declaringRowIdx, ordinal, arg))
        throw std::runtime_error(
            "NLang VM: ReadStruct T field without its instantiation argument");
    ReadTypeArgPayload(arg, heapIdx, cellOffset,
        std::forward<Reader>(read), st, depth);
}

} //namespace nlang
