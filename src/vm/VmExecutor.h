#pragma once
#include "nlang/core/CompiledModule.h"
#include "nlang/vm/NativeHost.h"
#include <nlang/core/BytecodeReader.h>
#include "IDebugHooks.h"
#include "IHostFunctions.h"
#include "IHostIo.h"
#include "TokenView.h"
#include "VmExecutorNativeHost.h"
#include "VmRng.h"
#include "VmClassLayout.h"
#include "VmStaticSlots.h"
#include "NativeLibraryLoader.h"
#include "CallFrame.h"
#include "ChunkedArray.h"
#include <nlang/core/GenericInstDescriptor.h>
#include "ShardFreeList.h"
#include "VmDomainLocks.h"
#include "VmScheduler.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <fstream>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nlang {

//Phase 9d: unified C++ exception type for NLang-level throws. Carries the
//heap idx of the Exception instance (slot[0] = classIdx distinguishes the
//specific Exception subclass). Inherits std::runtime_error so the top-level
//`catch (const std::exception&)` in nvm/ncc main catches unhandled throws
//(otherwise std::terminate fires and the exit code is wrong).
struct NLangThrow : public std::runtime_error {
    int32_t heapIdx;
    NLangThrow(int32_t h, std::string msg)
        : std::runtime_error(msg), heapIdx(h) {}
};

//K8: deferred-raise carrier for code inside a domain-guarded section.
//RaiseNlangException builds an exception object (a Container acquisition)
//and runs FireOnThrow (the scheduler lock) — both reverse acquisitions
//under any domain. The guarded site throws this instead; the section
//boundary converts it into the real raise.
struct DeferredNlangRaise {
    int16_t classIdx;
    std::string message;
};

//v0.8.5: single source for one backtrace frame's text, shared by
//FormatBacktrace and RaiseNlangException's Exception.backtrace
//build (both used to fabricate "<module>.n" for every frame).
//file is the frame function's compiled translation unit (absolute path);
//empty falls back to the legacy "<module>.n" spelling (theoretical:
//synthetic stubs). line 0 prints "?" (the existing convention). line is
//uint32_t (v0.13.22): source lines are uncapped, the line table carries
//them whole.
std::string FormatBacktraceFrame(const std::string& funcName,
    const std::string& file, uint32_t line,
    const std::string& fallbackModule);

//Phase 13: slot[2] of a function-handle record — selects the dispatch
//strategy in OP_CallDelegate. Slot contents differ by form: [0] holds a
//functions[] index for static handles, a string-constant index (method
//name) for virtual-dispatch handles.
enum FuncHandleForm : int32_t {
    kFuncFormStatic = 0,
    kFuncFormVirtual = 1,
};

class VmExecutor : public IVmDebugView {
public:
    VmExecutor() = default;
    ~VmExecutor();

    int Execute(const CompiledModule& module);
    //v0.17.1: true when main's terminal state is Cancelled; the host
    //maps it to exit code 130 instead of the uncaught-runtime 101.
    bool MainCancelled();
    //v0.17.4: multi-line report for an exception object (group children,
    //suppressed section). Public for the nvm host report.
    std::string FormatExceptionReport(int32_t excIdx);
    std::vector<std::string> ExceptionAsyncTrace(int32_t heapIdx) const override;
    //v0.17.4: wire the scheduler domain exception callbacks.
    void InstallDomainExceptionOps();
    //v0.17.5: async causal backtrace support.
    std::string SiteOfFrame(const CallFrame& frame) const;
    void AppendAsyncTrace(int32_t excIdx, const std::string& entry);
    void AppendSuppressedReport(std::ostringstream& out, int32_t excIdx);
    //v0.17.3: host surfacing after the domain drain and the main-stop test.
    void SurfaceMainTerminal();
    bool CarrierShouldStop(int ctx);

    //ndb: install a debugger front end. null (default) = previous
    //behavior; checkpoints then cost one null test per instruction.
    //v0.13.22 Task 6: installing or clearing the front end drops the
    //cached statement-start bitmaps (rebuilt from the line tables on
    //the next arrival check — see StatementStartBitsOf).
    void SetDebugHooks(IDebugHooks* hooks) {
        m_pDebugHooks = hooks;
        RebuildStatementStartBits();
    }

    //Machine mode / IDE front ends: install a host I/O sink. null
    //(default) = the executor keeps its stdout/stdin behavior.
    void SetHostIo(IHostIo* io) { m_pHostIo = io; }

    //Extension point ⑤ (spec 2026-10-08 §8): host-function dispatch
    //hook. CallNative asks it first; null (default) = unchanged
    //behavior (m_natives, then the lazy DLL path).
    void SetHostFunctions(IHostFunctions* hostFunctions) {
        m_pHostFunctions = hostFunctions;
    }

    //Extension point ① (spec 2026-10-08 §8): one-time run-state
    //initialization for a linked module — the Execute() entry sequence
    //extracted. Execute() still calls this per run (behavior unchanged);
    //embedding calls it once at load() so the heap and host proxies
    //survive across run()/call().
    void InitializeForRun(const CompiledModule& module);

    //K1 Slice 10: embedding run() entry — execute a loaded module's
    //function as the main context through the scheduler carrier WITHOUT
    //re-initializing per-run state (InitializeForRun ran at load();
    //re-running it would clear host-held values and GC roots created
    //between load() and run()). Suspensions are serviced like any
    //Execute() run: sleep wakes on its deadline, spawned contexts get
    //scheduled, and a main that parks with nothing left to run surfaces
    //as the catchable deadlock error. resultCell: 8 bytes out.
    void ExecuteLoadedEntry(uint16_t entryIdx, uint8_t* resultCell);

    //0.10.20: run-end report for spawned contexts whose failure no joiner
    //ever observed — the containment model used to swallow those
    //silently. Called on the Execute thread after the carriers have
    //joined (registry quiesced); one stderr line per unobserved failure.
    void ReportUnobservedSpawnedFailures();

    //Extension point ② (spec §8): invoke a free function without a
    //compiler-generated call site. argCells: argc marshalled 8-byte
    //cells (argc <= callee.paramCount); formals beyond argc fill from
    //callee.defaultValues — a non-constant (Unfoldable) default throws.
    //resultCell: 8 bytes out, caller reads per the declared return kind.
    //Throws std::runtime_error on unknown name; NLangThrow propagates
    //with the backtrace captured.
    void CallByName(const std::string& qualifiedName,
                    const uint8_t* argCells, uint32_t argc,
                    uint8_t* resultCell);
    //Index form: the adapter resolves overloads itself and passes the
    //functions[] index (CallByName is a FindFunction + this).
    void CallFunctionByIdx(uint16_t funcIndex, const uint8_t* argCells,
                           uint32_t argc, uint8_t* resultCell);

    //Host value bridge (extension point ② surface): the minimal
    //creating/allocation/typed-access primitives the embedding adapter
    //needs. Thin public wrappers over existing internal machinery —
    //no new semantics.
    //K7: single-embedding-thread constraint — these wrappers do not
    //self-guard the stores they touch; a second embedding thread
    //would need each of them guarded first.
    //The GC creation gate is applied per call, so it does not span
    //consecutive calls: an embedder building one multi-call span
    //(AllocHostList then HostListPushBack*, AllocHostDict then
    //HostDictUpsert*) must hold the GIL across the whole span or
    //root the interim handles itself; the gate alone covers each
    //single call, not the gap between calls.
    int32_t CreateHostString(const std::string& content);
    int32_t BoxHostScalar(uint8_t typeTag, int64_t bits);
    int32_t AllocHostList();
    int32_t AllocHostDict();
    void HostListPushBack(int32_t listHeapIdx, int32_t elemHeapIdx);
    void HostDictUpsert(int32_t dictHeapIdx, int32_t keyHeapIdx,
                        int32_t valHeapIdx);
    bool HostKeysEqual(int32_t aHeapIdx, int32_t bHeapIdx);
    uint32_t HostArrayLength(int32_t heapIdx) const;
    void HostArrayGetCell(int32_t heapIdx, uint32_t index,
                          uint8_t outCell[8]) const;
    void HostArraySetCell(int32_t heapIdx, uint32_t index,
                          const uint8_t cell[8]);
    //v0.12.7: the single view-creation choke point (the RTK_ArrayView
    //sibling of AllocArrayOnHeap). dims/strides/offset are OWNER-payload
    //positions: addr(idx) = offset + sum(idx[d]*strides[d]) addresses the
    //target's underlying owned record, whatever handle the caller holds.
    //A view target folds in one step (depth one); coverage validates
    //against the owner. Public because the native host ABI's view-creating
    //face (newArrayView) and the white-box view-record tests create views
    //from outside the executor's opcode paths — the same reach
    //CreateHostString gives the string face. Validation failures raise the
    //creation family (catchable OutOfBounds); a null target handle the
    //NPE family; an out-of-range handle a host-level runtime_error.
    int32_t AllocViewOnHeap(uint16_t arrayTypeIdx, uint8_t rank,
        const int32_t* dims, const int32_t* strides, int32_t offset,
        int32_t targetIdx);
    uint32_t HostListSize(int32_t heapIdx) const;
    int32_t HostListGet(int32_t heapIdx, uint32_t index) const;
    bool HostDictEntryGet(int32_t heapIdx, uint32_t index,
                          int32_t& keyOut, int32_t& valOut) const;
    uint32_t HostDictSize(int32_t heapIdx) const;
    bool HostBoxedRead(int32_t boxHeapIdx, uint8_t& tagOut,
                       int64_t& bitsOut) const;
    //Object/struct field cell access per the DECLARED field kind. The
    //descriptor is resolved from the heap slot's runtime kind — class
    //instances: slot[0]=classIdx into classes[]; struct instances:
    //m_slotStructIdx into structs[] (a separate table). Stride is
    //uniform 2 cells/field: class field i at cell 1+2i, struct field i
    //at 2i (pinned: VmExecutorDebug.cpp FormatDebugClassInstance/
    //FormatDebugStructInstance/FormatDebugField). 8-byte kinds
    //(RTK_Long/RTK_ULong/RTK_Double) span the cell pair [base,base+1].
    //Get returns the declared RTK so the caller decodes per declaration.
    uint8_t HostFieldCellGet(int32_t heapIdx, uint16_t fieldIndex,
                             uint8_t outCell[8]) const;
    void HostFieldCellSet(int32_t heapIdx, uint16_t fieldIndex,
                          const uint8_t cell[8]);
    bool HostFieldNameToIndex(int32_t heapIdx, const std::string& fieldName,
                              uint16_t& indexOut) const;
    //Class instances only: the declaring CompiledClass's name (slot[0]
    //class idx → classes[]). Used by the adapter to translate thrown
    //exceptions ("Exception", "IOException", ...).
    std::string HostClassName(int32_t heapIdx) const;

    //Proxy-surface mutators and probes (Task 9; impl in
    //VmExecutorHostProxyBridge.cpp). Same contract as the accessors
    //above: thin wrappers, std::runtime_error on bad indices/handles.
    void HostListSet(int32_t listHeapIdx, uint32_t index,
                     int32_t elemHeapIdx);
    void HostListRemoveAt(int32_t listHeapIdx, uint32_t index);
    void HostListClear(int32_t listHeapIdx);
    void HostDictRemove(int32_t dictHeapIdx, int32_t keyHeapIdx);
    void HostDictClear(int32_t dictHeapIdx);
    //Array element kind from the array-type table ([1]=arrayTypeIdx).
    uint8_t HostArrayElemKind(int32_t heapIdx) const;
    //Slot runtime kind (m_slotKinds) — boxed/class discrimination for
    //element decode (class instances are 3+ cells, size alone lies).
    uint8_t HostSlotKind(int32_t heapIdx) const;
    //K8: rethrow target for a host-held script exception. The instance
    //may have been collected between the escape into host code and a
    //later rethrow (host memory is not scanned). Probe: the recorded
    //index still holds the same class and message → same instance;
    //otherwise create a fresh instance from the saved fields. The re-creation
    //is observationally equivalent (same class, same message; the fresh
    //backtrace reflects the rethrow site, and any pre-death script
    //mutation of the original was lost by the collection either way).
    //The target is rooted for the unwind — NativeRaiseException's
    //build-root-throw choreography.
    int32_t ExceptionRethrowTarget(const std::string& exceptionClass,
                                   const std::string& message,
                                   int32_t maybeLiveHeapIdx);

    //Testing knobs (white-box GC pressure): clamp both thresholds so any
    //untraced handle turns stale almost immediately, and observe the live
    //string-object population for bounded-memory assertions. The
    //post-sweep backoff still applies (pre-K6 stress semantics): the
    //tiny clamp keeps the store small, so the cadence stays high —
    //hundreds of collections per churn run — without forcing every
    //safepoint of a growing live set (quadratic; the deep-chain e2e
    //pins the timing).
    //K8: the clamp also shrinks the allocation growth quantum to one
    //slot — block batching would pad the store past the clamp and the
    //sweep's high-water floor would absorb the padding (first collection
    //starves every later one in a small run).
    void SetGcStressThresholds(size_t records) {
        m_gcThreshold = records;
        m_strGcThreshold = records;
        m_allocQuantum = 1;
    }
    //K6 D3: restore default thresholds. The test binaries run every
    //test function in one process — the stress clamp must be clearable
    //or it leaks into later tests.
    void ResetGcThresholds() {
        m_gcThreshold = GC_THRESHOLD_DEFAULT;
        m_strGcThreshold = kStrGcThresholdDefault;
        m_allocQuantum = DEFAULT_SHARD_BLOCK;
    }
    size_t LiveStringObjectCount() const;   //live slots, immortal included
    //K6 D7 white-box observability: collection count (per run; resets
    //with ResetPerRunState) and live heap slots (kinds != free).
    size_t GcCollectionCount() const { return m_gcCollections; }
    size_t LiveHeapSlotCount() const;
    //K7: this thread's own executing bit — registry-membership observability
    //(the white-box shape the K6 window count served: parked-in-native reads
    //false, a nested evaluation window reads true, quiescent reads false).
    bool GcExecutingSelf() const {
        return m_spScheduler->GcStop().ExecutingSelf();
    }
    //K7: per-run count of rendezvous parks — arrivals that blocked in
    //WaitForCompletion instead of collecting inline (single-carrier
    //degenerate runs read 0; real multiparty runs read > 0).
    int GcRendezvousParks() const {
        return m_gcRendezvousParks.load(std::memory_order_relaxed);
    }
    //K8 Task 6: per-run per-domain lock telemetry (acquisitions,
    //contended acquisitions, cumulative wait microseconds) — the
    //successor of the K7 store-guard counters, which died with the
    //domain split. Cleared by ResetPerRunState.
    DomainTelemetry DomainTelemetrySnapshot() const {
        return m_domainLocks.Snapshot();
    }
    //K8 Task 6 white-box seam: drive this executor's domain lock set
    //from test threads (deterministic contention for the telemetry
    //contract). Production code never calls this.
    DomainLockSet& DomainLocksForTests() { return m_domainLocks; }
    //P2-4 white-box seam: tests inject RequestStop from a foreign
    //thread while a nested pump waits (the shutdown translation test —
    //no production stop surface exists on the executor by design).
    VmScheduler& SchedulerForTests() { return *m_spScheduler; }
    //K8 Task 5 white-box knob: make the NEXT collection throw once at
    //its entry — proves the collector's completion guard releases the
    //rendezvous waiters instead of stranding them on the epoch.
    void SetThrowOnceInCollectForTests() {
        m_gcThrowOnceForTests.store(true, std::memory_order_relaxed);
    }
    //White-box knob: run one real collection in RunContextWindow's
    //escape catch — after the handler search popped every frame, while
    //the escaping exception is rooted only by the early failExcHeapIdx
    //publish and the carrier is still in the GC rendezvous set. Proves
    //the in-flight exception object survives a collection there.
    void SetCollectInFailureCatchForTests() {
        m_gcCollectInFailureCatchForTests.store(true,
                                                std::memory_order_relaxed);
    }
    //White-box seam for the creator-vs-collection race: pause inside
    //NativeNewString after the slot leaves the arena and before
    //RootCreatedNativeHandle registers it, and inside RaiseNlangException
    //after the exception object graph (instance, message, backtrace) is
    //created and before it reaches a durable root (v0.13.6 review I1), so
    //a test can run real collections against the unrooted creation windows.
    //Production never arms this knob.
    void SetCreationRootGapMsForTests(int ms) {
        m_creationRootGapMs.store(ms, std::memory_order_relaxed);
    }
    //I1 pin readout: true when the armed RaiseNlangException window found
    //this blocking arm's value-form creation-root entry for the just-created
    //exception instance in the native-call root registry (the
    //RootCreatedNativeHandle contract — the instance is then visible to any
    //collection running in the window). False while the knob is unarmed or
    //when the raise path skipped the creation-root.
    bool LastRaiseCreatedRootedForTests() const {
        return m_lastRaiseCreatedRootedForTests;
    }
    //White-box seam for the collector-side lock-order pin (v0.13.6
    //review C1): pause INSIDE the exclusive native-creator gate for the
    //next `times` elected collections, so a GIL-holding creation callback
    //meets a gate-holding collection deterministically. If the
    //collector took the gate before the GIL, the pair deadlocks the
    //rendezvous (the creator holds the GIL waiting for the gate while
    //the collector holds the gate waiting for the GIL); under the
    //global GIL-before-gate order the collector holds both and the
    //creator merely waits at the gate until the collection finishes.
    //Production never arms this knob.
    void SetCollectGateGapMsForTests(int ms, int times) {
        m_collectGateGapMsForTests.store(ms, std::memory_order_relaxed);
        m_collectGateGapTimesForTests.store(times, std::memory_order_relaxed);
    }
    //K6 D11 white-box hooks (test_native_root_owner_removal): drive the
    //native-root ownership set through the same push/remove paths the
    //blocking arm uses. Production code never calls these.
    void TestPushNativeRoot(const uint8_t* cells, uint32_t cellCount,
                            int32_t value, uint64_t owner) {
        std::lock_guard<std::mutex> g(m_rootRegistryMutex);
        m_nativeCallRoots.push_back(
            NativeCallRoot{cells, cellCount, value, owner});
    }
    void TestRemoveNativeRoots(uint64_t owner) { RemoveNativeRoots(owner); }
    size_t TestNativeRootCount() const { return m_nativeCallRoots.size(); }
    //K2 slice 5 white-box knob: force the conservative both-domain band
    //scan even when a valid handle mask is present — the A/B baseline
    //for proving the precise scan keeps the same object graph alive.
    void SetConservativeBandForTests(bool conservative) {
        m_conservativeBandForTests = conservative;
    }
    //White-box GC drive: the safepoint entry, exposed so tests can force
    //full collections outside a run (the debugger tests reach collection
    //through real execution; white-box heap tests have no frames).
    //Mirrors the elected collector's locks (GIL first, then the
    //exclusive native-creator gate), so a test-driven collection cannot
    //sweep under a concurrent creator either.
    void CollectGarbageForTests() {
        GilEnsureGuard gil(*this);
        std::unique_lock<std::shared_mutex> creationGate(m_nativeAllocGate);
        CollectGarbage();
    }
    //0.11.4 B white-box probes: corrupt a live array record so tests can
    //drive the native callbacks against a malformed record (the defensive
    //checks are otherwise unreachable — records are VM-built). The tests
    //pair these with a stack-local VmNativeHost built by InitNativeHost,
    //mirroring the production native-call wiring.
    void TruncateArrayRecordForTests(int32_t handle, size_t cells) {
        m_structHeap[static_cast<size_t>(handle)].resize(cells);
    }
    void OverwriteArrayRecordCellForTests(int32_t handle, size_t cell,
                                          int32_t value) {
        m_structHeap[static_cast<size_t>(handle)][cell] = value;
    }
    //White-box read probes (the read face of the two write probes above):
    //GC survival checks read the slot's kind byte (0 = swept) and live
    //record cells without dereferencing a freed record.
    uint8_t HeapSlotKindForTests(int32_t handle) const {
        return m_slotKinds[static_cast<size_t>(handle)];
    }
    int32_t ReadHeapRecordCellForTests(int32_t handle, size_t cell) const {
        return m_structHeap[static_cast<size_t>(handle)][cell];
    }
    //v0.13.21 Task 2: the record's total cell count — compacted rows
    //are quota-driven, so test scans that walk records need the bound
    //from the row itself (a fixed 2*i walk reads past the end).
    size_t HeapRecordCellCountForTests(int32_t handle) const {
        return m_structHeap[static_cast<size_t>(handle)].size();
    }
    //v0.13.1 D1: the object's instantiation descriptor — null when the
    //slot carries none (non-instantiation objects, non-objects, free
    //slots, out-of-range handles). The read-only view consumed by cast
    //dispatch, typeName, equality and the ABI callbacks.
    const GenericInstDescriptor* InstDescriptorOf(int32_t heapIdx) const {
        if (heapIdx <= 0
            || static_cast<size_t>(heapIdx) >= m_instDescByHeap.size())
            return nullptr;
        return m_instDescByHeap[static_cast<size_t>(heapIdx)];
    }
    //Test probe: the descriptor parallel array's length (= heap slots).
    size_t HeapSlotCountForTests() const {
        return m_instDescByHeap.size();
    }
    //Test probe: the record's struct-table index (0xFFFF when the slot
    //carries no struct).
    uint16_t HeapStructIdxForTests(int32_t handle) const {
        return m_slotStructIdx[static_cast<size_t>(handle)];
    }
    //Record stabilization pin (v0.13.9 phase ②): the raw handle a
    //static slot's cell currently holds (low half of the uniform cell;
    //0 = no record yet).
    int32_t StaticSlotHandleForTests(uint16_t slotIdx) const {
        int32_t handle;
        std::memcpy(&handle, m_staticSlots.Cell(slotIdx), sizeof(handle));
        return handle;
    }
    //Test probe: exact record-allocation count. HeapSlotCountForTests
    //grows in shard-block quanta and can absorb small counts in block
    //slack — allocation pins read this counter instead.
    size_t HeapAllocCountForTests() const {
        return m_heapAllocCountForTests;
    }
    //Record stabilization (v0.13.9 phase ②): the in-place write
    //primitive. dst handle ≤ 0 establishes one fresh record (delegating
    //to DeepCopyStruct); dst == src is a no-op; otherwise dst's cells
    //are overwritten in place with zero allocation. Cell-granularity —
    //no record-level lock (see the m_slotKinds block). Returns the dst
    //handle — the existing record or the newly established one — so
    //callers can store the handle back. Public for the white-box
    //stabilization tests; the runtime write arms (intrinsics,
    //OpStoreStatic) reach it as members.
    int32_t CopyStructInPlace(int32_t dstHeapIdx, int32_t srcHeapIdx,
                              uint16_t structIdx);
    //Task 6: container set() element stabilization for one old/new pair
    //(List and Dict replace arms share it). Struct elements deep-copy in
    //place (the phase ② arm); boxed scalar/string elements — whose
    //record identity aliases taken before the set hold (RefOfPromoted
    //pairs) — copy their payload cells into the existing box. Other
    //kinds (class refs are identities) keep the bare store: false =
    //not stabilized, the caller stores the fresh handle.
    bool StabilizeContainerElement(int32_t oldHeapIdx, int32_t freshHeapIdx);
    //Task 6: value-carrier isolation for freshly populated containers
    //(List_Copy/Dict_Copy/Dict_Keys). A boxed scalar/string element is
    //the value's invisible storage and a struct element is a value
    //record — a copy owns fresh carriers, so a later in-place store
    //(StabilizeContainerElement) through the copy cannot write through
    //to the source container (the v0.12.4 D5 copy-on-read seal rides
    //List_Copy/Dict_Copy). Class refs stay shared: reference
    //semantics.
    int32_t CloneValueCarrier(int32_t heapIdx);
    //Builds a production-shaped stack-local host (the native-call path
    //wires one per call). Public for the white-box defense tests only:
    //VmNativeHost itself is private to src/vm, so the method is
    //unreachable for outside users.
    void InitNativeHost(VmNativeHost& host);
    //v12: fill the call-local receiver handle from the callee's slot 0
    //(definition in VmExecutorNativeHost.cpp).
    void FillNativeReceiver(VmNativeHost& host,
        const CompiledFunction& callee, uint16_t callParamBase,
        uint8_t* locals);

    //Testing knobs (scheduler quota injection + observability, K1
    //decision 5): clamp the back-edge trip limit, then observe the
    //quota-fire/skip counters and the context registry after a run.
    //Single-context runs must fire-and-skip forever — preemption
    //requires another runnable context (or a carrier waiting on the
    //GIL — the K2 yield rule).
    void SetSchedulerTripForTests(int backedges) {
        m_schedTripLimit = backedges > 0 ? backedges : 1;
    }
    int SchedulerQuotaFires() const { return m_quotaFires; }
    int SchedulerPreemptSkips() const { return m_preemptSkips; }
    //K7 white-box probe: the current thread's evaluation slot must be
    //empty around a completed run — pins the frame-privatization routing
    //(carrier slot / fallback slot) without exposing the stack itself.
    bool EvalStackProbeEmpty() { return EvalStack().empty(); }
    //K2 slice 2 white-box observability: contexts dispatched on
    //auxiliary carriers, and the peak number of carriers contending
    //for the GIL — together they prove a configured pool genuinely
    //works (not a silently single-carrier no-op).
    int SchedulerAuxDispatchCount() const {
        return m_spScheduler->AuxDispatchCount();
    }
    int SchedulerGilWaitersPeak() const {
        return m_spScheduler->GilWaitersPeak();
    }
    //K5 batch 1 white-box observability: the GIL wait-time dimension —
    //cumulative nanoseconds waited and acquisitions that began while
    //another waiter was already queued. Per run (cleared by the
    //scheduler's Reset).
    uint64_t SchedulerGilWaitNanosTotal() const {
        return m_spScheduler->GilWaitNanosTotal();
    }
    uint64_t SchedulerGilContendedAcquires() const {
        return m_spScheduler->GilContendedAcquires();
    }
    //K4: carrier -> context currently held in its execution window (the
    //scheduler's GIL-guarded mirror; -1 = idle). White-box only — the
    //threads listing and tests consume it.
    int SchedulerHeldContextOfCarrier(int carrierId) const {
        return m_spScheduler->HeldContextOfCarrier(carrierId);
    }
    //GIL removal batch 1 (§7.2) white-box observability: is a native
    //name in the registry (host table or pre-warmed module)? Pins the
    //run-init prewarm invariant without forcing a call.
    bool IsNativeRegistered(const std::string& name) const {
        return m_natives.count(name) != 0;
    }

