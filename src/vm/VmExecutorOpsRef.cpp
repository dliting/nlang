/*---
    VmExecutorOpsRef.cpp — v0.13.9 phase ③: the byref slot representation.
    The RefOf* family builds the (base heap-record handle, cell offset)
    pair for every bindable location (design doc §3.2); OP_RefHandle
    extracts the base handle back into a struct-valued slot; the
    OP_LoadRef/OP_StoreRef pair dereferences it. All ops are lock-free
    (cell-granularity value races only, the phase ② ruling) and allocate
    nothing — a byref value moves between slots as a raw 8-byte copy
    through the existing OP_VarLocal/OP_Assign pair.
---*/
#include "VmExecutor.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <cstring>
#include <string>

namespace nlang {

namespace {
//Frame cell count for one dereference kind byte: scalar rows are 1 or 2
//cells by slot width, strings one cell (the handle's low half). Anything
//else is an emitter bug — byrefs bind scalars and strings only — and
//fails loudly instead of corrupting a record.
size_t RefDerefCells(uint8_t kind) {
    if (kind == RTK_String)
        return 1;
    const int prim = ScalarPrimIndexOfRtk(kind);
    if (prim < 0)
        throw std::runtime_error(
            "NLang VM: ref dereference on a non-bindable kind");
    return kScalarPrims[prim].slotWidth / kHeapCellBytes;
}
} //namespace

//Read and validate a byref pair; see VmExecutor.h for the contract.
int32_t VmExecutor::ByrefTarget(uint16_t slotOff, uint8_t* locals,
                                size_t cells, const char* opName,
                                size_t& cellOut) {
    int32_t pair[2];
    std::memcpy(pair, locals + slotOff, sizeof(pair));
    const int32_t handle = pair[0];
    if (handle <= 0 || static_cast<size_t>(handle) >= m_structHeap.size())
        throw std::runtime_error(std::string(opName)
            + ": corrupt byref base handle");
    const auto& record = m_structHeap[static_cast<size_t>(handle)];
    if (pair[1] < 0
        || static_cast<size_t>(pair[1]) + cells > record.size())
        throw std::runtime_error(std::string(opName)
            + ": byref cell window out of bounds");
    cellOut = static_cast<size_t>(pair[1]);
    return handle;
}

//Struct-typed local bind: the slot IS the record handle — pair (handle, 0).
void VmExecutor::OpRefOfLocal(BytecodeReader& reader, uint8_t* locals) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t src = reader.ReadUint16();
    int32_t handle;
    std::memcpy(&handle, locals + src, sizeof(handle));
    if (handle <= 0 || static_cast<size_t>(handle) >= m_structHeap.size())
        throw std::runtime_error(
            "NLang VM: OP_RefOfLocal on an invalid record slot");
    const int32_t pair[2] = {handle, 0};
    std::memcpy(locals + dst, pair, sizeof(pair));
}

//Promoted scalar/string local bind: the & binding established the
//local's stable boxing record (the emitter boxed once at the binding
//site); the slot low half carries its handle — pair (handle, 1), the
//boxing record's payload cell (a wide payload just extends into cell 2;
//the pair names the first).
void VmExecutor::OpRefOfPromoted(BytecodeReader& reader, uint8_t* locals) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t src = reader.ReadUint16();
    int32_t handle;
    std::memcpy(&handle, locals + src, sizeof(handle));
    if (handle <= 0 || static_cast<size_t>(handle) >= m_structHeap.size()
        || m_slotKinds[static_cast<size_t>(handle)] != RTK_Boxed)
        throw std::runtime_error(
            "NLang VM: OP_RefOfPromoted expects a boxed record slot");
    const int32_t pair[2] = {handle, 1};
    std::memcpy(locals + dst, pair, sizeof(pair));
}

//Record field bind: the emitter names the field's own cell (heap cells,
//not the byte offsets the field ops use — byref dereference walks cells
//directly).
void VmExecutor::OpRefOfField(BytecodeReader& reader, uint8_t* locals) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t base = reader.ReadUint16();
    const uint16_t cellOff = reader.ReadUint16();
    int32_t handle;
    std::memcpy(&handle, locals + base, sizeof(handle));
    if (handle <= 0 || static_cast<size_t>(handle) >= m_structHeap.size()
        || static_cast<size_t>(cellOff)
            >= m_structHeap[static_cast<size_t>(handle)].size())
        throw std::runtime_error(
            "NLang VM: OP_RefOfField on an invalid record or field offset");
    const int32_t pair[2] = {handle, static_cast<int32_t>(cellOff)};
    std::memcpy(locals + dst, pair, sizeof(pair));
}

