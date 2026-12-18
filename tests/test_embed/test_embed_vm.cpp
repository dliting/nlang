//VM-level embedding entry tests: CallByName/CallFunctionByIdx + the host
//value bridge, driven directly on VmExecutor with a real ncc-built .ncu
//(no mocks). Runtime::StaticInit first — the IdString tables must exist
//before any module work (in-process host init contract).
#include "NcuLoader.h"
#include "NcuLinker.h"
#include "VmExecutor.h"
#include "HostFunctionTable.h"
#include <nlang/runtime/Runtime.h>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>

using namespace nlang;
namespace fs = std::filesystem;

static int g_pass = 0, g_fail = 0;
#define TEST(name) do { std::cerr << "  " << #name << " ... "; } while(0)
#define PASS() do { ++g_pass; std::cerr << "OK\n"; } while(0)
#define FAIL(msg) do { ++g_fail; std::cerr << "FAIL: " << msg << "\n"; } while(0)
#define CHECK(cond, msg) \
    do { if (!(cond)) { FAIL(msg); return; } } while(0)

//The fixture .ncu is built at build time by the nlang_embed_fixtures
//target; the path arrives as a compile definition (forward slashes).
#ifndef EMBED_VALUES_NCU
#error "EMBED_VALUES_NCU must be defined by the build"
#endif

static VmExecutor& LoadedExecutor() {
    //Both static: the executor's m_currModule must outlive every test —
    //the member-lifetime pattern Interpreter::Impl uses (a stack-local
    //module would dangle after the first test returns).
    static CompiledModule module;
    static VmExecutor executor;
    static bool initialized = false;
    if (!initialized) {
        const fs::path artifact(EMBED_VALUES_NCU);
        NcuLoader::Options opts;
        opts.searchDirs = {artifact.parent_path().string()};
        const NcuLoader::Result loaded =
            NcuLoader::LoadClosure(artifact.string(), opts);
        module = NcuLinker::Link(loaded.units, loaded.entryKey);
        executor.InitializeForRun(module);
        initialized = true;
    }
    return executor;
}

static void TestCallByNameScalars() {
    TEST(TestCallByNameScalars);
    VmExecutor& e = LoadedExecutor();
    uint8_t args[2][8] = {};
    const int32_t a0 = 2, a1 = 3;
    std::memcpy(args[0], &a0, sizeof(a0));
    std::memcpy(args[1], &a1, sizeof(a1));
    uint8_t result[8] = {};
    e.CallByName("values_demo.add", &args[0][0], 2, result);
    int32_t sum = 0;
    std::memcpy(&sum, result, sizeof(sum));
    CHECK(sum == 5, "add(2,3) == 5");
    PASS();
}

static void TestCallByNameFillsDefaults() {
    TEST(TestCallByNameFillsDefaults);
    VmExecutor& e = LoadedExecutor();
    uint8_t args[1][8] = {};
    const int32_t a0 = 1;
    std::memcpy(args[0], &a0, sizeof(a0));
    uint8_t result[8] = {};
    //withDefaults(1) → b、c 由 defaultValues 补齐（5、9）→ 159
    e.CallByName("values_demo.withDefaults", &args[0][0], 1, result);
    int32_t got = 0;
    std::memcpy(&got, result, sizeof(got));
    CHECK(got == 159, "withDefaults(1) == 159 (defaults 5,9)");
    PASS();
}

static void TestCallByNameStringRoundTrip() {
    TEST(TestCallByNameStringRoundTrip);
    VmExecutor& e = LoadedExecutor();
    const int32_t handle = e.CreateHostString("embed");
    uint8_t args[1][8] = {};
    std::memcpy(args[0], &handle, sizeof(handle));
    uint8_t result[8] = {};
    e.CallByName("values_demo.greet", &args[0][0], 1, result);
    int32_t retHandle = 0;
    std::memcpy(&retHandle, result, sizeof(retHandle));
    CHECK(e.StrValCopy(retHandle) == "hello, embed", "greet round-trip");
    PASS();
}

static void TestCallByNameSurfacesNLangThrow() {
    TEST(TestCallByNameSurfacesNLangThrow);
    VmExecutor& e = LoadedExecutor();
    uint8_t result[8] = {};
    bool threw = false;
    try {
        e.CallByName("values_demo.boom", nullptr, 0, result);
    } catch (const NLangThrow& t) {
        threw = true;
        //Ground truth: a user `throw` raises NLangThrow carrying the heap
        //idx; the message lives on the heap object (Exception:
        //cell[1]=message handle) — since v0.8.5 what() also reads it via
        //ThrownMessageOf. The adapter layer (Task 5) reads it via the
        //field bridge, exactly like this assertion does.
        CHECK(t.heapIdx > 0, "NLangThrow carries the exception heap idx");
        uint16_t msgField = 0;
        CHECK(e.HostFieldNameToIndex(t.heapIdx, "message", msgField),
            "Exception field 'message' resolvable");
        uint8_t msgCell[8] = {};
        e.HostFieldCellGet(t.heapIdx, msgField, msgCell);
        int32_t msgHandle = 0;
        std::memcpy(&msgHandle, msgCell, sizeof(msgHandle));
        CHECK(e.StrValCopy(msgHandle) == "embedded-boom",
            "script message readable via the field bridge");
        CHECK(!e.Backtrace().empty(), "backtrace captured");
    }
    CHECK(threw, "uncaught script throw must surface as NLangThrow");
    PASS();
}