    //K2 slice 2 (plan ruling P1): carrier-thread count for the next run —
    //1 means the Execute thread alone (the library default: an embedding
    //host opts into parallel carriers explicitly); n>1 adds n-1 auxiliary
    //carriers, launched per run and joined at its end. Must be called
    //before Execute; takes effect on the next run.
    void SetCarrierThreadCount(uint32_t threads) {
        m_carrierThreadCount = threads > 0 ? threads : 1;
    }
    uint32_t CarrierThreadCount() const { return m_carrierThreadCount; }
    size_t SchedulerContextCount() const {
        return m_spScheduler->ContextCount();
    }
    const ExecutionContext* SchedulerContext(int id) const {
        return m_spScheduler->Find(id);
    }

    //IVmDebugView — definitions in VmExecutorDebug.cpp. Frame queries
    //address one context by id: the context in this carrier's execution
    //window reads the current thread's evaluation stack, every other context reads its parked
    //frames in the scheduler registry (K4: unified inspection face).
    size_t ContextCount() const override;
    DebugContextInfo ContextInfo(int contextId) const override;
    size_t FrameCount(int contextId) const override;
    DebugFrameInfo FrameInfo(int contextId, size_t depth) const override;
    std::vector<DebugLocalValue> FrameLocals(int contextId,
        size_t depth) const override;
    //v0.12.6 Task 9: static-slot listing for the debug view — live cell
    //values (locals rendering) plus the owning init machine's phase.
    std::vector<DebugStaticSlotInfo> StaticSlots() const override;
    //K7 task 5: the freeze parking bracket (see IDebugHooks.h). The
    //frozen carrier leaves the GC rendezvous denominator, hands off any
    //held global lock, and takes a count on the dispatch gate; exit
    //mirrors it (the last one out opens the gate).
    void EnterFreezePark(GilHolder*& parkedHolder) override;
    void ExitFreezePark(GilHolder* parkedHolder) override;
    //Frame source resolution behind the view face (see
    //VmExecutorDebug.cpp): execution-window context → its carrier's stack,
    //otherwise the registry's parked stack.
    const std::vector<CallFrame>* FramesOfContext(int contextId) const;

    //Native functions (standard library AND third-party) share the public
    //NativeHost ABI (nlang/vm/NativeHost.h): each call receives a NativeHost
    //function table for all VM access, a return cell, the argument cells and
    //the declared parameter count. A namespace function's args start at
    //slot 0; methods pass the receiver in slot 0. Native code is stateless;
    //lookup is by the CompiledFunction name (a qualified "ns.name" for
    //library functions, an unqualified name for host-registered natives).
    using NativeFn = ::NativeFn;
    void RegisterNative(const std::string& name, NativeFn fn);
    //K2 slice 4 (§2.5): declare a native that may take unbounded time.
    //The VM stages its arguments/result off the frame, parks the context
    //as BlockedNative and releases the GIL around the call, so other
    //carriers keep running. Duplicate registration of one name through
    //either channel is a load error.
    void RegisterNativeBlocking(const std::string& name, NativeFn fn);

    //Append a directory searched for native modules (nlang_<ns>.dll /
    //libnlang_<ns>.so). The executable directory is searched by default.
    void AddNativeSearchDir(std::string dir);

    //Append a PINNED native search dir: the package extraction cache
    //(fingerprint-verified copies), scanned before every regular dir —
    //a loose same-named file on the library search path must never
    //shadow the closure-resolved package member.
    void AddPinnedNativeSearchDir(std::string dir);

    //Backtrace captured from the last Execute() call. Empty if execution
    //succeeded without throwing.
    const std::string& Backtrace() const { return m_lastBacktrace; }

    //Extension point ⑤: raise a script-visible base Exception carrying
    //msg (message + backtrace populated by the private raiser). The
    //embed adapter translates host C++ failures into this — the one
    //public door to the private RaiseNlangExceptionBase family.
    [[noreturn]] void RaiseHostException(const std::string& msg);

    //Extension point ③ (spec 2026-10-08 §8): host-held handles are GC
    //roots while registered — the embed adapter pushes a root when a
    //reference Value is created and pops when its last shared copy
    //dies. kind routes the marking: RTK_String values are string-store
    //handles, everything else is a heap idx.
    void PushHostRoot(uint8_t kind, int32_t value);
    void PopHostRoot(uint8_t kind, int32_t value);

    //Non-mutating string read: flattens into a local buffer, never touches
    //the node (safe for const observers). Public because the intrinsic
    //family TUs read string arguments through file-local static helpers
    //that are not member functions.
    std::string StrValCopy(int32_t handle) const;   //frozen view

private:
    //2026-09-26 maintainability split: Execute's per-run phases, in
    //invocation order (definitions in VmExecutor.cpp).
    void ResetPerRunState(const CompiledModule& module);
    void InitStringStore(const CompiledModule& module);
    void InitStructHeap();
    //v0.13.1: intern the module's static descriptor rows so OP_New's
    //descIdx operand resolves to a pointer (composition record rows stay null).
    void InitDescriptorTable(const CompiledModule& module);
    //v0.13.1 D3, 0.13.1a: compose this execution's descriptor from a
    //composition record row (ARG_CONTEXT reads the executing frame's context cell).
    //See the encoding in CompiledModule.h DescriptorEntry.
    GenericInstDescriptor* ComposeInstDescriptor(
        const std::vector<uint8_t>& composition);
    //One whole composition record row's spelling, no interning — typeName renders
    //the string; self-describing by leading tag (0 = instantiation
    //form, else a single argument encoding).
    std::string ComposeRecordRowSpelling(
        const std::vector<uint8_t>& composition);
    //One composition range's canonical name: TEMPLATE_HEAD + argument
    //encodings until end. [pos, end) spans a complete composition stream
    //(nested streams carry their own length prefix on the tag-4 operand).
    std::string ComposeRecordSpelling(const std::vector<uint8_t>& composition,
        size_t& pos, size_t end);
    //One argument encoding's canonical name (the tag-4 arm recurses
    //into ComposeRecordSpelling).
    std::string ComposeArgSpelling(const std::vector<uint8_t>& composition,
        size_t& pos);
    //K1 Slice 6: cache builtin class indexes (Exception family + Thread)
    //from the freshly linked module — extracted from ResetPerRunState
    //for the function size guard.
    void CacheBuiltinClassIndexes(const CompiledModule& module);

    //Frame machine (concurrency K1): NLang calls push frames onto
    //the evaluation stack and one iterative dispatch loop runs them — NLang
    //recursion no longer consumes C++ stack. RunFrames(baseDepth) runs
    //until the stack shrinks back to baseDepth (root window: 0; nested
    //toString/host windows: the depth at their entry). Definitions in
    //VmExecutorOps.cpp.
    void RunFrames(size_t baseDepth);
    //K6 D2: RunFrames is a thin wrapper holding the evaluation-window
    //guard; the frame-machine body lives in RunFramesInner (the body is
    //at the source-size guard's function line ceiling).
    void RunFramesInner(size_t baseDepth);
    //K1 Slice 6: at RunFrames entry, throw the armed join-target failure
    //(a resumed joiner over a FAILED target) inside the handler-search
    //try — no-op unless the carrier armed ResumeThrowExcIdxRef().
    void ConsumeResumeThrow();
    void DispatchFrames(size_t baseDepth);   //segment selector; throws on error
    //v0.13.22 Task 7 (design §双路径): the instruction loop as a
    //bool template — the debug path carries the statement-arrival
    //check, the production path compiles without it. DispatchFrames
    //picks the path at each segment edge from the hook state; the
    //definition and both explicit instantiations live in
    //VmExecutorOps.cpp.
    template <bool kDebug>
    void DispatchSegment(size_t baseDepth);
    //v0.13.23 Task 5: unwinding search (definitions in
    //VmExecutorOpsUnwind.cpp). RouteThrowJunction classifies the
    //NLangThrow that just reached RunFrames' handler-search try: it
    //links replacements into cause chains (cycle-guarded), registers
    //crossed-statement clause exclusions, and returns the frame whose
    //recorded searchPc continues this search (nullptr = new origin —
    //the search starts fresh at each frame's opPc). RunUnwindSearchStep
    //advances the walk by one frame: enter the catch handler, arm the
    //next crossed-block deferred entry (dispatch re-enters), arm the
    //candidate's `when` filter trampoline (dispatch re-enters, spec
    //D-5 filter-before-unwind), or pop the visited frame (pending
    //defers must all be dispatched).
    enum class UnwindStep { kHandlerEntered, kReArmed, kFilterArmed,
                            kFramePopped };
    CallFrame* RouteThrowJunction(int32_t excHeapIdx);
    //v0.13.23 Task 6 (filters): the filter-owner arm of the junction —
    //link the replacement, clear the filter arm, register the filtering
    //clause's own group as crossed (the drain origin's visited-set
    //replay does not apply here; see the definition's comment).
    CallFrame* RouteFilterThrow(CallFrame& owner, int32_t excHeapIdx);
    UnwindStep RunUnwindSearchStep(int32_t excHeapIdx,
                                   CallFrame* searchOwner);
    //Search-step helpers (VmExecutorOpsUnwind.cpp): the stack's search
    //owner (any frame carrying a drain- or filter-arm flag, innermost
    //first — at most one per stack, single-search invariant); the
    //f14b consumption at a frame visit (the finally body's pending
    //exception becomes a cause link); the failed-search frame exit
    //chain-emptiness assert + record/pop.
    CallFrame* FindSearchOwner();
    void ConsumeFinallyPending(CallFrame& frame, int32_t excHeapIdx);
    void CompleteFrameUnwind();
    //Candidate clause for (exc, pc) in this function: declaration-order
    //first match (innermost first, exclusion, veto and type filtered).
    const TryBlock* FindCatchCandidate(
        const CompiledFunction& func, int32_t excHeapIdx, uint32_t pc,
        const std::vector<CallFrame::ExclusionEntry>& exclusions,
        const std::vector<CallFrame::FilterVeto>& vetoes);
    //Clause type gate (v0.13.23 Task 7): the guard row admits
    //everything; a resolved row list admits the object when its runtime
    //class row reaches one of the listed arm rows. An arm whose parallel
    //descriptor entry (TryBlock::armDescRowIdxs, v0.13.20 D-8) is not
    //kInstDescNone adds the closed-instantiation identity proof on top;
    //a mismatch declines that arm only and the scan continues.
    bool MatchesCatchTypes(const TryBlock& tb, int32_t excHeapIdx);
    //Bind the catch var, push the handler exception (for throw;) with
    //its throw point (HandlerEntry.throwLine: the line of originPc —
    //the offset the propagation reached this clause from, or the one
    //its armed search started at; a rethrow from a finally reports it),
    //clear the unwind records, set the resume pc; the catch-all
    //(finally) arm additionally records finallyPendingExc (f14b linking
    //hook).
    void EnterCatchHandler(CallFrame& frame, int32_t excHeapIdx,
                           const TryBlock& tb, uint32_t originPc);
    //Deferred-chain legs: the next undispatched entry of a block region
    //containing pc but not the candidate's handler (crossed blocks,
    //innermost block first, chain back-to-front within a block); null +
    //outIdx untouched when nothing is armable.
    CallFrame::DeferredEntry* FindCrossedDeferredEntry(
        CallFrame& frame, uint32_t pc, const TryBlock* pCand,
        size_t& outIdx);
    //Arm one entry: dispatched flag, window restage, frame.pc = tailPc,
    //search state (inflight root, searchPc, pendingExcl = the clause
    //groups the candidate scan crossed at searchPc before pCand — the
    //transited statements, spec ②).
    void ArmDeferredDrain(CallFrame& frame, CallFrame::DeferredEntry& entry,
                          size_t entryIdx, int32_t excHeapIdx,
                          uint32_t searchPc, const TryBlock* pCand);
    //v0.13.23 Task 6 (filters): arm one candidate clause's filter
    //trampoline: write the catch binding (the same runtime write
    //EnterCatchHandler applies at handler entry — idempotent on the
    //true arm), register the (object, clause) veto before evaluating,
    //set the search state (inflight root, searchPc, filterEvalPending,
    //filterTryIdx) and park frame.pc at tb.filterPc. Definition in
    //VmExecutorOpsUnwind.cpp.
    void ArmFilterEval(CallFrame& frame, const TryBlock& tb,
                       uint32_t searchPc, int32_t excHeapIdx);
    //Cause-linking core shared by the drain-replacement junction and
    //the f14b finally linking: replace-only when either chain already
    //reaches the other node (cycle guard), direct cause when the
    //replacement's cause slot is empty, chain-tail append otherwise.
    void LinkReplacementJunction(int32_t newer, int32_t older);
    //Push/pop. PushCalleeFrame stages params from the caller's
    //callParamBase cells and inherits the caller's result cell.
    //0.13.1a: descIdx/receiverHeapIdx fill the generic record's owner
    //frame cell (PushFrameCore's three-source rule); ownDescIdx fills
    //the method-own cell (v0.13.20 Task 5 — the second table's row,
    //no receiver source). Returns the new top frame's locals pointer.
    uint8_t* PushCalleeFrame(const CompiledFunction& callee,
        uint16_t callParamBase, uint16_t descIdx, uint16_t ownDescIdx,
        int32_t receiverHeapIdx);
    uint8_t* PushBoundCalleeFrame(const CompiledFunction& callee,
        int32_t thisIdx, uint16_t callParamBase);
    //Root/toString/host windows. deferSafepoint: callers that stage raw
    //caller-owned handle cells into the frame right after the push must
    //defer the entry safepoint until staging completes — a collection at
    //the gap would see zeroed param slots and kill the not-yet-staged
    //handles (they exist nowhere else; host memory is not scanned). Such
    //callers run CheckGCSafepoint() themselves once staging is done.
    uint8_t* PushRootFrame(const CompiledFunction& func,
        uint8_t* externalResult, bool deferSafepoint = false);
    //Shared push core (boundThisIdx > 0 = bound staging), and the unwind
    //bookkeeping both exception paths in RunFrames share. descIdx/
    //receiverHeapIdx fill the generic frame's owner descriptor cell
    //(0.13.1a three-source rule: receiver head, caller forward, table
    //row); ownDescIdx fills the method-own cell (Task 5 — the same rule
    //minus the receiver source).
    uint8_t* PushFrameCore(const CompiledFunction& callee,
        uint16_t callParamBase, int32_t boundThisIdx, uint16_t descIdx,
        uint16_t ownDescIdx, int32_t receiverHeapIdx);
    //0.13.1a: PushFrameCore's descriptor-cell resolution — the
    //three-source rule (receiver head, caller forward, table row);
    //null for non-generic records. Must run BEFORE the push (the
    //compose path reads the caller's cell) and before any safepoint.
    const GenericInstDescriptor* ResolveFrameInstDesc(
        const CompiledFunction& callee, uint16_t descIdx,
        int32_t receiverHeapIdx,
        const GenericInstDescriptor* callerInstDesc);
    //v0.13.20 Task 5: the method-own cell's twin of the resolve above —
    //the own table's row (caller forward or table row; no receiver
    //source). Null for records without a method-own table.
    const GenericInstDescriptor* ResolveFrameOwnDesc(
        const CompiledFunction& callee, uint16_t ownDescIdx,
        const GenericInstDescriptor* callerOwnDesc);
    void RecordUnwindAndPopFrame();
    //The frame's result cell: the external C++ cell (root/toString/host
    //windows) or a slot in another frame — resolved fresh, never cached
    //across a push (stack growth moves CallFrame objects; the
    //per-frame localsBuf buffer itself is move-stable).
    uint8_t* FrameResultCell(const CallFrame& frame);

    //Host-bridge internals (definitions in VmExecutorHostBridge.cpp):
    //FillDefaults stages the Option-B defaults for a by-name call's
    //missing formals (what a compiler call site would have staged);
    //RunBridgeNativeCall stages the caller-frame ABI copy and invokes
    //CallNative for CallFunctionByIdx's native arm.
    void FillDefaults(const CompiledFunction& callee,
                      uint8_t* frameCells, uint32_t argc);
    void RunBridgeNativeCall(const CompiledFunction& callee,
                             const uint8_t* argCells, uint32_t argc,
                             uint8_t* resultCell);
    void FillOneDefault(const CompiledFunction& callee,
                        const DefaultValueDesc& d, uint8_t* cell);
    //0.9.11 T4: the single folded-constant write site (definition in
    //VmDefaultMaterializer.cpp) — an 8-byte cell (frame slot or heap
    //field slot) takes the descriptor's value. False = no materializable
    //value (RTK_Void sentinel; RTK_Expr/RTK_Unfoldable are function-
    //default-only) and the caller decides.
    bool MaterializeDefaultValue(const DefaultValueDesc& d, uint8_t* cell);

    //private: resolves a host-side field access on an instance slot.
    //Returns the resolved field's declared RTK kind and sets baseOut to
    //the cell holding the field's low half (structs: fieldIndex*2;
    //classes: 1 + fieldIndex*2). Structs read the CompiledStruct record;
    //classes read the VmClassLayout view (0.9.12 T1: the view mirrors
    //the record today, T2 joins the superClassIdx chain). Throws on a
    //non-instance slot or an out-of-range fieldIndex.
    uint16_t ResolveHostField(int32_t heapIdx, uint16_t fieldIndex,
                              size_t& baseOut) const;

    //Opcode case-body helpers (2026-09-26 maintainability split):
    //the dispatch switch in VmExecutorOps.cpp routes every opcode
    //to a one-per-case method; definitions live in the domain TUs
    //(VmExecutorOpsArith/Control/Strings/Calls/Objects.cpp).
    void OpAssertFail(BytecodeReader& reader);
    void OpConstInt32(BytecodeReader& reader, uint8_t* pResult);
    void OpConstFloat(BytecodeReader& reader, uint8_t* pResult);
    void OpConstString(BytecodeReader& reader, uint8_t* pResult);
    void OpVarLocal(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult);
    void OpAssign(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult);
    void OpJump(BytecodeReader& reader);
    void OpJumpIfNot(BytecodeReader& reader, uint8_t* locals);
    void OpSwitch(BytecodeReader& reader);
    void OpCase(BytecodeReader& reader);
    void OpEnum_to_str(BytecodeReader& reader, uint8_t* pResult);
    void OpArray_to_str(uint8_t* pResult);
    //v0.12.7 Task 5: shared array toString — null/stale/kind validation,
    //FormatArray, create. OP_Array_to_str and the Array.toString intrinsic
    //format through this one path.
    int32_t CreateArrayString(int32_t heapIdx);
    void OpConcat_str(BytecodeReader& reader, uint8_t* locals);
    void OpEq_str(BytecodeReader& reader, uint8_t* locals);
    void OpNe_str(BytecodeReader& reader, uint8_t* locals);
    //Phase 11 Q4 bytewise relational family (memcmp order; a null
    //handle reads ""); DispatchFrames forwards here like the rest.
    void OpLess_str(BytecodeReader& reader, uint8_t* locals);
    void OpLessEqual_str(BytecodeReader& reader, uint8_t* locals);
    void OpGreater_str(BytecodeReader& reader, uint8_t* locals);
    void OpGreaterEqual_str(BytecodeReader& reader, uint8_t* locals);
    void OpStrLen(BytecodeReader& reader, uint8_t* locals);
    //0.7.5 char bridge: s[i] byte read and the code-point iteration step
    //(operand contracts in BytecodeOps.h).
    void OpStrByteAt(BytecodeReader& reader, uint8_t* locals);
    void OpStrForeachStep(BytecodeReader& reader, uint8_t* locals);
    //0.7.5 generalized numeric family (VmExecutorOpsPrim.cpp): handlers
    //read the kind immediate, resolve the registry row, and dispatch
    //through the function-pointer tables in VmPrimOps.h — no per-kind
    //switches in the executor.
    void OpAdd(BytecodeReader& reader, uint8_t* locals);
    void OpSub(BytecodeReader& reader, uint8_t* locals);
    void OpMul(BytecodeReader& reader, uint8_t* locals);
    void OpDiv(BytecodeReader& reader, uint8_t* locals);
    void OpMod(BytecodeReader& reader, uint8_t* locals);
    //0.9.9 shifts: same kind-immediate encoding as the arithmetic family;
    //the count slot carries the result carrier row (resolver casts the
    //right operand), so the width check reads it with that row.
    void OpShl(BytecodeReader& reader, uint8_t* locals);
    void OpShr(BytecodeReader& reader, uint8_t* locals);
    //Raises the named range error when the count slot (read with the
    //carrier row) is negative or reaches the row's bit width.
    void CheckShiftCount(int row, const uint8_t* p);
    void OpNeg(BytecodeReader& reader, uint8_t* locals);
    //0.13.7 bitwise family: one handler for the four opcodes (the
    //family is one case arm in DispatchFrames); same kind-immediate
    //encodings as the shift and neg handlers, integer rows only.
    void OpBitOp(BytecodeReader& reader, uint8_t* locals, OpCode op);
    void OpCmp(BytecodeReader& reader, uint8_t* locals);
    void OpPrimCast(BytecodeReader& reader, uint8_t* pResult);
    void OpPrimToStr(BytecodeReader& reader, uint8_t* pResult);
    void OpConstInt64(BytecodeReader& reader, uint8_t* pResult);
    void OpConstDouble(BytecodeReader& reader, uint8_t* pResult);
    //Registry-driven slot read: sign-extends signed rows by width,
    //zero-extends unsigned rows, truncates float rows first. Used by
    //OpPrimCast's numeric->char code-point validation.
    int64_t ReadScalarAsInt64(int row, const uint8_t* p) const;
    void OpLogicalNot(BytecodeReader& reader, uint8_t* locals);
    //Call family contract (frame machine): return true when a new frame
    //was pushed — the dispatcher must re-fetch EvalStack().back() before
    //the next instruction. False = handled inline (native/intrinsic/
    //diagnostic throw).
    bool OpCallStatic(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult);
    void OpMakeFunc(BytecodeReader& reader, uint8_t* pResult);
    bool OpCallDelegate(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult);
    void OpMakeBoundFunc(BytecodeReader& reader, uint8_t* pResult);
    void OpMakeVFunc(BytecodeReader& reader, uint8_t* pResult);
    void OpFuncEquality(BytecodeReader& reader, uint8_t* locals, OpCode op);
    //v0.13.0 D2: struct ==/!= — delegates to StructValuesEqual with the
    //OpFuncEquality operand protocol (null sentinel = plain index).
    void OpStructEquality(BytecodeReader& reader, uint8_t* locals, OpCode op);
    void OpFunc_to_str(uint8_t* pResult);
    bool OpCallMethodDirect(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult);
    bool OpCallMethod(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult);
    //v0.13.23 defer opcode family (implementations in VmExecutorOpsDefer.cpp):
    //registration snapshots the staged call window plus the call-tail copy
    //offset onto the current frame's chain, the Enter/Exit pair brackets
    //each defer-bearing block, and the exit handler drives the LIFO drain
    //by tail replay — restage + Seek into the copy; the copy's own call
    //opcode pushes frames through its standard case arm, so the drain
    //handler itself never switches frames (the dispatch loop's frameDone
    //protocol is untouched). The handler is re-entrant: the copy ends at
    //OP_DeferDone, which Seeks back to the Exit (deferResumePc), whose
    //re-entry retires the dispatched entry and continues LIFO
    //(exactly-once via the entry's dispatched flag). Resume points inside
    //the copy (a parked native, a parking intrinsic, a callee return)
    //ride the existing call-op pc parking — the copy is ordinary bytecode.
    void OpDeferPush(BytecodeReader& reader, uint8_t* locals);
    void OpDeferBlockEnter();
    void OpDeferBlockExit(BytecodeReader& reader, uint8_t* locals);
    //LIFO drain advance for OpDeferBlockExit: retire dispatched entries,
    //pop exhausted block marks, and return the next entry to dispatch
    //(null once the whole drain finished — the caller clears the armed
    //state). Pushes no frame, so the returned pointer stays valid.
    CallFrame::DeferredEntry* NextDeferEntry(CallFrame& frame);
    //End of a duplicated call-tail copy: Seek the reader back to the
    //frame's armed drain position (the OP_DeferBlockExit that dispatched
    //the entry) and park frame.pc there for any later suspension resume.
    void OpDeferDone(BytecodeReader& reader);
    //v0.13.23 Task 5: the unwind-driven DeferDone half (drain-owner
    //frame): retire-and-rescan (re-arm at the next crossed entry) or
    //complete-and-rethrow (continues the same search). Return = the
    //reader stands at the next dispatch target; throw = completion.
    void DeferDoneUnwind(CallFrame& frame, BytecodeReader& reader);
    //v0.13.23 Task 14 (arch review C-1): retire the normal block-exit
    //drain that a propagating exception interrupted (its dispatched
    //deferred tail threw). Handler entry is the only mid-frame resume
    //point — the search already ran the abandoned block's entries as
    //crossed entries, so a surviving armed state would hijack the
    //handler's continuation (caller: EnterCatchHandler; the definition
    //carries the mark-retirement rule).
    void RetireInterruptedDrain(CallFrame& frame, uint32_t handlerPc);
    //v0.13.23 Task 6 (filters): end of a `when` filter trampoline
    //(operands: the clause's tryBlocks row + the verdict claim slot).
    //True: EnterCatchHandler on the still-topmost frame and Seek to the
    //handler. False: the veto-completion rethrow of the same object
    //(filterDoneFlag routes it back into the same search). A malformed
    //or un-armed completion is the named corrupt-image failure.
    void OpFilterResult(BytecodeReader& reader);
    //Virtual-dispatch target resolution: validate the receiver, read its
    //class header, walk the hierarchy by name. Every rejection happens
    //before any callee frame exists — the backtrace shows the caller
    //only (the callee never ran), matching mainstream NPE reporting.
    int32_t ResolveVirtualCallee(int32_t thisHeapIdx,
        const std::string& methodName);
    void OpCallIntrinsic(BytecodeReader& reader, uint8_t* locals, uint8_t* pResult);
    void OpAllocStruct(BytecodeReader& reader, uint8_t* locals);
    //v0.13.21 Task 1: resolve a field operand against a heap slot —
    //struct records read the row's layout table (ordinal → cell offset
    //+ copy width); every other slot kind keeps the legacy byte-offset
    //contract. False = out of bounds (caller throws the named error).
    bool ResolveFieldOperand(int32_t heapIdx, uint16_t fieldOperand,
                             size_t& cellOff, size_t& copyBytes);
    void OpLoadField(BytecodeReader& reader, uint8_t* locals);
    void OpStoreField(BytecodeReader& reader, uint8_t* locals);
    //v0.13.9 phase ③: the byref slot representation. The RefOf* family
    //builds the (base heap-record handle, cell offset) pair — struct
    //locals at offset 0, promoted scalar/string locals at their boxing
    //record's payload cell, record fields at the field's own cell,
    //array elements through the flat-address walk (views peel to the
    //owner). OpRefHandle extracts the base handle back into a
    //struct-valued slot (byrefs are never stored, so consumption goes
    //through the handle); OpLoadRef/OpStoreRef dereference the pair.
    //Every op is lock-free (cell-granularity value races only, the
    //phase ② ruling) and allocates nothing.
    void OpRefOfLocal(BytecodeReader& reader, uint8_t* locals);
    void OpRefOfPromoted(BytecodeReader& reader, uint8_t* locals);
    void OpRefOfField(BytecodeReader& reader, uint8_t* locals);
    //Task 13: the generic-body field bind — the frame context's type
    //argument kind picks the pair shape (cell pair for scalar/string,
    //offset-0 record pair for struct/identity).
    void OpRefOfFieldTypeArg(BytecodeReader& reader, uint8_t* locals);
    void OpRefOfElement(BytecodeReader& reader, uint8_t* locals);
    void OpRefOfElementN(BytecodeReader& reader, uint8_t* locals);
    //Shared bind tail of both element binds: peel views to the owner,
    //decode the flat address, validate the cell window, store the pair
    //(struct cells deref to the element record — offset-0 pair = record
    //handle convention). Throws on corrupt records.
    void StoreElementBindPair(uint16_t dst, std::vector<int32_t>& slot,
        uint8_t kind, int32_t ownerHandle, int64_t flat, uint8_t* locals);
    void BindStructElementCell(uint16_t dst,
        const std::vector<int32_t>& payload, int64_t cell, uint8_t* locals);
    void OpRefHandle(BytecodeReader& reader, uint8_t* locals);
    void OpLoadRef(BytecodeReader& reader, uint8_t* locals);
    //The OP_LoadRef body over an explicit kind byte — shared with the
    //descriptor-dispatched T& read below.
    void LoadRefCells(uint8_t kind, uint16_t dst, uint16_t src,
        uint8_t* locals);
    void OpStoreRef(BytecodeReader& reader, uint8_t* locals);
    //The OP_StoreRef body over an explicit kind byte — shared with the
    //descriptor-dispatched T& store below.
    void StoreRefCells(uint8_t kind, uint16_t dstByref, uint16_t srcVal,
        uint8_t* locals);
    //Task 8: the generic-body store through a T& formal pair — the kind
    //rides the frame context's ordinal-th type argument (scalar/string
    //→ cell write, struct → in-place record overwrite, identity → slot
    //rebind per D9).
    void OpStoreRefTypeArg(BytecodeReader& reader, uint8_t* locals);
    //Task 8: the generic-body read through a T& formal pair — scalar/
    //string deref like OP_LoadRef, struct/identity copy the pair raw
    //(offset-0 pairs read as record handles, D9).
    void OpLoadRefTypeArg(BytecodeReader& reader, uint8_t* locals);
    //0.12.6: static slot cell copies against the module's VmStaticSlots
    //table (lock-free like the field family — benign value races, K8).
    void OpLoadStatic(BytecodeReader& reader, uint8_t* locals);
    void OpStoreStatic(BytecodeReader& reader, uint8_t* locals);

