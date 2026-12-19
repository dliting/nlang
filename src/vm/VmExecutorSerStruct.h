/*---
    VmExecutorSerStruct.h — the struct half of the serialization family:
    the shared len-prefixed string body plus the struct-field template
    pair. Split from VmExecutorSer.h (v0.13.16 Task 6 file-size guard);
    the family keeps its header-template shape (templates take
    call-site local lambdas as type parameters, so instantiation can
    only happen inside the consuming TUs) — including VmExecutorSer.h
    yields the whole family: this file first, then the class half and
    the array / instantiation-descriptor headers after it.
---*/
#pragma once
#include "VmExecutor.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <cstring>

namespace nlang {

//Len-prefixed string body shared by every string arm (struct fields,
//class fields, T-dispatched type-argument fields): i32 length, then the
//bytes; the read side validates against the string cap.
template<typename Writer>
void VmExecutor::WriteStringBody(const std::string& s, Writer&& write)
{
    int32_t len = static_cast<int32_t>(s.size());
    uint8_t lenBytes[4];
    std::memcpy(lenBytes, &len, 4);
    write(lenBytes, 4);
    write(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

template<typename Reader>
int32_t VmExecutor::ReadStringBody(Reader&& read)
{
    uint8_t lenBytes[4];
    read(lenBytes, 4);
    int32_t len;
    std::memcpy(&len, lenBytes, 4);
    if (len < 0 || static_cast<size_t>(len) > MAX_STRING_LENGTH)
        throw std::runtime_error(
            "NLang VM: ReadStruct string length out of range ("
            + std::to_string(len) + ")");
    std::string s(static_cast<size_t>(len), '\0');
    if (len > 0)
        read(reinterpret_cast<uint8_t*>(&s[0]), static_cast<size_t>(len));
    return CreateNewString(std::move(s));
}

//Phase 8b struct serialization helpers: SerializeStructFields walks a
//struct's fields and emits bytes via the Writer. Class fields recurse
//via SerializeClassFields (Phase 8c), array fields via SerializeArrayRecord
//(v0.12.7 Task 13). The depth limit prevents pathological cycles (a
//struct array's elements can point back at it — the back-ref resolves).
template<typename Writer, typename StreamState>
void VmExecutor::SerializeStructFields(int32_t heapIdx, uint16_t structIdx,
    Writer&& write, StreamState& st, int depth)
{
    if (depth >= static_cast<int>(STRUCT_SERIALIZE_DEPTH_LIMIT))
        throw std::runtime_error("NLang VM: struct serialize depth limit exceeded");
    if (structIdx >= m_currModule->structs.size())
        throw std::runtime_error("NLang VM: invalid struct index in SerializeStructFields");
    if (heapIdx <= 0 || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        throw std::runtime_error("NLang VM: invalid struct heap index in SerializeStructFields");
    const auto& cs = m_currModule->structs[structIdx];
    auto& slot = m_structHeap[static_cast<size_t>(heapIdx)];
    for (uint16_t i = 0; i < cs.fieldCount; ++i)
    {
        uint16_t ftk = cs.fieldTypeKinds[i];
        //v0.13.21 Task 2: every field addresses its row-table offset
        //(quota-driven, not the uniform 2*i stride). The serialized
        //WIDTH is unchanged — still kScalarPrims[row].slotWidth per
        //kind; only the cell addressing moved to the table.
        const size_t off = cs.fieldCellOffsets[i];
        int primRow = ScalarPrimIndexOfRtk(static_cast<uint8_t>(ftk));
        if (primRow >= 0)
        {
            //0.7.5: registry-driven scalar fields — every primitive row
            //(byte..ulong, bool/char) serializes at its own width; the
            //value is value-extended in the field's low cell(s), so
            //8-byte rows span the field's two table cells.
            uint8_t bytes[8];
            std::memcpy(bytes, &slot[off],
                kScalarPrims[primRow].slotWidth);
            write(bytes, kScalarPrims[primRow].slotWidth);
        }
        else if (ftk == RTK_String)
        {
            WriteStringBody(StrVal(slot[off]),
                std::forward<Writer>(write));
        }
        else if (ftk == RTK_Struct)
        {
            if (cs.fieldStructIndices[i] == 0xFFFF)
                throw std::runtime_error("NLang VM: unresolved nested struct type");
            int32_t innerHeapIdx = slot[off];
            SerializeStructFields(innerHeapIdx, cs.fieldStructIndices[i],
                std::forward<Writer>(write), st, depth + 1);
        }
        else if (ftk == RTK_Class)
        {
            if (cs.fieldClassIndices[i] == 0xFFFF)
                throw std::runtime_error("NLang VM: unresolved nested class type");
            int32_t childHeapIdx = slot[off];
            SerializeClassFields(childHeapIdx,
                std::forward<Writer>(write), st, depth + 1);
        }
        else if (ftk == RTK_Array)
        {
            SerializeArrayRecord(slot[off],
                std::forward<Writer>(write), st, depth + 1);
        }
        else if (ftk == RTK_Func)
        {
            //Phase 13: handles reference module functions/objects and
            //are not serializable bytes.
            throw std::runtime_error(
                "NLang VM: WriteStruct does not support func fields");
        }
        else
        {
            //Unrecognized kinds must fail loudly, not skip: a silent
            //skip desynchronizes writer and reader (0.7.5 stage-2
            //review finding — this arm used to be absent).
            throw std::runtime_error(
                "NLang VM: WriteStruct unsupported field kind ("
                + std::to_string(ftk) + ")");
        }
    }
}

template<typename Reader, typename StreamState>
void VmExecutor::DeserializeStructFields(int32_t heapIdx, uint16_t structIdx,
    Reader&& read, StreamState& st, int depth)
{
    if (depth >= static_cast<int>(STRUCT_SERIALIZE_DEPTH_LIMIT))
        throw std::runtime_error("NLang VM: struct serialize depth limit exceeded");
    if (structIdx >= m_currModule->structs.size())
        throw std::runtime_error("NLang VM: invalid struct index in DeserializeStructFields");
    if (heapIdx <= 0 || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        throw std::runtime_error("NLang VM: invalid struct heap index in DeserializeStructFields");
    const auto& cs = m_currModule->structs[structIdx];
    size_t heapIdxSz = static_cast<size_t>(heapIdx);
    for (uint16_t i = 0; i < cs.fieldCount; ++i)
    {
        uint16_t ftk = cs.fieldTypeKinds[i];
        //v0.13.21 Task 2: the write side's mirror — row-table offsets;
        //the read WIDTH stays kScalarPrims[row].slotWidth per kind.
        const size_t off = cs.fieldCellOffsets[i];
        int primRow = ScalarPrimIndexOfRtk(static_cast<uint8_t>(ftk));
        if (primRow >= 0)
        {
            //0.7.5: registry-driven scalar read at the row's own width;
            //4-byte rows fill exactly the low cell, 8-byte rows span the
            //field's two table cells (mirrors the write side).
            uint8_t bytes[8] = {0, 0, 0, 0, 0, 0, 0, 0};
            read(bytes, kScalarPrims[primRow].slotWidth);
            std::memcpy(&m_structHeap[heapIdxSz][off], bytes,
                kScalarPrims[primRow].slotWidth);
        }
        else if (ftk == RTK_String)
        {
            m_structHeap[heapIdxSz][off] =
                ReadStringBody(std::forward<Reader>(read));
        }
        else if (ftk == RTK_Struct)
        {
            if (cs.fieldStructIndices[i] == 0xFFFF)
                throw std::runtime_error("NLang VM: unresolved nested struct type");
            int32_t innerHeapIdx = AllocStructOnHeap(cs.fieldStructIndices[i]);
            m_structHeap[heapIdxSz][off] = innerHeapIdx;
            DeserializeStructFields(innerHeapIdx, cs.fieldStructIndices[i],
                std::forward<Reader>(read), st, depth + 1);
        }
        else if (ftk == RTK_Class)
        {
            if (cs.fieldClassIndices[i] == 0xFFFF)
                throw std::runtime_error("NLang VM: unresolved nested class type");
            int32_t childHeapIdx = 0;
            DeserializeClassFields(cs.fieldClassIndices[i], childHeapIdx,
                std::forward<Reader>(read), st, depth + 1);
            m_structHeap[heapIdxSz][off] = childHeapIdx;
        }
        else if (ftk == RTK_Array)
        {
            m_structHeap[heapIdxSz][off] = DeserializeArrayRecord(
                std::forward<Reader>(read), st, depth + 1);
        }
        else if (ftk == RTK_Func)
        {
            //Phase 13: no writer can emit a func field (the write side
            //throws), so reaching this arm means a corrupted stream.
            throw std::runtime_error(
                "NLang VM: ReadStruct does not support func fields");
        }
        else
        {
            //No writer emits an unrecognized kind (the write side
            //throws), so this means a corrupted or hand-crafted stream.
            throw std::runtime_error(
                "NLang VM: ReadStruct unsupported field kind ("
                + std::to_string(ftk) + ")");
        }
    }
}

} //namespace nlang