//Task 13: the generic-body field bind — the final hop's kind is only
//known at runtime (the frame context's ordinal-th type argument), the
//field-bind twin of OP_LoadRef_T/OP_StoreRef_T. Scalar/string kinds
//pair the field's own cell (OP_RefOfField's shape); struct and
//identity kinds deref the cell first — it names the record/object,
//and the offset-0 pair reads as that handle (D9).
void VmExecutor::OpRefOfFieldTypeArg(BytecodeReader& reader,
    uint8_t* locals) {
    const uint8_t ordinal = reader.ReadByte();
    const uint16_t dst = reader.ReadUint16();
    const uint16_t base = reader.ReadUint16();
    const uint16_t cellOff = reader.ReadUint16();
    const TypeArgDesc& arg = ContextTypeArgOf(ordinal);
    int32_t handle;
    std::memcpy(&handle, locals + base, sizeof(handle));
    if (handle <= 0 || static_cast<size_t>(handle) >= m_structHeap.size()
        || static_cast<size_t>(cellOff)
            >= m_structHeap[static_cast<size_t>(handle)].size())
        throw std::runtime_error(
            "NLang VM: OP_RefOfField_T on an invalid record or field "
            "offset");
    int32_t pair[2];
    if (ScalarPrimIndexOfRtk(arg.resolvedKind) >= 0
        || arg.resolvedKind == RTK_String) {
        pair[0] = handle;
        pair[1] = static_cast<int32_t>(cellOff);
    } else {
        std::memcpy(&pair[0],
            m_structHeap[static_cast<size_t>(handle)].data() + cellOff,
            sizeof(int32_t));
        pair[1] = 0;
    }
    std::memcpy(locals + dst, pair, sizeof(pair));
}

//Struct array cells hold the element record's handle, so the bind
//derefs the cell: the pair names the ELEMENT record itself, keeping
//the phase-3 convention that an offset-0 pair reads as a plain record
//handle (member ops and in-place whole-stores consume the pair's low
//half). Scalar/string cells stay cell-address pairs — the dereference
//ops resolve them to the cell directly.
void VmExecutor::BindStructElementCell(uint16_t dst,
        const std::vector<int32_t>& payload, int64_t cell,
        uint8_t* locals) {
    int32_t elemHandle;
    std::memcpy(&elemHandle, &payload[static_cast<size_t>(cell)],
        sizeof(elemHandle));
    if (elemHandle <= 0
        || static_cast<size_t>(elemHandle) >= m_structHeap.size()
        || m_slotKinds[static_cast<size_t>(elemHandle)] != RTK_Struct)
        throw std::runtime_error(
            "NLang VM: element bind on a corrupt struct element cell");
    const int32_t pair[2] = {elemHandle, 0};
    std::memcpy(locals + dst, pair, sizeof(pair));
}

//Shared bind tail of both element binds: peel views to the owner
//(depth-one), decode the flat address over the view's own dims, and
//validate the cell window before storing the (record, cell) pair —
//struct cells deref to the element record (BindStructElementCell).
//ElementPayloadRecord validates the view's depth-one target (throw on
//a corrupt record) and returns the record owning the cells.
void VmExecutor::StoreElementBindPair(uint16_t dst,
        std::vector<int32_t>& slot, uint8_t kind, int32_t ownerHandle,
        int64_t flat, uint8_t* locals) {
    int32_t baseHandle = ownerHandle;
    if (kind == RTK_ArrayView)
        baseHandle = slot[ArrayViewTargetCell(
            static_cast<uint8_t>(slot[2]))];
    const int64_t addr = kind == RTK_ArrayView
        ? ViewFlatElementAddress(slot, static_cast<int32_t>(flat))
        : flat;
    size_t payloadBase;
    auto& payload = ElementPayloadRecord(slot, kind, payloadBase);
    const uint16_t elemArrayTypeIdx = static_cast<uint16_t>(slot[1]);
    if (elemArrayTypeIdx >= m_currModule->arrayTypes.size())
        throw std::runtime_error(
            "NLang VM: element bind on invalid array type");
    const uint8_t elemKind =
        m_currModule->arrayTypes[elemArrayTypeIdx].elemKind;
    const int cells = ArrayElemCells(elemKind);
    const int64_t cell = static_cast<int64_t>(payloadBase)
        + addr * cells;
    if (cell < 0
        || static_cast<size_t>(cell) + static_cast<size_t>(cells)
            > payload.size())
        throw std::runtime_error(
            "NLang VM: element bind cell window out of bounds");
    if (elemKind == RTK_Struct) {
        BindStructElementCell(dst, payload, cell, locals);
        return;
    }
    const int32_t pair[2] = {baseHandle, static_cast<int32_t>(cell)};
    std::memcpy(locals + dst, pair, sizeof(pair));
}

