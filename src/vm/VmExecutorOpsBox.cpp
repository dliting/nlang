/*---
    VmExecutorOpsBox.cpp — the Object-slot boxing/unboxing family:
    OP_Box/OP_Unbox/OP_UnboxStruct and the accumulator bodies the
    descriptor-dispatched boundary pair reuses (BoxAccumulatorAs/
    UnboxAccumulatorAs). Split from VmExecutorOpsObjects.cpp at the
    v0.13.15 size budget; zero behavior change.
    K8: lock-free like the parent family — allocation goes through
    the per-carrier shard free lists and error paths re-acquire
    inside RaiseNlangException.
---*/
#include "VmExecutor.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <cstring>
#include <exception>

namespace nlang {

void VmExecutor::OpBox(BytecodeReader& reader, uint8_t* pResult) {
    BoxAccumulatorAs(reader.ReadByte(), pResult);
}

void VmExecutor::OpUnbox(BytecodeReader& reader, uint8_t* pResult) {
    UnboxAccumulatorAs(reader.ReadByte(), pResult);
}

//v0.13.15: the struct unbox — the operand names the expected struct row
//and the accumulator holds the Object slot's value (design D-H). Every
//failure raises the catchable InvalidCastException; a struct unbox has
//no null form (unlike a class downcast, which accepts null).
void VmExecutor::OpUnboxStruct(BytecodeReader& reader, uint8_t* pResult) {
    UnboxStructFromSlot(reader.ReadUint16(), pResult);
}

//The struct box arm shared by the static OP_Box (tag RTK_Struct) and
//the generic-body Object entry (OP_Box_ObjectTypeArg): the accumulator
//holds the source record's handle, the record's own m_slotStructIdx
//stamp names the row (the one authority — no tag byte could carry it),
//and the box is an INDEPENDENT deep copy (design D-G): value semantics
//for the boxed boundary, no remote mutation, no aliasing channel.
void VmExecutor::BoxStructAccumulator(uint8_t* pResult) {
    int32_t srcHeapIdx;
    std::memcpy(&srcHeapIdx, pResult, sizeof(srcHeapIdx));
    if (srcHeapIdx <= 0
        || static_cast<size_t>(srcHeapIdx) >= m_structHeap.size()
        || m_slotKinds[static_cast<size_t>(srcHeapIdx)] != RTK_Struct)
        throw std::runtime_error(
            "NLang VM: struct box on a non-record value");
    const uint16_t structIdx =
        m_slotStructIdx[static_cast<size_t>(srcHeapIdx)];
    const int32_t copyHeapIdx = DeepCopyStruct(srcHeapIdx, structIdx);
    const int32_t heapIdx = AllocBoxedStruct(structIdx, copyHeapIdx);
    std::memcpy(pResult, &heapIdx, sizeof(heapIdx));
}

//v0.13.15: the shared unbox body over the accumulator (the plan's
//unbox primitive — Task 12's value-protocol work reuses it). Check
//order per design D-H: null/invalid and a non-boxed slot raise the
//catchable family (the null form does not exist for structs — the
//message says so); a scalar/string box payload and a wrong struct row
//raise with both spellings; success deep-copies the boxed copy out
//(the box and the destination stay independent).
void VmExecutor::UnboxStructFromSlot(uint16_t structIdx, uint8_t* pResult) {
    if (structIdx >= m_currModule->structs.size())
        throw std::runtime_error(
            "NLang VM: invalid struct index in OP_UnboxStruct");
    int32_t heapIdx;
    std::memcpy(&heapIdx, pResult, sizeof(heapIdx));
    const auto raiseInvalidCast = [this](const std::string& detail) {
        RaiseNlangException(m_invalidCastExcClassIdx,
            "NLang VM: invalid cast - " + detail);
    };
    if (heapIdx <= 0 || static_cast<size_t>(heapIdx) >= m_structHeap.size())
    {
        raiseInvalidCast("struct unbox has no null form");
        return;
    }
    const size_t slot = static_cast<size_t>(heapIdx);
    if (m_slotKinds[slot] != RTK_Boxed)
    {
        raiseInvalidCast("expected a boxed struct value");
        return;
    }
    const auto& rec = m_structHeap[slot];
    if (static_cast<uint8_t>(rec[0]) != RTK_Struct)
    {
        raiseInvalidCast(std::string("expected struct `")
            + LeafNameOfKey(m_currModule->structs[structIdx].name)
            + "`, the boxed value is not a struct");
        return;
    }
    if (static_cast<uint16_t>(rec[1]) != structIdx)
    {
        const uint16_t actualIdx = static_cast<uint16_t>(rec[1]);
        raiseInvalidCast(std::string("expected `")
            + LeafNameOfKey(m_currModule->structs[structIdx].name)
            + "`, got `"
            + (actualIdx < m_currModule->structs.size()
                ? LeafNameOfKey(m_currModule->structs[actualIdx].name)
                : "?")
            + "`");
        return;
    }
    const int32_t copyHeapIdx = DeepCopyStruct(rec[2], structIdx);
    std::memcpy(pResult, &copyHeapIdx, sizeof(copyHeapIdx));
}

//The OpBox body over an explicit tag (shared with the descriptor-
//dispatched boundary pair, which resolves the tag from the frame
//context at runtime).
void VmExecutor::BoxAccumulatorAs(uint8_t typeTag, uint8_t* pResult) {
    //v0.13.15: the struct tag routes to the deep-copy box arm — the
    //record's own stamp is the row authority (no payload bits here).
    if (typeTag == RTK_Struct)
    {
        BoxStructAccumulator(pResult);
        return;
    }
    //0.7.5: payload width from the registry — 8-byte rows (long/ulong)
    //read the full slot; ≤4-byte tags keep the legacy 4-byte read (the
    //upper half of the slot can be stale for narrow writers).
    int pi = ScalarPrimIndexOfRtk(typeTag);
    bool wide = pi >= 0 && kScalarPrims[pi].slotWidth == 8;
    int64_t val = 0;
    std::memcpy(&val, pResult, wide ? sizeof(val) : sizeof(int32_t));
    //Allocation (incl. the always-allocate invariant for val==0)
    //lives in AllocBoxedValue — shared with IntrinsicsString.cpp.
    int32_t heapIdx = AllocBoxedValue(typeTag, val);
    std::memcpy(pResult, &heapIdx, sizeof(heapIdx));
}

//The OpUnbox body over an explicit tag (shared with the descriptor-
//dispatched boundary pair).

namespace {

//v0.13.23 Task 8 (D-7): the boxed-tag spelling for the unbox failure
//message — scalars/string/struct through the scalar registry (the
//BoxAccumulatorAs mirror), anything else keeps the legacy "unknown".
std::string BoxedKindName(uint8_t rtk) {
    int i = ScalarPrimIndexOfRtk(rtk);
    return i < 0 && rtk == RTK_String ? "string"
         : i < 0 && rtk == RTK_Struct ? "struct"
         : i < 0 ? "unknown" : kScalarPrims[i].name;
}

//v0.13.23 Task 8 (D-7): the operand-kind spelling for the unbox failure
//message (same shape as the mistagged arm's boxed-tag names): a class
//operand reports its row's leaf name, the other reference citizens their
//kind word; anything unexpected reads as the generic "object".
std::string BoxedOperandName(const std::vector<CompiledClass>& classes,
                             uint8_t kind, const std::vector<int32_t>& rec) {
    if (kind == RTK_Class && !rec.empty()) {
        int32_t clsIdx = rec[0];
        if (clsIdx >= 0 && static_cast<size_t>(clsIdx) < classes.size())
            return LeafNameOfKey(classes[static_cast<size_t>(clsIdx)].name);
        return "object";
    }
    if (kind == RTK_Array || kind == RTK_ArrayView)
        return "array";
    if (kind == RTK_Func)
        return "function";
    return "object";
}

} // namespace

void VmExecutor::UnboxAccumulatorAs(uint8_t expectedTag, uint8_t* pResult) {
    //0.7.5: names come from the scalar registry so every primitive kind
    //(bool today, the full family in P4) reports correctly. v0.13.15:
    //RTK_Struct is a real boxed tag now (a struct value in an Object
    //slot) — the "got" side must not say "unknown".
    //v0.13.23 Task 8 (D-7): unbox failures over an Object slot raise the
    //catchable InvalidCastException with the cast family's message shape
    //("expected <target>, got <actual>") — the null, the unboxed-operand
    //and the mistagged shape alike (the M-5 probe pinned the third
    //shape's reachability). Malformed non-null slots stay host-level.
    auto raiseUnboxFailure = [this, expectedTag](const std::string& actual) {
        RaiseNlangException(m_invalidCastExcClassIdx,
            std::string("NLang VM: invalid unbox - expected ") +
            BoxedKindName(expectedTag) + ", got " + actual);
    };
    int32_t heapIdx;
    std::memcpy(&heapIdx, pResult, sizeof(heapIdx));
    if (heapIdx < 0
        || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        throw std::runtime_error(
            "NLang VM: unbox on null/invalid reference");
    if (heapIdx == 0)
        raiseUnboxFailure("null");
    const size_t slot = static_cast<size_t>(heapIdx);
    if (m_slotKinds[slot] != RTK_Boxed)
        raiseUnboxFailure(BoxedOperandName(m_currModule->classes,
            m_slotKinds[slot], m_structHeap[slot]));
    int32_t actualTag = m_structHeap[slot][0];
    if (static_cast<uint8_t>(actualTag) != expectedTag)
        raiseUnboxFailure(BoxedKindName(static_cast<uint8_t>(actualTag)));
    //0.7.5: payload width from the registry (mirror of OpBox) — 8-byte
    //rows rebuild the value from cells [1..2]; ≤4-byte tags read
    //cell[1].
    int pi = ScalarPrimIndexOfRtk(expectedTag);
    if (pi >= 0 && kScalarPrims[pi].slotWidth == 8)
    {
        auto& rec = m_structHeap[slot];
        uint64_t bits = static_cast<uint32_t>(rec[1])
            | (static_cast<uint64_t>(
                static_cast<uint32_t>(rec[2])) << 32);
        std::memcpy(pResult, &bits, sizeof(bits));
    }
    else
    {
        int32_t val = m_structHeap[slot][1];
        std::memcpy(pResult, &val, sizeof(val));
    }
}

//v0.13.15 (Task 12): the box family's own render, called from
//FormatHeapValue's RTK_Boxed arm. Boxed records are {tag, lo, hi} —
//strings keep the quoting arm, scalars go through the canonical
//registry renderer, struct payloads render as Name{field=value, ...}.
std::string VmExecutor::FormatBoxedRecord(int32_t heapIdx, int depth) {
    const auto& slot = m_structHeap[static_cast<size_t>(heapIdx)];
    if (slot[0] == RTK_String)
        return QuoteString(StrVal(slot[1]));
    if (slot[0] == RTK_Struct)
        return RenderStructValue(slot[2], depth + 1);
    return FormatScalarValue(static_cast<uint8_t>(slot[0]),
        slot[1], slot[2]);
}

//v0.13.15 (Task 12): one struct record as its user-facing value —
//LeafName{field=value, ...}. Field rendering mirrors the collection
//element convention: scalars through the canonical registry renderer,
//strings quoted (QuoteString, the list/dict element arm), nested struct
//fields recursing under the same depth cap, reference-shaped fields
//through FormatHeapValue — a class field's user toString override runs,
//exactly like a list element's would.
std::string VmExecutor::RenderStructValue(int32_t structHeapIdx,
                                          int depth) {
    if (depth > static_cast<int>(TOSTRING_DEPTH_LIMIT))
        throw std::runtime_error(
            "NLang VM: toString depth limit exceeded");
    if (structHeapIdx <= 0
        || static_cast<size_t>(structHeapIdx) >= m_structHeap.size())
        return "<null>";
    if (m_slotKinds[static_cast<size_t>(structHeapIdx)] != RTK_Struct)
        return "<unknown>";
    const uint16_t typeIdx =
        m_slotStructIdx[static_cast<size_t>(structHeapIdx)];
    if (!m_currModule || typeIdx >= m_currModule->structs.size())
        return "<unknown>";
    const CompiledStruct& cs = m_currModule->structs[typeIdx];
    const auto& rec = m_structHeap[static_cast<size_t>(structHeapIdx)];
    std::string result = LeafNameOfKey(cs.name) + "{";
    for (uint16_t i = 0; i < cs.fieldCount; ++i) {
        if (i > 0) result += ", ";
        result += cs.fieldNames[i] + "=";
        const uint8_t kind =
            static_cast<uint8_t>(cs.fieldTypeKinds[i]);
        //Row-table offset; a 1-cell quota has no second cell (hi = 0).
        const int32_t cell =
            static_cast<int32_t>(cs.fieldCellOffsets[i]);
        const int32_t hi =
            cs.fieldCellWidths[i] >= 2 ? rec[cell + 1] : 0;
        //An enum field renders its member name via the descriptor row.
        const TypeDesc& td = cs.fieldTypeDescs[i];
        if (td.kind == RTK_Enum && m_currModule
            && td.typeIdx < m_currModule->enumNames.size()) {
            const auto& names = m_currModule->enumNames[td.typeIdx];
            const int32_t v = rec[cell];
            result += (v >= 0 && static_cast<size_t>(v) < names.size())
                ? names[static_cast<size_t>(v)] : std::to_string(v);
        }
        else if (kind == RTK_Struct && cs.fieldStructIndices[i] != 0xFFFF)
            result += RenderStructValue(rec[cell], depth + 1);
        else if (kind == RTK_String)
            result += QuoteString(StrValCopy(rec[cell]));
        else if (ScalarPrimIndexOfRtk(kind) >= 0)
            result += FormatScalarValue(kind, rec[cell], hi);
        else
            result += FormatHeapValue(rec[cell], depth + 1);
    }
    result += "}";
    return result;
}

} // namespace nlang
