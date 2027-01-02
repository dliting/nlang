/*---
    IntrinsicsContainer.cpp — List/Dict intrinsic family (K8).
    Moved verbatim from ExecuteIntrinsic (VmExecutorIntrinsics.cpp):
    structural arms run under one Container-domain guard; the
    toString arms snapshot-and-release inside FormatList/FormatDict,
    so a user toString override re-enters any domain without
    ordering against a held guard.
---*/
#include "VmExecutor.h"
#include <nlang/runtime/StackDump.h>
#include <cstring>
#include <stdexcept>

namespace nlang {

//K8: DeferredNlangRaise moved to VmExecutor.h (shared with the Sync
//family) — same contract: thrown by structural arms inside the domain
//guard, converted at the section boundary.

//Container set() element stabilization (see VmExecutor.h). The boxed
//arm copies payload cells 1..2 verbatim: both boxes were allocated for
//the same declared element type (AllocBoxedValue's 3-cell layout —
//tag, payload low, payload high), so the copy is width-correct for
//narrow and wide payloads alike and the tag cell needs no rewrite.
bool VmExecutor::StabilizeContainerElement(int32_t oldHeapIdx,
    int32_t freshHeapIdx)
{
    if (oldHeapIdx <= 0)
        return false;
    const uint8_t kind
        = m_slotKinds[static_cast<size_t>(oldHeapIdx)];
    if (kind == RTK_Struct) {
        NLANG_ASSERT(freshHeapIdx > 0
            && "struct-typed store sources are established records");
        CopyStructInPlace(oldHeapIdx, freshHeapIdx,
            m_slotStructIdx[static_cast<size_t>(oldHeapIdx)]);
        return true;
    }
    if (kind == RTK_Boxed) {
        NLANG_ASSERT(freshHeapIdx > 0
            && m_slotKinds[static_cast<size_t>(freshHeapIdx)] == RTK_Boxed
            && "boxed store sources are established boxes");
        auto& oldRec = m_structHeap[static_cast<size_t>(oldHeapIdx)];
        const auto& freshRec
            = m_structHeap[static_cast<size_t>(freshHeapIdx)];
        NLANG_ASSERT(oldRec[0] == freshRec[0]
            && "boxed element stores keep one declared payload type");
        oldRec[1] = freshRec[1];
        //0.13.15 (Task 12): a boxed struct's cell 2 is the payload
        //record HANDLE — the stabilized element deep-copies it (design
        //D-G: the box owns an independent copy), never shares the
        //source's record. Scalar/string boxes carry value cells;
        //verbatim stays correct for them.
        if (oldRec[0] == RTK_Struct)
            oldRec[2] = DeepCopyStruct(freshRec[2],
                static_cast<uint16_t>(freshRec[1]));
        else
            oldRec[2] = freshRec[2];
        return true;
    }
    return false;
}

//Value-carrier isolation (see VmExecutor.h). Boxed payloads ride the
//AllocBoxedValue layout (tag, payload low, payload high) — rebuild the
//payload integer by the source tag's width. Strings share the string
//record (immutable); only the box is fresh.
int32_t VmExecutor::CloneValueCarrier(int32_t heapIdx)
{
    if (heapIdx <= 0)
        return heapIdx;
    const uint8_t kind = m_slotKinds[static_cast<size_t>(heapIdx)];
    if (kind == RTK_Boxed) {
        const auto& rec = m_structHeap[static_cast<size_t>(heapIdx)];
        const uint8_t tag = static_cast<uint8_t>(rec[0]);
        //0.13.15 (Task 12): a boxed struct clones as a deep copy of the
        //payload record wrapped in a fresh box (design D-G — the box
        //owns its copy); the scalar/string fallthrough below would
        //rebuild {tag, structIdx, 0} and lose the payload.
        if (tag == RTK_Struct) {
            const auto structIdx = static_cast<uint16_t>(rec[1]);
            return AllocBoxedStruct(structIdx,
                DeepCopyStruct(rec[2], structIdx));
        }
        const int prim = ScalarPrimIndexOfRtk(tag);
        int64_t val;
        if (prim >= 0 && kScalarPrims[prim].slotWidth == 8) {
            const uint64_t lo = static_cast<uint32_t>(rec[1]);
            const uint64_t hi = static_cast<uint32_t>(rec[2]);
            val = static_cast<int64_t>((hi << 32) | lo);
        } else {
            val = rec[1];
        }
        return AllocBoxedValue(tag, val);
    }
    if (kind == RTK_Struct) {
        return CopyStructInPlace(0, heapIdx,
            m_slotStructIdx[static_cast<size_t>(heapIdx)]);
    }
    return heapIdx;
}

bool VmExecutor::ExecuteIntrinsicContainer(uint16_t intrinsicId,
    uint16_t callParamBase, uint8_t* locals, uint8_t* pResult)
{
    //INTR_List_toString (Phase 9b-pre): format the list's elements as
    //"[e1, e2, ...]" via FormatList. Create a string object, write its
    //handle to pResult. Strings inside are quoted via QuoteString.
    if (intrinsicId == INTR_List_toString) {
        int32_t handle = ReadListHandle(callParamBase, locals, "toString");
        std::string s = FormatList(handle, 0);
        int32_t strHandle = CreateNewString(std::move(s));
        std::memcpy(pResult, &strHandle, sizeof(strHandle));
        return true;
    }
    //INTR_Dict_toString (Phase 9b-pre): format the dict's entries as
    //"{k1: v1, k2: v2, ...}" via FormatDict.
    if (intrinsicId == INTR_Dict_toString) {
        int32_t handle = ReadDictHandle(callParamBase, locals, "toString");
        std::string s = FormatDict(handle, 0);
        int32_t strHandle = CreateNewString(std::move(s));
        std::memcpy(pResult, &strHandle, sizeof(strHandle));
        return true;
    }


    DeferredNlangRaise deferred;
    {
        DomainGuard g(m_domainLocks, DomainId::Container);
        try {
            return ExecuteIntrinsicContainerStructural(
                intrinsicId, callParamBase, locals, pResult);
        } catch (DeferredNlangRaise& r) {
            deferred = std::move(r);
        }
    }
    RaiseNlangException(deferred.classIdx, deferred.message);
}

//Everything below the toString arms: one contiguous Container-domain
//critical section (handle resolution, structure mutation, growth —
//AllocListHandle/AllocDictHandle grow the side-table vectors here;
//inner allocations/creations are forward acquisitions).
bool VmExecutor::ExecuteIntrinsicContainerStructural(uint16_t intrinsicId,
    uint16_t callParamBase, uint8_t* locals, uint8_t* pResult)
{
    //Phase 8e-3: List<T> built-in generic (erasure-style, 9 intrinsics).
    //All elements are heap idxs — boxed primitives or class refs. The same
    //CompiledClass "List" serves all instantiations. T-typed args are boxed
    //by VmBackend before OP_CallMethod; Get() returns boxed and is unboxed
    //by OP_Unbox after.

    //INTR_List_Ctor: allocate a ListSlot, store handle in __handle field.
    if (intrinsicId == INTR_List_Ctor) {
        int32_t thisHeapIdx;
        std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
        if (thisHeapIdx <= 0)
            throw std::runtime_error("NLang VM: List ctor on null instance");
        if (static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
            throw std::runtime_error("NLang VM: List ctor on stale reference");
        int32_t handle = AllocListHandle();
        //__handle is field slot kListHandleFieldOffset (slot 0 = classIdx)
        m_structHeap[static_cast<size_t>(thisHeapIdx)]
            [kListHandleFieldOffset] = handle;
        return true;
    }
    //INTR_List_Add: push element to list.
    if (intrinsicId == INTR_List_Add) {
        int32_t value;
        std::memcpy(&value, locals + callParamBase + kFrameSlotBytes, sizeof(value));
        int32_t handle = ReadListHandle(callParamBase, locals, "add");
        m_listStore[handle - 1].elements.push_back(value);
        return true;
    }
    //INTR_List_Get: return element at index.
    if (intrinsicId == INTR_List_Get) {
        int32_t idx;
        std::memcpy(&idx, locals + callParamBase + kFrameSlotBytes, sizeof(idx));
        int32_t handle = ReadListHandle(callParamBase, locals, "get");
        auto& lst = m_listStore[handle - 1];
        //v0.14.22 D-4: sugar and functional spelling share one
        //intrinsic and one wrapped domain (spec forbids the fork).
        //The int64 result is gated whole; in-range it fits size_t.
        const int64_t pos = WrapSubscriptIndex(
            idx, static_cast<int64_t>(lst.elements.size()));
        if (pos < 0 || static_cast<size_t>(pos) >= lst.elements.size())
            throw DeferredNlangRaise{m_oobExcClassIdx,
                                     "NLang VM: List index out of bounds"};
        int32_t val = lst.elements[static_cast<size_t>(pos)];
        std::memcpy(pResult, &val, sizeof(val));
        return true;
    }
    //INTR_List_Set: replace element at index.
    if (intrinsicId == INTR_List_Set) {
        int32_t idx, value;
        std::memcpy(&idx, locals + callParamBase + kFrameSlotBytes, sizeof(idx));
        std::memcpy(&value, locals + callParamBase + 2 * kFrameSlotBytes, sizeof(value));
        int32_t handle = ReadListHandle(callParamBase, locals, "set");
        auto& lst = m_listStore[handle - 1];
        //v0.14.22 D-4: the write arm shares the read arm's wrapped
        //domain (one contract, no sugar/functional fork).
        const int64_t pos = WrapSubscriptIndex(
            idx, static_cast<int64_t>(lst.elements.size()));
        if (pos < 0 || static_cast<size_t>(pos) >= lst.elements.size())
            throw DeferredNlangRaise{m_oobExcClassIdx,
                                     "NLang VM: List index out of bounds"};
        idx = static_cast<int32_t>(pos);
        //Record stabilization (v0.13.9 phase ②; Task 6 completes the
        //boxed arm): the element's existing record is written in place —
        //struct elements deep-copy, boxed scalar/string elements take
        //the fresh box's payload cells — so record identity never
        //changes and references taken before the set stay live. The
        //emit side suppressed the staging copy for this slot; the old
        //handle is only knowable here, at runtime. Cell-granularity —
        //no record-level lock (VmExecutor.h m_slotKinds block).
        int32_t old = lst.elements[idx];
        if (StabilizeContainerElement(old, value))
            return true;
        lst.elements[idx] = value;
        return true;
    }
    //INTR_List_Length: return elements.size().
    if (intrinsicId == INTR_List_Length) {
        int32_t handle = ReadListHandle(callParamBase, locals, "length");
        int32_t len = static_cast<int32_t>(m_listStore[handle - 1].elements.size());
        std::memcpy(pResult, &len, sizeof(len));
        return true;
    }
    //INTR_List_RemoveAt: erase element at index.
    if (intrinsicId == INTR_List_RemoveAt) {
        int32_t idx;
        std::memcpy(&idx, locals + callParamBase + kFrameSlotBytes, sizeof(idx));
        int32_t handle = ReadListHandle(callParamBase, locals, "removeAt");
        auto& lst = m_listStore[handle - 1];
        if (idx < 0 || static_cast<size_t>(idx) >= lst.elements.size())
            throw DeferredNlangRaise{m_oobExcClassIdx,
                                     "NLang VM: List index out of bounds"};
        lst.elements.erase(lst.elements.begin() + idx);
        return true;
    }
    //INTR_List_IndexOf: linear search; return position or -1.
    //C2 fix: for primitive-T lists, OP_Box wraps `value` before this call,
    //so `value` is a heap idx into a RTK_Boxed slot. Compare slot[1] (value
    //bits). For class-T lists, `value` is the heap idx directly. Decide by
    //peeking at m_slotKinds of the first element (or of `value` itself when
    //the list is empty — caller-side OP_Box still allocated a slot we can
    //inspect).
    if (intrinsicId == INTR_List_IndexOf) {
        int32_t value;
        std::memcpy(&value, locals + callParamBase + kFrameSlotBytes, sizeof(value));
        int32_t handle = ReadListHandle(callParamBase, locals, "indexOf");
        int32_t result = FindListElement(m_listStore[handle - 1], value);
        std::memcpy(pResult, &result, sizeof(result));
        return true;
    }
    //INTR_List_Contains: return 1 if found, 0 otherwise. Same primitive-vs-
    //class branching as IndexOf (C2 fix); matching lives in FindListElement.
    if (intrinsicId == INTR_List_Contains) {
        int32_t value;
        std::memcpy(&value, locals + callParamBase + kFrameSlotBytes, sizeof(value));
        int32_t handle = ReadListHandle(callParamBase, locals, "contains");
        int32_t result =
            (FindListElement(m_listStore[handle - 1], value) >= 0) ? 1 : 0;
        std::memcpy(pResult, &result, sizeof(result));
        return true;
    }
    //INTR_List_Clear: remove all elements.
    if (intrinsicId == INTR_List_Clear) {
        int32_t handle = ReadListHandle(callParamBase, locals, "clear");
        m_listStore[handle - 1].elements.clear();
        return true;
    }
    //INTR_List_Copy (v0.12.4 D9): shallow copy — allocate a fresh List
    //object + side slot (the Dict_Keys allocation shape), then copy the
    //element vector. Class elements ride along shared (nested objects);
    //boxed carriers and struct records are cloned per element
    //(CloneValueCarrier) — in-place stores through the copy must not
    //write through to the source (D5 copy-on-read seal).
    if (intrinsicId == INTR_List_Copy) {
        int32_t srcHandle = ReadListHandle(callParamBase, locals, "copy");
        if (m_listClassIdx < 0)
            throw std::runtime_error("NLang VM: List class not registered");
        int32_t listHeapIdx = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        int32_t listHandle  = AllocListHandle();
        m_structHeap[static_cast<size_t>(listHeapIdx)]
            [kListHandleFieldOffset] = listHandle;
        auto& src = m_listStore[srcHandle - 1].elements;
        auto& dst = m_listStore[listHandle - 1].elements;
        dst.reserve(src.size());
        for (int32_t elem : src)
            dst.push_back(CloneValueCarrier(elem));
        std::memcpy(pResult, &listHeapIdx, sizeof(listHeapIdx));
        NoteGcPressure();
        return true;
    }

    //Phase 8e-4: Dict<K,V> built-in generic (erasure-style, 7 intrinsics).
    //Keys and values are uniformly heap idxs (boxed primitives via OP_Box at
    //the call site, or class refs directly). Linear-scan lookup with kind-
    //aware equality via DictKeysEqual.

    //INTR_Dict_Ctor: allocate DictSlot, store handle.
    if (intrinsicId == INTR_Dict_Ctor) {
        int32_t thisHeapIdx;
        std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
        if (thisHeapIdx <= 0)
            throw std::runtime_error("NLang VM: Dict ctor on null instance");
        if (static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
            throw std::runtime_error("NLang VM: Dict ctor on stale reference");
        int32_t handle = AllocDictHandle();
        m_structHeap[static_cast<size_t>(thisHeapIdx)]
            [kListHandleFieldOffset] = handle;
        return true;
    }
    //INTR_Dict_Set: insert-or-replace (linear scan).
    if (intrinsicId == INTR_Dict_Set) {
        int32_t k, v;
        std::memcpy(&k, locals + callParamBase + kFrameSlotBytes, sizeof(k));
        std::memcpy(&v, locals + callParamBase + 2 * kFrameSlotBytes, sizeof(v));
        int32_t handle = ReadDictHandle(callParamBase, locals, "set");
        auto& entries = m_dictStore[handle - 1].entries;
        for (auto& kv : entries) {
            if (DictKeysEqual(kv.first, k)) {
                //Record stabilization replace arm (v0.13.9 phase ②):
                //the existing element record is written in place —
                //identity-preserving, zero allocation (mirrors
                //INTR_List_Set; see the arm's comment there).
                int32_t old = kv.second;
                if (StabilizeContainerElement(old, v))
                    return true;
                kv.second = v;
                return true;
            }
        }
        //Record stabilization new-key arm: no old record exists, so
        //key-absence — not the old-handle shape — is the discriminator
        //for struct values. CopyStructInPlace's establish fallback
        //(dst ≤ 0) allocates ONE fresh record and returns its handle;
        //the entry stores that handle, never v's raw identity.
        //The KEY side mirrors the value side: a struct key is an owned
        //deep copy, not an alias of the caller's record. Keys are
        //deep-compared (DictKeysEqual), so the copy is the only shape
        //consistent with the documented set-stores-a-copy contract —
        //and the sugar spelling d[k]=v stages the key raw
        //(PlanBoundaryBox boxes primitives only), so this chokepoint
        //is what makes both spellings agree. The copy lives at
        //establishment only: the replace arm above keeps its
        //zero-allocation in-place path and never rewrites the stored
        //key.
        if (k > 0 && m_slotKinds[static_cast<size_t>(k)] == RTK_Struct) {
            k = CopyStructInPlace(0, k,
                m_slotStructIdx[static_cast<size_t>(k)]);
        }
        if (v > 0 && m_slotKinds[static_cast<size_t>(v)] == RTK_Struct) {
            int32_t fresh = CopyStructInPlace(0, v,
                m_slotStructIdx[static_cast<size_t>(v)]);
            entries.push_back({k, fresh});
            return true;
        }
        entries.push_back({k, v});
        return true;
    }
    //INTR_Dict_Get: lookup; throw on missing key.
    if (intrinsicId == INTR_Dict_Get) {
        int32_t k;
        std::memcpy(&k, locals + callParamBase + kFrameSlotBytes, sizeof(k));
        int32_t handle = ReadDictHandle(callParamBase, locals, "get");
        auto& entries = m_dictStore[handle - 1].entries;
        for (auto& kv : entries) {
            if (DictKeysEqual(kv.first, k)) {
                std::memcpy(pResult, &kv.second, sizeof(kv.second));
                return true;
            }
        }
        throw DeferredNlangRaise{m_exceptionClassIdx,
                                 "NLang VM: Dict key not found"};
    }
    //INTR_Dict_GetOrDefault: lookup; on a missing key the caller's
    //default (third argument slot) is returned by value — nothing is
    //inserted and nothing is thrown, so the map stays untouched.
    if (intrinsicId == INTR_Dict_GetOrDefault) {
        int32_t k;
        std::memcpy(&k, locals + callParamBase + kFrameSlotBytes, sizeof(k));
        int32_t handle = ReadDictHandle(callParamBase, locals, "getOrDefault");
        auto& entries = m_dictStore[handle - 1].entries;
        for (auto& kv : entries) {
            if (DictKeysEqual(kv.first, k)) {
                std::memcpy(pResult, &kv.second, sizeof(kv.second));
                return true;
            }
        }
        int32_t fallback;
        std::memcpy(&fallback,
            locals + callParamBase + 2 * kFrameSlotBytes, sizeof(fallback));
        std::memcpy(pResult, &fallback, sizeof(fallback));
        return true;
    }
    //INTR_Dict_ContainsKey: 1 if found, 0 otherwise.
    if (intrinsicId == INTR_Dict_ContainsKey) {
        int32_t k;
        std::memcpy(&k, locals + callParamBase + kFrameSlotBytes, sizeof(k));
        int32_t handle = ReadDictHandle(callParamBase, locals, "containsKey");
        auto& entries = m_dictStore[handle - 1].entries;
        int32_t result = 0;
        for (auto& kv : entries) {
            if (DictKeysEqual(kv.first, k)) { result = 1; break; }
        }
        std::memcpy(pResult, &result, sizeof(result));
        return true;
    }
    //INTR_Dict_Remove: 1 if removed, 0 if not found.
    if (intrinsicId == INTR_Dict_Remove) {
        int32_t k;
        std::memcpy(&k, locals + callParamBase + kFrameSlotBytes, sizeof(k));
        int32_t handle = ReadDictHandle(callParamBase, locals, "remove");
        auto& entries = m_dictStore[handle - 1].entries;
        int32_t result = 0;
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            if (DictKeysEqual(it->first, k)) {
                entries.erase(it);
                result = 1;
                break;
            }
        }
        std::memcpy(pResult, &result, sizeof(result));
        return true;
    }
    //INTR_Dict_Clear: drop all entries.
    if (intrinsicId == INTR_Dict_Clear) {
        int32_t handle = ReadDictHandle(callParamBase, locals, "clear");
        m_dictStore[handle - 1].entries.clear();
        return true;
    }
    //INTR_Dict_Count: entry count.
    if (intrinsicId == INTR_Dict_Count) {
        int32_t handle = ReadDictHandle(callParamBase, locals, "length");
        int32_t n = static_cast<int32_t>(m_dictStore[handle - 1].entries.size());
        std::memcpy(pResult, &n, sizeof(n));
        return true;
    }
    //INTR_Dict_Keys (Phase 8e-5): allocate a fresh List<K> heap instance and
    //populate it with every dict entry's key (entries[i].first). The result
    //is a heap idx the caller treats as List<K>; element type K is known to
    //codegen (set when the resolver synthesized the List<K> return type), so
    //any subsequent Get(i) on the result will unbox correctly for primitive K.
    if (intrinsicId == INTR_Dict_Keys) {
        int32_t dictHandle = ReadDictHandle(callParamBase, locals, "keys");
        auto& src = m_dictStore[dictHandle - 1].entries;

        //Allocate the List<K> class instance on the heap + a fresh List handle.
        if (m_listClassIdx < 0)
            throw std::runtime_error("NLang VM: List class not registered");
        int32_t listHeapIdx = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        int32_t listHandle  = AllocListHandle();
        m_structHeap[static_cast<size_t>(listHeapIdx)]
            [kListHandleFieldOffset] = listHandle;

        //Populate elements from dict keys (cloned carriers: a store
        //through the keys list must not write the dict's own key
        //boxes — same isolation as the copy intrinsics).
        auto& dst = m_listStore[listHandle - 1].elements;
        dst.reserve(src.size());
        for (auto& kv : src)
            dst.push_back(CloneValueCarrier(kv.first));

        std::memcpy(pResult, &listHeapIdx, sizeof(listHeapIdx));
        NoteGcPressure();
        return true;
    }
    //INTR_Dict_Copy (v0.12.4 D9): shallow copy — the Dict twin of
    //INTR_List_Copy: fresh Dict object + side slot, entry vector
    //rebuilt with cloned carriers (keys and values; class entries ride
    //along shared).
    if (intrinsicId == INTR_Dict_Copy) {
        int32_t srcHandle = ReadDictHandle(callParamBase, locals, "copy");
        if (m_dictClassIdx < 0)
            throw std::runtime_error("NLang VM: Dict class not registered");
        int32_t dictHeapIdx = AllocClassOnHeap(
            static_cast<uint16_t>(m_dictClassIdx));
        int32_t dictHandle  = AllocDictHandle();
        m_structHeap[static_cast<size_t>(dictHeapIdx)]
            [kListHandleFieldOffset] = dictHandle;
        auto& src = m_dictStore[srcHandle - 1].entries;
        auto& dst = m_dictStore[dictHandle - 1].entries;
        dst.reserve(src.size());
        for (auto& kv : src)
            dst.push_back({CloneValueCarrier(kv.first),
                           CloneValueCarrier(kv.second)});
        std::memcpy(pResult, &dictHeapIdx, sizeof(dictHeapIdx));
        NoteGcPressure();
        return true;
    }

    return false;
}

} // namespace nlang