    //v0.12.6 lazy static initialization (spec §6.2): gate dispatch,
    //Done publish, Fail reset; waiters wake re-walking the gate.
    //ExecuteStaticAccessOps is the dispatch arm of the whole
    //static-access family (LoadStatic/StoreStatic + the protocol
    //opcodes), held beside them in VmExecutorOpsStaticInit.cpp.
    void ExecuteStaticAccessOps(OpCode op, BytecodeReader& reader,
                                uint8_t* locals);
    void OpClassInitGate(BytecodeReader& reader);
    void OpClassInitDone(BytecodeReader& reader);
    void OpClassInitFail(BytecodeReader& reader);
    //Task 7 (spec §8): the static-local twin of the class-init protocol,
    //keyed on the slot's own machine instead of the owner table.
    void OpSlotInitGate(BytecodeReader& reader);
    void OpSlotInitDone(BytecodeReader& reader);
    void OpSlotInitFail(BytecodeReader& reader);
    void ParkOnClassInitOwner(VmStaticSlots::StaticOwnerState* owner,
                              uint32_t selfId, uint16_t gatePc);
    void WakeClassInitWaiters(VmStaticSlots::StaticOwnerState* owner);
    void OpNew(BytecodeReader& reader, uint8_t* locals);
    //v0.13.1: typeName arms — descriptor argument read and composition
    //composition (implementations beside OpNew).
    void OpTypeNameArg(BytecodeReader& reader, uint8_t* locals);
    void OpTypeNameCompose(BytecodeReader& reader, uint8_t* locals);
    //v0.13.20 Task 10 (spec D-9): the open arm of default(T) — the
    //kind-dispatched zero materialization off the frame's cell
    //(implementation beside the typeName arms in VmExecutorOpsCompose).
    void OpDefaultTypeParam(BytecodeReader& reader, uint8_t* locals);
    void OpNullCheck(BytecodeReader& reader, uint8_t* locals);
    void OpCopyStruct(BytecodeReader& reader, uint8_t* locals);
    //Record stabilization: same operand layout as OP_CopyStruct, but the
    //dst slot's existing record is overwritten in place (establish on a
    //null dst handle). Implementation beside OpCopyStruct.
    void OpCopyStructInPlace(BytecodeReader& reader, uint8_t* locals);
    void OpAllocArrayN(BytecodeReader& reader, uint8_t* locals);
    //v0.12.7 Task 11: create the slice-subscript view (OP_MakeArrayView)
    //— normalize staged endpoints/steps, fold scalar axes into the
    //offset, allocate the depth-one view. Contract at the implementation.
    void OpMakeArrayView(BytecodeReader& reader, uint8_t* locals);
    //v0.12.7 Task 11: accumulator of the slice axis fold — the offset
    //(owner space, int64 until the record store) and the kept axes
    //(dims sized to the rank cap; see Config.h).
    struct SliceFoldState {
        int64_t offset = 0;
        int32_t newDims[64] = {};
        int32_t newStrides[64] = {};
        uint8_t viewRank = 0;
    };
    //Fold helpers of OpMakeArrayView (static members so they can raise
    //through the executor's private family; see the implementation).
    static void FoldSliceAxes(VmExecutor* e, uint16_t rank,
        uint16_t paramsBase, const uint8_t* locals, uint8_t baseKind,
        const std::vector<int32_t>& record, SliceFoldState& st);
    static void FoldOneSliceAxis(VmExecutor* e, uint16_t axis,
        uint32_t bits, const int32_t* dims, const int32_t* strides,
        const uint8_t* locals, uint16_t paramsBase, SliceFoldState& st);
    //Stage-3 D3: assemble a rank>=2 array from staged row handles (the
    //dynamic-shape initializer arm); contract at the implementation.
    void OpAssembleArrayN(BytecodeReader& reader, uint8_t* locals);
    //Validation pass of OpAssembleArrayN: null/kind/row-rank gates plus
    //the shared per-level width check, and the handle/dims snapshot the
    //allocation consumes.
    void SnapshotAssembleRows(const uint8_t* locals, uint16_t elemSlotBase,
        uint16_t rowCount, uint8_t rank, std::vector<int32_t>& rowHandles,
        int32_t* dims);
    //Row-payload copy of OpAssembleArrayN (see the implementation).
    void CopyAssembleRows(int32_t heapIdx,
        const CompiledArrayType& arrayType,
        const std::vector<int32_t>& rowHandles);
    //Device-arm twin: every element resolves through its row's OWNER
    //residency (device owners read through the hooks' one-element
    //transfer); numeric elements only.
    void CopyAssembleRowsDevice(int32_t staging,
        const CompiledArrayType& arrayType,
        const std::vector<int32_t>& rowHandles);
    //View-row arm of the copy: every element runs through the affine
    //map into the row's owner payload (see the implementation).
    void CopyAssembleViewRow(int32_t heapIdx, size_t rowSlot,
        size_t rowElems, size_t destBase, size_t rowOrdinal,
        const CompiledArrayType& arrayType, size_t cells,
        bool structElems);
    void OpLoadElementN(BytecodeReader& reader, uint8_t* locals);
    void OpStoreElementN(BytecodeReader& reader, uint8_t* locals);
    void OpLoadElementFlat(BytecodeReader& reader, uint8_t* locals);
    void OpArrayShape(BytecodeReader& reader, uint8_t* locals);
    void OpArrayLength(BytecodeReader& reader, uint8_t* locals);
    //v0.12.7 Task 3: boundary rank check — the runtime half of the
    //promise model. Null passes through; a rank mismatch (or a non-array
    //handle flowed through Object) raises the catchable
    //InvalidCastException.
    void OpCheckArrayRank(BytecodeReader& reader, uint8_t* locals);
    //v0.12.7 Task 5: the Object→array downcast check (`o as int[]`) —
    //null passes through; a non-array handle or an arrayTypes-row
    //mismatch (rank or element type) raises the catchable
    //InvalidCastException.
    void OpCheckArrayType(BytecodeReader& reader, uint8_t* locals);
    //v0.12.7 Task 4: the unannotated Array<E> spelling's element pair —
    //the record rank is unknown to the compiler, so the source-written
    //coordinate count verifies at run time (catchable OOB on mismatch).
    void OpLoadElementDyn(BytecodeReader& reader, uint8_t* locals);
    void OpStoreElementDyn(BytecodeReader& reader, uint8_t* locals);
    //Shared prologue of the element op family: resolves the base slot
    //and rejects a null or non-array-typed base (the kind gate is a
    //compiler invariant violation, so uncatchable).
    int32_t ResolveElementArrayBase(uint16_t arr, uint8_t* locals,
                                    const char* opcode);
    //v0.12.7 Task 4: `Array(dims)` — the rank is dims.length() and the
    //extents are the dims payload, validated through AllocArrayOnHeap.
    void OpAllocArrayDyn(BytecodeReader& reader, uint8_t* locals);
    //v0.14.22 D-2/D-3: the single coordinate normalization shared by the
    //language's subscript positions — a negative position counts from the
    //end (one add, never clamped: -len-1 stays negative and fails the
    //caller's own bounds gate). int64 in/out so each site tests and
    //addresses with the result without a narrowing step; no bounds
    //decision lives here — exception class and wording stay per-site.
    static int64_t WrapSubscriptIndex(int64_t idx, int64_t len);
    //Row-major element address shared by the element op family: per-dim
    //wrap + bounds check (catchable OOB naming the dimension), then the
    //flat index in OWNER payload space — an owning record folds computed
    //row-major strides from offset 0, a view folds its recorded strides
    //from its recorded offset. The caller has already gated
    //null/kind/rank.
    int64_t ElementFlatAddress(const std::vector<int32_t>& slot,
        uint8_t kind, uint16_t rank, uint16_t idxBase, uint8_t* locals);
    //Dual-shape payload window: owning records carry the payload at
    //their own padded header, view records in their OWNER's payload
    //(the depth-one peel invariant). Returns the record owning the
    //cells and its payload base; the caller must not hold either
    //across a heap-growing call.
    std::vector<int32_t>& ElementPayloadRecord(
        std::vector<int32_t>& slot, uint8_t kind, size_t& payloadBaseOut);
    //v0.13.9 phase ③: read a byref pair from a frame slot and validate
    //the dereference window [cell, cell+cells) against the base record.
    //Returns the base handle, writes the validated cell through cellOut;
    //a corrupt pair (stale handle or out-of-range window) is an
    //uncatchable invariant — the emitter only produces pairs the RefOf*
    //family validated at build time.
    int32_t ByrefTarget(uint16_t slotOff, uint8_t* locals, size_t cells,
                        const char* opName, size_t& cellOut);
    //Affine address of the flat-eth element (row-major over the record's
    //own dims) of a VIEW record, in owner payload space. Callers bound
    //flat by the record's elemCount first.
    int64_t ViewFlatElementAddress(const std::vector<int32_t>& view,
                                   int64_t flat) const;
    //Stores through a spanning broadcast axis are not definable (more
    //than one logical index folds onto one owner cell — silent alias
    //corruption); reject them once over all axes at store entry. The
    //check keys on aliasing (stride 0 AND dim > 1), not on the stride
    //encoding alone: a size-1 axis addresses one cell through any
    //stride and stays writable. Loads are fine: broadcast reads repeat
    //the target cell.
    void RejectZeroStrideStore(const std::vector<int32_t>& slot,
                               uint8_t rank);
    void OpBox(BytecodeReader& reader, uint8_t* pResult);
    void OpUnbox(BytecodeReader& reader, uint8_t* pResult);
    //v0.13.15: the struct box/unbox pair (design D-G/D-H/D-K). The box
    //resolves the struct row from the source record's own stamp and
    //deep-copies into an independent [RTK_Struct, structIdx, copy]
    //record; the unbox verifies identity against the operand's struct
    //row and deep-copies the payload out, raising the catchable
    //InvalidCastException on every mismatch (no null form, D-H).
    void OpUnboxStruct(BytecodeReader& reader, uint8_t* pResult);
    void BoxStructAccumulator(uint8_t* pResult);
    void UnboxStructFromSlot(uint16_t structIdx, uint8_t* pResult);
    //v0.13.15 Task 11: the Object-slot outbound cast pair (accumulator
    //channel like the box family). The interface arm walks the operand
    //class chain's implements edges — an edge resolving to the target
    //face row admits, bare or instantiated alike (an interface's extends
    //closure is itself: NLang interfaces declare no extends clause), and
    //every non-class Object citizen (boxed/array/func) fails as a
    //catchable InvalidCastException, membership being false rather than
    //a host error; null passes. The func arm matches the func record's
    //resolved signature (the erased row's, substituted through the
    //record's instantiation descriptor) against the TypeDesc constant
    //pool's target — param count, per-position ref flags, then leaves
    //by canonical spelling; null passes, anything else raises the
    //catchable family.
    void OpCheckCastInterface(BytecodeReader& reader, uint8_t* pResult);
    void OpCheckCastFunc(BytecodeReader& reader, uint8_t* pResult);
    //v2.29 (0.13.15): the outbound pair's shared helpers — the
    //catchable-raise construction (both spellings ride one
    //InvalidCastException), the protocol-citizen reject both arms
    //print the same way, the class-chain membership walk, the func
    //record's erased-row resolution and instantiation environment, the
    //record's user-facing signature render (declared formals — the
    //this slot is not a formal), the non-func operand reject, and the
    //count/ref/spelling compare.
    std::function<void(const std::string&)> OutboundCastRejectTo(
        const std::string& expectedSpelling);
    void RaiseProtocolCitizenReject(
        int32_t heapIdx,
        const std::function<void(const std::string&)>& fail) const;
    bool ClassChainImplementsFace(int32_t classIdx, uint16_t faceIdx) const;
    int32_t ResolveFuncRecordTarget(
        const std::vector<int32_t>& rec);
    std::vector<TypeArgDesc> FuncRecordInstantiationEnv(
        const std::vector<int32_t>& rec, const CompiledFunction& erased);
    size_t RenderFuncRecordArgs(const CompiledFunction& erased,
        const std::vector<TypeArgDesc>& env,
        std::vector<TypeArgDesc>& gotArgs) const;
    //v0.13.16 Task 14: the display-only order rotation of a func
    //signature — the wire order (params in declaration order, return
    //last) becomes the user-facing order (return first, the order the
    //descriptor channel spells and users declare). Comparison sites
    //keep the wire order as their contract; only diagnostics rotate.
    //An empty vector is returned unchanged (the arm's defense).
    static std::vector<TypeArgDesc> FuncArgsUserFacingOrder(
        const std::vector<TypeArgDesc>& wireArgs);
    void RejectNonFuncOperand(
        int32_t heapIdx, uint8_t slotKind,
        const std::function<void(const std::string&)>& fail) const;
    bool FuncRecordMatchesTarget(const TypeDesc& target,
        const std::vector<TypeArgDesc>& targetArgs,
        const std::vector<ParamTypeDesc>& paramDescs,
        const std::vector<TypeArgDesc>& gotArgs,
        size_t declaredParams) const;
    //v0.13.15: the generic-body Object entry's descriptor-dispatched box
    //— the frame's ordinal-th type argument decides the normalization
    //(scalar/string box, struct boxes as an independent copy, reference
    //kinds pass the handle through). NOT the container boundary: struct
    //elements stay raw records there, uniform with the static path.
    void OpBoxObjectTypeArg(BytecodeReader& reader, uint8_t* pResult);
    //0.13.1a Task 5: the descriptor-dispatched container-boundary
    //normalization pair (the uniform-T-representation invariant) —
    //the executing frame's ordinal-th type argument decides whether
    //the accumulator's value crosses the erased-container boundary
    //through the box or passes through as the handle.
    void OpBoxTypeArg(BytecodeReader& reader, uint8_t* pResult);
    void OpUnboxTypeArg(BytecodeReader& reader, uint8_t* pResult);
    //The shared OpBox/OpUnbox bodies over an explicit tag (the static
    //opcodes read theirs from the operand byte, the descriptor-
    //dispatched pair from the frame context).
    void BoxAccumulatorAs(uint8_t typeTag, uint8_t* pResult);
    void UnboxAccumulatorAs(uint8_t expectedTag, uint8_t* pResult);
    void OpCheckCast(BytecodeReader& reader, uint8_t* locals,
                     uint8_t* pResult);
    //v0.14.31: OP_IsType — the accumulator's handle against a TypeDesc
    //constant row; null and every non-matching shape yield false. Boxed
    //scalars compare their payload tag, references reuse the same
    //predicate the as-T binding runs.
    void OpIsType(BytecodeReader& reader, uint8_t* pResult);
    //v0.13.1: a cast's descriptor row → target descriptor (static rows
    //pre-interned; composition record rows compose against the executing frame's
    //context cell — 0.13.1a unified the compose source onto the frame).
    GenericInstDescriptor* CastTargetDescriptor(uint16_t descIdx);
    //v0.13.1 D5: stamp an array allocation's element instantiation
    //descriptor on the record's heap slot (0xFFFF = nothing to stamp).
    void StampElemDescriptor(int32_t heapIdx, uint16_t descIdx);
    //v0.13.1 D5: an array record's element instantiation descriptor —
    //the owning record's stamp, or its owner's through a view (views
    //validate their element kind against the owner at creation).
    const GenericInstDescriptor* ArrayElemDescriptorOf(int32_t heapIdx);
    //v0.13.1 D5: does the record's element satisfy the Array<E> face
    //target's type argument? (See VmExecutorOpsArrayCheck.cpp for the
    //two-tier comparison — the erased row cannot subdivide templates.)
    bool ArrayElemMatchesTarget(int32_t heapIdx,
                                const GenericInstDescriptor& target);
    //v0.13.1 D6: the argument-descriptor form of the element check —
    //the as-T array arm dispatches without a face-target descriptor row.
    bool ArrayElemArgMatchesTarget(int32_t heapIdx, const TypeArgDesc& arg);
    bool FuncArrayRowMatchesSignature(const CompiledArrayType& row,
                                      const std::vector<TypeArgDesc>& nested);
    //v0.13.1 D5: the record's element type spelling for cast diagnostics.
    std::string ArrayElemSpellingOf(int32_t heapIdx);
    //v0.13.1 D5: the element-instantiation tail of a matching
    //OP_CheckArrayType row (0xFFFF never reaches here).
    void CheckArrayTypeElemDescriptor(int32_t heapIdx, uint16_t descIdx);
    //v0.13.1 D6, 0.13.1a D3: the executing frame's ordinal-th type
    //argument — the kind the T operations dispatch on. v0.13.20 Task 5:
    //ordinal bit 7 routes the read to the frame's method-own cell
    //(the stripped low 7 bits index it); plain ordinals stay on the
    //owner context cell as before.
    const TypeArgDesc& ContextTypeArgOf(uint8_t ordinal);
    //0.13.1a D1: the executing frame's instantiation context — the
    //cell every T operation and composition-record read. Null for
    //non-generic frames and erased-row degradation.
    const GenericInstDescriptor* ContextInstDescOf() const {
        return EvalStack().back().instDesc;
    }
    //v0.13.20 Task 5: the executing frame's method-own context — the
    //cell every bit-7-ordinal read and own-row composition resolves.
    //Null for frames without a method-own table.
    const GenericInstDescriptor* ContextOwnDescOf() const {
        return EvalStack().back().ownDesc;
    }
    //v0.13.1 D6: two T-typed slot values under the resolved kind, each
    //kind mirroring its dedicated equality opcode.
    bool TypeArgValuesEqual(const TypeArgDesc& arg, const uint8_t* lhs,
                            const uint8_t* rhs);
    //v0.13.1 D6: OP_Eq_T/OP_Ne_T — the kind-dispatched comparison
    //(0xFFFF marks the null-literal side).
    void OpTypeParamEquality(BytecodeReader& reader, uint8_t* locals,
                             OpCode op);
    //v0.13.19 D-3 (Task 6): OP_Add_T/OP_Sub_T/OP_Mul_T/OP_Div_T/
    //OP_Mod_T — the kind-dispatched arithmetic on a number-constrained
    //T (the resolver admits the shape only under that constraint); each
    //kind's arm is its dedicated opcode's registry row impl, the div/
    //mod zero-divisor exception included.
    void OpTypeParamArithmetic(BytecodeReader& reader, uint8_t* locals,
                               OpCode op);
    //v0.13.19 D-3 (Task 6): OP_Neg_T — the unary-minus arm of the
    //family above (no rhs operand).
    void OpTypeParamNegate(BytecodeReader& reader, uint8_t* locals);
    //v0.13.19 D-3 (Task 7): OP_Lt_T/OP_Le_T/OP_Gt_T/OP_Ge_T — the
    //kind-dispatched relational comparison on an ordered-family-
    //constrained T (the number family's kinds are inside ordered). The
    //caller emits the precedented binary-tail shape (dst == lhs): the
    //handler reads both operands in full before writing the verdict,
    //so the alias never observes a half-written result.
    void OpTypeParamRelational(BytecodeReader& reader, uint8_t* locals,
                               OpCode op);
    //v0.13.21 Task 6: OP_BitAnd_T/OP_BitXor_T/OP_BitOr_T — the T
    //bitwise family over the concrete bitwise tables (result = T, the
    //arithmetic arm's fold shape); OP_BitNot_T its complement arm. A
    //float/double instantiation has no bitwise row — the concrete
    //family's named error through the catchable channel.
    void OpTypeParamBitwise(BytecodeReader& reader, uint8_t* locals,
                            OpCode op);
    void OpTypeParamBitNot(BytecodeReader& reader, uint8_t* locals);
    //v0.13.21 Task 6: OP_CheckLiteralDomain — the mixed-pair guard:
    //validate the literal against the ordinal-th type argument's kind
    //and rewrite the slot into that kind's representation; an
    //out-of-domain literal raises the catchable DomainException.
    void OpCheckLiteralDomain(BytecodeReader& reader, uint8_t* locals);
    //v0.13.1 D6: OP_TypeArg_to_str — the kind's own render on the
    //accumulator's T value.
    void OpTypeArgToStr(BytecodeReader& reader, const uint8_t* locals,
                        uint8_t* pResult);
    //v0.13.1 D6: OP_As_TypeParam — `x as T` decided by the receiver's
    //type argument kind (the accumulator holds the value in and out).
    void OpAsTypeParam(BytecodeReader& reader, const uint8_t* locals,
                       uint8_t* pResult);
    //v0.13.1 D6: the reference-operand arms — string handle identity,
    //struct row, class super chain + instantiation, interface
    //implements membership (v0.13.16 Task 6), array rank + element,
    //and the func signature arm (v0.13.16 Task 8).
    bool AsReferenceMatchesArg(const TypeArgDesc& arg, int32_t heapIdx,
                               size_t slot, uint8_t slotKind);
    //v0.13.16 Task 8 (D-2): the func binding's arm of
    //AsReferenceMatchesArg — the operand record's erased signature
    //renders through its instantiation environment and compares against
    //the bound nested tree (the return-first D-1 order adapts to the
    //record side's params-then-return order here) through the shared
    //judgment body FuncRecordMatchesTarget.
    bool AsFuncMatchesArg(const TypeArgDesc& bound, int32_t heapIdx,
                          size_t slot);
    //v0.13.1 D6: the boxed-operand arm — tag match against the argument's
    //resolved kind, then the OP_Unbox payload extract.
    bool AsBoxedToArg(const TypeArgDesc& arg, size_t slot, uint8_t* pResult);
    //v0.13.1 D6, v0.13.16 Task 10: the class operand's instantiation
    //proof — a descriptor compares its spelling; a bare binding keeps
    //the row passthrough; an instantiated binding demands the F-C1
    //environment proof from a descriptor-less operand (the leaf anchor
    //mirrors CheckCastLeafAnchor).
    bool ClassInstantiationMatches(int32_t heapIdx, const TypeArgDesc& arg);
    //v0.13.16 Task 14: the func operand's own spelling — the record's
    //signature rendered through the AsFuncMatchesArg chain in the
    //user-facing order, so the binding arm's "got" side matches the
    //direct OP_CheckCastFunc channel byte for byte.
    std::string FuncRecordSpellingOf(const std::vector<int32_t>& rec);
    //v0.13.1 D6: the as-T diagnostics — the operand's kind spelling and
    //the catchable InvalidCastException naming both sides.
    std::string AsOperandSpellingOf(int32_t heapIdx);
    void RaiseAsTypeParamMismatch(const TypeArgDesc& arg, int32_t heapIdx);
    //The instantiation-matching tail of OpCheckCast (0xFFFF skips).
    //targetClassIdx is the already-passed row-check target — the erased
    //row the generic-base anchor resolves against (v0.13.15 C2).
    void CheckCastInstantiation(uint16_t descIdx, int32_t heapIdx,
                                uint16_t targetClassIdx);
    //v0.13.16 Task 7: the instantiated-target tail of
    //OpCheckCastInterface (0xFFFF skips — a bare face's identity is
    //its row, the membership that already passed) — the descriptor
    //row's bound arguments prove through the implements-edge
    //environment walk, the same single entry the as-T arm runs.
    void CheckCastInterfaceInstantiation(uint16_t descIdx,
        int32_t heapIdx, uint16_t faceIdx, int32_t operandClassIdx);
    //One wire TypeDesc argument's runtime form for the generic-base
    //chain (v0.13.15 C2): keyword leaves through the shared vocabulary
    //table, the rest through the link-key arm. Throws on a kind no
    //base-argument position admits.
    TypeArgDesc EdgeArgToTypeArg(const TypeDesc& td) const;
    //The link-key arm of EdgeArgToTypeArg: a thin dispatcher over the
    //per-kind helpers below. Declared leaves spell their row key (=
    //the descriptor spelling, the two-key contract's producer side),
    //nested instantiations recurse, and the func/List/Dict/NonSerialized
    //kinds convert through their dedicated arms (v0.13.16 Task 9);
    //anything else is a kind no base-argument position admits.
    TypeArgDesc EdgeArgLinkKeyToTypeArg(const TypeDesc& td) const;
    //A table-row leaf argument: the row-key spelling, its runtime kind,
    //and the row that carries the identity (the serializer's T-field
    //arms and the as-T membership walks read it). Interfaces file under
    //their own kind with their row since Task 9 — the RTK_Class
    //disguise starved those consumers of the row; enums spell their
    //row name but resolve as the erased int32 the value layer keeps.
    TypeArgDesc EdgeRowArgOf(const std::string& name, uint8_t kind,
                             int32_t row) const;
    //A nested instantiation head: the template's row name with the
    //argument tree converted recursively. An interface head keeps its
    //own kind and row (the loader's ResolveTemplateHead pair) — the
    //class-kind disguise this arm used to file forged a class row out
    //of an interface.
    TypeArgDesc EdgeInstArgOf(const TypeDesc& td) const;
    //An array argument: the element converts recursively and the
    //spelling is the canonical array form (rank commas included) —
    //the nested element is dispatch structure, never part of the
    //render (the CanonicalArgSpelling rule).
    TypeArgDesc EdgeArrayArgOf(const TypeDesc& td) const;
    //A func type argument: the keyword builtin template, rowless under
    //its native RTK_Func kind (the loader's kFuncTemplateKey pair).
    //The wire speaks params in declaration order with the return last;
    //the descriptor channel spells the return first (D-1), so this is
    //the wire side's one order adaptation ([P1..Pn, R] into [R,
    //P1..Pn]) — the bound side adapts the same seam in
    //AsFuncMatchesArg.
    TypeArgDesc EdgeFuncArgOf(const TypeDesc& td) const;
    //A builtin container instantiation (List/Dict): the wire kind
    //carries no row, so the face-class row resolves at runtime through
    //the bare-or-unique-suffix bridge (the same lookup the loader's
    //ResolveTemplateHead runs) and the spelling is the builtin leaf
    //name. Elements convert recursively in wire order, which is the
    //descriptor channel's order too (T; K, V).
    TypeArgDesc EdgeContainerArgOf(const TypeDesc& td) const;
    //The depth cap's degrade marker (RTK_NonSerialized): the wire
    //dropped the argument's structure, so no position can be proven.
    //The answer is a never-matching sentinel, not a host error — the
    //"?" spelling is diagnostic-only (identifiers cannot carry "?", so
    //no real argument spells it) and every comparison against a real
    //tree fails, turning the cast sites' verdict catchable; the kind
    //lets the wire-to-wire comparison (the func signature arm) reject
    //the position outright.
    TypeArgDesc EdgeNonSerializedArgOf() const;
    //Substitute one type argument against a binding environment (the
    //leaf step of the threaded substitution, v0.13.15): a parameter
    //leaf reads its ordinal's binding, a nested tree substitutes
    //recursively, everything else passes through. An open position with
    //no binding raises — the compiler refuses every shape that could
    //reach one. Shared by the generic-base chain and the func-record
    //signature check (Task 11).
    static TypeArgDesc SubstituteTypeArg(const TypeArgDesc& arg,
                                        const std::vector<TypeArgDesc>& env);
    //The threaded substitution environment (v0.13.15 C2, spec D-E): the
    //leaf row's parameter bindings seed from the operand's own
    //descriptor, each v2.27 superclass edge rebinds the row it enters
    //with the accumulated environment substituted in, and the anchor
    //row's bindings come out in outBindings. The anchor row sits on the
    //erased chain by construction (the row check passed), so false
    //means corrupt state — the caller raises the host error.
    bool ResolveGenericEnvironment(int32_t operandClassIdx,
        const std::vector<TypeArgDesc>& leafBindings,
        uint16_t targetClassIdx, std::vector<TypeArgDesc>& outBindings);
    //Per-argument identity of the anchor bindings against the target's
    //arguments: canonical spellings are unique per identity, so a
    //tree-complete string compare of both sides is the whole check.
    bool BoundArgsMatch(const std::vector<TypeArgDesc>& targetArgs,
                        const std::vector<TypeArgDesc>& bindings) const;
    //v0.13.16 Task 7 (D-2④): the implements-edge environment walk —
    //the instantiated interface binding's argument proof. The operand
    //heap record's class chain walks with the environment threaded
    //through the superclass edges (ResolveGenericEnvironment's rebind
    //rules); every anchor edge resolving to the bound face row
    //substitutes its open positions through the row's environment and
    //compares per position — a mismatching edge is no verdict (a row
    //may carry several to the one face and an ancestor's edge may
    //prove what a descendant's own cannot, rev-t7 F-1). The operand's
    //own instantiation seeds from its per-object descriptor; an
    //unresolved open position answers "no" (the wrapper raises the
    //catchable InvalidCastException). Single entry — Task 10/11/12
    //consume the same walk.
    bool ImplementsEdgeArgsMatch(int32_t heapIdx,
                                 const TypeArgDesc& bound) const;
    //The anchor-edge argument comparison of the walk above: one edge's
    //wire arguments substituted through the row's environment, then
    //BoundArgsMatch against the bound arguments.
    bool ImplementsEdgeArgsResolve(const TypeDesc& edge,
        const std::vector<TypeArgDesc>& env,
        const std::vector<TypeArgDesc>& bound) const;
    //Leaf-name rendering of one instantiation for the user-facing cast
    //message ("Box<Cat>") — the row-check arm's leaf convention
    //(LeafNameOfKey) applied to the argument tree.
    static std::string LeafSpellingOfArgs(
        const std::string& templateName,
        const std::vector<TypeArgDesc>& args);
    //The leaf==anchor arm of the cast tail: the erasure model gives
    //same-named generic templates of different packages one shared row,
    //so the leaf descriptor's qualified head spelling is the
    //distinguishing fact; raises on a mismatch, passes through without
    //a descriptor (the D6 ClassInstantiationMatches rule).
    void CheckCastLeafAnchor(const GenericInstDescriptor& target,
                             const GenericInstDescriptor* leaf);
    //The class a checked-cast operand dispatches on: a class record's
    //own header; boxed values and arrays (owned or view) resolve their
    //protocol roots (Object / the Array face — spec 4.1, final-review
    //I1). Non-class, non-Object kinds have no row (host error).
    int32_t CastOperandClassIndex(int32_t heapIdx) const;
    //True when the class at actualClassIdx is targetClassIdx or a
    //subclass of it — the super-chain walk OpCheckCast checks. Exact
    //mirror of the historical inline loop (range-breaks included).
    bool ClassMatchesTarget(int32_t actualClassIdx,
                            uint16_t targetClassIdx) const;
    void OpThrow(BytecodeReader& reader, uint8_t* locals);
    void OpRethrow();
    void OpPopHandler();

