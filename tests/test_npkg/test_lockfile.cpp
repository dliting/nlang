//tests/test_npkg/test_lockfile.cpp - lock file + store layout + project
//lock validation (design D6/D7): golden bytes, round trip, ordering,
//strict parse rejections, checksum helpers, depsHash sensitivity, the
//missing-lock/missing-store-file diagnostics pointing at npkg install.
#include "nlang/pkg/LockFile.h"
#include "nlang/pkg/Manifest.h"
#include "nlang/core/NcuPackage.h"
#include "test_support/test_scratch.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace nlang;
using namespace nlang::pkg;

static int g_failures = 0;
#define CHECK(cond) DoCheck((cond), #cond, __LINE__)
static void DoCheck(bool ok, const char* text, int line) {
    if (!ok) { ++g_failures; std::printf("FAIL line %d: %s\n", line, text); }
}

static void WriteText(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

static ManifestDependency Dep(const char* name, const char* range) {
    ManifestDependency d; d.name = name;
    CHECK(VersionRange::Parse(range, d.range));
    return d;
}

static void GoodLockRoundTrip() {
    const std::string dir = nlang::test::ScratchDir("lockfile_ok").string();
    LockData data;
    data.depsHash = FormatChecksumHex(0x0123456789abcdefull);
    LockEntry e; e.name = "json"; e.version = "1.2.0";
    e.checksum = FormatChecksumHex(0xfedcba9876543210ull);
    e.origin = "C:/reg";
    data.packages.push_back(e);
    const std::string path = dir + "/nlang.lock";
    std::string err;
    CHECK(WriteLockFile(path, data, &err));
    const std::string golden =
        "<Lock depsHash=\"0123456789abcdef\">\n"
        "    <Pkg name=\"json\" version=\"1.2.0\" checksum=\"fedcba9876543210\" origin=\"C:/reg\"/>\n"
        "</Lock>\n";
    std::ifstream in(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
    CHECK(bytes == golden);
    // Idempotent second write = identical bytes
    CHECK(WriteLockFile(path, data, &err));
    std::ifstream in2(path, std::ios::binary);
    const std::string bytes2((std::istreambuf_iterator<char>(in2)),
                             std::istreambuf_iterator<char>());
    CHECK(bytes2 == golden);
    // Round trip
    LockData back; std::string why;
    CHECK(ReadLockFile(path, back, &why));
    CHECK(back.depsHash == data.depsHash);
    CHECK(back.packages.size() == 1);
    CHECK(back.packages[0].name == "json");
    CHECK(back.packages[0].version == "1.2.0");
    CHECK(back.packages[0].checksum == e.checksum);
    CHECK(back.packages[0].origin == "C:/reg");
}

static void SortingAndHelpers() {
    const std::string dir = nlang::test::ScratchDir("lockfile_sort").string();
    LockData data;
    data.depsHash = FormatChecksumHex(1);
    LockEntry z; z.name = "zeta"; z.version = "1.0.0";
    z.checksum = FormatChecksumHex(1); z.origin = "r";
    LockEntry a; a.name = "alpha"; a.version = "2.0.0";
    a.checksum = FormatChecksumHex(2); a.origin = "r";
    data.packages = {z, a};
    std::string err;
    CHECK(WriteLockFile(dir + "/nlang.lock", data, &err));
    LockData back; std::string why;
    CHECK(ReadLockFile(dir + "/nlang.lock", back, &why));
    CHECK(back.packages[0].name == "alpha");  //sorted on write
    CHECK(back.packages[1].name == "zeta");
    CHECK(FormatChecksumHex(0) == "0000000000000000");
    CHECK(FormatChecksumHex(0xffffffffffffffffull)
          == "ffffffffffffffff");
    // FileChecksumFnv over a known file = NcuChecksum of its bytes
    const fs::path probe = nlang::test::ScratchDir("lockfile_hash") / "probe.bin";
    WriteText(probe, "abc");
    std::string ferr;
    CHECK(FileChecksumFnv(probe.string(), &ferr)
          == NcuChecksum("abc", 3));
}

static void ReadRejections() {
    const std::string dir = nlang::test::ScratchDir("lockfile_bad").string();
    fs::create_directories(dir);
    const std::string path = dir + "/nlang.lock";
    LockData out; std::string err;
    struct { const char* name; std::string text; } cases[] = {
        {"wrong root",
         "<NotLock depsHash=\"00\"/>\n"},
        {"missing depsHash",
         "<Lock><Pkg name=\"a\" version=\"1.0.0\" checksum=\"aa\" "
         "origin=\"o\"/></Lock>\n"},
        {"bad checksum hex",
         "<Lock depsHash=\"0f\"><Pkg name=\"a\" version=\"1.0.0\" "
         "checksum=\"nothex\" origin=\"o\"/></Lock>\n"},
        {"bad version",
         "<Lock depsHash=\"0f\"><Pkg name=\"a\" version=\"1.0\" "
         "checksum=\"aa\" origin=\"o\"/></Lock>\n"},
        {"bad name",
         "<Lock depsHash=\"0f\"><Pkg name=\"a/b\" version=\"1.0.0\" "
         "checksum=\"aa\" origin=\"o\"/></Lock>\n"},
        {"missing origin",
         "<Lock depsHash=\"0f\"><Pkg name=\"a\" version=\"1.0.0\" "
         "checksum=\"aa\"/></Lock>\n"},
    };
    for (const auto& c : cases) {
        WriteText(path, c.text);
        CHECK(!ReadLockFile(path, out, &err));
        CHECK(!err.empty());
    }
    CHECK(!ReadLockFile(dir + "/missing.lock", out, &err));
}

static void ValidateProjectLockCases() {
    const std::string dir = nlang::test::ScratchDir("lockfile_proj").string();
    const std::vector<ManifestDependency> deps = {Dep("json", "^1.0.0")};
    const std::string file =
        StorePackageFile(dir, "json", "1.2.0");
    fs::create_directories(fs::path(file).parent_path());
    WriteText(file, "package bytes");

    LockData lock;
    lock.depsHash = FormatChecksumHex(ComputeDepsHash(deps));
    LockEntry e; e.name = "json"; e.version = "1.2.0";
    e.checksum = FormatChecksumHex(123); e.origin = "C:/reg";
    lock.packages.push_back(e);
    std::string err;
    CHECK(WriteLockFile(LockFilePath(dir), lock, &err));

    // Happy path: store dirs filled, one per entry.
    {
        LockData got; std::vector<std::string> storeDirs; std::string why;
        CHECK(ValidateProjectLock(dir, deps, got, storeDirs, &why));
        CHECK(storeDirs.size() == 1);
        CHECK(storeDirs[0] == StorePackageDir(dir, "json", "1.2.0"));
    }
    // depsHash mismatch (changed range) -> pointer to npkg install.
    {
        const std::vector<ManifestDependency> changed =
            {Dep("json", "^2.0.0")};
        LockData got; std::vector<std::string> storeDirs; std::string why;
        CHECK(!ValidateProjectLock(dir, changed, got, storeDirs, &why));
        CHECK(why.find("npkg install") != std::string::npos);
    }
    // Hand-deleted store file -> named missing file + pointer.
    {
        fs::remove(file);
        LockData got; std::vector<std::string> storeDirs; std::string why;
        CHECK(!ValidateProjectLock(dir, deps, got, storeDirs, &why));
        CHECK(why.find("json-1.2.0.npkg") != std::string::npos);
        CHECK(why.find("npkg install") != std::string::npos);
        WriteText(file, "package bytes");  //restore
    }
    // Missing lock entirely -> named file + pointer.
    {
        LockData got; std::vector<std::string> storeDirs; std::string why;
        CHECK(!ValidateProjectLock(nlang::test::ScratchDir("lockfile_nolock").string(),
                                  deps, got, storeDirs, &why));
        CHECK(why.find("nlang.lock") != std::string::npos);
        CHECK(why.find("npkg install") != std::string::npos);
    }
}

static void LoadLockForRunCases() {
    const std::string dir = nlang::test::ScratchDir("lockfile_run").string();
    const std::string file = StorePackageFile(dir, "json", "1.2.0");
    fs::create_directories(fs::path(file).parent_path());
    WriteText(file, "package bytes");
    LockData lock;
    lock.depsHash = FormatChecksumHex(1);
    LockEntry e; e.name = "json"; e.version = "1.2.0";
    e.checksum = FormatChecksumHex(1); e.origin = "C:/reg";
    lock.packages.push_back(e);
    std::string err;
    CHECK(WriteLockFile(LockFilePath(dir), lock, &err));

    {
        std::vector<std::string> storeDirs; std::string why;
        CHECK(LoadLockForRun(LockFilePath(dir), storeDirs, &why));
        CHECK(storeDirs.size() == 1);
        CHECK(storeDirs[0] == StorePackageDir(dir, "json", "1.2.0"));
    }
    {
        fs::remove(file);
        std::vector<std::string> storeDirs; std::string why;
        CHECK(!LoadLockForRun(LockFilePath(dir), storeDirs, &why));
        CHECK(why.find("json-1.2.0.npkg") != std::string::npos);
    }
    {
        std::vector<std::string> storeDirs; std::string why;
        CHECK(!LoadLockForRun(dir + "/nope.lock", storeDirs, &why));
        CHECK(!why.empty());
    }
}

int main() {
    GoodLockRoundTrip();
    SortingAndHelpers();
    ReadRejections();
    ValidateProjectLockCases();
    LoadLockForRunCases();
    if (g_failures) { std::printf("%d failure(s)\n", g_failures); return 1; }
    std::printf("all tests passed\n");
    return 0;
}