//Array element bind: the flat-address walk of OP_LoadElementFlat, but
//the destination is the (record, cell) pair instead of the payload. A
//view's payload lives in its owner (depth-one peel), so the pair must
//name the OWNER record or every dereference would miss.
void VmExecutor::OpRefOfElement(BytecodeReader& reader, uint8_t* locals) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t arr = reader.ReadUint16();
    const uint16_t flatSlot = reader.ReadUint16();
    int32_t heapIdx, flat;
    std::memcpy(&heapIdx, locals + arr, sizeof(heapIdx));
    std::memcpy(&flat, locals + flatSlot, sizeof(flat));
    if (heapIdx <= 0 || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null array access");
    const uint8_t kind = m_slotKinds[static_cast<size_t>(heapIdx)];
    if (kind != RTK_Array && kind != RTK_ArrayView)
        throw std::runtime_error(
            "NLang VM: OP_RefOfElement expects an array slot");
    auto& slot = m_structHeap[static_cast<size_t>(heapIdx)];
    const int32_t elemCount = slot[3];
    //v0.14.22 D-2: the rank-1 bind shares the wrapped subscript domain
    //— for a rank-1 record the flat index is its single position (a
    //view against its own count). The int64 result is tested whole and
    //narrowed only after the gate, where it is within [0, elemCount).
    const int64_t pos = WrapSubscriptIndex(flat, elemCount);
    if (pos < 0 || pos >= elemCount)
        RaiseNlangException(m_oobExcClassIdx,
                            "NLang VM: array index out of bounds");
    StoreElementBindPair(dst, slot, kind, heapIdx,
                         static_cast<int32_t>(pos), locals);
}

//Rank-N array element bind: the flat-address walk of OP_LoadElementN
//(the emitter cannot precompute the flat index for dynamic shapes),
//but the destination is the (owner record, cell) pair like
//OP_RefOfElement. The view peel, the cell window check and the struct
//deref are the rank-1 opcode's, shared verbatim.
void VmExecutor::OpRefOfElementN(BytecodeReader& reader, uint8_t* locals) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t arr = reader.ReadUint16();
    const uint16_t idxBase = reader.ReadUint16();
    const uint16_t rank = reader.ReadUint16();
    int32_t heapIdx;
    std::memcpy(&heapIdx, locals + arr, sizeof(heapIdx));
    if (heapIdx <= 0 || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        RaiseNlangException(m_nullPtrExcClassIdx,
                            "NLang VM: null array access");
    const uint8_t kind = m_slotKinds[static_cast<size_t>(heapIdx)];
    if (kind != RTK_Array && kind != RTK_ArrayView)
        throw std::runtime_error(
            "NLang VM: OP_RefOfElementN expects an array slot");
    auto& slot = m_structHeap[static_cast<size_t>(heapIdx)];
    if (static_cast<uint16_t>(slot[2]) != rank)
        throw std::runtime_error(
            "NLang VM: OP_RefOfElementN rank mismatch");
    const int64_t flat =
        ElementFlatAddress(slot, kind, rank, idxBase, locals);
    StoreElementBindPair(dst, slot, kind, heapIdx, flat, locals);
}

//Struct& consumption: extract the pair's base handle back into a
//struct-valued slot (offset 0) — the field ops take it from there.
void VmExecutor::OpRefHandle(BytecodeReader& reader, uint8_t* locals) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t src = reader.ReadUint16();
    int32_t handle;
    std::memcpy(&handle, locals + src, sizeof(handle));
    if (handle <= 0 || static_cast<size_t>(handle) >= m_structHeap.size())
        throw std::runtime_error(
            "NLang VM: OP_RefHandle on an invalid byref slot");
    const int32_t zero = 0;
    std::memcpy(locals + dst, &handle, sizeof(handle));
    std::memcpy(locals + dst + sizeof(handle), &zero, sizeof(zero));
}

//Dereference read: copy the addressed cells into dst (the LoadElementFlat
//copy discipline — narrow rows fill the low half, wide rows the slot).
void VmExecutor::OpLoadRef(BytecodeReader& reader, uint8_t* locals) {
    const uint8_t kind = reader.ReadByte();
    const uint16_t dst = reader.ReadUint16();
    const uint16_t src = reader.ReadUint16();
    LoadRefCells(kind, dst, src, locals);
}