    //Deep-copy a struct from srcHeapIdx to a new heap slot (the read
    //walk + allocate + publish establish path). Cell-granularity — no
    //record-level lock (see the m_slotKinds block). Returns the new
    //heap index.
    int32_t DeepCopyStruct(int32_t srcHeapIdx, uint16_t structIdx);

    //Record stabilization (v0.13.9 phase ②): overwrite dst's existing
    //cells in place from src, following DeepCopyStruct's member rule
    //(struct-typed fields recurse into the EXISTING dst sub-records;
    //everything else copies the cell as-is). Zero allocation — callers
    //must guarantee dst's record already exists. dst and src trees are
    //type-level disjoint (a record cannot be its own subtree), so no
    //snapshot copy is needed.
    void CopyStructCellsInPlace(int32_t dstHeapIdx, int32_t srcHeapIdx,
                                uint16_t structIdx);

    //Serialize all fields of a struct to a byte sink.
    //Recursive over nested struct, class and array fields (class via
    //SerializeClassFields — Phase 8c; array via SerializeArrayRecord —
    //v0.12.7 Task 13). Depth limit guards against pathological cycles.
    //Writer callable signature: void(const uint8_t* p, size_t n)
    template<typename Writer, typename StreamState>
    void SerializeStructFields(int32_t heapIdx, uint16_t structIdx,
        Writer&& write, StreamState& st, int depth = 0);

    //Deserialize fields from a byte source into a freshly-allocated struct.
    //Reader callable signature: void(uint8_t* dst, size_t n) — must throw
    //on short read (EOF). Caller must have pre-allocated root struct via
    //AllocStructOnHeap; nested struct slots are allocated here.
    template<typename Reader, typename StreamState>
    void DeserializeStructFields(int32_t heapIdx, uint16_t structIdx,
        Reader&& read, StreamState& st, int depth = 0);

    //Phase 8c class serialization helpers. Declarations only — definitions
    //are added in Task 4. StreamState is templated so the same helper works
    //for both ByteStreamState and FileStreamState without a common base.
    template<typename Writer, typename StreamState>
    void SerializeClassFields(int32_t heapIdx,
        Writer&& write, StreamState& st, int depth);

    template<typename Reader, typename StreamState>
    void DeserializeClassFields(uint16_t declaredClassIdx, int32_t& outHeapIdx,
        Reader&& read, StreamState& st, int depth,
        bool declaredRowIsInterface = false);

    //Len-prefixed string field body shared by every string arm of the
    //serialization templates (definitions in VmExecutorSerStruct.h —
    //the struct half of the ser family, split from VmExecutorSer.h in
    //v0.13.16).
    template<typename Writer>
    void WriteStringBody(const std::string& s, Writer&& write);

    template<typename Reader>
    int32_t ReadStringBody(Reader&& read);

    //v0.13.1 D3: instantiation-aware serialization (definitions in
    //VmExecutorSerInstDesc.h). The class-ref head carries the table key
    //plus the descriptor spelling; the T-field arms dispatch through
    //the receiver's instantiation argument.
    template<typename Writer>
    void WriteClassRefHead(const std::string& className,
        const GenericInstDescriptor* instDesc, Writer&& write);

    template<typename Reader>
    void ReadClassRefHead(Reader&& read, std::string& classNameOut,
        GenericInstDescriptor*& instDescOut, const CompiledModule& module);

    template<typename Writer, typename StreamState>
    void SerializeTypeArgField(int32_t heapIdx, uint16_t ordinal,
        uint16_t declaringRowIdx, const std::vector<int32_t>& slot,
        size_t cellOffset, Writer&& write, StreamState& st, int depth);

    template<typename Reader, typename StreamState>
    void DeserializeTypeArgField(int32_t heapIdx, uint16_t ordinal,
        uint16_t declaringRowIdx, size_t cellOffset, Reader&& read,
        StreamState& st, int depth);

    //v0.13.15 D-E2: the per-kind payload switches the field wrappers
    //delegate to after the environment resolves the field's argument —
    //one write, one read, mirroring each other arm by arm (definitions
    //in VmExecutorSerInstDesc.h).
    template<typename Writer, typename StreamState>
    void WriteTypeArgPayload(const TypeArgDesc& arg,
        const std::vector<int32_t>& slot, size_t cellOffset,
        Writer&& write, StreamState& st, int depth);

    template<typename Reader, typename StreamState>
    void ReadTypeArgPayload(const TypeArgDesc& arg, int32_t heapIdx,
        size_t cellOffset, Reader&& read, StreamState& st, int depth);

    //v0.13.16: the per-kind payload arms the dispatchers above route to
    //— one small helper per arm, write and read mirroring arm by arm (the
    //string and array arms stay inline in the dispatchers: each is one
    //call into the shared ser functions). Definitions in
    //VmExecutorSerInstDesc.h.
    template<typename Writer>
    void WriteTypeArgScalar(const TypeArgDesc& arg,
        const std::vector<int32_t>& slot, size_t cellOffset,
        Writer&& write);
    template<typename Writer, typename StreamState>
    void WriteTypeArgStruct(const TypeArgDesc& arg,
        const std::vector<int32_t>& slot, size_t cellOffset,
        Writer&& write, StreamState& st, int depth);
    template<typename Writer, typename StreamState>
    void WriteTypeArgClass(int32_t heapIdx,
        Writer&& write, StreamState& st, int depth);

    template<typename Reader>
    void ReadTypeArgScalar(const TypeArgDesc& arg, int32_t heapIdx,
        size_t cellOffset, Reader&& read);
    template<typename Reader, typename StreamState>
    void ReadTypeArgStruct(const TypeArgDesc& arg, int32_t heapIdx,
        size_t cellOffset, Reader&& read, StreamState& st, int depth);
    template<typename Reader, typename StreamState>
    void ReadTypeArgClass(const TypeArgDesc& arg, int32_t heapIdx,
        size_t cellOffset, Reader&& read, StreamState& st, int depth);
    template<typename Reader, typename StreamState>
    void ReadTypeArgInterface(const TypeArgDesc& arg, int32_t heapIdx,
        size_t cellOffset, Reader&& read, StreamState& st, int depth);

    //One T field's argument, resolved through the threaded substitution
    //environment from the receiver's row up to the field's declaring row
    //(see VmExecutorOpsCastEnv.cpp).
    bool ResolveTFieldArg(int32_t operandClassIdx,
        const std::vector<TypeArgDesc>& leafBindings,
        uint16_t declaringRowIdx, uint16_t ordinal, TypeArgDesc& outArg);

    //v0.12.7 Task 13: array content serialization — writeObject's array
    //arm and the array fields of struct/class graphs. Tag 3 in the
    //class-ref tag space; the payload is self-describing (elemKind,
    //struct element name, rank, dims) so readArray rebuilds owning
    //records without an external type literal. A view record
    //materializes first (fresh owning copy, logical content).
    template<typename Writer, typename StreamState>
    void SerializeArrayRecord(int32_t heapIdx,
        Writer&& write, StreamState& st, int depth);
    template<typename Writer>
    void WriteArrayHeader(const CompiledArrayType& at,
        const std::vector<int32_t>& slot, Writer&& write);
    template<typename Writer, typename StreamState>
    void WriteArrayElements(const CompiledArrayType& at,
        const std::vector<int32_t>& slot, Writer&& write,
        StreamState& st, int depth);

    template<typename Reader, typename StreamState>
    int32_t DeserializeArrayRecord(Reader&& read, StreamState& st,
        int depth);
    //The tag-dispatch tail behind DeserializeArrayRecord; class-field
    //reader positions that already peeked the tag (tag 3 there) enter
    //here directly.
    template<typename Reader, typename StreamState>
    int32_t DeserializeArrayRecordTagged(uint8_t tag, Reader&& read,
        StreamState& st, int depth);
    template<typename Reader>
    void ReadArrayHeader(Reader&& read, uint8_t& elemKindOut,
        uint16_t& elemTypeIdxOut, uint8_t& rankOut, int32_t* dimsOut);
    template<typename Reader, typename StreamState>
    void ReadArrayElements(int32_t heapIdx, uint8_t elemKind,
        uint16_t elemTypeIdx, int32_t elemCount, Reader&& read,
        StreamState& st, int depth);

    //Final-review C4: boxed values in Object-typed positions — tag 4 in
    //the class-ref tag space. Payload: the wrapped kind byte, then a
    //string (length-prefixed), a scalar at the registry width, or a
    //boxed struct (0.13.15: the struct table key by name, mirroring the
    //array header's struct elements, then the payload record through
    //the struct field channel; nested references resolve through the
    //caller's back-ref tables). Boxes are immutable values: the box
    //itself never takes a back-reference, each read creates fresh.
    template<typename Writer, typename StreamState>
    void WriteBoxedRecord(int32_t heapIdx, Writer&& write,
        StreamState& st, int depth);
    template<typename Reader, typename StreamState>
    int32_t ReadBoxedRecord(Reader&& read, StreamState& st, int depth);
    //0.13.15 (Task 12): the boxed-struct read half of the pair above —
    //the name-keyed row resolution, the payload's deep allocation, the
    //struct field read and the fresh box wrap (extracted for the size
    //budget).
    template<typename Reader, typename StreamState>
    int32_t ReadBoxedStructRecord(Reader&& read, StreamState& st,
        int depth);

    //Materialize a view record into a fresh owning record of the view's
    //dims (per-element affine copy). Returns the new heap index; the
    //view itself is untouched.
    int32_t MaterializeViewRecord(int32_t viewHeapIdx);

    //General row lookup by (elemKind, elemTypeIdx, rank) in the
    //VM-owned full row space (m_arrayTypeRows: module rows first, so
    //declared shapes keep their compile-time indices; the pre-
    //registered overlay tail covers undeclared scalar shapes). A miss
    //names a shape outside the row space — for stream reads this is a
    //legitimate reject (unknown kind, or a struct the reader never
    //declared), and the historical diagnostic stands.
    uint16_t FindArrayTypeDef(uint8_t elemRtk, uint16_t elemTypeIdx,
                              uint8_t rank) const;
    //Build the VM-owned full row space at run bind: copy the module
    //rows, then append the overlay tail (m_arrayTypeRows). Throws if
    //the total would overflow the uint16 row-index cells.
    void BuildArrayRowSpace();

    //Allocate a struct on the heap with recursive nested struct allocation.
    //Returns the heap index.
    //v0.13.21 (M-3): the instantiation descriptor for the receiver stamp —
    //OP_New's twin channel (OpAllocStruct resolves the descIdx row and
    //passes it); nested/default callers keep nullptr.
    int32_t AllocStructOnHeap(uint16_t structIdx,
        GenericInstDescriptor* instDesc = nullptr);
    //v0.13.20 review fix (F3): one T-typed instance field's struct-kind
    //zero record (the documented default under a struct instantiation,
    //a private copy), or -1 when the argument's runtime kind is not
    //struct — AllocClassOnHeap's stamping arm. Resolves the kind with
    //the serializer's T-field dispatch; see the definition for the
    //empty-seed (non-generic subclass of a generic base) note.
    int32_t StructKindFieldZero(uint16_t classIdx,
        GenericInstDescriptor* instDesc, const VmClassLayout::Entry& field);
    //K8 sharding: own-shard lock-free pop, Growth-locked block refill.
    int32_t TakeHeapSlot();
    int32_t TakeStringSlot();
    size_t CurrentShard() const;
    void GrowHeapShardBlockLocked(size_t shard);
    void GrowStrShardBlockLocked(size_t shard);
    //Sweep-only routing of a free heap index to its mapped shard.
    void HeapSweepPush(int32_t idx);

    //Allocate a class object on the heap with recursive field allocation.
    //instDesc (v0.13.1 D1) rides the parallel descriptor array — null
    //for every non-instantiation construction. Returns the heap index.
    int32_t AllocClassOnHeap(uint16_t classIdx,
                             GenericInstDescriptor* instDesc = nullptr);

    //Phase 9b-pre: collection toString helpers. These recurse through
    //nested collections with a depth cap (TOSTRING_DEPTH_LIMIT) to bound
    //output size and prevent runaway recursion on cyclic structures.
    //Returns the formatted result; throws on depth overflow.
    std::string QuoteString(const std::string& s) const;
    std::string FormatHeapValue(int32_t heapIdx, int depth);
    //v0.13.15 (Task 12): one boxed record's toString contribution —
    //strings quoted, scalars through the canonical renderer, struct
    //payloads through RenderStructValue. FormatHeapValue's boxed arm
    //delegates here; both live with the box family
    //(VmExecutorOpsBox.cpp) — every render consumer of the box layout
    //sits in one TU.
    std::string FormatBoxedRecord(int32_t heapIdx, int depth);
    //v0.13.15 (Task 12): a struct record rendered as its user-facing
    //value — LeafName{field=value, ...}, nested struct fields recursing
    //(the same depth cap as FormatHeapValue), strings quoted, reference-
    //shaped fields through FormatHeapValue (a class field's user
    //toString override runs — the execution half makes this non-const,
    //like FormatHeapValue). Shared by the boxed struct's toString
    //(INTR_Object_toString) and the collection/element display.
    std::string RenderStructValue(int32_t structHeapIdx, int depth);
    //0.7.5: canonical scalar renderer — one value in little-endian cell
    //form (lo cell + hi cell; narrow rows ignore hi), formatted through
    //the registry's RnBuiltinDataType row, the same single source
    //OP_Prim_to_str uses. Every boxed payload, array element, heap field
    //and debug-view rendering delegates here — one format decision per
    //kind, family-wide (uint renders unsigned; narrow/long tags no
    //longer fall to "<unknown>").
    std::string FormatScalarValue(uint8_t rtk, int32_t lo, int32_t hi) const;
    std::string FormatArrayElemScalar(int32_t elemVal, uint8_t elemKind,
        int depth);
    void FormatArrayElement(std::string& result,
        const std::vector<int32_t>& slot, size_t off, uint8_t elemKind,
        int cells, int depth);
    //View-record formatting: the same brackets as an owning record over
    //the view's own dims, but every element read runs through the
    //affine map into the owner payload.
    void FormatViewNDLevel(std::string& result,
        const std::vector<int32_t>& view, uint8_t rank, uint8_t level,
        int32_t flat, int32_t viewHeapIdx, uint8_t elemKind, int cells,
        int depth);
    std::string FormatViewArray(int32_t heapIdx, int depth);
    void FormatArrayNDLevel(std::string& result,
        const std::vector<int32_t>& slot, uint8_t rank, uint8_t level,
        size_t& flatIndex, uint8_t elemKind, int cells, int depth);
    std::string FormatArray(int32_t heapIdx, int depth);
    std::string FormatList(int32_t handle, int depth);
    std::string FormatDict(int32_t handle, int depth);
    //Unqualified-name class-row scans over the prelude root: builtins' face
    //classes are keyed bare in every image, a user package's same-name
    //row is package-qualified and must not shadow them. -1 when absent
    //(callers report an invalid class index). ObjectRootClassIdx backs
    //boxed-value dispatch/casts (a boxed record's header holds the
    //wrapped type tag, not a class index); ArrayFaceClassIdx backs
    //array-value dispatch/casts (an array record's header holds its
    //kind byte — spec 4.1: Array<E> <: Object).
    int32_t ObjectRootClassIdx() const;
    int32_t ArrayFaceClassIdx() const;
    //Class index a virtual method call on this receiver dispatches on:
    //a class record by its header, boxed values and arrays (owned or
    //view) by their protocol roots above.
    int32_t ReceiverClassIndex(int32_t heapIdx) const;

    //Invoke virtual toString on a class instance by heap idx, returning
    //the result string. Mirrors OP_CallMethod's vtable walk; used by
    //collection formatters for class-typed elements.
    std::string InvokeVirtualToString(int32_t thisHeapIdx);

    //Execution half of InvokeVirtualToString for a resolved override:
    //synthetic this-only frame, intrinsic dispatch via
    //ExecuteIntrinsic, native records refused (no marshalling), plain
    //methods through a nested RunFrames window. Returns the interned
    //result string (StrVal flattens a cons chain on first read).
    std::string CallToStringOverride(const CompiledFunction& callee,
        int32_t thisHeapIdx, int32_t classIdx);

    //Phase 8d — polymorphism check for class-typed deserialization.
    //Walks superClassIdx chain. Returns true if actualIdx is declaredIdx
    //or a subclass thereof.
    bool IsSubclassOf(uint16_t actualIdx, uint16_t declaredIdx);

    //Allocate an array on the heap.
    //Returns the heap index.
    //The single array-allocation choke point (language opcodes and
    //native creation). Grows m_structHeap via emplace_back, so EVERY
    //reference or pointer into m_structHeap held by the caller is
    //invalidated: read what is needed into locals first, call, then
    //re-index. OpArrayShape once read the source record's dims through
    //a reference held across this call and landed in freed memory.
    //v0.14.x device line: the residency policy for an array mint. The
    //single choke point (AllocArrayOnHeap) serves eight callers with
    //different rulings (spec D2's mechanism/kind gate):
    //  FollowActiveDevice - language creation (sized creation opcodes,
    //      init-list assembly): numeric four-kind arrays mint device
    //      when a device backend is active;
    //  ForceHost          - native minting (newArray/newArrayShaped),
    //      deserialization, view materialization and the shape() helper
    //      mint: I/O buffers and VM-internal metadata stay host.
    enum class ArrayResidency : uint8_t { FollowActiveDevice, ForceHost };
    int32_t AllocArrayOnHeap(uint16_t arrayTypeIdx, uint8_t rank,
        const int32_t* dims,
        ArrayResidency residency = ArrayResidency::ForceHost);
    //The device mint (newArrayResident's path): numeric four-kind +
    //hooks active or raise by name; allocates through the hooks on
    //`device` and stores the device pointer in the record's descriptor
    //cells (the side vector pins the record's device entry to it).
    int32_t AllocDeviceArrayOnHeap(uint16_t arrayTypeIdx, uint8_t rank,
        const int32_t* dims, int32_t device);
    //The spec D2 kind/mechanism gate: true when the mint routes to
    //AllocDeviceArrayOnHeap (numeric four-kind + FollowActiveDevice +
    //active hooks).
    bool FollowActiveDeviceMint(uint16_t arrayTypeIdx,
                               ArrayResidency residency);
    //Device payload helpers (definitions in VmExecutorDeviceArray.cpp):
    //the 64-bit device pointer lives in the record's payload-area
    //descriptor cells.
    void* DevicePayloadOf(int32_t heapIdx) const;
    void SetDevicePayload(int32_t heapIdx, void* devicePtr);
    //Transparent element access on device records (the subscript ops'
    //branch): one-element synchronous transfer through the hooks.
    //elemCell is the ELEMENT index (payload-relative); cellBytes the
    //carrier width; cell receives/reads the 8-byte frame cell (4-byte
    //kinds in the low half, matching the staging convention).
    void DeviceLoadElement(int32_t heapIdx, int64_t elemCell,
        int64_t cellBytes, uint8_t* cell) const;
    void DeviceStoreElement(int32_t heapIdx, int64_t elemCell,
        int64_t cellBytes, const uint8_t* cell) const;
    //Bulk device→host staging (serialization/print/debug paths): one
    //copy into a caller-owned byte buffer.
    void DeviceStageToHost(int32_t heapIdx, void* dst, size_t bytes) const;
    //Bulk host→device landing (the assemble staging twin, toDevice):
    //one copy from a caller-owned host buffer.
    void DeviceStageFromHost(int32_t heapIdx, const void* src,
        size_t bytes) const;
    //The view materialization's device arm: stages the view's owner
    //payload (the owner's WHOLE element space) into `staged` when the
    //owner is device-resident; false (and `staged` empty) when it is
    //host-resident.
    bool StageDeviceOwnerForView(int32_t viewHeapIdx, uint8_t rank,
                                 int cells,
                                 std::vector<int32_t>& staged);
    //The formatter's device arm: stages the record's real payload into
    //`stagedSlot` (a record-shaped local) when it is device-resident;
    //leaves it empty when host-resident.
    void StageDeviceArrayForFormat(int32_t heapIdx,
        std::vector<int32_t>& stagedSlot) const;
    //True when the handle's record carries a device payload.
    bool IsDeviceArray(int32_t heapIdx) const;
    //Per-dim and product validation; raises OutOfBounds. Returns elemCount.
    int32_t ValidateArrayDims(uint8_t rank, const int32_t* dims);
    //Validation half of AllocViewOnHeap (function-size split): target
    //families + depth-one peel + type identity + dims/product + coverage.
    //Returns the peeled OWNED target; carries elemCount out.
    int32_t ValidateViewCreation(uint16_t arrayTypeIdx, uint8_t rank,
        const int32_t* dims, const int32_t* strides, int32_t offset,
        int32_t targetIdx, int32_t& elemCountOut);
    //Element-level type identity: caller's row names the view's rank and
    //the owner's element (rank may differ — slicing changes it).
    void ValidateViewTypeMatch(uint16_t arrayTypeIdx, uint8_t rank,
                               int32_t ownerIdx);
    //Coverage half of the view validation: min/max affine addresses
    //within the owner's element range; raises OutOfBounds.
    void ValidateViewCoverage(uint8_t rank, const int32_t* dims,
        const int32_t* strides, int32_t offset, int64_t ownerCount);

