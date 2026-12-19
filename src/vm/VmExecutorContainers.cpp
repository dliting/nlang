/*---
    VmExecutorContainers.cpp — List/Dict 句柄与元素查找辅助
    从 VmExecutor.cpp 抽取（2026-09-26 可维护性重构，零行为变化）。
---*/
#include "VmExecutor.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <cstring>
#include <cstdio>
#include <exception>
#include <functional>

namespace nlang {

//Stub implementations — will be filled in Step 7.

int32_t VmExecutor::AllocByteStreamHandle() {
    if (!m_byteStreamFreeList.empty()) {
        int32_t h = m_byteStreamFreeList.back();
        m_byteStreamFreeList.pop_back();
        m_byteStreams[static_cast<size_t>(h) - 1] = std::make_unique<ByteStreamState>();
        return h;
    }
    int32_t h = static_cast<int32_t>(m_byteStreams.size()) + 1;
    m_byteStreams.push_back(std::make_unique<ByteStreamState>());
    return h;
}

int32_t VmExecutor::AllocFileStreamHandle() {
    if (!m_fileStreamFreeList.empty()) {
        int32_t h = m_fileStreamFreeList.back();
        m_fileStreamFreeList.pop_back();
        m_fileStreams[static_cast<size_t>(h) - 1] = std::make_unique<FileStreamState>();
        return h;
    }
    int32_t h = static_cast<int32_t>(m_fileStreams.size()) + 1;
    m_fileStreams.push_back(std::make_unique<FileStreamState>());
    return h;
}

//Phase 8e-3: allocate a handle from the List<T> side table.
//Handles are 1-based; __handle==0 means null (uninitialized).
//K8: read-side snapshots for formatting faces — one Container-domain
//critical section each; callers format the copy without holding the
//guard (a user toString override may re-enter any domain).
std::vector<int32_t> VmExecutor::SnapshotListElements(
    int32_t handle) const {
    DomainGuard g(m_domainLocks, DomainId::Container);
    return m_listStore[static_cast<size_t>(handle) - 1].elements;
}

std::vector<std::pair<int32_t, int32_t>>
VmExecutor::SnapshotDictEntries(int32_t handle) const {
    DomainGuard g(m_domainLocks, DomainId::Container);
    return m_dictStore[static_cast<size_t>(handle) - 1].entries;
}

//K8: the allocators own the Container-domain guard — the side tables
//are plain vectors, so free-list pops and growth must be serialized
//against element writes. Reentrant for callers already inside the
//domain (intrinsic arms); the host bridge reaches here unguarded.
int32_t VmExecutor::AllocListHandle() {
    DomainGuard g(m_domainLocks, DomainId::Container);
    if (!m_listFreeList.empty()) {
        int32_t h = m_listFreeList.back();
        m_listFreeList.pop_back();
        m_listStore[h - 1] = ListSlot{};
        return h;
    }
    int32_t h = static_cast<int32_t>(m_listStore.size()) + 1;
    m_listStore.emplace_back();
    return h;
}

//Phase 8e-4: Dict<K,V> helpers — mirror List's shape.
int32_t VmExecutor::AllocDictHandle() {
    DomainGuard g(m_domainLocks, DomainId::Container);
    if (!m_dictFreeList.empty()) {
        int32_t h = m_dictFreeList.back();
        m_dictFreeList.pop_back();
        m_dictStore[h - 1] = DictSlot{};
        return h;
    }
    int32_t h = static_cast<int32_t>(m_dictStore.size()) + 1;
    m_dictStore.emplace_back();
    return h;
}

int32_t VmExecutor::ReadDictHandle(uint16_t callParamBase, uint8_t* locals,
    const char* methodName)
{
    int32_t thisHeapIdx;
    std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
    if (thisHeapIdx <= 0)
        throw std::runtime_error(
            std::string("NLang VM: Dict ") + methodName + " on null instance");
    if (static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
        throw std::runtime_error(
            std::string("NLang VM: Dict ") + methodName + " on stale reference");
    int32_t handle = m_structHeap[static_cast<size_t>(thisHeapIdx)]
        [kListHandleFieldOffset];
    if (handle <= 0)
        throw std::runtime_error(
            std::string("NLang VM: Dict ") + methodName +
            " on uninitialized instance");
    return handle;
}

bool VmExecutor::DictKeysEqual(int32_t k1, int32_t k2) const {
    //Identity fast path (also handles k1==k2==0/null).
    if (k1 == k2) return true;
    if (k1 <= 0 || k2 <= 0) return false;
    if (static_cast<size_t>(k1) >= m_slotKinds.size()
        || static_cast<size_t>(k2) >= m_slotKinds.size())
        return false;
    //Kind must match.
    if (m_slotKinds[k1] != m_slotKinds[k2]) return false;
    auto kind = m_slotKinds[k1];
    if (kind != RTK_Boxed && kind != RTK_Class && kind != RTK_Struct
        && kind != RTK_Func)
        return false;
    if (kind == RTK_Class)
        return k1 == k2;  //identity (k1!=k2 already checked above → false)
    //v0.13.0 D1: struct keys carry value semantics (every boundary deep
    //copies), so identity could never match — compare by field value.
    if (kind == RTK_Struct)
        return StructValuesEqual(k1, k2);
    //v0.13.0 D4: func keys compare by the handle-content triple —
    //OpMakeFunc never interns, so two references to one function are
    //distinct records with one identity.
    if (kind == RTK_Func)
        return FuncRecordValuesEqual(k1, k2);
    //RTK_Boxed: the shared full-payload comparator (0.7.5: 8-byte rows
    //carry a hi cell a lo-only compare silently dropped).
    return BoxedValuesEqual(k1, k2);
}

bool VmExecutor::BoxedValuesEqual(int32_t a, int32_t b) const
{
    if (a <= 0 || b <= 0
        || static_cast<size_t>(a) >= m_structHeap.size()
        || static_cast<size_t>(b) >= m_structHeap.size())
        return false;
    const auto& recA = m_structHeap[static_cast<size_t>(a)];
    const auto& recB = m_structHeap[static_cast<size_t>(b)];
    if (recA[0] != recB[0])
        return false;
    if (recA[0] == RTK_String) {
        //Value cells are string-object handles. This method is const (a
        //GC/dict helper, never an execution path), so content comparison
        //goes through the non-mutating StrValCopy; invalid handles read "".
        return StrValCopy(recA[kBoxedValueSlot])
            == StrValCopy(recB[kBoxedValueSlot]);
    }
    //0.13.15 (Task 12): a boxed struct — same struct type, then the two
    //payload records compare field by field (AllocBoxedStruct's layout:
    //cell 1 the structIdx, cell 2 the independent copy's handle).
    if (recA[0] == RTK_Struct) {
        return recA[kBoxedValueSlot] == recB[kBoxedValueSlot]
            && StructValuesEqual(recA[kBoxedValueSlot + 1],
                                 recB[kBoxedValueSlot + 1]);
    }
    int row = ScalarPrimIndexOfRtk(static_cast<uint8_t>(recA[0]));
    if (row < 0)
        return false;
    if (recA[kBoxedValueSlot] != recB[kBoxedValueSlot])
        return false;
    //8-byte rows (long/ulong) must compare the hi cell too; narrower
    //rows keep the value-extension convention in the lo cell alone.
    return kScalarPrims[row].slotWidth < 8
        || recA[kBoxedValueSlot + 1] == recB[kBoxedValueSlot + 1];
}

//Struct equality walk — cell-granularity, no record-level lock (see the
//m_slotKinds block in VmExecutor.h). The self-recursion on struct-typed
//fields stays on this same function.
bool VmExecutor::StructValuesEqual(int32_t a, int32_t b) const
{
    //Identity fast path; 0 is the null sentinel and equals only itself.
    if (a == b) return true;
    if (a <= 0 || b <= 0
        || static_cast<size_t>(a) >= m_structHeap.size()
        || static_cast<size_t>(b) >= m_structHeap.size())
        return false;
    if (m_slotKinds[static_cast<size_t>(a)] != RTK_Struct
        || m_slotKinds[static_cast<size_t>(b)] != RTK_Struct)
        return false;
    //Different struct types are different values.
    const uint16_t typeIdx = m_slotStructIdx[static_cast<size_t>(a)];
    if (typeIdx != m_slotStructIdx[static_cast<size_t>(b)]
        || typeIdx >= m_currModule->structs.size())
        return false;
    const auto& cs = m_currModule->structs[typeIdx];
    const auto& recA = m_structHeap[static_cast<size_t>(a)];
    const auto& recB = m_structHeap[static_cast<size_t>(b)];
    //Each field lives at its row-table offset (v0.13.21 Task 2). The
    //walk mirrors DeepCopyStruct's member rule — its recursion arm here
    //recurses, its verbatim-copy arms compare handles.
    for (uint16_t i = 0; i < cs.fieldCount; ++i) {
        const uint8_t kind = cs.fieldTypeKinds[i];
        const int32_t cell =
            static_cast<int32_t>(cs.fieldCellOffsets[i]);
        if (kind == RTK_Struct && cs.fieldStructIndices[i] != 0xFFFF) {
            if (!StructValuesEqual(recA[cell], recB[cell]))
                return false;
        } else if (kind == RTK_String) {
            if (StrValCopy(recA[cell]) != StrValCopy(recB[cell]))
                return false;
        } else if (int row = ScalarPrimIndexOfRtk(kind); row >= 0) {
            //Narrow kinds keep the value-extension convention in the lo
            //cell; 8-byte rows carry a hi cell (BoxedValuesEqual rule).
            if (recA[cell] != recB[cell]) return false;
            if (kScalarPrims[row].slotWidth >= 8
                && recA[cell + 1] != recB[cell + 1]) return false;
        } else {
            //Reference-shaped fields (class/array/interface/func): the
            //copy path stores the handle verbatim, so equality is the
            //handle — the dual of the shallow-copy arm.
            if (recA[cell] != recB[cell]) return false;
        }
    }
    return true;
}

bool VmExecutor::FuncRecordValuesEqual(int32_t a, int32_t b) const
{
    if (a <= 0 || b <= 0
        || static_cast<size_t>(a) >= m_structHeap.size()
        || static_cast<size_t>(b) >= m_structHeap.size())
        return false;
    //The record is {target, receiver, form, descIdx} in cells 0..3
    //(OpMakeFunc and the bound/virtual creates); OpFuncEquality
    //compares exactly these four cells — v2.23 adds the descriptor
    //row, so two instantiations of one generic never compare equal.
    const auto& recA = m_structHeap[static_cast<size_t>(a)];
    const auto& recB = m_structHeap[static_cast<size_t>(b)];
    return recA[0] == recB[0] && recA[1] == recB[1] && recA[2] == recB[2]
        && recA[3] == recB[3];
}

namespace {
//The payload hash of a scalar at the row's registry width — narrow rows
//hash the value-extended lo cell alone, 8-byte rows the combined pair
//(the BoxedValuesEqual cell discipline; float hashes its value bits).
//Free function on plain cells — both hash walks below feed it.
int32_t HashScalarPayload(int32_t lo, int32_t hi, size_t slotWidth) {
    if (slotWidth < 8)
        return static_cast<int32_t>(std::hash<int32_t>{}(lo));
    const uint64_t bits = static_cast<uint32_t>(lo)
        | (static_cast<uint64_t>(static_cast<uint32_t>(hi)) << 32);
    return static_cast<int32_t>(std::hash<uint64_t>{}(bits));
}
} //namespace

//v0.13.15 (Task 12): the hash twin of BoxedValuesEqual — one RTK_Boxed
//record's value hash, arm for arm: strings by content through the same
//std::hash the String face's getHashCode uses (a boxed "xy" and the
//plain "xy" hash alike), scalars by payload at the row's width, structs
//through the recursive field walk. An unknown tag falls back to the
//identity hash — the caller's contract stays intact, never a crash.
int32_t VmExecutor::BoxedValueHashCode(int32_t a) const
{
    if (a <= 0 || static_cast<size_t>(a) >= m_structHeap.size())
        return 0;
    const auto& rec = m_structHeap[static_cast<size_t>(a)];
    if (rec[0] == RTK_String)
        return static_cast<int32_t>(std::hash<std::string>{}(
            StrValCopy(rec[kBoxedValueSlot])));
    if (rec[0] == RTK_Struct)
        return StructValueHashCode(static_cast<uint16_t>(
                                       rec[kBoxedValueSlot]),
                                   rec[kBoxedValueSlot + 1]);
    const int row = ScalarPrimIndexOfRtk(static_cast<uint8_t>(rec[0]));
    if (row < 0)
        return a;
    return HashScalarPayload(rec[kBoxedValueSlot],
                             rec[kBoxedValueSlot + 1],
                             kScalarPrims[row].slotWidth);
}

//v0.13.15 (Task 12): the hash twin of StructValuesEqual — the same
//field walk (nested structs recurse, strings hash content, scalars hash
//payload at the row's width, reference-shaped fields hash the handle
//that is both what the copy path stores and what equality compares).
//Java-style rolling combine: deterministic and order-sensitive; the
//struct index seeds the walk, free to include since different struct
//types are never equal.
int32_t VmExecutor::StructValueHashCode(uint16_t typeIdx,
                                        int32_t recordIdx) const
{
    if (!m_currModule
        || typeIdx >= m_currModule->structs.size()
        || recordIdx <= 0
        || static_cast<size_t>(recordIdx) >= m_structHeap.size())
        return 0;
    const CompiledStruct& cs = m_currModule->structs[typeIdx];
    const auto& rec = m_structHeap[static_cast<size_t>(recordIdx)];
    int32_t hash = static_cast<int32_t>(typeIdx);
    for (uint16_t i = 0; i < cs.fieldCount; ++i) {
        const uint8_t kind = cs.fieldTypeKinds[i];
        //Same address source as StructValuesEqual — the row-table
        //offset (v0.13.21 Task 2); a hash/equality disagreement on
        //one field breaks Dict's contract.
        const int32_t cell =
            static_cast<int32_t>(cs.fieldCellOffsets[i]);
        int32_t fieldHash;
        if (kind == RTK_Struct && cs.fieldStructIndices[i] != 0xFFFF) {
            fieldHash = StructValueHashCode(cs.fieldStructIndices[i],
                                            rec[cell]);
        } else if (kind == RTK_String) {
            fieldHash = static_cast<int32_t>(
                std::hash<std::string>{}(StrValCopy(rec[cell])));
        } else if (int row = ScalarPrimIndexOfRtk(kind); row >= 0) {
            //v0.13.21 Task 2: a 1-cell quota means no hi cell exists in
            //the record — the high word passes 0 (HashScalarPayload
            //reads only slotWidth bytes; 0 hashes uniformly).
            fieldHash = HashScalarPayload(
                rec[cell],
                cs.fieldCellWidths[i] >= 2 ? rec[cell + 1] : 0,
                kScalarPrims[row].slotWidth);
        } else {
            //Reference-shaped fields (class/array/interface/func): the
            //handle — the dual of the comparator's verbatim arm.
            fieldHash = static_cast<int32_t>(
                std::hash<int32_t>{}(rec[cell]));
        }
        hash = hash * 31 + fieldHash;
    }
    return hash;
}

//Phase 8e-3 fix-up: read this.__handle from callParamBase[0] for a List
//intrinsic. Validates this-heap-idx, upper bound, and handle. Throws uniformly
//on null/stale/uninitialized; the previous "silently no-op for some methods"
//behavior was inconsistent (H1) and made bugs hard to spot.
int32_t VmExecutor::ReadListHandle(uint16_t callParamBase, uint8_t* locals,
    const char* methodName)
{
    int32_t thisHeapIdx;
    std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
    if (thisHeapIdx <= 0)
        throw std::runtime_error(
            std::string("NLang VM: List ") + methodName + " on null instance");
    if (static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
        throw std::runtime_error(
            std::string("NLang VM: List ") + methodName + " on stale reference");
    int32_t handle = m_structHeap[static_cast<size_t>(thisHeapIdx)]
        [kListHandleFieldOffset];
    if (handle <= 0)
        throw std::runtime_error(
            std::string("NLang VM: List ") + methodName +
            " on uninitialized instance");
    return handle;
}

//Shared matcher behind IndexOf/Contains (was ~25 verbatim-duplicated
//lines in each intrinsic). Decodes the probe value, then compares it
//against each stored element: boxed primitives through BoxedValuesEqual
//(strings by content, scalars by full payload — 0.7.5: 8-byte rows
//compare both cells), struct values through StructValuesEqual (v0.13.0
//D1: every boundary deep-copies, so identity never matched), func
//values through FuncRecordValuesEqual (v0.13.0 D4: references are not
//interned), and class/reference values by identity. Returns the
//matching index or -1.
int32_t VmExecutor::FindListElement(const ListSlot& list, int32_t value)
{
    bool primitiveT = (value > 0
        && static_cast<size_t>(value) < m_slotKinds.size()
        && m_slotKinds[value] == RTK_Boxed);
    bool structT = (value > 0
        && static_cast<size_t>(value) < m_slotKinds.size()
        && m_slotKinds[value] == RTK_Struct);
    bool funcT = (value > 0
        && static_cast<size_t>(value) < m_slotKinds.size()
        && m_slotKinds[value] == RTK_Func);
    for (size_t i = 0; i < list.elements.size(); ++i) {
        int32_t elem = list.elements[i];
        bool match = false;
        if (primitiveT) {
            if (elem > 0
                && static_cast<size_t>(elem) < m_slotKinds.size()
                && m_slotKinds[elem] == RTK_Boxed)
                match = BoxedValuesEqual(elem, value);
        } else if (structT) {
            match = (elem > 0
                && static_cast<size_t>(elem) < m_slotKinds.size()
                && m_slotKinds[elem] == RTK_Struct)
                && StructValuesEqual(elem, value);
        } else if (funcT) {
            match = (elem > 0
                && static_cast<size_t>(elem) < m_slotKinds.size()
                && m_slotKinds[elem] == RTK_Func)
                && FuncRecordValuesEqual(elem, value);
        } else {
            if (elem == value) match = true;
        }
        if (match) return static_cast<int32_t>(i);
    }
    return -1;
}

} // namespace nlang