static void TestCallByNameTwiceHeapSurvives() {
    TEST(TestCallByNameTwiceHeapSurvives);
    VmExecutor& e = LoadedExecutor();
    uint8_t result[8] = {};
    try { e.CallByName("values_demo.boom", nullptr, 0, result); } catch (...) {}
    uint8_t args[1][8] = {};
    const int32_t a0 = 4;
    std::memcpy(args[0], &a0, sizeof(a0));
    e.CallByName("values_demo.withDefaults", &args[0][0], 1, result);
    int32_t got = 0;
    std::memcpy(&got, result, sizeof(got));
    CHECK(got == 459, "call after an exception still works (459)");
    PASS();
}

//Dispatch-boundary guard: a native-method callee must never marshal
//through the host table. A method frame carries `this` in slot 0 —
//paramCount counts it while paramTypeDescs/defaultValues exclude it
//(CompiledModule.h sizing contract) — so ArgsFromCells would pair every
//cell with the wrong declared kind. Public registration keys always
//carry a separator dot (registerHostFunction) while method dispatch
//names are bare, which keeps method callees out of the table only as an
//unstated intersection of two distant facts; this test drives the
//internal table directly with a bare key to pin the explicit guard.
static void TestHostTableRejectsNativeMethod() {
    TEST(TestHostTableRejectsNativeMethod);
    VmExecutor& e = LoadedExecutor();
    HostFunctionTable table;
    table.AttachExecutor(&e);
    bool hostFnCalled = false;
    table.Register("bump",
        [&](const std::vector<Value>&) -> Value {
            hostFnCalled = true;
            return Value(int32_t(1));
        });
    e.SetHostFunctions(&table);
    bool threw = false;
    try {
        uint8_t result[8] = {};
        e.CallByName("values_demo.callNativeMethod", nullptr, 0, result);
    } catch (const BadValue& bv) {
        threw = true;
        const std::string msg(bv.what());
        CHECK(msg.find("bump") != std::string::npos,
            "guard message names the method");
        CHECK(msg.find("native method") != std::string::npos,
            "guard message says what was rejected");
    }
    e.SetHostFunctions(nullptr);
    CHECK(threw, "method callee through the host table throws BadValue");
    CHECK(!hostFnCalled, "guard fires before the host function body");
    PASS();
}