//The OP_LoadRef body over an explicit kind byte (shared with the
//descriptor-dispatched T& read, which resolves the kind from the frame
//context at runtime).
void VmExecutor::LoadRefCells(uint8_t kind, uint16_t dst, uint16_t src,
    uint8_t* locals) {
    const size_t cells = RefDerefCells(kind);
    size_t cell;
    const int32_t handle =
        ByrefTarget(src, locals, cells, "NLang VM: OP_LoadRef", cell);
    std::memcpy(locals + dst,
                m_structHeap[static_cast<size_t>(handle)].data() + cell,
                cells * sizeof(int32_t));
}

//Dereference write: copy src's addressed cells into the record.
void VmExecutor::OpStoreRef(BytecodeReader& reader, uint8_t* locals) {
    const uint8_t kind = reader.ReadByte();
    const uint16_t dstByref = reader.ReadUint16();
    const uint16_t srcVal = reader.ReadUint16();
    StoreRefCells(kind, dstByref, srcVal, locals);
}

//The OP_StoreRef body over an explicit kind byte (shared with the
//descriptor-dispatched T& store, which resolves the kind from the frame
//context at runtime).
void VmExecutor::StoreRefCells(uint8_t kind, uint16_t dstByref,
    uint16_t srcVal, uint8_t* locals) {
    const size_t cells = RefDerefCells(kind);
    size_t cell;
    const int32_t handle =
        ByrefTarget(dstByref, locals, cells, "NLang VM: OP_StoreRef", cell);
    std::memcpy(m_structHeap[static_cast<size_t>(handle)].data() + cell,
                locals + srcVal, cells * sizeof(int32_t));
}

//Task 8: the generic-body store through a T& formal — the body is
//template-shared, so the pair's kind is only known at runtime (the
//frame context's ordinal-th type argument). Scalar/string kinds take
//the OP_StoreRef cell write. A struct kind overwrites the pair's base
//record in place under the descriptor's own struct row — writes reach
//the caller's record, the by-slot-copy fork of D9 (a null base
//establishes one fresh record, handle written back into the pair).
//Identity kinds rebind the formal's slot alone (T&≡T): the staged pair
//is an offset-0 pair that reads as the plain record handle, so the raw
//8-byte copy IS the slot write.
void VmExecutor::OpStoreRefTypeArg(BytecodeReader& reader,
    uint8_t* locals) {
    const uint8_t ordinal = reader.ReadByte();
    const uint16_t dstByref = reader.ReadUint16();
    const uint16_t srcVal = reader.ReadUint16();
    const TypeArgDesc& arg = ContextTypeArgOf(ordinal);
    if (ScalarPrimIndexOfRtk(arg.resolvedKind) >= 0
        || arg.resolvedKind == RTK_String) {
        StoreRefCells(arg.resolvedKind, dstByref, srcVal, locals);
        return;
    }
    if (arg.resolvedKind == RTK_Struct) {
        int32_t pair[2];
        std::memcpy(pair, locals + dstByref, sizeof(pair));
        int32_t srcHandle;
        std::memcpy(&srcHandle, locals + srcVal, sizeof(srcHandle));
        pair[0] = CopyStructInPlace(pair[0], srcHandle,
            static_cast<uint16_t>(arg.rowRef));
        std::memcpy(locals + dstByref, pair, sizeof(pair));
        return;
    }
    std::memcpy(locals + dstByref, locals + srcVal, kFrameSlotBytes);
}

//Task 8: the generic-body read through a T& formal — the body is
//template-shared, so the pair's kind is only known at runtime (the
//frame context's ordinal-th type argument). Scalar/string kinds
//dereference like OP_LoadRef (the pair names a promoted-box payload or
//field cell). Struct/identity kinds copy the pair raw: an offset-0 pair
//reads as the plain record handle every value consumer already reads
//per D9, so the raw 8-byte copy IS the value read.
void VmExecutor::OpLoadRefTypeArg(BytecodeReader& reader, uint8_t* locals) {
    const uint8_t ordinal = reader.ReadByte();
    const uint16_t dst = reader.ReadUint16();
    const uint16_t src = reader.ReadUint16();
    const TypeArgDesc& arg = ContextTypeArgOf(ordinal);
    if (ScalarPrimIndexOfRtk(arg.resolvedKind) >= 0
        || arg.resolvedKind == RTK_String) {
        LoadRefCells(arg.resolvedKind, dst, src, locals);
        return;
    }
    std::memcpy(locals + dst, locals + src, kFrameSlotBytes);
}

} // namespace nlang
