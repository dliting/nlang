/*---
VmExecutorNativeArray.cpp — the native array side of the host ABI:
getArrayView's pinned payload views (owning and view-record arms, ABI
v7/v10), the creating family newArray/newArrayShaped/newArrayView, and
the array-type-row lookup they share. Split from
VmExecutorNativeCallbacks.cpp at the source-size guard, zero behavior
change. Table wiring stays in InitNativeHost; the other callback
families stay in VmExecutorNativeCallbacks.cpp.
---*/
#include "VmExecutor.h"
#include "VmExecutorNativeHost.h"

#include <stdexcept>
#include <string>
#include <vector>

namespace nlang {

namespace {
//A native side holds NativeHost* equal to &vmNativeHost.c (the first
//member); restore the wrapper. Same file-local helper as the other
//native-side translation units.
VmNativeHost* Wrap(NativeHost* self) {
    return reinterpret_cast<VmNativeHost*>(self);
}

//The overlay tail's kinds (0.14.24 D1): the full streamable scalar
//universe — 12 scalar primitives plus string — so the same fix covers
//the cross-process stream reader (whose kind domain is exactly this,
//see VmExecutorSerArray.h), not only the six NEK creatable kinds
//(NativeHost.h, a strict subset). Ranks 1..kMaxArrayRank complete the
//space; the row space itself is the stream-side accept whitelist.
constexpr uint8_t kOverlayKinds[] = {
    RTK_Int32, RTK_Float, RTK_String,
    RTK_Byte, RTK_UByte, RTK_Short, RTK_UShort, RTK_UInt32,
    RTK_Long, RTK_ULong, RTK_Double, RTK_Bool, RTK_Char,
};
constexpr size_t kOverlayRowCount =
    sizeof(kOverlayKinds) / sizeof(kOverlayKinds[0])
    * static_cast<size_t>(kMaxArrayRank);
} // namespace

//Contract (NativeHost.h): the view's pointers are valid for the duration
//of this native call only. The GC is non-moving and the argument record
//is rooted (staged-argument address roots in the blocking protocol, the
//caller's frame in the non-blocking path), so the payload pointer cannot
//stale mid-call. Pointer math uses data()+offset throughout — &v[size]
//would be UB for zero-length records.

//View filling for NativeGetArrayView: row-major strides computed into
//the view's own inline storage (ABI v7) — every live view owns its
//strides; the v6 host scratch let a second view corrupt the first's.
//Dims and data point into the validated record header (contract: the
//pointers stay valid for the duration of the native call only). The
//record is VmExecutor's heap StructSlot (a vector of int32 cells),
//taken non-const because the view exposes its raw storage.
static void FillArrayView(NativeArrayView* out,
                          std::vector<int32_t>& record,
                          const CompiledArrayType& at,
                          size_t payloadBase, uint8_t residency,
                          uint8_t device) {
    //Stage-2 header: [2]=rank, [3]=elemCount, [4..]=dims, payload after
    //the padded header.
    const int32_t rank = record[2];
    const int64_t elemCount = record[3];
    int32_t stride = 1;
    for (int32_t d = rank - 1; d >= 0; --d)
    {
        out->stridesInline[d] = stride;
        stride *= record[4 + d];
    }
    out->rank = rank;
    out->dims = record.data() + 4;   //the dims run
    out->strides = out->stridesInline;
    out->elemCount = elemCount;
    out->elemKind = at.elemKind;
    out->elemCellBytes = static_cast<uint8_t>(
        ArrayElemCells(at.elemKind) * kHeapCellBytes);
    out->reserved[0] = residency;   //ABI v13: payload residency
    //ABI v16: the device id of a device payload; host payloads stay 0.
    out->reserved[1] = residency == 1 ? device : 0;
    out->offset = 0;   //owning array: data already points at element zero
    if (residency == 1) {
        //The device record's payload area is the descriptor: two int32
        //cells holding the 64-bit device pointer.
        void* devicePtr = nullptr;
        std::memcpy(&devicePtr, record.data() + payloadBase,
                    sizeof(devicePtr));
        out->data = devicePtr;
    } else {
        out->data = record.data() + payloadBase;   //payload base
    }
}

//ABI v10 view arm of getArrayView: fill from the VIEW record's own
//dims/strides/offset (owner-payload-space element units), with data
//pointing at the OWNING record's payload base — element (i0,..) lives
//at data + (offset + sum(ik*strides[k])) * elemCellBytes. The view's
//type row carries the element kind (creation validated it against the
//owner, and the rank may differ from the owner's — slicing reduces it).
static void FillViewArrayView(NativeArrayView* out,
                              std::vector<int32_t>& view,
                              std::vector<int32_t>& owner,
                              const CompiledArrayType& at,
                              size_t ownerPayloadBase, uint8_t residency,
                              uint8_t device) {
    const int32_t rank = view[2];
    for (int32_t d = 0; d < rank; ++d)
        out->stridesInline[d] =
            view[ArrayViewStridesBase(static_cast<uint8_t>(rank)) + d];
    out->rank = rank;
    out->dims = view.data() + 4;
    out->strides = out->stridesInline;
    out->elemCount = view[3];
    out->elemKind = at.elemKind;
    out->elemCellBytes = static_cast<uint8_t>(
        ArrayElemCells(at.elemKind) * kHeapCellBytes);
    out->reserved[0] = residency;   //ABI v13: owner payload residency
    //ABI v16: the owner's device id rides the view (a view never lives
    //on a device other than its owner's); host owners stay 0.
    out->reserved[1] = residency == 1 ? device : 0;
    out->offset = view[ArrayViewOffsetCell(static_cast<uint8_t>(rank))];
    if (residency == 1) {
        void* devicePtr = nullptr;
        std::memcpy(&devicePtr, owner.data() + ownerPayloadBase,
                    sizeof(devicePtr));
        out->data = devicePtr;
    } else {
        out->data = owner.data() + ownerPayloadBase;
    }
}

//ABI v10 view-record arm of NativeGetArrayView (declaration in
//VmExecutor.h): fill from the VIEW record's own recorded strides/offset,
//with data at the OWNING record's payload base. Corrupt-record checks
//are VM invariant breaks (runtime_error), like the owning arm's reads.
void VmExecutor::FillViewRecordArrayView(VmExecutor* e, int32_t handle,
                                         NativeArrayView* out) {
    auto& view = e->m_structHeap[static_cast<size_t>(handle)];
    const int32_t viewRank = view[2];
    if (viewRank < 1 || viewRank > kMaxArrayRank)
        throw std::runtime_error(
            "NLang VM: corrupt view record (rank)");
    const int32_t target = view[ArrayViewTargetCell(
        static_cast<uint8_t>(viewRank))];
    if (target <= 0
        || static_cast<size_t>(target) >= e->m_structHeap.size()
        || e->m_slotKinds[static_cast<size_t>(target)] != RTK_Array)
        throw std::runtime_error(
            "NLang VM: corrupt view record (target out of range)");
    auto& owner = e->m_structHeap[static_cast<size_t>(target)];
    const int32_t viewTypeIdx = view[1];
    if (viewTypeIdx < 0
        || static_cast<size_t>(viewTypeIdx)
            >= e->m_arrayTypeRows.size())
        e->RaiseNlangExceptionBase(
            "getArrayView: corrupt array type index");
    FillViewArrayView(out, view, owner,
        e->m_arrayTypeRows[static_cast<size_t>(viewTypeIdx)],
        ArrayPayloadBase(owner),
        e->m_arrResidency[static_cast<size_t>(target)],
        e->m_arrDevice[static_cast<size_t>(target)]);
}

int VmExecutor::NativeGetArrayView(NativeHost* self, int32_t handle,
                                   NativeArrayView* out) {
    VmExecutor* e = Wrap(self)->executor;
    GilEnsureGuard gil(*e);
    if (!out)
        e->RaiseNlangExceptionBase("getArrayView: null out view");
    //A dead handle (0, negative, or past the table) reads as null — the
    //live-language null array is handle 0; the rest is defensive.
    if (handle <= 0
        || static_cast<size_t>(handle) >= e->m_slotKinds.size()) {
        e->RaiseNlangException(e->m_nullPtrExcClassIdx,
            "getArrayView: array is null");
    }
    const uint8_t kind = e->m_slotKinds[static_cast<size_t>(handle)];
    if (kind != RTK_Array && kind != RTK_ArrayView) {
        e->RaiseNlangExceptionBase("getArrayView: value is not an array");
    }
    //ABI v10: a view handle fills from its own record (recorded
    //strides/offset) with data at the owning record's payload base.
    if (kind == RTK_ArrayView) {
        FillViewRecordArrayView(e, handle, out);
        return 1;
    }
    auto& record = e->m_structHeap[static_cast<size_t>(handle)];
    //Validate before reading any header cell: ArrayPayloadBase covers the
    //fixed header, the rank range, and the dims run in one place. The
    //row-space index is bounds-checked here too — a corrupt record[1]
    //must not index the row space (or the record) out of range.
    const size_t payloadBase = ArrayPayloadBase(record);
    const int32_t arrayTypeIdx = record[1];
    const auto& rows = e->m_arrayTypeRows;
    if (arrayTypeIdx < 0
        || static_cast<size_t>(arrayTypeIdx) >= rows.size())
        e->RaiseNlangExceptionBase("getArrayView: corrupt array type index");
    FillArrayView(out, record,
                  rows[static_cast<size_t>(arrayTypeIdx)], payloadBase,
                  e->m_arrResidency[static_cast<size_t>(handle)],
                  e->m_arrDevice[static_cast<size_t>(handle)]);
    return 1;
}

int32_t VmExecutor::NativeNewArray(NativeHost* self, uint8_t elemKind,
                                   int32_t length) {
    VmExecutor* e = Wrap(self)->executor;
    GilEnsureGuard gil(*e);
    //Native-creator gate: GIL first, then the gate (GIL-before-gate is
    //the global order; contract in VmExecutor.h). Creation + root push are
    //one span against a collection led by another carrier.
    NativeCreationGate creationGate(*e);
    //NEK values mirror the RTK scalar codes (NativeHost.h tie comment) —
    //accept exactly the six creatable kinds, reject the rest by name.
    if (elemKind != NEK_Int32 && elemKind != NEK_Int64
        && elemKind != NEK_Float32 && elemKind != NEK_Float64
        && elemKind != NEK_Byte && elemKind != NEK_UByte) {
        e->RaiseNlangExceptionBase(
            "newArray: element kind is not a creatable scalar");
    }
    //Length bounds (negative and cap) raise in AllocArrayOnHeap — the
    //choke point shared with the language's sized creation. Native
    //creating is rank-1 in stage 1; the single dim is the length.
    const uint16_t arrayTypeIdx = e->FindScalarArrayTypeIdx(elemKind, 1);
    const int32_t handle = e->AllocArrayOnHeap(arrayTypeIdx, 1, &length);
    //Root across the blocking section: the native holds this handle while
    //filling the payload, and other carriers may GC before it reaches ret.
    e->RootCreatedNativeHandle(handle);
    return handle;
}

int32_t VmExecutor::NativeNewArrayShaped(NativeHost* self, uint8_t elemKind,
                                         int32_t rank, const int32_t* dims) {
    VmExecutor* e = Wrap(self)->executor;
    GilEnsureGuard gil(*e);
    //Native-creator gate (GIL first; contract in VmExecutor.h).
    NativeCreationGate creationGate(*e);
    //Same six creatable kinds as newArray (rationale there).
    if (elemKind != NEK_Int32 && elemKind != NEK_Int64
        && elemKind != NEK_Float32 && elemKind != NEK_Float64
        && elemKind != NEK_Byte && elemKind != NEK_UByte) {
        e->RaiseNlangExceptionBase(
            "newArrayShaped: element kind is not a creatable scalar");
    }
    //The language cap is the ABI contract: a creation above kMaxArrayRank
    //could never be addressed from NLang code.
    if (rank < 1 || rank > kMaxArrayRank) {
        e->RaiseNlangExceptionBase("newArrayShaped: rank out of range");
    }
    //Per-dim bounds (negative, cap, product) raise in AllocArrayOnHeap —
    //the choke point shared with the language's sized creation.
    const uint16_t arrayTypeIdx = e->FindScalarArrayTypeIdx(elemKind,
        static_cast<uint8_t>(rank));
    const int32_t handle = e->AllocArrayOnHeap(arrayTypeIdx,
        static_cast<uint8_t>(rank), dims);
    //Root across the blocking section (same discipline as newArray).
    e->RootCreatedNativeHandle(handle);
    return handle;
}

//ABI v10 owner resolution for NativeNewArrayView (declaration in
//VmExecutor.h): depth-one peel to the owning record (the view-record
//invariant), then the owner's element kind picks the created rank's type
//row. Raises for a non-array owner and a non-scalar element kind; a
//corrupt view record is a VM invariant break (runtime_error).
uint16_t VmExecutor::ResolveViewOwnerType(VmExecutor* e, int32_t targetHandle,
                                          uint8_t rank) {
    int32_t ownerIdx = targetHandle;
    if (e->m_slotKinds[static_cast<size_t>(ownerIdx)] == RTK_ArrayView) {
        const int32_t viewRank =
            e->m_structHeap[static_cast<size_t>(ownerIdx)][2];
        ownerIdx = e->m_structHeap[static_cast<size_t>(ownerIdx)]
            [ArrayViewTargetCell(static_cast<uint8_t>(viewRank))];
        if (ownerIdx <= 0
            || static_cast<size_t>(ownerIdx) >= e->m_structHeap.size())
            throw std::runtime_error(
                "NLang VM: corrupt view record (target out of range)");
    }
    if (e->m_slotKinds[static_cast<size_t>(ownerIdx)] != RTK_Array)
        e->RaiseNlangException(e->m_oobExcClassIdx,
            "newArrayView: target is not an array");
    const int32_t ownerTypeIdx =
        e->m_structHeap[static_cast<size_t>(ownerIdx)][1];
    if (ownerTypeIdx < 0
        || static_cast<size_t>(ownerTypeIdx)
            >= e->m_arrayTypeRows.size())
        e->RaiseNlangExceptionBase(
            "newArrayView: corrupt array type index");
    const uint8_t elemKind =
        e->m_arrayTypeRows[static_cast<size_t>(ownerTypeIdx)]
            .elemKind;
    //The scalar-array type rows exist for the four creatable kinds; a
    //target of any other kind could never be addressed from NLang code.
    if (elemKind != NEK_Int32 && elemKind != NEK_Int64
        && elemKind != NEK_Float32 && elemKind != NEK_Float64) {
        e->RaiseNlangExceptionBase(
            "newArrayView: target element kind is not a scalar view kind");
    }
    return e->FindScalarArrayTypeIdx(elemKind, rank);
}

//ABI v10 (contract in NativeHost.h): create a view over an existing
//handle. The element kind comes from the TARGET (a view's type row must
//match its owner's), so the arrayTypes row derives after resolving the
//target family; every further check (rank, dims, type identity,
//coverage) raises inside AllocViewOnHeap's validation — the choke point
//the language's view creation shares.
int32_t VmExecutor::NativeNewArrayView(NativeHost* self,
    int32_t targetHandle, int32_t rank, const int32_t* dims,
    const int32_t* strides, int64_t offset) {
    VmExecutor* e = Wrap(self)->executor;
    GilEnsureGuard gil(*e);
    //Native-creator gate (GIL first; contract in VmExecutor.h).
    NativeCreationGate creationGate(*e);
    if (rank < 1 || rank > kMaxArrayRank)
        e->RaiseNlangExceptionBase("newArrayView: rank out of range");
    //The view record stores offset in an int32 cell (element units);
    //a 64-bit offset beyond that range could never be addressed.
    if (offset < INT32_MIN || offset > INT32_MAX)
        e->RaiseNlangException(e->m_oobExcClassIdx,
            "newArrayView: offset out of range");
    if (targetHandle <= 0
        || static_cast<size_t>(targetHandle) >= e->m_slotKinds.size())
        e->RaiseNlangException(e->m_nullPtrExcClassIdx,
            "newArrayView: target array is null");
    const uint16_t arrayTypeIdx = ResolveViewOwnerType(e, targetHandle,
        static_cast<uint8_t>(rank));
    const int32_t handle = e->AllocViewOnHeap(arrayTypeIdx,
        static_cast<uint8_t>(rank), dims, strides,
        static_cast<int32_t>(offset), targetHandle);
    //Root across the blocking section (same discipline as newArray).
    e->RootCreatedNativeHandle(handle);
    return handle;
}

uint16_t VmExecutor::FindScalarArrayTypeIdx(uint8_t elemRtk,
                                            uint8_t rank) const {
    return FindArrayTypeDef(elemRtk, 0xFFFF, rank);
}

//Build the VM-owned full row space (0.14.24 D1/D3b): module rows first
//so declared shapes keep their compile-time row indices (the as-cast
//identity depends on it), then the pre-registered overlay tail. Called
//at run bind, single-threaded; nothing writes the member afterwards.
void VmExecutor::BuildArrayRowSpace() {
    m_arrayTypeRows.clear();
    const auto& moduleRows = m_currModule->arrayTypes;
    //Row indices live in uint16 cells (record[1], m_slotStructIdx):
    //the module table must leave room for the tail.
    if (moduleRows.size() + kOverlayRowCount > 0xFFFF)
        throw std::runtime_error(
            "NLang VM: module array type table too large for the "
            "uint16 row-index space");
    m_arrayTypeRows.reserve(moduleRows.size() + kOverlayRowCount);
    m_arrayTypeRows.insert(m_arrayTypeRows.end(), moduleRows.begin(),
                           moduleRows.end());
    for (const uint8_t kind : kOverlayKinds) {
        for (uint8_t rank = 1; rank <= kMaxArrayRank; ++rank) {
            CompiledArrayType row;
            row.elemKind = kind;
            row.elemTypeIdx = 0xFFFF;
            row.rank = rank;
            m_arrayTypeRows.push_back(row);
        }
    }
}

//General row lookup by (elemKind, elemTypeIdx, rank) in the full
//row space — the scalar finder is the elemTypeIdx==0xFFFF case, struct
//rows carry their element type index. Module rows sit first and the
//table is deduped at compile/link time (NcuLinker's MergeArrayTypes),
//so the first exact match is today's index for every declared shape.
uint16_t VmExecutor::FindArrayTypeDef(uint8_t elemRtk, uint16_t elemTypeIdx,
                                      uint8_t rank) const {
    if (!m_currModule) {
        throw std::runtime_error(
            "NLang VM: no linked module for array-type lookup");
    }
    const auto& table = m_arrayTypeRows;
    for (size_t i = 0; i < table.size(); ++i) {
        //Rank filter: without it int[] and int[,] would collapse onto
        //one entry — native creation picks the entry matching its rank.
        if (table[i].elemKind == elemRtk
            && table[i].elemTypeIdx == elemTypeIdx
            && table[i].rank == rank) {
            return static_cast<uint16_t>(i);
        }
    }
    //The row space is the accept whitelist (0.14.24 D4): creation
    //entries gate their creatable kinds before getting here, so a miss
    //names a stream (or a hand-crafted stream) outside the declared
    //and pre-registered shapes — an unknown kind, or a struct element
    //type the reader never declared. The diagnostic text is unchanged.
    throw std::runtime_error(
        "NLang VM: no array type registered for elem kind "
        + std::to_string(static_cast<int>(elemRtk)) + " type idx "
        + std::to_string(static_cast<int>(elemTypeIdx)) + " rank "
        + std::to_string(static_cast<int>(rank)));
}

} // namespace nlang
