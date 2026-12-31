// NativeLibraryLoader unit tests. Real fixture shared libraries are built
// alongside this test; we load them for real (no mocks of the loader) and
// verify discovery, registration, ABI/entry errors and idempotence.
#include "test_support/test_scratch.h"

#include "NativeLibraryLoader.h"
#include "nlang/vm/NativeHost.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>

using namespace nlang;

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg) \
    do { \
        if (cond) { ++g_pass; } \
        else { ++g_fail; std::fprintf(stderr, "FAIL: %s\n", msg); } \
    } while (0)

namespace {

// Minimal host for invoking the registered sample functions (string creation).
struct MiniHost {
    NativeHost table;
    std::map<int32_t, std::string> strings;
    int nextHandle = 1;

    MiniHost() {
        std::memset(&table, 0, sizeof(table));
        table.abiVersion = NLANG_HOST_ABI_VERSION;
        table.getString = &GetString;
        table.newString = &NewString;
    }

    //v13 string side: the byte length carries the content.
    static const char* GetString(NativeHost* self, int32_t handle,
                                 int64_t* outLen) {
        auto* m = reinterpret_cast<MiniHost*>(self);
        auto it = m->strings.find(handle);
        if (it == m->strings.end()) {
            if (outLen) *outLen = 0;
            return nullptr;
        }
        if (outLen) *outLen = static_cast<int64_t>(it->second.size());
        return it->second.c_str();
    }
    static int32_t NewString(NativeHost* self, const char* utf8, int64_t len) {
        auto* m = reinterpret_cast<MiniHost*>(self);
        int32_t h = m->nextHandle++;
        m->strings[h] = (utf8 && len > 0)
            ? std::string(utf8, static_cast<size_t>(len)) : std::string();
        return h;
    }
};

void PutInt(uint8_t* args, int slot, int32_t v) {
    std::memcpy(args + slot * NLANG_VALUE_SIZE, &v, sizeof(v));
}

int32_t GetRetInt(const uint8_t* ret) {
    int32_t v = 0;
    std::memcpy(&v, ret, sizeof(v));
    return v;
}

void TestLoadAndCall(const std::string& fixtureDir) {
    NativeLibraryLoader loader;
    loader.AddSearchDir(fixtureDir);

    std::map<std::string, NativeFn> fns;
    std::map<std::string, bool> blocking;
    //The fixture modules' init functions never touch the host argument,
    //so nullptr stands in for the executor's host here.
    loader.EnsureLoaded("sample",
        [&](const std::string& ns, const std::string& name, NativeFn fn,
            bool isBlocking) {
            fns[ns + "." + name] = fn;
            blocking[ns + "." + name] = isBlocking;
        },
        nullptr);

    CHECK(fns.size() == 4, "sample module registers 4 functions");
    CHECK(fns.count("sample.add") && fns.count("sample.doubleFloat")
          && fns.count("sample.greet")
          && fns.count("sample.blockPing"), "sample function names");
    //ABI v5: the blocking registrar routes through the same callback
    //with the flag set; the plain registrar leaves it false.
    CHECK(blocking["sample.blockPing"], "blockPing registered blocking");
    CHECK(!blocking["sample.add"] && !blocking["sample.doubleFloat"]
          && !blocking["sample.greet"],
          "other sample functions registered non-blocking");

    MiniHost host;

    // add(2, 3) -> 5
    uint8_t args[NLANG_VALUE_SIZE * 2] = {};
    PutInt(args, 0, 2);
    PutInt(args, 1, 3);
    uint8_t ret[NLANG_VALUE_SIZE] = {};
    fns["sample.add"](&host.table, ret, args, 2);
    CHECK(GetRetInt(ret) == 5, "sample.add computes 2+3");

    // doubleFloat(2.5) -> 5.0
    float in = 2.5f;
    int32_t inBits = 0;
    std::memcpy(&inBits, &in, sizeof(float));
    PutInt(args, 0, inBits);
    fns["sample.doubleFloat"](&host.table, ret, args, 1);
    float out = 0.0f;
    int32_t outBits = GetRetInt(ret);
    std::memcpy(&out, &outBits, sizeof(float));
    CHECK(out == 5.0f, "sample.doubleFloat computes 2*2.5");

    // greet("bob") -> "hello bob"
    int32_t nameHandle =
        host.table.newString(&host.table, "bob", std::strlen("bob"));
    PutInt(args, 0, nameHandle);
    fns["sample.greet"](&host.table, ret, args, 1);
    int32_t resultHandle = GetRetInt(ret);
    const char* text = host.table.getString(&host.table, resultHandle, nullptr);
    std::string copied = text ? text : "";
    CHECK(copied == "hello bob", "sample.greet builds greeting");

    // blockPing("bob") -> "blocking:bob" (same call ABI either channel)
    PutInt(args, 0, nameHandle);
    fns["sample.blockPing"](&host.table, ret, args, 1);
    resultHandle = GetRetInt(ret);
    text = host.table.getString(&host.table, resultHandle, nullptr);
    copied = text ? text : "";
    CHECK(copied == "blocking:bob", "sample.blockPing callable");
}

void TestIdempotent(const std::string& fixtureDir) {
    NativeLibraryLoader loader;
    loader.AddSearchDir(fixtureDir);
    int firstCount = 0;
    loader.EnsureLoaded("sample",
        [&](const std::string&, const std::string&, NativeFn, bool) {
            ++firstCount;
        },
        nullptr);
    int secondCount = 0;
    loader.EnsureLoaded("sample",
        [&](const std::string&, const std::string&, NativeFn, bool) {
            ++secondCount;
        },
        nullptr);
    CHECK(firstCount == 4, "first init registers 4");
    CHECK(secondCount == 0, "second EnsureLoaded does not re-init");
}

void TestNotFound() {
    NativeLibraryLoader loader;
    loader.AddSearchDir("Z:/no/such/dir/one");
    loader.AddSearchDir("Z:/no/such/dir/two");
    bool threw = false;
    std::string message;
    try {
        loader.EnsureLoaded("ghost",
            [](const std::string&, const std::string&, NativeFn, bool) {},
            nullptr);
    } catch (const std::runtime_error& e) {
        threw = true;
        message = e.what();
    }
    CHECK(threw, "missing module throws");
    CHECK(message.find("ghost") != std::string::npos
          && message.find("one") != std::string::npos,
          "missing-module error names the namespace and searched paths");
}

void TestBadAbi(const std::string& fixtureDir) {
    NativeLibraryLoader loader;
    loader.AddSearchDir(fixtureDir);
    bool threw = false;
    std::string message;
    int registrations = 0;
    try {
        loader.EnsureLoaded("badabi",
            [&](const std::string&, const std::string&, NativeFn, bool) {
                ++registrations;
            },
            nullptr);
    } catch (const std::runtime_error& e) {
        threw = true;
        message = e.what();
    }
    CHECK(threw, "bad ABI throws");
    CHECK(message.find("ABI") != std::string::npos,
          "bad-ABI error mentions ABI");
    //0.11.4 follow-up: the fixture registers before returning its bad
    //version. Version validation must reject the module BEFORE its init
    //runs — a registration delivered here points into a module the
    //loader unloads on the very next line.
    CHECK(registrations == 0,
          "rejected module must not leak registrations into the host");
}

//0.11.4 follow-up: the ABI check is an nlang_abi_version export resolved
//and validated before nlang_native_init is even resolved. A module
//without the probe is rejected by name; its init (which registers and
//returns a correct version) must never run.
void TestMissingAbiProbe(const std::string& fixtureDir) {
    NativeLibraryLoader loader;
    loader.AddSearchDir(fixtureDir);
    bool threw = false;
    std::string message;
    int registrations = 0;
    try {
        loader.EnsureLoaded("noprobe",
            [&](const std::string&, const std::string&, NativeFn, bool) {
                ++registrations;
            },
            nullptr);
    } catch (const std::runtime_error& e) {
        threw = true;
        message = e.what();
    }
    CHECK(threw, "module without the ABI probe must be rejected");
    CHECK(message.find("nlang_abi_version") != std::string::npos,
          "missing-probe error names nlang_abi_version");
    CHECK(registrations == 0,
          "no registration may run before the probe is validated");
}

//0.11.4 follow-up review: the init return value is informational — the
//probe is the single version authority. A module whose init returns a
//wrong constant must still load and its registration must reach the
//host; a refactor that re-adds a return-value check fails here.
void TestInitReturnInformational(const std::string& fixtureDir) {
    NativeLibraryLoader loader;
    loader.AddSearchDir(fixtureDir);
    int registrations = 0;
    bool threw = false;
    try {
        loader.EnsureLoaded("badreturn",
            [&](const std::string&, const std::string&, NativeFn, bool) {
                ++registrations;
            },
            nullptr);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(!threw, "a wrong init return must not reject the module");
    CHECK(registrations == 1,
          "the module's registration must reach the host");
}

void TestNoEntry(const std::string& fixtureDir) {
    NativeLibraryLoader loader;
    loader.AddSearchDir(fixtureDir);
    bool threw = false;
    std::string message;
    try {
        loader.EnsureLoaded("noentry",
            [](const std::string&, const std::string&, NativeFn, bool) {},
            nullptr);
    } catch (const std::runtime_error& e) {
        threw = true;
        message = e.what();
    }
    CHECK(threw, "missing entry throws");
    CHECK(message.find("nlang_native_init") != std::string::npos,
          "missing-entry error names nlang_native_init");
}

} // namespace

//0.11.4 C: build-tree fallback. With no explicit search dirs, the loader
//must still find the stdlib native modules through the built-in fallback
//(walk up from the executable to <build>/native/<config>). The test exe
//runs from <build>/tests/<config>, so the walk reaches the build root.
void TestBuildTreeFallback() {
    NativeLibraryLoader loader;
    const std::string path = loader.LocateModuleFile("io");
    CHECK(!path.empty(), "fallback must resolve nlang_io in the build tree");
    CHECK(path.find("native") != std::string::npos,
          "resolved path must come from the native output directory");
}

//0.11.4 C review: pin the explicit-dirs-before-fallback order. A decoy
//nlang_io.dll (the badabi fixture renamed) sits in an explicit search
//dir while the real module is reachable through the fallback: correct
//order loads the decoy and dies on its ABI check; a reversed order
//would load the real module silently.
void TestExplicitDirsWinOverFallback() {
    namespace fs = std::filesystem;
    const fs::path decoyDir = nlang::test::ScratchDir("nlang_loader_order_test");
    std::error_code ec;
    fs::remove_all(decoyDir, ec);
    fs::create_directories(decoyDir, ec);
#if defined(_WIN32)
    const fs::path badAbi = fs::path(FIXTURE_DIR) / "nlang_badabi.dll";
    const fs::path ioDecoy = "nlang_io.dll";
#else
    const fs::path badAbi = fs::path(FIXTURE_DIR) / "libnlang_badabi.so";
    const fs::path ioDecoy = "libnlang_io.so";
#endif
    fs::copy_file(badAbi, decoyDir / ioDecoy,
                  fs::copy_options::overwrite_existing, ec);
    CHECK(!ec, "decoy copy must succeed");

    NativeLibraryLoader loader;
    loader.AddSearchDir(decoyDir.string());
    bool threw = false;
    std::string message;
    try {
        loader.EnsureLoaded("io",
            [](const std::string&, const std::string&, NativeFn, bool) {},
            nullptr);
    } catch (const std::runtime_error& e) {
        threw = true;
        message = e.what();
    }
    CHECK(threw, "the explicit-dir decoy must win the load");
    CHECK(message.find("ABI") != std::string::npos,
          "the decoy is detectable through its ABI mismatch");

    fs::remove_all(decoyDir, ec);
}

//Package-cache precedence (v0.16.31): the extraction cache holds the
//closure loader's fingerprint-verified copies, so a same-named loose
//file on the library search path — even the working directory a ctest
//run happens to sit in (the pkg_artifact_imports corpus pins exactly
//this on Linux, where the single-config build drops the probe .so
//right into the CWD) — must never answer first. Pinned dirs are
//scanned before every regular search dir; pure file-lookup probe, no
//real module needed.
void TestPinnedCacheDirsWinOverSearchDirs() {
    namespace fs = std::filesystem;
    const fs::path looseDir =
        nlang::test::ScratchDir("nlang_loader_pinned_loose");
    const fs::path pinnedDir =
        nlang::test::ScratchDir("nlang_loader_pinned_cache");
    std::error_code ec;
    fs::remove_all(looseDir, ec);
    fs::remove_all(pinnedDir, ec);
    fs::create_directories(looseDir, ec);
    fs::create_directories(pinnedDir, ec);
    CHECK(!ec, "scratch dirs must create");
#if defined(_WIN32)
    const char* moduleName = "nlang_zzpinned.dll";
#else
    const char* moduleName = "libnlang_zzpinned.so";
#endif
    const fs::path fileName(moduleName);
    { std::ofstream loose(looseDir / fileName); loose << "loose"; }
    { std::ofstream pinned(pinnedDir / fileName); pinned << "pinned"; }

    //Pinned outranks the regular search dirs, whatever their order.
    NativeLibraryLoader loader;
    loader.AddSearchDir(looseDir.string());
    loader.AddPinnedSearchDir(pinnedDir.string());
    const std::string found = loader.LocateModuleFile("zzpinned");
    CHECK(found == (pinnedDir / fileName).string(),
          "the pinned (package-cache) dir must win the lookup");

    //A namespace only the regular dir carries is still found there.
    NativeLibraryLoader plainLoader;
    plainLoader.AddSearchDir(looseDir.string());
    const std::string looseOnly = plainLoader.LocateModuleFile("zzpinned");
    CHECK(looseOnly == (looseDir / fileName).string(),
          "a regular dir without a pinned rival still resolves");

    fs::remove_all(looseDir, ec);
    fs::remove_all(pinnedDir, ec);
}

int main() {
    std::string fixtureDir = FIXTURE_DIR;
    std::fprintf(stderr, "=== NativeLibraryLoader Unit Tests ===\n");
    std::fprintf(stderr, "fixtureDir=%s\n", fixtureDir.c_str());
    auto run = [](const char* name, void(*fn)(const std::string&),
                  const std::string& arg) {
        try {
            fn(arg);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "UNCAUGHT in %s: %s\n", name, e.what());
            ++g_fail;
        }
    };
    run("LoadAndCall", &TestLoadAndCall, fixtureDir);
    run("Idempotent", &TestIdempotent, fixtureDir);
    try { TestNotFound(); }
    catch (const std::exception& e) {
        std::fprintf(stderr, "UNCAUGHT in NotFound: %s\n", e.what());
        ++g_fail;
    }
    run("BadAbi", &TestBadAbi, fixtureDir);
    run("MissingAbiProbe", &TestMissingAbiProbe, fixtureDir);
    run("InitReturnInformational", &TestInitReturnInformational, fixtureDir);
    run("NoEntry", &TestNoEntry, fixtureDir);
    try { TestBuildTreeFallback(); }
    catch (const std::exception& e) {
        std::fprintf(stderr, "UNCAUGHT in BuildTreeFallback: %s\n", e.what());
        ++g_fail;
    }
    try { TestExplicitDirsWinOverFallback(); }
    catch (const std::exception& e) {
        std::fprintf(stderr, "UNCAUGHT in ExplicitDirsWinOverFallback: %s\n",
                     e.what());
        ++g_fail;
    }
    try { TestPinnedCacheDirsWinOverSearchDirs(); }
    catch (const std::exception& e) {
        std::fprintf(stderr, "UNCAUGHT in PinnedCacheDirsWinOverSearchDirs: %s\n",
                     e.what());
        ++g_fail;
    }
    std::fprintf(stderr, "=== Results: %d passed, %d failed ===\n",
                 g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
