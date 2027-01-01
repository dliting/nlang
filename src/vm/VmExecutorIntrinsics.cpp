/*---
    VmExecutorIntrinsics.cpp — 内建函数分派（ExecuteIntrinsic）与 native 桥
    从 VmExecutor.cpp 抽取（2026-09-26 可维护性重构，零行为变化）。
---*/
#include "VmExecutor.h"
#include "VmExecutorSer.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/StackDump.h>
#include <cstring>
#include <cstdio>

namespace nlang {

//K2 slice 4: the native-call bridge (registration, CallNative dispatch
//and the blocking-native protocol) lives in VmExecutorNativeHost.cpp
//with the rest of the native ABI surface. This file keeps the VM-side
//intrinsic dispatch.

void VmExecutor::ExecuteIntrinsic(uint16_t intrinsicId, uint16_t callParamBase,
    uint8_t* locals, uint8_t* pResult)
{
    //K8: no whole-dispatch guard — each family owns its domain lock
    //(Container/Stream in their TUs; string arms self-lock via creation
    //flatten); the thread/sync family still holds the store lock
    //wholly (see IntrinsicsThread.cpp) until the scheduler lock
    //restatement lands alongside its Sync domain.
    //ByteStream intrinsics (0-18): family delegation to
    //IntrinsicsByteStream.cpp (same shape as the string family below).
    if (ExecuteIntrinsicByteStream(intrinsicId, callParamBase, locals, pResult))
        return;

    //FileStream intrinsics (20-37): family delegation to
    //IntrinsicsFileStream.cpp.
    if (ExecuteIntrinsicFileStream(intrinsicId, callParamBase, locals, pResult))
        return;

    //K1 concurrency intrinsics (129-141): thread.* free calls and the
    //Mutex/Channel methods — family delegation to IntrinsicsThread.cpp
    //(same contract: false when the id is not ours).
    if (ExecuteIntrinsicThread(intrinsicId, callParamBase, locals, pResult))
        return;

    //Phase 8e-1: Object protocol intrinsics.
    //Object.Equals(this, other) → 0 or 1. Reference citizens (class
    //instances, arrays, funcs) keep identity on the heap idx; boxed
    //citizens compare by value (0.13.15 Task 12 — the s11 behavior
    //change: two 5-boxes now answer 1, BoxedValuesEqual's arms decide).
    //Object.GetHashCode(this) mirrors that split: identity hash for
    //reference kinds, value hash for boxes (the equals => hash contract).
    //Both handle null: two nulls are equal, null has hash 0.
    if (intrinsicId == INTR_Object_Equals) {
        int32_t thisHeapIdx, otherHeapIdx;
        std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
        std::memcpy(&otherHeapIdx, locals + callParamBase + kFrameSlotBytes,
                    sizeof(otherHeapIdx));
        int32_t result;
        if (thisHeapIdx == 0 && otherHeapIdx == 0)
            result = 1;  //two nulls are equal
        else if (thisHeapIdx == 0 || otherHeapIdx == 0)
            result = 0;  //one null, one non-null
        else if (thisHeapIdx == otherHeapIdx)
            result = 1;  //identity fast path, any citizen
        else if (static_cast<size_t>(thisHeapIdx) < m_slotKinds.size()
            && static_cast<size_t>(otherHeapIdx) < m_slotKinds.size()
            && m_slotKinds[static_cast<size_t>(thisHeapIdx)] == RTK_Boxed
            && m_slotKinds[static_cast<size_t>(otherHeapIdx)] == RTK_Boxed)
            result = BoxedValuesEqual(thisHeapIdx, otherHeapIdx) ? 1 : 0;
        else
            result = 0;  //reference citizens: distinct slots are unequal
        std::memcpy(pResult, &result, sizeof(result));
        return;
    }
    if (intrinsicId == INTR_Object_GetHashCode) {
        int32_t thisHeapIdx;
        std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
        int32_t result;
        if (thisHeapIdx <= 0)
            result = 0;
        else if (static_cast<size_t>(thisHeapIdx) < m_slotKinds.size()
            && m_slotKinds[static_cast<size_t>(thisHeapIdx)] == RTK_Boxed)
            result = BoxedValueHashCode(thisHeapIdx);
        else
            result = thisHeapIdx;  //reference kinds: identity-based hash
        std::memcpy(pResult, &result, sizeof(result));
        return;
    }

    //Phase 8e-1: String.Equals/GetHashCode migrated to
    //IntrinsicsString.cpp (ids unchanged); the Phase 11 Step 3 string
    //methods dispatch there too — see the family chain below.

    //Phase 8e-9b: Object.toString() default intrinsic.
    //Returns "TypeName@hex(heapIdx)" — Java-compat (lowercase, no padding).
    //Null receiver throws NPE. The hex uses heap idx directly (not user
    //override of getHashCode) — documented divergence from Java.
    if (intrinsicId == INTR_Object_toString) {
        int32_t thisHeapIdx;
        std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
        if (thisHeapIdx <= 0)
            RaiseNlangException(m_nullPtrExcClassIdx,
                                "NLang VM: NullPointerException");
        if (static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
            throw std::runtime_error("NLang VM: toString on invalid heap idx");
        //Boxed receiver: the payload IS the value — format it like the
        //matching primitive-to-string conversion (a boxed string's
        //toString shares the payload handle: string objects are
        //immutable, and boxing only ever takes the handle out of a live
        //string slot, so the payload handle is live by construction).
        if (m_slotKinds[static_cast<size_t>(thisHeapIdx)] == RTK_Boxed) {
            const auto& rec = m_structHeap[static_cast<size_t>(thisHeapIdx)];
            int32_t handle;
            if (rec[0] == RTK_String) {
                NLANG_ASSERT(IsLiveStringHandle(rec[1]));
                handle = rec[1];
            } else if (ScalarPrimIndexOfRtk(
                           static_cast<uint8_t>(rec[0])) >= 0) {
                //0.7.5: the full scalar family (narrow rows, uint,
                //long/ulong) renders through the canonical registry
                //renderer — records are {tag, lo, hi}.
                handle = CreateNewString(FormatScalarValue(
                    static_cast<uint8_t>(rec[0]), rec[1], rec[2]));
            } else if (rec[0] == RTK_Struct) {
                //0.13.15 (Task 12): a boxed struct renders its payload
                //record — LeafName{field=value, ...} with nested
                //recursion (records are {tag, structIdx, payload}).
                handle = CreateNewString(RenderStructValue(rec[2], 0));
            } else {
                throw std::runtime_error(
                    "NLang VM: toString on unsupported boxed type tag");
            }
            std::memcpy(pResult, &handle, sizeof(handle));
            return;
        }
        //0.13.15 (Task 12): a func value in an Object slot renders its
        //identity — the same string a direct func-to-string conversion
        //gives (the class fallthrough below would misread the record's
        //target cell as a class index).
        if (m_slotKinds[static_cast<size_t>(thisHeapIdx)] == RTK_Func) {
            const int32_t handle =
                CreateNewString(FormatFuncHandle(thisHeapIdx));
            std::memcpy(pResult, &handle, sizeof(handle));
            return;
        }
        int32_t classIdx = m_structHeap[static_cast<size_t>(thisHeapIdx)][0];
        if (classIdx < 0
            || static_cast<size_t>(classIdx) >= m_currModule->classes.size())
            throw std::runtime_error("NLang VM: toString on invalid class idx");
        const std::string& className =
            m_currModule->classes[static_cast<size_t>(classIdx)].name;
        char buf[64];
        //%x yields lowercase no-padding (Java Integer.toHexString-compatible).
        //Leaf name: the table key is package-qualified linkage identity;
        //toString names the class as source wrote it (Java style).
        std::snprintf(buf, sizeof(buf), "%s@%x",
                      LeafNameOfKey(className).c_str(),
                      static_cast<unsigned>(thisHeapIdx));
        int32_t handle = CreateNewString(buf);
        std::memcpy(pResult, &handle, sizeof(handle));
        return;
    }

    //v0.12.7 Task 5: Array.toString() — the face's virtual-dispatch arm
    //(an Object-receiver protocol call on an array receiver lands here
    //via the Array face row). Null raises NPE like the Object default;
    //the payload formats through the shared array formatter.
    if (intrinsicId == INTR_Array_toString) {
        int32_t thisHeapIdx;
        std::memcpy(&thisHeapIdx, locals + callParamBase,
                    sizeof(thisHeapIdx));
        if (thisHeapIdx <= 0)
            RaiseNlangException(m_nullPtrExcClassIdx,
                                "NLang VM: NullPointerException");
        int32_t handle = CreateArrayString(thisHeapIdx);
        std::memcpy(pResult, &handle, sizeof(handle));
        return;
    }

    //Phase 9d: Exception ctor intrinsic. Shared by every built-in
    //Exception subclass (INTR_Exception_Ctor, INTR_NullPointer..,
    //INTR_DivByZero.., INTR_IndexOutOfBounds.., INTR_Assertion..).
    //v0.12.4 D7 formals: (this, message, cause). Writes message idx to
    //cell[1], allocates an empty List<string> and stores its heap idx
    //in cell[3] (backtrace — field 1 under the uniform 2-cell stride),
    //and stores the cause idx (0 for null) in cell[5]. One-argument
    //calls arrive with the default null staged into the cause slot.
    //Direct writes (no held references) because AllocClassOnHeap may
    //reallocate m_structHeap mid-execution.
    if (intrinsicId == INTR_Throwable_Ctor
        || intrinsicId == INTR_Exception_Ctor
        || intrinsicId == INTR_NullPointerException_Ctor
        || intrinsicId == INTR_DivByZeroException_Ctor
        || intrinsicId == INTR_IndexOutOfBoundsException_Ctor
        || intrinsicId == INTR_AssertionException_Ctor
        || intrinsicId == INTR_IOException_Ctor
        || intrinsicId == INTR_InvalidCastException_Ctor
        || intrinsicId == INTR_InitializationException_Ctor
        || intrinsicId == INTR_ChannelClosedException_Ctor
        || intrinsicId == INTR_DomainException_Ctor) {
        int32_t thisHeapIdx;
        std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
        if (thisHeapIdx <= 0)
            throw std::runtime_error(
                "NLang VM: Exception ctor on null instance");
        if (static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
            throw std::runtime_error(
                "NLang VM: Exception ctor on stale reference");

        //Read message and cause formals (string/class heap handles;
        //cause is 0 when null).
        int32_t msgHandle;
        std::memcpy(&msgHandle, locals + callParamBase + kFrameSlotBytes,
                    sizeof(msgHandle));
        int32_t causeIdx;
        std::memcpy(&causeIdx, locals + callParamBase + 2 * kFrameSlotBytes,
                    sizeof(causeIdx));

        //cell[1] = message (string handle). Direct write — safe because
        //no allocation between read and write.
        m_structHeap[static_cast<size_t>(thisHeapIdx)][1] = msgHandle;

        //cell[5] = cause (class heap idx, 0 = null; field 2 under the
        //2-cell stride). Same direct-write reasoning.
        m_structHeap[static_cast<size_t>(thisHeapIdx)][5] = causeIdx;

        //cell[3] = backtrace. Allocate a List<string> and initialize it
        //to a real empty list — a side-table slot via AllocListHandle,
        //handle >= 1. User-thrown exceptions carry no raise-time frames
        //by design, but the field must be a usable empty List:
        //ReadListHandle rejects handle <= 0 as uninitialized. Mirrors
        //BuildNlangException (the VM-throw path). The allocation may
        //reallocate m_structHeap, so no references are held across it.
        int32_t listHeapIdx = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        if (listHeapIdx > 0) {
            int32_t listHandle = AllocListHandle();
            m_structHeap[static_cast<size_t>(listHeapIdx)][1] = listHandle;
            m_structHeap[static_cast<size_t>(thisHeapIdx)][3] = listHeapIdx;
        }
        //cell[7] = suppressed (v0.17.4): its own usable empty List.
        int32_t supHeapIdx = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        if (supHeapIdx > 0) {
            int32_t supHandle = AllocListHandle();
            m_structHeap[static_cast<size_t>(supHeapIdx)][1] = supHandle;
            m_structHeap[static_cast<size_t>(thisHeapIdx)][7] = supHeapIdx;
        }
        int32_t asyncHeap = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        if (asyncHeap > 0) {
            m_structHeap[static_cast<size_t>(asyncHeap)][1] = AllocListHandle();
            m_structHeap[static_cast<size_t>(thisHeapIdx)][9] = asyncHeap;
        }
        return;
    }

    //v0.17.4: ExceptionGroup ctor. Formals (this, message, exceptions,
    //cause); cell9 carries the inner List<Exception>.
    if (intrinsicId == INTR_ExceptionGroup_Ctor) {
        int32_t thisHeapIdx;
        std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
        if (thisHeapIdx <= 0
            || static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
            throw std::runtime_error(
                "NLang VM: ExceptionGroup ctor on invalid instance");
        int32_t msgHandle;
        std::memcpy(&msgHandle, locals + callParamBase + kFrameSlotBytes,
                    sizeof(msgHandle));
        int32_t innerIdx;
        std::memcpy(&innerIdx, locals + callParamBase + 2 * kFrameSlotBytes,
                    sizeof(innerIdx));
        int32_t causeIdx;
        std::memcpy(&causeIdx, locals + callParamBase + 3 * kFrameSlotBytes,
                    sizeof(causeIdx));
        if (innerIdx <= 0
            || static_cast<size_t>(innerIdx) >= m_structHeap.size())
            RaiseNlangException(m_exceptionClassIdx,
                "ExceptionGroup requires a non-null exception list");
        const int32_t innerHandle
            = m_structHeap[static_cast<size_t>(innerIdx)][1];
        if (innerHandle <= 0
            || static_cast<size_t>(innerHandle) > m_listStore.size()
            || m_listStore[static_cast<size_t>(innerHandle) - 1]
                   .elements.empty())
            RaiseNlangException(m_exceptionClassIdx,
                "ExceptionGroup requires at least one exception");
        m_structHeap[static_cast<size_t>(thisHeapIdx)][1] = msgHandle;
        m_structHeap[static_cast<size_t>(thisHeapIdx)][5] = causeIdx;
        m_structHeap[static_cast<size_t>(thisHeapIdx)][11] = innerIdx;
        int32_t bt = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        if (bt > 0) {
            m_structHeap[static_cast<size_t>(bt)][1] = AllocListHandle();
            m_structHeap[static_cast<size_t>(thisHeapIdx)][3] = bt;
        }
        int32_t sup = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        if (sup > 0) {
            m_structHeap[static_cast<size_t>(sup)][1] = AllocListHandle();
            m_structHeap[static_cast<size_t>(thisHeapIdx)][7] = sup;
        }
        int32_t asyncList = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        if (asyncList > 0) {
            m_structHeap[static_cast<size_t>(asyncList)][1]
                = AllocListHandle();
            m_structHeap[static_cast<size_t>(thisHeapIdx)][9] = asyncList;
        }
        return;
    }

    //v0.17.1: Cancelled ctor (private, VM-created). Formals
    //(this, message, reason, cause); base fields land exactly as the
    //Throwable branch above, reason goes to cell[7] (field 3 under the
    //uniform 2-cell stride).
    if (intrinsicId == INTR_Cancelled_Ctor) {
        int32_t thisHeapIdx;
        std::memcpy(&thisHeapIdx, locals + callParamBase, sizeof(thisHeapIdx));
        if (thisHeapIdx <= 0
            || static_cast<size_t>(thisHeapIdx) >= m_structHeap.size())
            throw std::runtime_error(
                "NLang VM: Cancelled ctor on invalid instance");
        int32_t msgHandle;
        std::memcpy(&msgHandle, locals + callParamBase + kFrameSlotBytes,
                    sizeof(msgHandle));
        int32_t reasonHandle;
        std::memcpy(&reasonHandle, locals + callParamBase + 2 * kFrameSlotBytes,
                    sizeof(reasonHandle));
        int32_t causeIdx;
        std::memcpy(&causeIdx, locals + callParamBase + 3 * kFrameSlotBytes,
                    sizeof(causeIdx));
        m_structHeap[static_cast<size_t>(thisHeapIdx)][1] = msgHandle;
        m_structHeap[static_cast<size_t>(thisHeapIdx)][5] = causeIdx;
        m_structHeap[static_cast<size_t>(thisHeapIdx)][11] = reasonHandle;
        int32_t supHeapIdx = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        if (supHeapIdx > 0) {
            m_structHeap[static_cast<size_t>(supHeapIdx)][1] = AllocListHandle();
            m_structHeap[static_cast<size_t>(thisHeapIdx)][7] = supHeapIdx;
        }
        int32_t asyncHeap = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        if (asyncHeap > 0) {
            m_structHeap[static_cast<size_t>(asyncHeap)][1] = AllocListHandle();
            m_structHeap[static_cast<size_t>(thisHeapIdx)][9] = asyncHeap;
        }
        int32_t listHeapIdx = AllocClassOnHeap(
            static_cast<uint16_t>(m_listClassIdx));
        if (listHeapIdx > 0) {
            int32_t listHandle = AllocListHandle();
            m_structHeap[static_cast<size_t>(listHeapIdx)][1] = listHandle;
            m_structHeap[static_cast<size_t>(thisHeapIdx)][3] = listHeapIdx;
        }
        return;
    }

    //Container intrinsics (List/Dict, Phase 8e-3/8e-4): family
    //delegation to IntrinsicsContainer.cpp — the Container domain
    //lock lives there (structural arms under it, toString arms
    //snapshot-and-release so user overrides re-enter freely).
    if (ExecuteIntrinsicContainer(intrinsicId, callParamBase, locals,
                                  pResult))
        return;

    //String methods (receiver at callParamBase slot 0, args from slot 1).
    //Chained before the unknown-id throw so each family TU stays
    //independently extensible. math/io/fs are not here: they are library
    //sources whose native members run from nlang_<ns>.dll.
    if (ExecuteIntrinsicString(intrinsicId, callParamBase, locals, pResult))
        return;

    throw std::runtime_error("NLang VM: unknown intrinsic id " + std::to_string(intrinsicId));
}

} // namespace nlang