    //GC: mark-sweep garbage collection.
    //Design decisions (see docs/user_manual/en/vm-architecture/garbage-collection-design.md
    //for full rationale):
    //  1. Safepoint-triggered, not allocation-point-triggered.
    //     Why: avoids tracking tempSlot/tempSlot2 references in MarkPhase.
    //  2. Precise scan via LocalDescriptor, not conservative byte scan.
    //     Why: decouples GC from stack frame physical layout (slot stride, alignment).
    //  3. m_slotStructIdx parallel array for struct type identification.
    //     Why: struct objects have no type header; smaller change than adding one.
    //  4. Iterative mark with worklist, not recursive.
    //     Why: avoids stack overflow on deep object chains (e.g. linked lists).
    void CollectGarbage();
    void MarkPhase();
    //2026-09-26 maintainability split: MarkPhase's root scans and per-kind
    //trace arms, extracted as named helpers (definitions in VmExecutorGC.cpp).
    //PushMarked is the mark+enqueue step every arm shares.
    void PushMarked(int32_t idx, std::vector<int32_t>& worklist);
    void MarkFrameLocals(const CallFrame& frame, std::vector<int32_t>& worklist);
    void MarkFrameResult(const CallFrame& frame, std::vector<int32_t>& worklist);
    //Conservative band scan of one frame's evalArea cells (beyond the
    //param slots) — staged call arguments live there with no locals-table
    //entry, so a co-argument's safepoint could otherwise sweep them (the
    //F2 gap). Value-tests each cell in both the string-handle and
    //heap-index domains: over-marking is safe (GC is non-moving), and
    //frame zero-init rejects never-written cells.
    void MarkFrameBand(const CallFrame& frame, std::vector<int32_t>& worklist);
    //v0.13.23 defer: root one frame's deferred-entry snapshot cells. The
    //entries outlive the windows they were staged from (the window gets
    //restaged or reused; the entry keeps the registration copy), so after
    //reuse the entry is the only anchor for the captured objects. Cells are
    //value-tested through TestRootValue — they came from band slots, and a
    //staged window re-staged with a different type makes the mask class of
    //the original slot meaningless; over-marking is safe (GC is non-moving).
    void MarkFrameDeferred(const CallFrame& frame, std::vector<int32_t>& worklist);
    //Both frame-root surfaces — the published carrier stacks (GcStop
    //registry scan) and the registry ctx->frames — under ONE scheduler
    //lock bracket so frame-ownership transfers cannot slip between the
    //arms (K8 Task 7; see the definition for the invariant).
    void ScanFrameRootSurfaces(std::vector<int32_t>& worklist);
    //K1 Slice 6: scheduler root arm — parked/queued contexts' frames
    //(not on any evaluation stack under the steal model) plus each context's
    //Thread object and a Failed context's exception object (join rethrows
    //it by heap idx). Same three frame arms as the running stack.
    void MarkSchedulerRoots(std::vector<int32_t>& worklist);
    //One context's resultCell: conservative both-domain value test for
    //live contexts (the accumulator of the whole root call tree — K8
    //Task 7), kind-classified by resultKind once finished/failed (K3).
    void MarkContextResultCell(const ExecutionContext* ctx,
                               std::vector<int32_t>& worklist);
    //K8 Task 7 product tripwire: every pending delivery destination
    //(channel waiter resultPtr, parked get() joinResultDst) must fall
    //inside one of the frame buffers the root scan just covered — a
    //destination escaping both surfaces means a frame transfer lost
    //its waiter's frame. Runs inside MarkPhase's transfer-freeze
    //bracket on a consistent range list.
    void AuditWaiterDestinationRanges(
        const std::vector<std::pair<const uint8_t*, const uint8_t*>>&
            frameRanges);
    //K2 slice 4: blocking-native local roots (staged cells and created
    //handles) — same dual-domain value test as the frame band.
    void MarkNativeCallRoots(std::vector<int32_t>& worklist);
    //Extension point ③: host-registered roots (host-held reference
    //Values) — same dual-domain value test as the frame band.
    void MarkHostRoots(std::vector<int32_t>& worklist);
    //v0.12.6 Task 9: static-slot cells are roots for their whole
    //module's run — a static field outlives every frame that stored it.
    //Declared-kind routing from the slot table (MarkFrameLocals'
    //discipline); cells are written only by bytecode handlers under the
    //GIL, so the quiescent rendezvous reads them race-free.
    void MarkStaticSlotRoots(std::vector<int32_t>& worklist);
    //Shared value test behind the frame band and the native roots: a
    //true reference is valid in exactly its own domain (string-store
    //handle vs heap idx); a cross-domain hit can only over-mark.
    void TestRootValue(int32_t val, std::vector<int32_t>& worklist);
    void MarkFuncReceiver(int32_t idx, std::vector<int32_t>& worklist);
    //v0.13.15: the worklist parameter — a boxed struct record's payload
    //cell[2] is a traceable record (the independent copy), so the mark
    //arms must enqueue it like every other reference edge.
    void MarkBoxedPayload(int32_t idx, std::vector<int32_t>& worklist);
    void MarkClassFields(int32_t idx, std::vector<int32_t>& worklist);
    //Pre-guard field-root routing: declared kinds whose cell holds
    //something other than a plain struct-heap index (string handle,
    //instantiation-dependent T, display capture base) — true when
    //the kind alone decided the root.
    bool RouteFieldRoot(uint8_t declaredKind, int32_t refIdx,
                        std::vector<int32_t>& worklist);
    void MarkListElements(int32_t idx, std::vector<int32_t>& worklist);
    void MarkDictEntries(int32_t idx, std::vector<int32_t>& worklist);
    void MarkChannelElements(int32_t idx, std::vector<int32_t>& worklist);
    void MarkStructFields(int32_t idx, std::vector<int32_t>& worklist);
    void MarkArrayElements(int32_t idx, std::vector<int32_t>& worklist);
    //v0.12.7: a view record owns no payload — its single reference edge
    //is the owned target (same single-edge shape as MarkFuncReceiver).
    void MarkArrayViewTarget(int32_t idx, std::vector<int32_t>& worklist);
    void SweepPhase();
    void RecycleClassContainerHandles(size_t heapIdx);
    void FreeOwnedStructs(int32_t heapIdx);
    void FreeNestedStructs(int32_t heapIdx, uint16_t structIdx);
    void FreeOwnedArrayStructElements(int32_t heapIdx);
    //The sweep's RTK_Array arm: release a dead device-resident array's
    //payload through the hooks, clear the residency mark, then free the
    //record's struct elements.
    void FreeDeadArrayRecord(int32_t heapIdx);
    //v0.16.27 rider (native_array_abi leak): a device-resident record
    //still marked when the executor dies strands its mirror in the
    //backend — the sweep only releases DEAD records. ~VmExecutor walks
    //every live mark and frees it exactly once (mint is the sole
    //producer, the sweep's free the sole other releaser and it clears
    //the mark, host allocs re-assert zero).
    void ReleaseResidualDeviceArrays();

    //Build a backtrace string from UnwindFrames(). Called when an exception
    //propagates out of main(); format is "  at <func> (<module>.n:<line>)".
    std::string FormatBacktrace() const;

    //Check if GC should run at a safepoint (function entry, loop back-edge).
    void CheckGCSafepoint();
    //K7 site 2 helpers. CollectAndReenter: the elected last arriver's
    //collection plus this thread's re-entry into the rendezvous
    //denominator — exception-balanced (the re-entry runs before any
    //unwind continues; see VmExecutorGC.cpp). CollectAndComplete: the
    //last arriver's epilogue — lock-free collection behind the
    //AssertAllArrived quiescence gate, pressure-flag clear, then an
    //RAII completion (clearing before the completion notify means
    //joiners wake to a cleared flag — no collection storm; an escaping
    //exception still completes the epoch before unwinding). NoteGcPressure:
    //the allocation sites' trigger store (GIL held; synthesizes both
    //threshold domains).
    //GcPressureExceeded: the backedge poll's acquire load. NestDepth /
    //GcPollRootDepth: this thread's slot reads for the poll gate.
    void CollectAndReenter(GcWorldStop& stop);
    void CollectAndComplete();
    void NoteGcPressure();
    bool GcPressureExceeded() const;
    int NestDepth() { return m_spScheduler->CarrierNestDepthRef(); }
    int GcPollRootDepth() {
        return m_spScheduler->CarrierGcPollRootDepthRef();
    }

    //K1 decision 5: back-edge quota side-check (called beside the GC
    //safepoint in OpJump). Budget exhaustion with another runnable
    //context parks this one via ParkSignal(Preempted); alone, the
    //budget reloads and execution continues — single-context programs
    //are bit-identical.
    void CheckSchedulerQuota();

    //Single chokepoint for every suspension request (O2 audit): inside
    //a nested evaluation window (toString / host CallByName) an
    //instruction is mid-flight, so parking is impossible — reject with
    //a catchable base exception instead of ParkSignal. All future
    //producers (quota, thread intrinsics, timer, mutex, channel) must
    //route through here.
    [[noreturn]] void RequestPark(ParkSignal::Reason reason);
    //Pre-park gate (decision 2 spec (a)): park producers that mutate
    //scheduler state BEFORE parking (join/sleep) must pass this first —
    //the nested-window rejection throws and must not leave a half-parked
    //context behind.
    void EnsureSuspensionAllowed() const;

    //K1 Slice 4: one context's root window — Execute's former run body
    //(native entry dispatch, or root-frame push + run to completion).
    void RunRootWindow(const CompiledFunction& entryFunc,
                       uint8_t* resultCell);

    //K1 Slice 4 / K2 slice 1: the carrier loop — runs contexts off the
    //scheduler's FIFO queue until main returns (or the queue drains).
    //K2: one loop iteration = one GIL holding window (INV-1/INV-2); the
    //loop body is shared by the primary carrier and (slice 2) the
    //auxiliary pool threads.
    void CarrierLoop(const CompiledFunction& mainFunc);

    //K2 slice 1: the primary carrier — runs the loop on the Execute
    //thread, then joins the auxiliary pool and rethrows any conflated
    //auxiliary error exactly once. Result routing goes through the
    //scheduler registry (main's ctx->resultCell), so no host cell is
    //passed in.
    void RunPrimaryCarrier(const CompiledFunction& mainFunc);

    //K2 slice 2: launch the auxiliary pool (n-1 threads for a configured
    //count of n; each thread installs its own carrier slot and runs the
    //same loop). JoinAndCollect waits for pool exit with a grace
    //deadline (a carrier stuck inside a host callback past the deadline
    //is detached — a leaked thread beats a hung host), then joins or
    //detaches per thread and clears the pool. RethrowAuxiliaryError is
    //the single rethrow point for the conflated slot.
    void LaunchAuxiliaryCarriers(const CompiledFunction& mainFunc);
    void RunAuxiliaryCarrier(const CompiledFunction& mainFunc, int carrierId);
    void JoinAndCollect();
    void RecordAuxiliaryError();
    void RethrowAuxiliaryError();

    //K1 Slice 6: one context's turn on the carrier — resume (frames
    //return to the carrier's evaluation stack; a failed-join joiner rethrows before
    //dispatch) or start main's fresh root window; on return, record the
    //result and wake joiners. K2: every context, main included, writes
    //its result into ctx->resultCell (registry cell — stable across
    //carriers); the host reads it after the run. May throw anything
    //RunFrames throws.
    void RunContextWindow(int ctx, ExecutionContext* info,
                          const CompiledFunction& mainFunc,
                          size_t baseDepth);

    //RunContextWindow's resume head (VmExecutorFrames.cpp): moves a
    //parked context's frames back onto the carrier's evaluation stack
    //(splice above baseDepth under a nested-pump serve) and arms the
    //rethrow. Returns false when the context has no parked frames
    //(fresh root).
    bool SpliceResumedFrames(ExecutionContext* info, size_t baseDepth);

    //RunContextWindow's escape catch (VmExecutorFailure.cpp): roots an
    //exception that is leaving the window as the context's failure
    //handle before the dispatch scope's ExecutingScope retires.
    void RootEscapingException(ExecutionContext* info, int32_t heapIdx);

    //P2-4 nested pump (VmExecutorPump.cpp): the window's suspension
    //entry and its helpers. RunNestedWindow runs the frames above
    //baseDepth; on a park it slices them into the context, pins it to
    //this thread's pump token and drives the scheduler until the
    //window's own frames complete.
    void RunNestedWindow(size_t baseDepth);
    void PumpServeOne(int ctx, ExecutionContext* info, size_t baseDepth);
    void ResumePinnedWindow(int ctx, size_t baseDepth);
    void PumpUntilWindowDone(int selfId, size_t baseDepth);

    //K1 Slice 6: arm ResumeThrowExcIdxRef() when this context was woken
    //over a FAILED join target (rethrowOnResume). Refuses loudly on a
    //missing/exceptionless target — never silently no-op.
    void ArmResumeRethrow(ExecutionContext* info);

    //K1 Slice 6: containment rule for an uncaught NLang exception
    //escaping a context root. Spawned: Failed + wake joiners (failure
    //reaches the host only through join; dead frames' unwind records
    //drop). Main: rethrow to the host. Returns true for main.
    bool FailContextContained(int ctx, int32_t excHeapIdx);

    //K2 slice 2: CarrierLoop's catch-all — a non-NLang error is fatal
    //for the whole run: mark the context failed, drop its frames, and
    //rethrow (the backtrace comes from the unwind records instead).
    [[noreturn]] void FailContextFatal(int ctx);

    //K7 site 1: per-dispatch participation scope — the carrier enters
    //the GC rendezvous denominator before executing bytecode and arrives
    //when the dispatch ends. Placement inside CarrierLoop's try block
    //is load-bearing (C++ unwinding rule): try-block automatic objects
    //destruct BEFORE catch bodies, so every throw out of the try — all
    //four catch arms — completes this thread's arrival (possibly
    //collecting inline as the last arriver) while the frames are still
    //on THIS thread's evaluation stack, exactly where the registry's
    //scan arm finds them. A zombie whose entry a Reset retired reads
    //false from both flips and skips (GcWorldStop zombie tolerance).
    class ExecutingScope {
    public:
        explicit ExecutingScope(VmExecutor& exec) : m_rExec(exec) {
            m_rExec.m_spScheduler->GcStop().BeginExecuting();
        }
        ExecutingScope(const ExecutingScope&) = delete;
        ExecutingScope& operator=(const ExecutingScope&) = delete;
        ~ExecutingScope() {
            if (m_rExec.m_spScheduler->GcStop().EndExecuting())
                m_rExec.CollectAndComplete();   //last arriver collects
        }
    private:
        VmExecutor& m_rExec;
    };

    //P2-4: serving another context inside a nested pump keeps GC
    //safepoints live. The poll gate compares nestDepth <=
    //gcPollRootDepth; the served frames run at nest depth 0 (the window
    //guard unwound with the caught ParkSignal), so raising the root is
    //belt-and-braces for the nested-pump-inside-pump case where an
    //outer window's guard is still held on this thread. Same shape as
    //BridgeExecutingScope's root bump for bridge windows.
    class PumpServeScope {
    public:
        explicit PumpServeScope(VmExecutor& exec) : m_rExec(exec),
            m_rRoot(exec.m_spScheduler->CarrierGcPollRootDepthRef()),
            m_saved(m_rRoot) {
            m_rRoot = exec.m_spScheduler->CarrierNestDepthRef();
        }
        PumpServeScope(const PumpServeScope&) = delete;
        PumpServeScope& operator=(const PumpServeScope&) = delete;
        ~PumpServeScope() { m_rRoot = m_saved; }
    private:
        VmExecutor& m_rExec;
        int& m_rRoot;
        int m_saved;
    };

    //P2-4: token + pin RAII for the pump loop — every exit path (window
    //completion, exception, shutdown translation) releases the pin, the
    //slot token and the central pump count. The deadlock predicate
    //subtracts the caller's own pump: a pumping thread suppresses OTHER
    //dispatchers' deadlock reports (it may still serve work), never its
    //own true deadlock. The pin lands BEFORE the caller's slice —
    //between them a foreign carrier could pop the parked context (the
    //pin is what PopAffinity skips on).
    class PumpPinScope {
    public:
        PumpPinScope(VmExecutor& exec, int ctxId) : m_rExec(exec),
            m_ctxId(ctxId),
            m_token(exec.m_spScheduler->AcquirePumpToken()) {
            exec.m_spScheduler->PinContext(ctxId, m_token);
        }
        PumpPinScope(const PumpPinScope&) = delete;
        PumpPinScope& operator=(const PumpPinScope&) = delete;
        ~PumpPinScope() {
            m_rExec.m_spScheduler->PinContext(m_ctxId, 0);
            m_rExec.m_spScheduler->ReleasePumpToken();
        }
    private:
        VmExecutor& m_rExec;
        int m_ctxId;
        int64_t m_token;
    };

    //K7 site 2: release the global lock across a whole rendezvous
    //sequence (CheckGCSafepoint's GIL-holding callers — the spawn tail
    //inside an intrinsic's store guard, guarded function entries). Rule
    //A parks on the rendezvous condition variable and the last arriver's
    //inline collection needs the global lock, so waiting under it
    //deadlocks; the bracket must span EndExecuting -> wait -> collect ->
    //BeginExecuting as a whole. The GilHolder* is saved BEFORE Release
    //clears t_gilOwner (RunBlockingNative's precedent). GIL-free callers
    //construct a no-op.
    class GilHandoffScope {
    public:
        explicit GilHandoffScope(VmExecutor&) {
            if (t_gilOwner != nullptr) {
                m_pHolder = t_gilOwner;
                m_pHolder->Release();
            }
        }
        GilHandoffScope(const GilHandoffScope&) = delete;
        GilHandoffScope& operator=(const GilHandoffScope&) = delete;
        ~GilHandoffScope() {
            if (m_pHolder)
                m_pHolder->Acquire();
        }
    private:
        GilHolder* m_pHolder = nullptr;
    };

    //K7 site 4: host-bridge participation RAII — self-classifying
    //through ExecutingSelf at every bridge entry (the embedder's
    //outermost call, a blocking-native callback's re-entry, nested
    //bridge calls):
    //  unregistered           -> RegisterThread + BeginExecuting (a
    //                            participation root; unregisters at exit)
    //  registered + executing -> no-op (already counted; a Rule A wait
    //                            here would self-deadlock the rendezvous)
    //  registered + not exec. -> BeginExecuting (callback re-entry: the
    //                            blocking arm parked this thread; the
    //                            callback's frames must be scanned
    //                            through this thread's own entry)
    // The flipping branches record a participation-root depth so
    // CheckGCSafepoint keeps polling inside the window — bridge windows
    // run at nestDepth >= 1 (NestEvalGuard increments unconditionally),
    // so a raw "depth > 0" gate would never poll a host-outermost run
    // and every stop snapshotting it executing would hang. Construct
    // BEFORE any global-lock acquisition at the entry (Rule A contract).
    class BridgeExecutingScope {
    public:
        explicit BridgeExecutingScope(VmExecutor& exec) : m_rExec(exec) {
            GcWorldStop& stop = m_rExec.m_spScheduler->GcStop();
            if (stop.ExecutingSelf())
                return;   //nested bridge call — already participating
            m_flipped = true;
            if (!stop.IsRegistered()) {
                m_token = stop.RegisterThread(
                    &m_rExec.m_spScheduler->CarrierEvalStackRef());
                m_registered = true;
            }
            stop.BeginExecuting();
            int& rootDepth =
                m_rExec.m_spScheduler->CarrierGcPollRootDepthRef();
            m_savedRootDepth = rootDepth;
            rootDepth = m_rExec.m_spScheduler->CarrierNestDepthRef() + 1;
        }
        BridgeExecutingScope(const BridgeExecutingScope&) = delete;
        BridgeExecutingScope& operator=(const BridgeExecutingScope&) = delete;
        ~BridgeExecutingScope() {
            if (!m_flipped)
                return;
            GcWorldStop& stop = m_rExec.m_spScheduler->GcStop();
            m_rExec.m_spScheduler->CarrierGcPollRootDepthRef()
                = m_savedRootDepth;
            if (stop.EndExecuting())
                m_rExec.CollectAndComplete();
            if (m_registered)
                stop.UnregisterThread(m_token);
        }
    private:
        VmExecutor& m_rExec;
        GcThreadToken m_token;
        bool m_flipped = false;
        bool m_registered = false;
        int m_savedRootDepth = 0;
    };

    //K2 slice 4 (§2.5 re-entrant callback GIL): acquire the GIL unless
    //this thread already holds it (carrier window or an outer ensure
    //guard). NativeHost callbacks and the by-name bridge enter the VM
    //through here — including from inside a blocking native, where the
    //carrier's window lock is away. K7: the mechanism lives in
    //VmScheduler::GilEnsureGuard now; this entry point keeps the
    //VmExecutor& shape so the re-entrant callback sites are unchanged.
    //Nesting works across both guard families through the shared
    //namespace-scope t_gilOwner.
    class GilEnsureGuard {
    public:
        explicit GilEnsureGuard(VmExecutor& exec)
            : m_guard(*exec.m_spScheduler) {}
        GilEnsureGuard(const GilEnsureGuard&) = delete;
        GilEnsureGuard& operator=(const GilEnsureGuard&) = delete;
    private:
        VmScheduler::GilEnsureGuard m_guard;
    };

    //K4: checkpoints fire for every context (K1 decision 7 lifted) —
    //the hooks see spawned contexts' statements and throws too.
    bool DebugHooksActive() const {
        return m_pDebugHooks != nullptr;
    }

    //K4: apply the hooks' declared focus to the scheduler's exclusive
    //dispatch gate. Called after every checkpoint callback (the front
    //end's resume command settles the desired focus inside the frozen
    //window; stepping holds the gate, Continue releases it). Runs while
    //the carrier still holds the GIL — the scheduler lock discipline.
    void SyncDebugFocus() {
        m_spScheduler->SetDebugFocusContext(
            m_pDebugHooks->DebugFocusContext());
    }

    //Execute a VM-side intrinsic function. Called from OP_CallMethod{,Direct}
    //when callee.intrinsicId != INTR_None.
    void ExecuteIntrinsic(uint16_t intrinsicId, uint16_t callParamBase,
        uint8_t* locals, uint8_t* pResult);

    //Phase 11: the surviving stdlib intrinsic family. The string methods live
    //in their own TU (IntrinsicsString.cpp; ids served by the binding table)
    //and return false when the id is not ours — ExecuteIntrinsic then reaches
    //the unknown-id throw. Receiver-dispatched: the receiver string handle is
    //at callParamBase[0] and the arguments start at slot 1 (the string.equals
    //ABI). math/io/fs are not intrinsics: they are library sources whose
    //native members run from nlang_<ns>.dll.
    bool ExecuteIntrinsicContainer(uint16_t intrinsicId,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);
    //Structural half: caller must hold the Container domain guard
    //(DomainGuard is per-thread reentrant; composite sites may nest).
    bool ExecuteIntrinsicContainerStructural(uint16_t intrinsicId,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);
    bool ExecuteIntrinsicString(uint16_t intrinsicId, uint16_t callParamBase,
        uint8_t* locals, uint8_t* pResult);

    //2026-09-26 maintainability split: the ByteStream and FileStream
    //families moved out of ExecuteIntrinsic into their own domain TUs
    //(IntrinsicsByteStream.cpp / IntrinsicsFileStream.cpp). Same family
    //contract: return false when the id is not ours.
    bool ExecuteIntrinsicByteStream(uint16_t intrinsicId,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);
    bool ExecuteIntrinsicFileStream(uint16_t intrinsicId,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);