//Host-bridge struct leg (v0.13.21 Task 2 review): the bridge must
//address struct fields through the quota-driven row table, not the
//uniform 2-cells-per-field stride. Mix carries offsets {0,1,3} and
//widths {1,2,1}: a stride regression reads field 1 at cells 2..3 —
//in-bounds garbage that fails the exact-value CHECK — while field 2
//lands past the record end and trips the width-aware bounds throw.
//Exact values on Get, Set, and a script-side read-back pin the
//addressing in both directions.
static void TestHostBridgeStructMixFields() {
    TEST(TestHostBridgeStructMixFields);
    VmExecutor& e = LoadedExecutor();
    const int32_t a = 17;
    const int64_t b = 5000000000LL;  //wide: exercises both row cells
    const int8_t c = -3;
    uint8_t args[3][8] = {};
    std::memcpy(args[0], &a, sizeof(a));
    std::memcpy(args[1], &b, sizeof(b));
    //Frame-slot ABI: a narrow scalar occupies the low half-cell as a
    //sign-extended int32 (Marshalling ReadCell/WriteCell contract);
    //staging only the raw 1-byte representation would hand the VM 253.
    const int32_t cCell = c;
    std::memcpy(args[2], &cCell, sizeof(cCell));
    uint8_t result[8] = {};
    e.CallByName("values_demo.makeMix", &args[0][0], 3, result);
    int32_t handle = 0;
    std::memcpy(&handle, result, sizeof(handle));
    CHECK(handle > 0, "makeMix returns a live struct handle");
    //Root the record for the whole leg: the later calls allocate, and a
    //collection during them must not reclaim the unrooted handle.
    e.PushHostRoot(RTK_Struct, handle);

    uint16_t idxA = 0, idxB = 0, idxC = 0;
    CHECK(e.HostFieldNameToIndex(handle, "a", idxA) && idxA == 0,
        "field 'a' resolves to ordinal 0");
    CHECK(e.HostFieldNameToIndex(handle, "b", idxB) && idxB == 1,
        "field 'b' resolves to ordinal 1");
    CHECK(e.HostFieldNameToIndex(handle, "c", idxC) && idxC == 2,
        "field 'c' resolves to ordinal 2");

    uint8_t cellA[8] = {}, cellB[8] = {}, cellC[8] = {};
    CHECK(e.HostFieldCellGet(handle, idxA, cellA) == RTK_Int32,
        "a declares Int32");
    CHECK(e.HostFieldCellGet(handle, idxB, cellB) == RTK_Long,
        "b declares Long");
    CHECK(e.HostFieldCellGet(handle, idxC, cellC) == RTK_Byte,
        "c declares Byte");
    int32_t gotA = 0;
    int64_t gotB = 0;
    int32_t gotC = 0;
    std::memcpy(&gotA, cellA, sizeof(gotA));
    std::memcpy(&gotB, cellB, sizeof(gotB));
    std::memcpy(&gotC, cellC, sizeof(gotC));
    CHECK(gotA == a, "host reads a == 17 from row cell 0");
    CHECK(gotB == b, "host reads wide b from row cells 1..2");
    CHECK(gotC == c, "host reads c == -3 from row cell 3");

    //Write side: overwrite the wide and the trailing narrow field, then
    //let the script read them back through the row-relative field ops.
    const int64_t newB = -6000000000LL;
    const int8_t newC = 9;
    uint8_t setB[8] = {}, setC[8] = {};
    std::memcpy(setB, &newB, sizeof(newB));
    const int32_t newCCell = newC;  //same half-cell ABI as the read side
    std::memcpy(setC, &newCCell, sizeof(newCCell));
    e.HostFieldCellSet(handle, idxB, setB);
    e.HostFieldCellSet(handle, idxC, setC);

    uint8_t rd[1][8] = {};
    std::memcpy(rd[0], &handle, sizeof(handle));
    uint8_t r[8] = {};
    e.CallByName("values_demo.mixB", &rd[0][0], 1, r);
    int64_t scriptB = 0;
    std::memcpy(&scriptB, r, sizeof(scriptB));
    CHECK(scriptB == newB, "script reads the host-written wide b");
    e.CallByName("values_demo.mixC", &rd[0][0], 1, r);
    int32_t scriptC = 0;
    std::memcpy(&scriptC, r, sizeof(scriptC));
    CHECK(scriptC == newC, "script reads the host-written c");
    e.CallByName("values_demo.mixA", &rd[0][0], 1, r);
    int32_t scriptA = 0;
    std::memcpy(&scriptA, r, sizeof(scriptA));
    CHECK(scriptA == a, "adjacent a survives the wide-field write");
    e.PopHostRoot(RTK_Struct, handle);
    PASS();
}

//Extension point ③: a host-held string handle stays a live GC root
//across collections triggered by real bytecode. The stress thresholds
//are clamped to 4 and never restored, so this test must stay LAST in
//main().
static void TestHostRootProtectsAcrossGc() {
    TEST(TestHostRootProtectsAcrossGc);
    VmExecutor& e = LoadedExecutor();
    e.SetGcStressThresholds(4);
    const int32_t handle = e.CreateHostString("rooted-survivor");
    e.PushHostRoot(RTK_String, handle);
    //Churn: each greet creates fresh cons nodes, pushing the string store
    //past the clamped threshold — CheckGCSafepoint at ExecuteFunction
    //entry collects. The churn arg stays reachable through the callee
    //frame (staged into locals before entry); the survivor is reachable
    //only via the host root — unregistered, the sweep reclaims it and
    //StrValCopy then reads "" (dead handles decode empty).
    uint8_t churnArgs[1][8] = {};
    const int32_t churn = e.CreateHostString("churn");
    std::memcpy(churnArgs[0], &churn, sizeof(churn));
    uint8_t result[8] = {};
    for (int i = 0; i < 16; ++i)
        e.CallByName("values_demo.greet", &churnArgs[0][0], 1, result);
    CHECK(e.StrValCopy(handle) == "rooted-survivor",
        "host-rooted string survives GC collections");
    e.PopHostRoot(RTK_String, handle);
    PASS();
}

int main() {
    Runtime::StaticInit();
    TestCallByNameScalars();
    TestCallByNameFillsDefaults();
    TestCallByNameStringRoundTrip();
    TestCallByNameSurfacesNLangThrow();
    TestCallByNameTwiceHeapSurvives();
    TestHostTableRejectsNativeMethod();
    TestHostBridgeStructMixFields();
    TestHostRootProtectsAcrossGc();
    std::cerr << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