    //K1: thread.* free-call intrinsics and the Mutex/Channel method
    //intrinsics (IntrinsicsThread.cpp). Same family contract: return
    //false when the id is not ours. thread.* functions are called via
    //OP_CallStatic — args start at callParamBase slot 0 (no `this`); the
    //sync-primitive methods ride the receiver-dispatched shape (slot 0
    //= this). K8: the family splits at the dispatch — thread.* arms keep
    //the scheduler domain lock (scheduler state + heap creating), while
    //the Mutex/Channel arms take the Sync domain over the side tables
    //(ExecuteIntrinsicSync) and must never hold the scheduler lock
    //across their park/wake calls.
    bool ExecuteIntrinsicThread(uint16_t intrinsicId,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);
    //The __handle builtin methods (Mutex/Channel/K3 Future —
    //receiver-dispatched, slot 0 = this); ExecuteIntrinsicThread's
    //default arm forwards here (50-line function budget). K8: Future
    //arms keep the scheduler lock; Mutex/Channel forward again to
    //ExecuteIntrinsicSync.
    bool ExecuteIntrinsicHandleMethods(uint16_t intrinsicId,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);
    //K8: the Mutex/Channel family entry. Structural work (slot
    //resolution, table mutation, waiter registration) runs inside
    //Sync-domain sections in the arms; park/wake scheduler calls run
    //between the sections — never under the domain. NLang raises inside
    //a section defer (DeferredNlangRaise) and convert here.
    bool ExecuteIntrinsicSync(uint16_t intrinsicId,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);
    //K1 Slice 6 spawn/join bodies (IntrinsicsThread.cpp), extracted from
    //ExecuteIntrinsicThread for the file/function size guards. spawn
    //resolves the func<void> handle, registers the context, builds its
    //root frame (receiver at slot 0 for bound handles) and creates the
    //Thread object; join parks or rethrows per the target's state.
    bool IntrinsicSpawn(uint16_t callParamBase, uint8_t* locals,
                        uint8_t* pResult);
    bool IntrinsicJoin(uint16_t callParamBase, uint8_t* locals);
    //P2-2: spawn-failure observability probes. Non-blocking reads of
    //the target context's failure state; failure() additionally
    //retrieves the original exception object (the same instance join
    //rethrows) and marks the failure observed, which silences the
    //run-end "never joined" warning. isFailed() never marks anything.
    bool IntrinsicThreadIsFailed(uint16_t callParamBase, uint8_t* locals,
                                 uint8_t* pResult);
    bool IntrinsicThreadFailure(uint16_t callParamBase, uint8_t* locals,
                                uint8_t* pResult);
    bool IntrinsicThreadCancel(uint16_t callParamBase, uint8_t* locals,
                               uint8_t* pResult);
    bool IntrinsicThreadIsCancelled(uint16_t callParamBase, uint8_t* locals,
                                    uint8_t* pResult);
    bool IntrinsicThreadDetach(uint16_t callParamBase, uint8_t* locals,
                               uint8_t* pResult);
    //v0.17.2: shared cancel dispatch — sync-parked targets need the
    //executor's side table first; everything else uses the scheduler.
    bool RequestCancelTarget(int id, const std::string& reason);
    //v0.17.3: cancel every live direct child of a draining parent.
    void CancelDomainChildren(int parentId);
    //v0.17.3: true when target is self or an ancestor (join/selectAny
    //would deadlock on a ParkedDomain ancestor).
    bool IsAncestorOrSelf(int targetId, int selfId);
    //Shared validation prologue of the two probes (join's shape).
    const ExecutionContext& ResolveProbeTarget(uint16_t callParamBase,
                                               uint8_t* locals);
    //K1 Slice 7: park the current context on a steady_clock deadline;
    // negative durations are rejected as a basic error.
    bool IntrinsicSleep(uint16_t callParamBase, uint8_t* locals);
    //K1 Slice 8 / K8: Mutex method intrinsics (IntrinsicsThread.cpp).
    //lock parks on contention (FIFO waiters, non-reentrant — a
    //self-relock parks and the carrier's exit guard reports the
    //deadlock) via the two-phase park handshake (see
    //ExecuteIntrinsicSync); tryLock never parks; unlock validates
    //ownership and hands off to the front waiter.
    struct MutexSlot;   //defined beside the side-table members below
    bool IntrinsicMutexCtor(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicMutexLock(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicMutexUnlock(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicMutexTryLock(uint16_t callParamBase, uint8_t* locals,
                               uint8_t* pResult);
    //0.10.21: the ReentrantMutex family — the Mutex shapes plus the
    //per-owner hold count (self-held lock()/tryLock() increment and
    //never park; unlock decrements, handing off only at zero).
    struct RMutexSlot;   //defined beside the side-table members below
    bool IntrinsicReentrantMutexCtor(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicReentrantMutexLock(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicReentrantMutexUnlock(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicReentrantMutexTryLock(uint16_t callParamBase,
                                        uint8_t* locals, uint8_t* pResult);
    //0.10.22: the AtomicInt family — no park paths anywhere; the
    //sync-category lock serializes every read-modify-write. Value
    //returners memcpy the full frame slot to pResult.
    struct AtomicSlot;   //defined beside the side-table members below
    bool IntrinsicAtomicIntCtor(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicAtomicIntLoad(uint16_t callParamBase, uint8_t* locals,
                                uint8_t* pResult);
    bool IntrinsicAtomicIntStore(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicAtomicIntGetAndSet(uint16_t callParamBase, uint8_t* locals,
                                     uint8_t* pResult);
    bool IntrinsicAtomicIntCompareExchange(uint16_t callParamBase,
                                           uint8_t* locals, uint8_t* pResult);
    bool IntrinsicAtomicIntGetAndAdd(uint16_t callParamBase, uint8_t* locals,
                                     uint8_t* pResult);
    bool IntrinsicAtomicIntAddAndGet(uint16_t callParamBase, uint8_t* locals,
                                     uint8_t* pResult);
    bool IntrinsicAtomicIntIncrementAndGet(uint16_t callParamBase,
                                           uint8_t* locals, uint8_t* pResult);
    bool IntrinsicAtomicIntGetAndIncrement(uint16_t callParamBase,
                                           uint8_t* locals, uint8_t* pResult);
    //The family's dispatcher — ExecuteIntrinsicSync's default arm
    //forwards here (IntrinsicsAtomic.cpp); false = unknown id.
    bool ExecuteIntrinsicAtomic(uint16_t intrinsicId, uint16_t callParamBase,
                                uint8_t* locals, uint8_t* pResult);

    //Slice 8 helpers. K8: the allocator owns the Sync-domain guard
    //(free-list pop + growth are structure writes; reentrant for
    //already-inside callers). The handle read is heap-side (lock-free —
    //D2 field reads; raises before any domain is taken); the slot lookup
    //runs under the caller's Sync guard and defers the
    //uninitialized-instance error via a null return.
    int32_t AllocMutexHandle();
    int32_t ReadSyncPrimitiveHandle(uint16_t callParamBase, uint8_t* locals,
                                    const char* callName);
    MutexSlot* SyncMutexSlotAt(int32_t handle);
    //v0.17.2: kAcquired = handoff stamp consumed (caller aborts);
    //kCancelled = the waiter was cancelled before handoff (caller aborts
    //and delivers); kMissing = entry gone (cancel already erased it).
    enum class SyncParkRecheck : uint8_t { kAcquired, kCancelled, kMissing };
    //0.10.21: the ReentrantMutex side-table helpers (same contracts).
    int32_t AllocRMutexHandle();
    RMutexSlot* SyncRMutexSlotAt(int32_t handle);
    SyncParkRecheck ConsumeRMutexParkStamp(int32_t handle, int selfId,
                                           bool cancelAtPark);
    //0.10.22: the AtomicInt side-table helpers (same contracts; no
    //park-stamp consumer — nothing parks).
    int32_t AllocAtomicHandle();
    AtomicSlot* SyncAtomicSlotAt(int32_t handle);
    //K8: the recheck half of the mutex handshake — commit a kPending
    //entry (RequestPark follows, [[noreturn]]) or consume a kAcquired
    //stamp (the caller aborts the migration).
    struct SyncWaiter;   //defined beside the side-table members below
    struct ChannelWaiter;
    struct PendingSend;
    //v0.17.2: erase a parked sync waiter of the given kind (no entry =
    //handoff already erased it); returns true when this call removed it.
    bool CancelSyncWaiter(int targetId, ContextState kind);
    bool EraseSyncWaiter(std::deque<SyncWaiter>& waiters, int targetId);
    bool EraseChannelWaiter(std::deque<ChannelWaiter>& waiters,
                            int targetId);
    bool ErasePendingSend(std::deque<PendingSend>& pending, int targetId);
    SyncParkRecheck ConsumeMutexParkStamp(int32_t handle, int selfId,
                                          bool cancelAtPark);
    //P2-1: the stamp-consumption core shared by the Mutex/Semaphore
    //recheck halves — both stores hold SyncWaiter deques.
    SyncParkRecheck ConsumeSyncWaiterStamp(std::deque<SyncWaiter>& waiters,
                                           int selfId,
                                           ParkSignal::Reason reason,
                                           bool cancelAtPark);
    //P2-1 (v0.10.17): Semaphore method intrinsics
    //(IntrinsicsSemaphore.cpp). acquire parks FIFO at zero permits (the
    //two-phase handshake, Mutex shape — release hands the permit to
    //the front waiter instead of counting up); tryAcquire never parks;
    //release with no waiter counts up (over-release is legal).
    struct SemaphoreSlot;   //defined beside the side-table members below
    bool IntrinsicSemaphoreCtor(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicSemaphoreAcquire(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicSemaphoreRelease(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicSemaphoreTryAcquire(uint16_t callParamBase,
                                      uint8_t* locals, uint8_t* pResult);
    //The allocator takes the initial count (the AllocChannelHandle
    //capacity shape: the slot write shares the allocation's Sync
    //section — a concurrent growth reallocates the store vector).
    int32_t AllocSemaphoreHandle(int initialCount);
    //P2-1: the semaphore store lookup + recheck half (the
    //ConsumeMutexParkStamp shapes over m_semaphoreStore).
    SemaphoreSlot* SyncSemaphoreSlotAt(int32_t handle);
    SyncParkRecheck ConsumeSemaphoreParkStamp(int32_t handle, int selfId,
                                              bool cancelAtPark);
    //K1 Slice 9 / K8: Channel method intrinsics (IntrinsicsChannel.cpp).
    //send parks when bounded and full, recv parks on an empty open
    //channel (the result is written at WAKE time through the saved
    //destination pointer — the parked call is not re-executed on resume,
    //the pc-advance invariant); both ride the two-phase handshake. close
    //is idempotent and wakes every waiter (buffered values drain first;
    //the rest wake with the catchable closed exception).
    struct ChannelWaiter;  //defined beside the side-table members below
    struct ChannelSlot;    //same
    bool IntrinsicChannelCtor(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicChannelCtorAlloc(int32_t thisIdx, int32_t capacity);
    bool IntrinsicChannelCtorUnbounded(uint16_t callParamBase,
                                       uint8_t* locals);
    bool IntrinsicChannelSend(uint16_t callParamBase, uint8_t* locals);
    bool IntrinsicChannelRecv(uint16_t callParamBase, uint8_t* locals,
                              uint8_t* pResult);
    bool IntrinsicChannelClose(uint16_t callParamBase, uint8_t* locals);
    //Same side-table discipline as the Mutex helpers above; the channel
    //allocator takes the initial capacity (the created handle is not yet
    //visible, but the slot write shares the growth section).
    int32_t AllocChannelHandle(int32_t capacity);
    ChannelSlot* SyncChannelSlotAt(int32_t handle);
    //K8: the recheck verdict of the two-phase handshake — the stamped
    //outcome a channel aborter self-serves at its call site (kValue:
    //the deliverer already wrote pResult / moved the value into the
    //buffer; kClosed: raise the closed exception after the release).
    enum class AbortOutcome : uint8_t { kValue, kClosed, kCancelled, kMissing };
    //K8: the recheck halves. Under Sync: our entry still kPending →
    //commit (mark kCommitted; RequestPark follows — [[noreturn]]).
    //Stamped → pop the entry, abort the migration, return the outcome.
    //A missing entry is a corrupt-table tripwire (each entry has
    //exactly one consumer by construction).
    AbortOutcome CommitOrAbortChanRecv(int32_t handle, int selfId,
                                       bool cancelAtPark);
    AbortOutcome CommitOrAbortChanSend(int32_t handle, int selfId,
                                       bool cancelAtPark);
    //v0.17.2: the post-park recheck dispatchers (kept out of the
    //intrinsics' size budget).
    void FinishChannelSendRecheck(int32_t handle, int selfId);
    void FinishChannelRecvRecheck(int32_t handle, int selfId);
    //K8: send's handoff to the first live waiter (see
    //IntrinsicsChannel.cpp); recv's slot-free staging of the head live
    //pending value into the buffer (returns the committed sender to
    //wake after the release, -1 when none — a pending sender gets
    //stamped kValue).
    bool HandoffToLiveWaiter(ChannelSlot& slot, int32_t value,
                             int& wakeRecv);
    int StagePendingSend(ChannelSlot& slot);
    //K8: close's exception arms — one prebuilt object per audience
    //(recv waiters / pending senders), armed inside the wake call's
    //scheduler critical section (rooted on the context via
    //resumeExcHeapIdx; the GC traces that field). Committed audiences
    //only — stamped parkers self-serve their stamps.
    void WakeClosedWaiters(const std::vector<int>& recvs,
                           const std::vector<int>& senders);
    //K8: close's Sync-section sweeps — stamp pending parkers / collect
    //committed audiences (see IntrinsicsChannel.cpp).
    void CollectClosedRecvOutcomes(ChannelSlot& slot,
                                   std::vector<int>& valueWoken,
                                   std::vector<int>& closedRecvs);
    void CollectClosedSenders(ChannelSlot& slot,
                              std::vector<int>& closedSenders);
    //K1 Slice 6 spawn helpers: validate + resolve the delegate target
    //(no native/intrinsic bodies, zero-argument contract) and create the
    //Thread object for a registered context (__handle = context id).
    const CompiledFunction& ResolveSpawnTarget(
        const std::vector<int32_t>& handle, int32_t& receiverIdx);
    int32_t CreateThreadObject(int ctxId);
    //K3: Future<T> — same receiver shape as the Thread face (slot 1 =
    //context id, no side table) plus the isDone membership probe. get()
    //shares the resolved context: Finished copies the result cell, Failed
    //rethrows the target's exception, otherwise the caller parks on the
    //join mechanism with a result destination for wake-time delivery.
    int32_t CreateFutureObject(int ctxId);
    const ExecutionContext& ResolveFutureContext(uint16_t callParamBase,
                                                 uint8_t* locals);
    bool IntrinsicFutureIsDone(uint16_t callParamBase, uint8_t* locals,
                               uint8_t* pResult);
    bool IntrinsicFutureGet(uint16_t callParamBase, uint8_t* locals,
                            uint8_t* pResult);
    bool IntrinsicFutureCancel(uint16_t callParamBase, uint8_t* locals,
                               uint8_t* pResult);
    bool IntrinsicFutureIsCancelled(uint16_t callParamBase, uint8_t* locals,
                                    uint8_t* pResult);
    //Future receiver family dispatch (isDone/get/cancel/isCancelled).
    bool ExecuteIntrinsicFutureFamily(uint16_t intrinsicId,
                                      uint16_t callParamBase,
                                      uint8_t* locals, uint8_t* pResult);
    //Static face — NO receiver: the wait-set array rides slot 0 (the
    //binding row's noReceiver ABI); dispatched via OP_CallIntrinsic.
    bool IntrinsicFutureSelectAny(uint16_t callParamBase, uint8_t* locals,
                                  uint8_t* pResult);
    //IntrinsicFutureSelectAny's structural half: read + validate the
    //wait-set array, collect the (contextId, index) pairs (throws on
    //every violation).
    void CollectSelectAnyTargets(uint16_t callParamBase, uint8_t* locals,
                                 int selfId,
                                 std::vector<std::pair<int, int>>& targets);
    //Promise<T>: the born-parked completion source. The ctor follows the
    //Semaphore protocol (the call site allocates the receiver; the ctor
    //writes the internal context's id into its hidden __handle slot —
    //same slot shape as Thread/Future); future() hands out a reader
    //handle that resolves to the SAME context, so every Future
    //operation (isDone/get) works on the promise's decision state
    //unchanged.
    bool IntrinsicPromiseCtor(uint16_t callParamBase, uint8_t* locals,
                              uint8_t* pResult);
    bool IntrinsicPromiseFuture(uint16_t callParamBase, uint8_t* locals,
                                uint8_t* pResult);
    //complete(T value): first-wins transition of the born-parked context
    //to Finished — the raw T bits land in the result cell, parked getters
    //receive them and wake. completeExceptionally(Exception) transitions
    //to Failed; parked getters rethrow the original exception object.
    //Both return false on an already-decided promise.
    bool IntrinsicPromiseComplete(uint16_t callParamBase, uint8_t* locals,
                                  uint8_t* pResult);
    bool IntrinsicPromiseCompleteExceptionally(uint16_t callParamBase,
                                               uint8_t* locals,
                                               uint8_t* pResult);
    //Rethrow a failed join target's original exception object (by heap
    //idx — same object, same raise-time backtrace). Shared by the join
    //intrinsic (target already Failed) and the resume path.
    [[noreturn]] void ThrowJoinTargetFailure(int32_t excHeapIdx);

    //Phase 11 Step 3: allocate one boxed-value heap slot (layout per
    //OP_Box: slot[0]=tag, slot[1]=value bits). Shared by OP_Box and the
    //string split / fs.listFiles intrinsics.
    int32_t AllocBoxedValue(uint8_t typeTag, int64_t val);
    //v0.13.15: allocate one boxed-struct heap slot — [0]=RTK_Struct,
    //[1]=structIdx, [2]=the independent copy's record handle; the
    //same RTK_Boxed slot kind as every box (design D-I).
    int32_t AllocBoxedStruct(uint16_t structIdx, int32_t copyHeapIdx);

    //Phase 13: allocate one function-handle heap record (4 slots:
    //[0]=target, [1]=this, [2]=form, [3]=descriptor row (v2.23;
    //kInstDescNone sentinel); m_slotKinds=RTK_Func). Always
    //allocates — handles are never interned, two references to the same
    //function are distinct records compared by content.
    int32_t AllocFuncRecord(int32_t target, int32_t thisIdx, int32_t form,
                            int32_t descIdx);

    //Phase 13: render a function handle for toString / container
    //formatting ("func <name>" for static handles, "method <name>" for
    //virtual-dispatch handles). Shared by OP_Func_to_str and
    //FormatHeapValue.
    std::string FormatFuncHandle(int32_t heapIdx) const;

    //Phase 13 Step 2: resolve a method by name on a runtime class —
    //walks the class's methodIndices then up the superClassIdx chain
    //(the OP_CallMethod lookup, extracted so virtual-dispatch handles
    //can share it). Returns a functions[] index or -1.
    int FindMethodByName(int classIdx, const std::string& methodName) const;

    //v0.14.32: signature virtual dispatch — the nearest same-name record on
    //the class chain whose parameter descriptors and own type-parameter
    //count match. Two passes: exact identity first, then a placeholder
    //wildcard pass for erased generic rows. Returns a functions[] index or -1.
    int FindMethodBySignature(int classIdx, const std::string& methodName,
                              const TypeDesc& signature,
                              uint16_t ownTypeParamCount);
    //The RTK_Func signature row for one compiled function record
    //(params + &/const flags); shared by delegate anchors and calls.
    TypeDesc SignatureDescOfFunction(uint16_t funcIdx) const;
    //OP_CallMethodSig executor; declared with the call family.
    bool OpCallMethodSig(BytecodeReader& reader, uint8_t* locals,
                         uint8_t* pResult);

    //0.13.1c: raised by FindMethodByName when a lookup lands on an
    //abstract record (artifact corruption, not a user-land exception).
    [[noreturn]] void RaiseAbstractMethodError(
        const std::string& methodName) const;

    //Phase 13 Step 2: shared engine for OP_CallDelegate. Reads the
    //handle's form, resolves the target (static funcIdx or by-name on
    //the runtime class), builds the callee frame (free functions copy
    //args from callParamBase verbatim; bound handles place the captured
    //receiver at frame slot 0 and shift the args by one) and executes.
    //Frame-machine contract: returns true when a callee frame was
    //pushed.
    bool ExecuteDelegateCall(const std::vector<int32_t>& handle,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);

    //Delegate-target resolution half of ExecuteDelegateCall: virtual
    //handles resolve by name on the receiver's runtime class (override
    //chain), static handles are a range-checked functions[] index.
    int ResolveDelegateTarget(const std::vector<int32_t>& handle);

    //Free-function delegate ABI (identical to OP_CallStatic, natives
    //included); the handle's descriptor cell fills the callee frame
    //(v2.23 — kInstDescNone for a non-generic target).
    bool CallDelegateFree(const CompiledFunction& callee,
        int32_t handleDescIdx, uint16_t callParamBase, uint8_t* locals,
        uint8_t* pResult);

    //Bound-method delegate ABI: the captured receiver rides at callee
    //slot 0, caller args shift right by one.
    bool CallDelegateBound(const CompiledFunction& callee, int32_t thisIdx,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);

    //Phase 9f: shared native-table dispatch for OP_CallStatic and the method
    //call paths (a native method receives `this` at args[0], mirroring the
    //bytecode calling convention). Throws when the host never registered
    //the name — failing at the call site rather than executing the
    //declaration's empty bytecode.
    void CallNative(const CompiledFunction& callee, uint16_t callParamBase,
        uint8_t* locals, uint8_t* pResult);
    //Extension point ⑤'s dispatch arm (definition in
    //VmExecutorBlockingNative.cpp): the host hook through the blocking
    //protocol; false when there is no host or the hook declined.
    bool DispatchHostFunction(const CompiledFunction& callee,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);
    //The spec D2 consumer-side gate: raise by name when a device-resident
    //array reaches a non-tensor native (definition in
    //VmExecutorDeviceArray.cpp).
    void CheckDeviceArrayArgs(const CompiledFunction& callee,
        uint16_t callParamBase, uint8_t* locals);

    //The three dispatch arms (host hook, blocking DLL, direct DLL),
    //split out of CallNative so the single ruling-D27 boundary check
    //covers every arm from one call site.
    void CallNativeDispatch(const CompiledFunction& callee,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult);

    //Ruling D27: the native ABI's string-result domain is handle-or-null
    //— 0 means the native produced no string (the ABI's existing
    //null-handle convention), a non-live handle is a producer bug. Both
    //raise a host-level error, so an nlang program never observes a
    //null string (internally handle 0 IS the empty string — ruling D26).
    void CheckNativeStringResult(const CompiledFunction& callee,
                                 const uint8_t* pResult);

    //K2 slice 4 (§2.5): the blocking-native arm. `invoke` runs the
    //native (or the host hook) against the staged cells and returns
    //whether the call was handled (the host hook may decline). The arm
    //stages args, arms local roots, steals the frame stack into the
    //context, releases the GIL through the current holder, invokes,
    //reacquires, truncates the roots to the watermark, honors the stop
    //flag (ShutdownSignal passthrough — frames stay parked), restores
    //the frames, and memcpy's the staged result into pResult.
    using BlockingInvoke =
        std::function<bool(const uint8_t* args, uint32_t argc,
                           uint8_t* ret)>;
    bool RunBlockingNative(const CompiledFunction& callee,
        uint16_t callParamBase, uint8_t* locals, uint8_t* pResult,
        const BlockingInvoke& invoke);
    //Steal the evaluation stack into the context (BlockedNative) / restore
    //exactly the stolen tail (Runnable-held). Split out of
    //RunBlockingNative for the source-size guard; park also raises
    //t_blockingNativeDepth (the restore lowers it in the caller,
    //next to the GIL reacquire).
    void ParkFramesForBlockingNative(ExecutionContext* ctx);
    void RestoreStolenFrames(ExecutionContext* ctx, size_t stolenDepth);
    //Root a handle created by a NativeHost callback — no-op outside a
    //blocking section (see t_blockingNativeDepth). Called under the GIL.
    void RootCreatedNativeHandle(int32_t handle);
    //K8: stage a blocking arm's ret/args cells into the root registry
    //(under the root-registry mutex).
    void StageNativeRoots(const uint8_t* ret, const uint8_t* args,
                          uint32_t argCount, uint64_t owner);
    //K6 D11: erase exactly one arm's root entries (staged cells + its
    //callbacks' created values) — replaces the old watermark truncation.
    void RemoveNativeRoots(uint64_t owner);
    //K6: the reacquire tail of RunBlockingNative (split for the source-
    //size guard): root teardown by owner identity, the run-generation
    //zombie guard (K6 D9), stop passthrough, and frame restore. Throws
    //ShutdownSignal when the run ended under the native (frames stay
    //parked; the caller's staged cells die with its stack).
    void FinishBlockingNative(GilHolder& owner, uint64_t rootOwner,
        uint64_t savedRootOwner, ExecutionContext* ctx, size_t stolenDepth);

    //NativeHost ABI plumbing (definitions in VmExecutorNativeHost.cpp).
    int32_t BuildListString(const char* const* items, const int64_t* lens,
                            int count);
    NativeLibraryLoader& EnsureNativeLoader();
    void EnsureNativeAvailable(const std::string& name);
    //Run-bind native pre-warm: resolve every native the module declares
    //once, so the table stays read-only while frames execute. A missing
    //module keeps its exact lazy failure at the first call (the loader
    //caches no failures; CallNative's lazy path is the cold fallback).
    void PreWarmNativeRegistry(const CompiledModule& module);
    //NativeHost function-table callbacks (static; they restore the
    //VmExecutor through the VmNativeHost wrapper whose first member is the
    //public table). v13: the string family carries byte lengths, because a
    //NUL byte is ordinary string content (contract in NativeHost.h).
    static const char* NativeGetString(NativeHost* self, int32_t handle,
        int64_t* outLen);
    static int32_t NativeNewString(NativeHost* self, const char* utf8,
        int64_t len);
    static int32_t NativeNewListString(NativeHost* self,
        const char* const* items, const int64_t* lens, int count);
    static void NativeWriteOutput(NativeHost* self, const char* text,
        int64_t len);
    static void NativeWriteError(NativeHost* self, const char* text,
        int64_t len);
    static const char* NativeReadLine(NativeHost* self, int64_t* outLen);
    static const char* NativeReadToken(NativeHost* self, int64_t* outLen);
    static int NativeReadChar(NativeHost* self, uint32_t* outChar);
    static int NativeHasInput(NativeHost* self);

    //Lazily built on the first input native call (stdin's first touch).
    //One executor runs one program once, so the lazily-built view is
    //never rebuilt.
    TokenView& EnsureInputView();
    static void NativeRaiseException(NativeHost* self, int exceptionKind,
        const char* message, int64_t len);
    static uint32_t NativeNextRandom(NativeHost* self);
    static void NativeSeedRandom(NativeHost* self, int32_t seed);
    //v6 array side (contract in NativeHost.h): pinned payload view and
    //zero-initialized creating for scalar-element arrays.
    static int NativeGetArrayView(NativeHost* self, int32_t handle,
        NativeArrayView* out);
    static int32_t NativeNewArray(NativeHost* self, uint8_t elemKind,
        int32_t length);
    //v9 ND side of creating (contract in NativeHost.h): shaped creation for the
    //matrix-family kernels.
    static int32_t NativeNewArrayShaped(NativeHost* self, uint8_t elemKind,
        int32_t rank, const int32_t* dims);
    //v10 view side of creating (contract in NativeHost.h): a view over an
    //existing handle, validated exactly like the language's creation.
    static int32_t NativeNewArrayView(NativeHost* self, int32_t targetHandle,
        int32_t rank, const int32_t* dims, const int32_t* strides,
        int64_t offset);
    //v11 IO-parking / module-state / work-pool side (contracts in
    //NativeHost.h; plan rulings R7/R8/R13/R14, r1 note 4). Definitions
    //in VmExecutorNativeCallbacks.cpp.
    static long long NativeNowMs(NativeHost* self);
    static int NativeParkForIo(NativeHost* self, int fd, unsigned events,
        long long deadlineMs, int hasDeadline);
    static void* NativeModuleState(NativeHost* self, const char* tag,
        void* (*ctor)(void), void (*dtor)(void*));
    static void NativeWakeIoWaiters(NativeHost* self, int fd);
    static int NativeCurrentContextId(NativeHost* self);
    static int NativeSubmitWork(NativeHost* self, void (*fn)(void*),
        void* arg, int ackFd, int priority);
    //v12 receiver type-argument side (contract in NativeHost.h): the
    //call in flight reads its receiver's instantiation descriptor.
    //Definitions in VmExecutorNativeCallbacks.cpp.
    static uint32_t NativeTypeArgCount(NativeHost* self);
    static uint8_t NativeTypeArgKind(NativeHost* self, uint32_t i);
    static const char* NativeTypeArgName(NativeHost* self, uint32_t i);
    //v13 tensor device side (contracts in NativeHost.h; definitions in
    //VmExecutorNativeCallbacks.cpp). setTensorDeviceHooks registers the
    //tensor module's device backend once at module init; newArrayResident
    //mints device-resident numeric arrays; snapshotRngForDevice is the
    //atomic snapshot+discard composite the uniform kernel's shared-stream
    //contract needs.
    static void NativeSetTensorDeviceHooks(NativeHost* self,
        const TensorDeviceHooks* hooks);
    static int32_t NativeNewArrayResident(NativeHost* self,
        uint8_t elemKind, int32_t rank, const int32_t* dims,
        int32_t device);
    static void NativeSnapshotRngForDevice(NativeHost* self,
        uint32_t* out624, uint32_t* outPosition, int64_t n);
    static void NativeSnapshotWindowRng(NativeHost* self,
        uint32_t* outWords, int64_t n, int64_t offset);
    //v10 helpers of the two callbacks above (definitions in
    //VmExecutorNativeCallbacks.cpp): the arm fills from a view record's
    //own strides/offset, the resolver peels depth-one to the owning
    //record's type row for the created rank.
    static void FillViewRecordArrayView(VmExecutor* e, int32_t handle,
                                        NativeArrayView* out);
    static uint16_t ResolveViewOwnerType(VmExecutor* e, int32_t targetHandle,
                                         uint8_t rank);
    //Locate the scalar row for (elemRtk, rank) (elemTypeIdx == 0xFFFF)
    //through FindArrayTypeDef. Lookup-only against the immutable in-run
    //row space: declared shapes resolve to their module rows, undeclared
    //scalar shapes to the pre-registered overlay tail.
    uint16_t FindScalarArrayTypeIdx(uint8_t elemRtk, uint8_t rank) const;

    //Allocate a handle from the ByteStream side table. Returns 1-based handle.
    int32_t AllocByteStreamHandle();
    //Allocate a handle from the FileStream side table. Returns 1-based handle.
    int32_t AllocFileStreamHandle();
    //Phase 8e-3: allocate a handle from the List<T> side table. Returns 1-based.
    int32_t AllocListHandle();
    //Phase 8e-3 fix-up: read this.__handle from callParamBase[0] for a List
    //intrinsic. Validates this-heap-idx, handle, and upper bound. Returns the
    //1-based handle. methodName is used in error messages.
    int32_t ReadListHandle(uint16_t callParamBase, uint8_t* locals,
        const char* methodName);
    //Phase 8e-4: Dict<K,V> side table operations. Mirror List's shape.
    int32_t AllocDictHandle();
    int32_t ReadDictHandle(uint16_t callParamBase, uint8_t* locals,
        const char* methodName);
    //Phase 8e-4: kind-aware key equality. Branches on m_slotKinds[k]:
    //  RTK_Class            → heap-idx identity
    //  RTK_Struct           → StructValuesEqual (below)
    //  RTK_Boxed            → BoxedValuesEqual (below)
    //Returns false when either idx is out of bounds or kind mismatch.
    bool DictKeysEqual(int32_t k1, int32_t k2) const;

    //0.7.5: full-payload equality for two RTK_Boxed records. Shared by
    //DictKeysEqual and FindListElement — both previously read only the
    //low value cell, which made 4294967295 == -1 true once 8-byte rows
    //(long/ulong) boxed into 3-cell records {tag, lo, hi}. Strings
    //compare by content (StrValCopy, the frozen-view equality path);
    //float keeps IEEE value-bit equality (NaN≠NaN) via the lo cell;
    //8-byte rows compare both cells.
    bool BoxedValuesEqual(int32_t a, int32_t b) const;

    //v0.13.0 D1: field-wise deep equality for two RTK_Struct records —
    //the DeepCopyStruct dual. Value fields compare by value (nested
    //structs recurse; strings by content; scalars width-aware, the
    //BoxedValuesEqual cell discipline); reference-shaped fields
    //(class/array/interface/func) compare by handle, exactly what the
    //copy path stores. Cell-granularity — no record-level lock (see the
    //m_slotKinds block).
    bool StructValuesEqual(int32_t a, int32_t b) const;

    //v0.13.15 (Task 12): the hash twins of the two comparators above —
    //INTR_Object_GetHashCode routes every RTK_Boxed receiver here so
    //the protocol keeps its equals => hash contract (value-equal boxes
    //hash equal). BoxedValueHashCode mirrors BoxedValuesEqual's arms
    //(string by content, the same std::hash the String face uses;
    //scalar by payload at the row's width; struct through the recursive
    //field walk); StructValueHashCode mirrors StructValuesEqual field
    //for field. Reference kinds never enter — the caller keeps their
    //identity hash.
    int32_t BoxedValueHashCode(int32_t a) const;
    int32_t StructValueHashCode(uint16_t typeIdx, int32_t recordIdx) const;

    //v0.13.0 D4: content equality for two RTK_Func records — the
    //OpFuncEquality triple (target, receiver, form) lifted into a const
    //comparator so container entries and Dict keys match two references
    //to one function (OpMakeFunc never interns). Callers pre-check the
    //kind; bounds are re-checked defensively.
    bool FuncRecordValuesEqual(int32_t a, int32_t b) const;

    //Phase 8c: clear per-stream object-ID tables. Called from BS_Reset,
    //BS_Close, and FS_Close so subsequent operations start with a fresh
    //identity table. Templated on StreamState so it works for both
    //ByteStreamState and FileStreamState without a common base.
    template<typename StreamState>
    static void ClearObjIdState(StreamState& st) {
        st.serializeObjIds.clear();
        st.deserializeObjIds.clear();
        st.nextObjId = 1;
    }

    static const size_t RECURSE_LIMIT = 1000;
    static const size_t GC_THRESHOLD_DEFAULT = 1024;
    static const size_t STRUCT_SERIALIZE_DEPTH_LIMIT = 64;
    static const size_t TOSTRING_DEPTH_LIMIT = 64;  //Phase 9b-pre: collection toString cycle/DoS bound
    //DoS hardening for untrusted streams: cap string/class-name length so a
    //garbage or malicious length prefix (e.g. 2 GiB) cannot trigger OOM.
    static const size_t MAX_STRING_LENGTH = 16 * 1024 * 1024;  // 16 MiB
    const CompiledModule* m_currModule = nullptr;
    //Runtime instance-field layout view (0.9.12 T1): rebuilt whenever
    //InitializeForRun binds a new module; consumers read class fields
    //through it instead of the CompiledClass parallel arrays.
    VmClassLayout m_classLayout;
    //0.12.6: static slot storage for the bound module — one zeroed
    //8-byte cell per staticSlots record, rebuilt with the layout view.
    VmStaticSlots m_staticSlots;
    //0.14.24 D3b: the VM-owned full array-type row space — the module
    //rows copied in order (a declared shape keeps its compile-time
    //row index, so the as-cast row-index identity holds), followed by
    //a pre-registered overlay tail: {kind, 0xFFFF, rank} for every
    //streamable scalar kind (12 primitives + string) x rank 1..
    //kMaxArrayRank. Rank-generic native outputs and cross-process
    //stream shapes the reader never declared mint through these rows;
    //the row space itself is the stream-side accept whitelist (a kind
    //or rank outside it misses and is rejected with the historical
    //diagnostic). Built at run bind (BuildArrayRowSpace, the
    //m_classLayout ownership precedent) and immutable in-run — no
    //carrier, collector or host bridge ever races a writer. All VM
    //row consumers read THIS member, never m_currModule->arrayTypes.
    std::vector<CompiledArrayType> m_arrayTypeRows;
    //String objectization: runtime strings are GC-managed immutable objects.
    //An RTK_String slot holds a handle into m_stringObjs; the string domain
    //has no null (0.13.4 ruling D26) — handle 0 is the immortal, interned
    //empty string, so the zero bit pattern is the string default value
    //(Go's zero-value string). Reference-kind slots keep 0 = null: strings
    //enter them only boxed, via OP_Box. Compile-time constants are eagerly
    //materialized as immortal Flat objects at Execute() start (JVM
    //constant-pool semantics).
    struct StrObj {
        enum class Form : uint8_t { Flat, Cons };
        Form form = Form::Flat;
        bool immortal = false;   //constant materialization; never swept
        bool interned = false;   //in the short-string table (== fast path)
        std::string str;         //Flat: content; Cons: unused
        int32_t left = 0, right = 0;  //Cons: child handles (0 = empty side)
    };
    ChunkedArray<StrObj> m_stringObjs;
    //Parallel to m_stringObjs — kept in step at exactly three sites:
    //GrowStrShardBlockLocked (the growth arm), MarkPhase's head reset,
    //SweepStrings' tail reset.
    std::vector<bool> m_strMarkBits;
    ShardFreeList m_strShards;
    std::vector<int32_t> m_constStrCache;  //constant idx -> immortal handle
    //Name → host function table for native calls. The flag carries the
    //K2 slice 4 blocking declaration (registration channel); non-blocking
    //natives run with the GIL held as before.
    //GIL removal batch 1 (§7.2) invariant: while frames execute this
    //table is read-only. Writes belong to registration time — host
    //RegisterNative* before the run, and the run-init prewarm in
    //InitializeForRun (which tolerates unavailable modules so the
    //first call keeps its lazy diagnostic).
    struct NativeEntry {
        NativeFn fn = nullptr;
        bool blocking = false;
    };
    std::unordered_map<std::string, NativeEntry> m_natives;
    //K2 slice 4 (§2.5): local roots live during a blocking native call
    //(JNI local-ref shape). Address entries cover the staged arg/ret
    //cells on the carrier's C++ stack (the native writes them after
    //entry, so only address rooting sees the final values); value
    //entries cover handles created by NativeHost callbacks mid-call
    //(newString et al.) before the native copies them into ret. All
    //mutations happen under the GIL; each blocking arm removes
    //exactly its own entries on every exit path after reacquiring
    //(K6 D11: concurrent arms interleave pushes, so position-based
    //truncation could erase a LIVE arm's roots).
    struct NativeCallRoot {
        const uint8_t* cells = nullptr;  //address form base (null = value)
        uint32_t cellCount = 0;          //address form: 8-byte cell count
        int32_t value = 0;               //value form: created handle
        uint64_t owner = 0;              //K6 D11: the blocking arm that
                                         //pushed this (0 = never valid)
    };
    std::vector<NativeCallRoot> m_nativeCallRoots;
    //K8: host-boundary resources are not stores, so they take small
    //dedicated leaf mutexes instead of domain locks. This one guards
    //both root registries (native call roots and host roots) — pushes,
    //staging and removal only; the collector reads at rendezvous.
    mutable std::mutex m_rootRegistryMutex;
    //Depth of blocking-native sections entered on this thread. Creating
    //callbacks root their handles only while this is non-zero (a
    //non-blocking native holds the GIL across the whole call, so no GC
    //can intervene between creation and the native writing the handle).
    static thread_local int t_blockingNativeDepth;
    //K6 D11: the innermost blocking arm on this thread — callback-created
    //value roots attribute to it (nested arms save/restore around their
    //invoke). 0 outside any blocking section.
    static thread_local uint64_t t_currentNativeRootOwner;
    //Lazy on-demand loader for native modules (standard-library DLLs and
    //third-party modules use it). Created on first native-module need.
    std::unique_ptr<NativeLibraryLoader> m_upNativeLoader;

    //Last captured backtrace (filled by Execute's catch block).
    std::string m_lastBacktrace;

    //K2 slice 1: confluence slot for an auxiliary-carrier error (slice 2
    //writes it; the primary carrier rethrows it exactly once in
    //JoinAndCollect). Backtrace snapshotted at the capture site because
    //the unwind records live on the capturing thread's slot (K7) —
    //the primary carrier cannot read them after the fact.
    std::exception_ptr m_auxError;
    std::string m_auxBacktrace;

    //ndb: debugger front end (null = disabled).
    IDebugHooks* m_pDebugHooks = nullptr;

    //v0.13.22 Task 6: per-function statement-start bitmaps — one bit
    //per instruction offset, set where the function's line table
    //records a numbered statement start. The dispatch loop's arrival
    //check tests one bit per instruction (the debug opcode this
    //replaces is gone: record, position and checkpoint are one thing).
    //Indexed by functions[] index; dropped whenever the module or the
    //hooks change, self-built on first use in between.
    std::vector<std::vector<uint64_t>> m_statementStartBits;

    //Host I/O sink (null = write stdout / read stdin as before).
    IHostIo* m_pHostIo = nullptr;

    //Extension point ⑤: owned by the embed adapter (HostFunctionTable);
    //never null-deref'd — CallNative tests before asking.
    IHostFunctions* m_pHostFunctions = nullptr;

    //Extension point ③: host-registered roots as (kind, value) pairs —
    //see PushHostRoot. Small by construction (host-held references);
    //linear pop is fine.
    struct HostRoot { uint8_t kind; int32_t value; };
    std::vector<HostRoot> m_hostRoots;

    //Input side: the source is the host seam when a host is installed,
    //else the portable stdin reader; TokenView owns the shared cursor.
    std::unique_ptr<LineSource> m_upInputSource;
    std::unique_ptr<TokenView> m_upInputView;
    //K8: the console conversation mutexes (host-boundary, not stores).
    //Input serializes the lazy view init and the cursor state; output
    //serializes host callbacks that are not promised thread-safe. They
    //are separate so a carrier blocked at a prompt does not stall
    //another carrier's prints.
    mutable std::mutex m_consoleInMutex;
    mutable std::mutex m_consoleOutMutex;

    //v11 R8: per-executor host module state slots (moduleState tag ->
    //stored pointer + dtor). Torn down in ~VmExecutor (defined with the
    //teardown in VmExecutorNativeHost.cpp): all carriers are stopped
    //and the scheduler member — with its work pool — is still alive,
    //so a net-module dtor can cv-wait on its queued resolver jobs.
    //Dtors run in tag order (std::map iteration).
    void TeardownModuleStates();
    std::map<std::string, std::pair<void*, void (*)(void*)>> m_moduleStates;
    mutable std::mutex m_moduleStateMutex;

    //ndb: functions[] index of the innermost frame. Module functions
    //vector is stable after load (no reallocation), so pointer
    //difference is valid.
    uint16_t CurrentFuncIdx() const;

    //ndb: OnThrow checkpoint fired from every NLangThrow raise site
    //v14 (ABI): the device status → language exception conversion —
    //the single mapping table (the category semantics are fixed in the
    //TensorDeviceStatus doc comment in NativeHost.h). The GC release
    //path does NOT call this (it cannot throw inside the sweep
    //invariants; its status parks in the backend's sticky register).
    void RaiseDeviceStatus(const TensorDeviceStatus& st);
    //(built-in RaiseNlangException, OP_Throw, OP_Rethrow) before the
    //throw, so the full NLang stack is still alive. pc/line are the
    //frame's position (PositionOfFrame): the interval of the raising
    //instruction, or the throw point when that interval is synthetic.
    //Definition in VmExecutorDebug.cpp.
    void FireOnThrow(int32_t exceptionHeapIdx = 0);

    //v0.13.22 Task 6: the OnStatement checkpoint, fired by the arrival
    //check in DispatchSegment<true> when the in-flight instruction
    //opens a statement — the offset holds a numbered line-table
    //record, so the record, the reported position and the checkpoint
    //are one thing (design §到达规则). opPc is that offset; the frame
    //has already stored it, so PositionOfFrame reads this statement's
    //interval. The re-entry that re-opens an already-reported
    //statement is exempted by the segment's one-shot resumeArrival,
    //not here. Definition in VmExecutorArrival.cpp.
    void FireOnStatementArrival(uint16_t opPc);

    //v0.13.22 Task 7: the arrival check queries this bitmap of every
    //instruction it dispatches, so the cache-hit path is defined
    //inline here; the cold (re)build lives in VmExecutorArrival.cpp.
    //Under a front end the whole cache is prebuilt at run start
    //(InitializeForRun) and at every hook change (SetDebugHooks), so
    //the dispatch loop never pays the builder. An empty vector means
    //a stripped artifact or no module: no statement ever arrives.
    const std::vector<uint64_t>& StatementStartBitsOf(
        const CompiledFunction& func) {
        static const std::vector<uint64_t> kNoBits;
        if (!m_currModule)
            return kNoBits;
        const size_t idx =
            static_cast<size_t>(&func - m_currModule->functions.data());
        if (idx < m_currModule->functions.size()
            && idx < m_statementStartBits.size()) {
            const std::vector<uint64_t>& bits = m_statementStartBits[idx];
            if (!bits.empty())
                return bits;
        }
        return BuildStatementStartBitsOf(func);
    }

    //Cold builder behind the inline lookup: validates func against
    //the loaded module, allocates the cache row when missing, fills
    //it from the line table's numbered records, and returns the
    //cache reference. Definition in VmExecutorArrival.cpp.
    const std::vector<uint64_t>& BuildStatementStartBitsOf(
        const CompiledFunction& func);

    //Drop the cached bitmaps; the next use rebuilds them from the
    //current module's line tables. Called when the module changes
    //(InitializeForRun) and when the hooks change (SetDebugHooks).
    void RebuildStatementStartBits();

    //v0.13.23 Task 12 (spec D-10): true while any frame of the running
    //context has an armed unwinding search — the deferred tail drain or
    //a catch-filter evaluation window (the armed flag is per-frame, so
    //the scan covers throws raised inside tail/filter calls; it doubles
    //as the propagating exception's GC root, CallFrame.h). FireOnThrow
    //suppresses the freeze inside that window: a pause there would
    //resume with the drain/filter bookkeeping still armed and shift the
    //recovery semantics.
    bool UnwindSearchInFlight() const {
        for (const auto& frame : EvalStack())
            if (frame.search.inflightExcHeapIdx != 0)
                return true;
        return false;
    }

    //ndb: shallow value formatters + view plumbing. Definitions live in
    //VmExecutorDebug.cpp (separate TU: the executor core only gains
    //checkpoint calls, all inspection logic stays out of it). All
    //const; none may execute NLang code or touch the NLang heap.
    std::string FormatDebugLocalSlot(const LocalDescriptor& ld,
        const uint8_t* frameLocals) const;
    std::string FormatDebugHeapValue(int32_t heapIdx) const;
    std::string FormatDebugClassInstance(int32_t heapIdx) const;
    std::string FormatDebugStructInstance(int32_t heapIdx) const;
    std::string FormatDebugArray(int32_t heapIdx) const;
    //v0.12.7 Task 13: view-record display — dims in the shape, the
    //strides/offset pair in a suffix, elements resolved along the owner.
    std::string FormatDebugViewArray(int32_t heapIdx) const;
    //Rank-notation short tag ("<double[,] view>") for nested references.
    std::string DebugViewShortTag(const std::vector<int32_t>& view) const;
    //Registry kind naming shared by the debug formatter TUs (defined in
    //VmExecutorDebug.cpp).
    static const char* DebugKindName(uint8_t kind);
    std::string FormatDebugList(int32_t handle) const;
    std::string FormatDebugDict(int32_t handle) const;
    //One field/element cell by declared kind, registry stride aware:
    //8-byte scalar kinds (long/ulong; double with Task 7) read cells
    //[cellIdx, cellIdx+1]. Single renderer for class/struct fields,
    //array elements and boxed payloads (the tag doubles as the
    //declared kind there).
    std::string FormatDebugField(const std::vector<int32_t>& slot,
        size_t cellIdx, uint16_t declaredKind) const;
    std::string FormatDebugElementHeap(int32_t heapIdx) const;
    std::string FormatDebugRefShort(int32_t heapIdx) const;
    std::string FormatDebugBoxed(const std::vector<int32_t>& slot) const;
    std::string FormatDebugStringIdx(int32_t idx) const;
    //v0.13.9 phase 3 Task 11: byref/promoted slot display (locals table
    //kinds RTK_Byref / RTK_ByrefCell / RTK_Promoted). A byref slot
    //renders the pair (&#<handle>[<cell>] -> value) — the aggregate kind
    //treats an offset-0 pair as the whole record (the D9 convention),
    //the cell kind always resolves the addressed cell's element kind; a
    //promoted slot renders its box's plain value (the slot's upper half
    //is stale — only the low handle is read). ByrefElementKindOf
    //resolves the element kind for the kindName composition in
    //FrameLocals (kDebugKindUnresolved = unresolved).
    std::string FormatDebugByrefSlot(const uint8_t* frameLocals,
        uint16_t offset, uint8_t slotKind) const;
    std::string FormatDebugPromotedSlot(const uint8_t* frameLocals,
        uint16_t offset) const;
    uint8_t ByrefElementKindOf(const uint8_t* frameLocals,
        uint16_t offset, uint8_t slotKind) const;
    uint8_t ByrefCellKindOf(size_t handle, size_t cell) const;
    //v0.12.6 Task 9: static-slot display helpers (VmExecutorDebug.cpp) —
    //cell rendering by declared kind + owner init-phase lookup.
    std::string StaticSlotInitPhase(const CompiledStaticSlot& slot,
                                    size_t slotIdx) const;
    std::string FormatDebugStaticCell(uint8_t kind,
                                      const uint8_t* cell) const;

    //String object store (definitions in VmExecutorStrings.cpp).
    //By value: rvalue products (to_string temporaries, concat/readFile
    //buffers moved at their call sites) arrive with zero copies; lvalue
    //callers pay one copy at the call boundary and the body then moves
    //into the slot — never worse than the old const& form.
    int32_t CreateNewString(std::string content);              //runtime create, interns <=kShortStringMaxBytes
    int32_t CreateConstantString(const std::string& content);  //immortal flat (intern path + immortal bit)
    bool IsInternedString(int32_t handle) const;             //live + in the short-string table
    bool StringsEqual(int32_t hA, int32_t hB);               //single source for OP_Eq_str / OP_Ne_str
    int32_t AllocConsString(int32_t left, int32_t right);    //O(1) zero-copy node
    int32_t AllocStringObj();                                //raw slot, sets m_gcPressure
    bool IsLiveStringHandle(int32_t handle) const;
    //Requires an Execute()-initialized store; all callers are
    //mid-execution today. A non-live handle fails fast (ruling D26:
    //handle 0 is the live empty string, so only a producer bug or a GC
    //defect reaches the throw).
    const std::string& StrVal(int32_t handle);               //execution path (flattens in place)
    //Shared cons-subtree walk behind both accessors (iterative; deep
    //left-leaning chains stay stack-safe).
    void FlattenInto(std::string& out, int32_t handle) const;
    void MarkString(int32_t handle);                         //traces cons children
    void SweepStrings();                                     //Task 2

    //Struct heap: each slot is a vector of int32 values (one per field).
    //Index 0 is a sentinel (empty slot).
    using StructSlot = std::vector<int32_t>;
    ChunkedArray<StructSlot> m_structHeap;

    //Payload base of a heap array record, derived from the record's
    //own rank cell: callers cannot pair a record with a foreign rank
    //(hardcoded rank-1 reads once corrupted rank >= 3 shapes). A
    //corrupt record throws here, at the single derivation point,
    //instead of mis-reading neighbouring cells.
    static size_t ArrayPayloadBase(const StructSlot& record)
    {
        if (record.size() < 4)
            throw std::runtime_error(
                "NLang VM: corrupt array record (truncated header)");
        const int32_t rank = record[2];
        if (rank < 1 || rank > kMaxArrayRank)
            throw std::runtime_error(
                "NLang VM: corrupt array record (rank out of range)");
        //The header includes the dims run (and its alignment pad cell):
        //a record shorter than the header has a truncated dims section,
        //and every dims reader (strides, format, GC) would walk past it.
        const size_t base =
            ArrayHeaderCells(static_cast<uint8_t>(rank));
        if (record.size() < base)
            throw std::runtime_error(
                "NLang VM: corrupt array record (truncated dimensions)");
        return base;
    }

    //GC infrastructure.
    ChunkedArray<uint8_t>  m_slotKinds;      //parallel to m_structHeap: RTK_Class/RTK_Struct/0=free
    ChunkedArray<uint16_t> m_slotStructIdx;  //parallel to m_structHeap: struct CompiledStruct index (class uses slot[0])
    //v0.13.9 phase ② ruling revision: whole-record struct reads and
    //writes are CELL-granularity, same as single-field access — no
    //record-level lock. Concurrent torn observation of a shared struct
    //is the user's coordination duty (Mutex/AtomicInt, spec §10.1),
    //matching the mainstream precedent (C# struct copy, Go value copy).
    //GC-safe by construction: NoteGcPressure is a pending-flag store,
    //not a safepoint — the GcWorldStop rendezvous happens only at
    //dispatch boundaries, never mid-copy-walk.
    //v0.13.1 (D1): per-object instantiation descriptor, parallel to
    //m_structHeap — construction (OP_New) writes the interned
    //GenericInstDescriptor*; every other slot kind and every free slot
    //stays null. Descriptors are interned and process-immortal, so the
    //sweep needs no hook here (freeing the slot just orphans the null).
    ChunkedArray<GenericInstDescriptor*> m_instDescByHeap;
    //v0.14.x device line: per-array payload residency, parallel to
    //m_structHeap — 0 = host payload inline in the record cells (every
    //pre-existing path), 1 = device payload (record stores the 64-bit
    //device pointer in its payload-area descriptor cells; byte/ubyte and
    //every native-minted array stay host — the D2 kind/mechanism gate).
    //Every Alloc*OnHeap writes it (host) before any device branch
    //overrides it; SweepPhase clears released device slots back to 0 so
    //free-list reuse never inherits a stale device mark.
    ChunkedArray<uint8_t>  m_arrResidency;
    //The device line's device selector (ABI v16): parallel to
    //m_arrResidency, meaningful only where that says device (1) — the
    //device id whose context owns the payload. Every lifecycle site
    //that writes m_arrResidency writes this entry in the same step;
    //host records keep it 0. uint8_t bounds the device count at 255 —
    //far above any device a single process hosts.
    ChunkedArray<uint8_t>  m_arrDevice;
    //The tensor module's device backend hooks (set once at module init
    //via setTensorDeviceHooks, immutable afterwards — the run-init
    //sequence registers natives before any user frame or carrier
    //starts). m_tensorHooksActive distinguishes "registered" from the
    //all-zero struct; device creation and transfers raise the Base
    //family by name when inactive.
    TensorDeviceHooks m_tensorHooks = {};
    bool m_tensorHooksActive = false;
    //v0.13.1: descriptor-table rows resolved at run start (index
    //parallel to CompiledModule::descriptorTable). Static rows intern
    //from their canonical name; composition record rows (runtime composition)
    //stay null until that path lands.
    std::vector<GenericInstDescriptor*> m_descCache;
    std::vector<bool>     m_markBits;       //parallel to m_structHeap: GC mark bit
    ShardFreeList m_heapShards;   //K8: per-carrier free heap slot shards
    DomainLockSet m_domainLocks;  //K8: Growth (later: Container/Sync/Stream/StrMaint)
    //Native-creator gate: keeps out-of-denominator creating and the
    //collection from interleaving. A carrier parked inside a blocking
    //native (and a host thread through the bridge) created VM objects
    //OUTSIDE the GC rendezvous — the collection's quiescence premise
    //("no bytecode and no store allocation can run") never covered
    //those creations, and a fresh slot could slip between the collector's
    //root-registry snapshot and the creating thread's root push, getting
    //swept dead before it was reachable (v0.13.6 net crash:
    //lastErrorText's creation swept mid-call). The elected collector takes
    //this gate EXCLUSIVELY across CollectGarbage; every creation callback
    //takes it SHARED across create + fill + root push, so a collection
    //either sees the root or waits for it, while creation-vs-creation stays as
    //concurrent as the lock-free allocator and m_rootRegistryMutex
    //already allow. The gate never sits on the hot bytecode path: only
    //out-of-denominator creation callbacks and the collection itself touch
    //it, so steady-state multithreaded execution pays nothing (a plain
    //mutex here would additionally serialize creators against each
    //other — a global lock wider than the race it closes).
    //Lock order: GIL before gate before domain/registry locks. The
    //collector holds the GIL across the whole collection (it retakes
    //it inside the mark scans); with the gate taken first, that gave
    //collector-gate/creator-GIL vs creator-gate/collector-GIL — an
    //ABBA deadlock (v0.13.6 review C1). Create callbacks that need the
    //GIL take GilEnsureGuard before the gate; GIL-free creation sites must
    //raise nothing inside their gate span, because raising takes the
    //GIL and would invert the order behind the gate.
    //Reentry: a gated creation span that raises (the array/view error
    //paths) reaches this gate a second time through RaiseNlangException,
    //which creates and roots the exception graph through the gate
    //itself. Shared ownership is not recursive — a waiting writer
    //blocks new shared owners — so those spans hold the gate through
    //NativeCreationGate below, which counts per-thread depth instead of
    //locking twice.
    //Durability contract: a created handle is only durable once rooted;
    //a span that creates several objects (the exception graph: instance,
    //message, backtrace) keeps the gate held across the group, or an
    //earlier unrooted handle could be swept between two creation calls
    //(v0.13.6 review I2).
    std::shared_mutex m_nativeAllocGate;
    //Shared-gate holder with per-thread reentry depth: creation callbacks
    //take it at their entry; a raise inside a gated span relocks the
    //same gate through the raiser's own creation and root push, and the
    //depth counter keeps the outer hold alive until the last scope
    //exits. Keyed by gate address so two executors driven from one
    //thread cannot cross counters.
    class NativeCreationGate {
    public:
        explicit NativeCreationGate(VmExecutor& exec)
            : m_gate(exec.m_nativeAllocGate) {
            if (++ThreadDepth()[&m_gate] == 1)
                m_gate.lock_shared();
        }
        NativeCreationGate(const NativeCreationGate&) = delete;
        NativeCreationGate& operator=(const NativeCreationGate&) = delete;
        ~NativeCreationGate() {
            if (--ThreadDepth()[&m_gate] == 0)
                m_gate.unlock_shared();
        }
    private:
        static std::map<std::shared_mutex*, int>& ThreadDepth() {
            static thread_local std::map<std::shared_mutex*, int> depth;
            return depth;
        }
        std::shared_mutex& m_gate;
    };
    //K8: slots appended per growth event. DEFAULT_SHARD_BLOCK in
    //production (mimalloc-style batch refill); 1 under gc-stress so the
    //store stays exactly as large as its population.
    size_t m_allocQuantum = DEFAULT_SHARD_BLOCK;
    size_t m_gcThreshold = GC_THRESHOLD_DEFAULT;
    //K7: atomic trigger flag — allocation sites store the synthesized
    //threshold condition under the GIL (release); the GIL-free backedge
    //poll only loads (acquire) and must never read the store sizes
    //unlocked. Cleared in CollectAndComplete (GIL held, after the
    //collection, before Complete).
    std::atomic<bool> m_gcPressure{false};
    std::atomic<int> m_gcRendezvousParks{0};  //K7: parked arrivals (per run)
    std::atomic<bool> m_gcThrowOnceForTests{false};  //K8: injected failure
    std::atomic<bool> m_gcCollectInFailureCatchForTests{false};
    std::atomic<int>  m_creationRootGapMs{0};  //white-box creation/root pause
    std::atomic<int>  m_collectGateGapMsForTests{0};   //C1 seam: gate pause
    std::atomic<int>  m_collectGateGapTimesForTests{0}; //C1 seam: remaining
    bool m_lastRaiseCreatedRootedForTests = false;  //I1 pin: window registry hit
    size_t m_gcCollections = 0;    //K6 D7: per-run collection count
    bool   m_conservativeBandForTests = false;  //K2 slice 5 A/B knob
    size_t m_heapAllocCountForTests = 0;  //exact TakeHeapSlot count (pins)

    //String-store GC plumbing (collection activates in Task 2).
    static const size_t kStrGcThresholdDefault = 1024;
    size_t m_strGcThreshold = kStrGcThresholdDefault;
    static const size_t kShortStringMaxBytes = 40;  //Lua short-string cutoff
    std::unordered_map<std::string, int32_t> m_shortStrTable;  //weak: content -> live handle
    static constexpr uint8_t kStrFormDead = 0xFF;   //free-slot sentinel

    //K7 frame privatization: the evaluation stack moved to the carrier
    //slot (running frames belong to the thread executing them). These
    //accessors route to the current thread's slot — the carrier's own
    //storage, or the fallback slot for host threads re-entering through
    //the bridge. The steal protocol is unchanged: parking moves frames
    //into ctx->frames, resume moves them back. Deliberately const (the
    //slot is thread state reached through the scheduler pointer, not
    //executor-object state; const debug views read it) and returning a
    //mutable ref for the same reason.
    std::vector<CallFrame>& EvalStack() const { return m_spScheduler->CarrierEvalStackRef(); }
    //Unwind records + resume-rethrow arming are per-thread companion
    //state for the same reason they were executor-global before: only
    //one evaluation window runs at a time per thread.
    std::vector<UnwindFrame>& UnwindFrames() const { return m_spScheduler->CarrierUnwindFramesRef(); }
    int32_t& ResumeThrowExcIdxRef() const { return m_spScheduler->CarrierResumeThrowExcIdxRef(); }

    //K1 decision 5: the single-carrier scheduler. The running context's
    //frames ARE the slot's evalStack (a park steals them into the context — see
    //VmScheduler.h's file header).
    std::unique_ptr<VmScheduler> m_spScheduler =
        std::make_unique<VmScheduler>();

    //Back-edge quota state (K1 decision 5; K2 slice 2 carrier-ized).
    //Trip limit = configured budget (test knob survives ResetPerRunState);
    //the budget itself lives on the running carrier's scheduler slot
    //(_several carriers are in flight at once — a single member would
    //serialize them wrongly_), reset per dispatch; fire/skip counters
    //feed the white-box tests. Nested evaluation windows skip the quota
    //entirely (bounded re-entrant slice; see the quota comment in
    //VmExecutorOpsControl.cpp).
    int m_schedTripLimit = DEFAULT_SCHEDULER_TRIP_BACKEDGES;
    //P2-4: the entry function of the current run, stashed by
    //CarrierLoop so a nested pump's served contexts can go through
    //RunContextWindow's uniform tail (their fresh-root arm is
    //unreachable — spawned contexts always resume — but the signature
    //requires the reference). Null outside a carrier dispatch.
    const CompiledFunction* m_pumpMainFunc = nullptr;
    //K7: incremented on the back-edge fast path outside the GIL.
    std::atomic<int> m_quotaFires{0};
    std::atomic<int> m_preemptSkips{0};
    //K2 slice 2: the auxiliary carrier pool. One record per launched
    //thread; exited is shared_ptr so a detached thread (grace deadline
    //hit mid-host-callback) still owns its flag safely.
    struct AuxCarrier {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> exited;
    };
    std::vector<AuxCarrier> m_auxCarriers;
    uint32_t m_carrierThreadCount = 1;   //plan ruling P1: library default 1
    std::mutex m_auxExitMutex;
    std::condition_variable m_auxExitCv;
    //K1 Slice 6: a pending exception object to throw at the next RunFrames
    //entry (a joiner resumed after its FAILED target rethrows the target's
    //original exception INTO the restored frame stack, so the joiner's own
    //try/catch — and the uncaught path — see it exactly as if the join
    //call had thrown). 0 = none; consumed at entry. Armed by the carrier
    //only (top-level resume, nestDepth 0). K7: lives on the carrier slot
    //as ResumeThrowExcIdxRef().
    //K1 Slice 6: cached "Thread" class index (spawn creates instances).
    int16_t m_threadClassIdx = -1;
    //K3: cached "Future" class index (typed spawn creates instances).
    int16_t m_futureClassIdx = -1;

    //Phase 9d: cached class indices for the built-in Exception hierarchy.
    //Initialized in Execute() via module.FindClass; -1 = not found (only
    //possible if the runtime is launched against a malformed module that
    //somehow lacks the built-in registrations).
    int16_t m_throwableClassIdx = -1;
    int16_t m_cancelledClassIdx = -1;
    int16_t m_exceptionGroupClassIdx = -1;
    int16_t m_exceptionClassIdx = -1;
    int16_t m_nullPtrExcClassIdx = -1;
    int16_t m_divZeroExcClassIdx = -1;
    int16_t m_invalidCastExcClassIdx = -1;  //v0.8.5: InvalidCastException
    int16_t m_oobExcClassIdx = -1;
    int16_t m_assertExcClassIdx = -1;
    int16_t m_ioExcClassIdx = -1;       //Phase 11: IOException
    int16_t m_initExcClassIdx = -1;  //v0.12.6 D12: InitializationException
    int16_t m_channelClosedExcClassIdx = -1;  //K3: ChannelClosedException
    int16_t m_domainExcClassIdx = -1;  //v0.13.21 Task 6: DomainException

    //Phase 11 Q9: PRNG for math.random/randomi. Bare MT19937 arithmetic
    //only — std::uniform_*_distribution is implementation-defined and
    //would break cross-platform determinism after math.srand. The engine
    //is the self-implemented VmMt19937 (bit-identical to std::mt19937 —
    //pinned by the vm_tests RNG test): the standard engine hides its
    //state, and the device line needs an exact snapshot + discard for
    //the uniform kernel's shared-stream contract. Reselected from
    //random_device at each Execute() so runs differ unless the program
    //calls math.srand itself.
    VmMt19937 m_rng;
    //K8: serializes the shared engine's draws and reseeds (host-boundary
    //leaf mutex — the engine is not a store).
    mutable std::mutex m_rngMutex;

    //Phase 9d: allocate a built-in Exception instance of the given class,
    //set message + populate backtrace from the current evaluation-stack snapshot,
    //and throw NLangThrow carrying its heap idx. The throw site is expected
    //to be a converted `throw std::runtime_error(...)` site; the caller
    //supplies the human-readable message (used for what() / debugging).
    [[noreturn]] void RaiseNlangException(int16_t classIdx, const std::string& msg);
    //K2 slice 4: building half of the above (no throw) — the NativeHost
    //raiseException callback roots the fresh object before throwing it
    //across the blocking-native GIL gap.
    int32_t BuildNlangException(int16_t classIdx, const std::string& msg);
    //v0.12.4 backtrace half of BuildNlangException: create the List<string>
    //cell[3] value with one boxed entry per active call frame,
    //innermost-first. Returns the list's heap idx (-1 when the List
    //class is not registered).
    int32_t CreateBacktraceList();
    //v0.13.23 Task 9 (D-1): the first-throw backtrace capture shared by
    //OP_Throw/OP_Rethrow. An Exception ctor initializes the backtrace
    //field (cell[3]) to an empty List; the FIRST throw over the object
    //writes the CreateBacktraceList snapshot (the VM-raise f02 shape),
    //any later throw reads a non-empty list and leaves the first shot.
    //Non-exception-shaped slots (too-short record, stale idx) are no-ops
    //— the raise's own report paths own malformed-operand diagnosis.
    void CaptureBacktraceOnFirstThrow(int32_t excHeapIdx);
    //v0.17.1: build the Cancelled object at the target's own safe point
    //(message = "task cancelled", reason = the request text, backtrace
    //from the restored evaluation stack) and deliver it once.
    int32_t BuildCancelled(const std::string& reason);
    //Called at entry and loop back-edges: throws NLangThrow(Cancelled)
    //when the current context has an undelivered request and is outside
    //any handler/cleanup mask and nested evaluation window.
    void DeliverCancelledIfPending();
    //v0.17.2: post-native IO-cancel delivery (aborted retry vs a
    //syscall that won the race).
    void DeliverBlockingNativeCancel(ExecutionContext* ctx);
    //v0.17.4: aggregation/suppression support.
    int32_t BuildExceptionGroup(
        const std::vector<std::pair<int, int32_t>>& failures);
    void AppendSuppressed(int32_t targetExcIdx, int32_t suppressedExcIdx);

    //v0.8.5: the message an NLangThrow carries for a thrown exception
    //object. cell[1] holds the message string handle (the ctor intrinsic
    //and RaiseNlangException share the layout); an empty message falls
    //back to the class leaf name (a bare `throw Exception()`-shaped
    //object still names itself). Anything unreadable (non-class object,
    //stale handle) keeps the caller's legacy text.
    //v0.12.4 D8: the returned text is the full chain — a
    //"<Type>: <message>" top line plus one "Caused by:" hop per cause
    //link (FormatExceptionChain).
    std::string ThrownMessageOf(int32_t heapIdx, const char* fallback) const;

    //v0.12.4 D8: the failure-report rendering of one exception object —
    //"<Type>: <message>" (bare "<Type>" when the message is empty) plus
    //one "\nCaused by: <Type>: <message>" line per cause hop. Cause
    //links live at cell[5] (D7 layout). v0.13.23: the unwind-time
    //chain-tail append (AppendCauseChainTail) can make a shared cause
    //node reach back into a wrapper's chain, so cycles are no longer
    //impossible by construction — both walks bound their hop count by
    //kMaxCauseChainWalk (defensive; a user-visible chain stays far
    //below the cap).
    //FormatCauseChainTail is the hops-only suffix, shared by this and
    //the unobserved-failure report (which composes its own top line).
    std::string FormatExceptionChain(int32_t excHeapIdx) const;
    std::string FormatCauseChainTail(int32_t excHeapIdx) const;

    //Phase 11: argument/range/parse errors of stdlib intrinsics raise the
    //BASE Exception (no dedicated argument-exception subclass exists).
    //Defined in IntrinsicsString.cpp; users are that family TU and the
    //public host bridge wrapper RaiseHostException.
    [[noreturn]] void RaiseNlangExceptionBase(const std::string& msg);

    //Frames captured during exception unwinding (records live on the
    //carrier slot via UnwindFrames(); the UnwindFrame struct itself
    //moved to CallFrame.h at namespace scope in K7). Populated by
    //RecordUnwindAndPopFrame as RunFrames unwinds frames innermost-first;
    //cleared when a catch handler takes the exception, so only the
    //uncaught path yields observable text (FormatBacktrace renders it).

    //ByteStream side table: handle (1-based) → state.
    struct ByteStreamState {
        std::vector<uint8_t> buf;
        size_t pos = 0;
        bool closed = false;
        //Phase 8c — per-stream object-identity table for class-typed struct
        //fields. Two maps because serialize looks up heapIdx→id and deserialize
        //looks up id→heapIdx; never both directions in one operation. A stream
        //is either reading or writing within a session, so a single nextObjId
        //counter serves both maps; Reset (BS only) and Close clear all three.
        std::unordered_map<int32_t, uint32_t> serializeObjIds;   // heapIdx -> assignedId
        std::unordered_map<uint32_t, int32_t> deserializeObjIds; // assignedId -> heapIdx
        uint32_t nextObjId = 1;
    };
    std::vector<std::unique_ptr<ByteStreamState>> m_byteStreams;
    std::vector<int32_t> m_byteStreamFreeList;

    //FileStream side table: handle (1-based) → state.
    struct FileStreamState {
        std::unique_ptr<std::fstream> fs;
        bool writable = false;
        bool readable = false;
        bool closed = false;
        //Phase 8c — see ByteStreamState for rationale.
        std::unordered_map<int32_t, uint32_t> serializeObjIds;   // heapIdx -> assignedId
        std::unordered_map<uint32_t, int32_t> deserializeObjIds; // assignedId -> heapIdx
        uint32_t nextObjId = 1;
    };
    std::vector<std::unique_ptr<FileStreamState>> m_fileStreams;
    std::vector<int32_t> m_fileStreamFreeList;

    //Phase 8e-3: List<T> side table. All elements are heap idxs (boxed
    //primitives via OP_Box, or class refs directly). One CompiledClass named
    //"List" is shared by all instantiations (erasure). The synthetic
    //SnClassDecl "List<int>" / "List<Point>" / ... exists only at compile time.
    struct ListSlot {
        std::vector<int32_t> elements;  //each entry is a heap idx (RTK_Boxed or RTK_Class)
    };
    std::vector<ListSlot> m_listStore;       //index = handle-1 (0 reserved for null)
    std::vector<int32_t>  m_listFreeList;    //recycled slots after GC sweep
    int16_t m_listClassIdx = -1;             //set when "List" CompiledClass is located
    //Shared INTR_List_IndexOf/Contains matcher (was ~25 verbatim-
    //duplicated lines in each intrinsic): decodes the probe value and
    //compares it against each stored element — boxed primitives by tag
    //(strings by content, others by bits), reference values by identity.
    //Returns the matching index or -1.
    int32_t FindListElement(const ListSlot& list, int32_t value);
    //K8 formatting snapshots: one Container-domain section, copy out.
    std::vector<int32_t> SnapshotListElements(int32_t handle) const;
    std::vector<std::pair<int32_t, int32_t>> SnapshotDictEntries(
        int32_t handle) const;

    //Phase 8e-4: Dict<K,V> side table. Entries are (K heap idx, V heap idx)
    //pairs; K and V are uniformly heap idxs (boxed primitives via OP_Box at
    //the call site, or class refs passed directly). Linear-scan lookup is
    //O(n) per op — acceptable for typical NLang scripts; future optimization
    //(open-addressing hashtable) is a separate phase.
    struct DictSlot {
        std::vector<std::pair<int32_t, int32_t>> entries;
    };
    std::vector<DictSlot> m_dictStore;       //index = handle-1 (0 reserved for null)
    std::vector<int32_t>  m_dictFreeList;    //recycled slots after GC sweep
    int16_t m_dictClassIdx = -1;             //set when "Dict" CompiledClass is located

    //K1 Slice 8 / K8: Mutex side table. ownerId -1 = unlocked (context
    //ids are ≥ 0 — main IS 0, so 0 cannot double as the free sentinel).
    //Only context ids live here, never heap idxs, so GC does not trace
    //this store.
    //K8 two-phase park handshake: a parking lock registers kPending and
    //its recheck either commits (kCommitted — parked or stealing; an
    //unlock in the mark→steal stretch delivers through the K7
    //framesParked handshake) or finds kAcquired — unlock already
    //transferred ownership inside the registration→migration window
    //(the aborting parker returns holding the lock). Wakers stamp
    //kPending entries and deliver to kCommitted entries; exactly one
    //party consumes each entry: stamped → its aborting parker, committed
    //→ its delivering waker.
    struct SyncWaiter {   //P2-1: renamed from MutexWaiter — one waiter
                          //shape shared by the Mutex/Semaphore stores
        enum class Phase : uint8_t { kPending, kAcquired, kCommitted };
        int contextId;
        Phase phase = Phase::kPending;
    };
    struct MutexSlot {
        int ownerId = -1;
        std::deque<SyncWaiter> waiters;   //FIFO arrival order
    };
    std::vector<MutexSlot> m_mutexStore;     //index = handle-1 (0 reserved for null)
    std::vector<int32_t>   m_mutexFreeList;  //recycled slots after GC sweep
    int16_t m_mutexClassIdx = -1;            //set when "Mutex" CompiledClass is located

    //0.10.21: ReentrantMutex side table — the Mutex shape plus a
    //per-owner hold count. Re-entry (owner == self) increments the
    //count and never parks; unlock decrements and only hands off at
    //zero (the handoff grants a FRESH count of 1). Same Sync-domain
    //two-phase park handshake and the 0.10.18 stamp discipline as the
    //Mutex store.
    struct RMutexSlot {
        int ownerId = -1;
        int count = 0;
        std::deque<SyncWaiter> waiters;   //FIFO arrival order
    };
    std::vector<RMutexSlot> m_rmutexStore;     //index = handle-1 (0 reserved for null)
    std::vector<int32_t>    m_rmutexFreeList;  //recycled slots after GC sweep
    int16_t m_rmutexClassIdx = -1;             //set when "ReentrantMutex" CompiledClass is located

    //0.10.22: AtomicInt side table. Plain int32 value — the
    //sync-category lock serializes every read-modify-write across
    //carriers (std::atomic is neither copyable nor movable, which the
    //store's growth/reuse paths require; and the lock makes it moot).
    struct AtomicSlot {
        int32_t value = 0;
    };
    std::vector<AtomicSlot> m_atomicStore;     //index = handle-1 (0 reserved for null)
    std::vector<int32_t>    m_atomicFreeList;  //recycled slots after GC sweep
    int16_t m_atomicClassIdx = -1;             //set when "AtomicInt" CompiledClass is located

    //P2-1 (v0.10.17): Semaphore side table. count = available permits;
    //waiters are the FIFO parked acquirers (SyncWaiter, shared with the
    //Mutex store). Invariant: a live waiter implies count ==
    //0 — release hands the permit straight to the front waiter, it
    //never counts up past one.
    struct SemaphoreSlot {
        int count = 0;
        std::deque<SyncWaiter> waiters;   //FIFO arrival order
    };
    std::vector<SemaphoreSlot> m_semaphoreStore;   //index = handle-1 (0 reserved for null)
    std::vector<int32_t>       m_semaphoreFreeList;  //recycled slots after GC sweep
    int16_t m_semaphoreClassIdx = -1;         //set when "Semaphore" CompiledClass is located

    //K1 Slice 9 / K8: Channel side table. buffered holds element values
    //as heap idxs (boxed primitives or class refs) in FIFO order; live
    //(kPending/kCommitted) waiters exist only while the buffer is empty
    //(recv parks solely on an empty open channel; send hands off to the
    //front live waiter directly instead of buffering). GC traces
    //buffered through MarkChannelElements; waiters hold raw pointers,
    //never heap idxs.
    //K8 two-phase park handshake (same shape as SyncWaiter): kValue —
    //a value was written through resultPtr (send handoff or close
    //draining the buffer); kClosed — close chose the exception outcome
    //(the aborting parker raises it locally; the delivering waker arms
    //the committed shape through the wake call's rethrow parameter —
    //never a flag, which would race a mid-park abort).
    struct ChannelWaiter {
        enum class Phase : uint8_t {
            kPending, kValue, kClosed, kCommitted
        };
        int contextId;
        uint8_t* resultPtr;   //frame slot / evalArea band — park-stable
        Phase phase = Phase::kPending;
    };
    //Bounded sends park value+owner FIFO; send returns nothing, so
    //there is no result destination. Phase semantics as above: recv's
    //slot-free path moves the value into the buffer and stamps kValue
    //(the aborting sender's recheck returns with the send complete) or
    //delivers to kCommitted (moved + wake); close stamps kClosed /
    //collects the committed senders. No trace arm: a pending value
    //stays anchored by its sender's parked frame until it lands in
    //buffered (traced) or is dropped.
    struct PendingSend {
        enum class Phase : uint8_t {
            kPending, kValue, kClosed, kCommitted
        };
        int32_t value;
        int senderId;
        Phase phase = Phase::kPending;
    };
    struct ChannelSlot {
        std::deque<int32_t> buffered;
        std::deque<ChannelWaiter> waiters;
        bool closed = false;
        int32_t capacity = 0;   //K3 task 4: 0 = unbounded
        std::deque<PendingSend> pending;
    };
    std::vector<ChannelSlot> m_channelStore;   //index = handle-1 (0 reserved for null)
    std::vector<int32_t>     m_channelFreeList;//recycled slots after GC sweep
    int16_t m_channelClassIdx = -1;            //set when "Channel" CompiledClass is located

    //slot[0] of a container/sync-primitive instance heap entry holds
    //classIdx; slot[1] holds __handle (List/Dict/Mutex/Channel share the
    //layout). Used by GC trace/sweep and ReadListHandle.
    static constexpr int kListHandleFieldOffset = 1;
    //A RTK_Boxed heap record has layout [typeTag, valueLo, valueHi]
    //(0.7.5: 3 cells; the hi cell carries the upper half of 8-byte rows
    //and is ignored for narrower ones). Used by boxing/unboxing, GC
    //trace, and the shared BoxedValuesEqual comparator.
    static constexpr int kBoxedValueSlot = 1;
    //Cap for one-level debug dumps ("<Point{x=1, y=2, ...}>"): the
    //element renderers in VmExecutorDebug*.cpp share it.
    static constexpr int kMaxElementsShown = 5;
};

//v0.13.23 Task 5: cause-chain walk helpers for the unwind-time
//replacement junction (spec section 5: shared-tail append with a
//bidirectional cycle guard). The
//cause slot is cell[5] (D7 layout). External linkage, declared in the
//VM-internal header so the unit-test TU includes them directly (the
//brief's link decision: static internal linkage is unreachable from
//the test binary); definitions in VmExecutorRaise.cpp, one template
//implementation per operation behind two thin overloads — the
//production heap (ChunkedArray<StructSlot>) and the test's raw
//cell vector share the walk.
//Hop cap (kMaxCauseChainWalk): the guard must terminate even on a
//cyclic chain — the shared-tail append can close a cycle
//(wrapper A's chain gains wrapper B whose chain already contains A's
//shared cause node), and a hang inside the unwinder search is worse
//than a skipped link.
constexpr uint32_t kMaxCauseChainWalk = 1024;

//True when the cause chain of fromHead (inclusive: identity hits)
//reaches target; bounded walk, misses on out-of-range or malformed
//cells.
bool CauseChainContains(const ChunkedArray<std::vector<int32_t>>& heap,
                        int32_t fromHead, int32_t target);
bool CauseChainContains(const std::vector<std::vector<int32_t>>& heap,
                        int32_t fromHead, int32_t target);
//Walk the cause chain of newerHead to its terminal cell (cause slot 0)
//and write older there; a non-positive/out-of-range head or a cap hit
//(no terminal cell found within kMaxCauseChainWalk hops — a cyclic
//chain) is a defensive no-op.
void AppendCauseChainTail(ChunkedArray<std::vector<int32_t>>& heap,
                          int32_t newerHead, int32_t older);
void AppendCauseChainTail(std::vector<std::vector<int32_t>>& heap,
                          int32_t newerHead, int32_t older);

//v0.13.23 Task 7 (D-6): handler-table matcher — true when the runtime
//class row reaches one of the listed catch-arm rows through the
//superClassIdx chain (every arm matches its own class and its
//subclasses; several arms match when any one hits). The guard row
//(0xFFFF first) answers before the walk; a walk leaving the table is a
//miss. This answers the shared template rows only: instantiations of one
//template share the row (erasure), so the closed-instantiation identity
//proof for descriptor-carrying arms (v0.13.20 D-8) is layered by
//VmExecutor::MatchesCatchTypes. External linkage for the unit test.
bool CatchTypeIndicesMatch(const std::vector<CompiledClass>& classes,
                           int32_t actualClassIdx,
                           const std::vector<uint16_t>& typeIndices);

} // namespace nlang
