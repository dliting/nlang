// nloader unit tests (phase 6 Step 3/4): synthetic .ncu images and .npkg
// archives drive the runtime closure loader — entry selection, eager
// discovery from the symbol-import tables, member location on the search
// path, and the one-shot diagnostics contract (design §4 steps 1-2, §6).
// No codegen and no linking here: nlink has its own suite
// (test_nculinker.cpp); these tests pin where the units come from.
#include "test_support/test_scratch.h"
#include "NcuLoader.h"
#include <nlang/core/ModuleLoader.h>
#include "nlang/core/BytecodeOps.h"
#include "nlang/core/CompiledModule.h"
#include "nlang/core/NcuPackage.h"
#include <nlang/compiler/SnExpressions.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace nlang;

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg) \
    do { if (cond) ++g_pass; else { ++g_fail; std::fprintf(stderr, "FAIL: %s\n", msg); } } while (0)

namespace {

namespace fs = std::filesystem;

// A fresh, isolated scenario directory under the temp tree.
fs::path scenarioDir(const char* name) {
    auto d = nlang::test::ScratchDir("nlang_test_nculoader") / name;
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

CompiledModule MakeUnit(const std::string& modulePath) {
    CompiledModule u;
    u.modulePath = modulePath;
    u.name = modulePath;
    return u;
}

// One own function record; names are fully qualified keys ("alib.add") —
// the table convention the linker and loader share.
void AddFunc(CompiledModule& u, const std::string& qualifiedName,
             uint32_t paramCount) {
    CompiledFunction f;
    f.name = qualifiedName;
    f.paramCount = static_cast<uint16_t>(paramCount);
    u.functions.push_back(std::move(f));
}

// One cross-unit function import slot (the discovery input). Mirrors the
// producer's table layout: the import record rides WITH a placeholder
// tail entry in the function table (own entries 0..n-1, imports n..n+m),
// so the image stays structurally well-formed for every ownCount
// consumer (the loader refuses an import count above the table size).
void AddFuncImport(CompiledModule& u, const std::string& targetModule,
                   const std::string& qualifiedName, uint32_t paramCount) {
    u.functionImports.push_back({targetModule, qualifiedName, paramCount, ""});
    AddFunc(u, qualifiedName, paramCount);
}

//One cross-unit static-slot import with its required placeholder tail.
//No class/function import names the target: closure discovery must read
//the static-slot table itself rather than relying on a companion edge.
void AddStaticSlotImport(CompiledModule& u,
                         const std::string& targetModule) {
    CompiledStaticSlot placeholder;
    placeholder.name = "value";
    placeholder.ownerKey = targetModule + ".Box";
    placeholder.ownerKind = 0;
    placeholder.type = TypeDesc{RTK_Int32};
    u.staticSlots.push_back(std::move(placeholder));
    u.staticSlotImports.push_back(
        {targetModule, "value", 0, targetModule + ".Box", false, 0, 0});
}

// Serialize a unit as <dir>/<modulePath>.ncu (the location convention the
// loader probes). entryKey round-trips through the file.
void WriteUnit(const fs::path& dir, const CompiledModule& u,
               const std::string& entryKey = "") {
    std::ofstream out(dir / (u.modulePath + ".ncu"), std::ios::binary);
    WriteCompiledModule(out, u, entryKey);
}

// LoadClosure that must fail; captures the diagnostic.
struct FailResult {
    bool failed = false;
    std::string msg;
};

FailResult MustFail(const std::string& entryArtifact,
                    const std::vector<std::string>& searchDirs) {
    FailResult out;
    try {
        NcuLoader::Options opts;
        opts.searchDirs = searchDirs;
        NcuLoader::LoadClosure(entryArtifact, opts);
    } catch (const std::exception& e) {
        out.failed = true;
        out.msg = e.what();
    }
    return out;
}

bool Contains(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

// Patch a written image's minor version field in place (magic is 8 bytes,
// then major/minor u16 per the .ncu header layout).
void PatchMinorVersion(const fs::path& file, uint16_t minor) {
    std::string image;
    {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream buf;
        buf << in.rdbuf();
        image = buf.str();
    }
    image[10] = static_cast<char>(minor & 0xFF);
    image[11] = static_cast<char>(minor >> 8);
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(image.data(), static_cast<std::streamsize>(image.size()));
    }
}

// --- shape 1: sibling unit discovered from a search dir (.ncu file) ---

void TestSiblingDiscoveredFromDir() {
    const auto dir = scenarioDir("sibling");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "alib", "alib.add", 2);
    WriteUnit(dir, main, "main.main");
    CompiledModule alib = MakeUnit("alib");
    AddFunc(alib, "alib.add", 2);
    WriteUnit(dir, alib);

    NcuLoader::Options opts;
    opts.searchDirs = { dir.string() };
    const NcuLoader::Result r =
        NcuLoader::LoadClosure((dir / "main.ncu").string(), opts);
    CHECK(r.units.size() == 2, "entry + sibling in the closure");
    CHECK(r.units[0].modulePath == "main", "entry unit is units[0]");
    CHECK(r.units[1].modulePath == "alib", "sibling unit follows");
    CHECK(r.entryKey == "main.main", "entry key round-trips");
}

// --- shape 2: transitive chain a -> b -> c, discovered eagerly ---

void TestTransitiveChain() {
    const auto dir = scenarioDir("chain");
    CompiledModule a = MakeUnit("a");
    AddFunc(a, "a.main", 0);
    AddFuncImport(a, "b", "b.f", 1);
    WriteUnit(dir, a, "a.main");
    CompiledModule b = MakeUnit("b");
    AddFunc(b, "b.f", 1);
    AddFuncImport(b, "c", "c.g", 0);
    WriteUnit(dir, b);
    CompiledModule c = MakeUnit("c");
    AddFunc(c, "c.g", 0);
    WriteUnit(dir, c);

    NcuLoader::Options opts;
    opts.searchDirs = { dir.string() };
    const NcuLoader::Result r =
        NcuLoader::LoadClosure((dir / "a.ncu").string(), opts);
    CHECK(r.units.size() == 3, "whole chain discovered");
    CHECK(r.units[2].modulePath == "c", "transitive unit loaded");
}

// --- shape 3: import cycle terminates (eager walk, dedup by module path) ---

void TestCycleLoads() {
    const auto dir = scenarioDir("cycle");
    CompiledModule a = MakeUnit("a");
    AddFunc(a, "a.main", 0);
    AddFuncImport(a, "b", "b.f", 0);
    WriteUnit(dir, a, "a.main");
    CompiledModule b = MakeUnit("b");
    AddFunc(b, "b.f", 0);
    AddFuncImport(b, "a", "a.main", 0);
    WriteUnit(dir, b);

    NcuLoader::Options opts;
    opts.searchDirs = { dir.string() };
    const NcuLoader::Result r =
        NcuLoader::LoadClosure((dir / "a.ncu").string(), opts);
    CHECK(r.units.size() == 2, "cycle loads each unit exactly once");
}

// --- shape 4: import resolved from a .npkg member on the search path ---

void TestPackageMemberFromSearchDir() {
    const auto entryDir = scenarioDir("pkg_entry");
    const auto libDir = scenarioDir("pkg_lib");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "io", "io.println", 1);
    WriteUnit(entryDir, main, "main.main");

    NcuPackageWriter pkg;
    NcuMember member;
    member.modulePath = "io";
    {
        CompiledModule io = MakeUnit("io");
        AddFunc(io, "io.println", 1);
        std::ostringstream out;
        WriteCompiledModule(out, io, "");
        member.bytes = out.str();
    }
    CHECK(pkg.AddMember(std::move(member)), "member added");
    std::string pkgError;
    CHECK(pkg.Write((libDir / "lib.npkg").string(), "lib",
                    nullptr, &pkgError),
          "package written");

    NcuLoader::Options opts;
    opts.searchDirs = { libDir.string() };
    const NcuLoader::Result r =
        NcuLoader::LoadClosure((entryDir / "main.ncu").string(), opts);
    CHECK(r.units.size() == 2, "entry + package member");
    CHECK(r.units[1].modulePath == "io", "member unit loaded from package");
    CHECK(r.units[1].FindFunction("io.println") >= 0,
          "member carries its function");
}

// --- shape 5: entry .npkg — entry record selects the member; siblings
// --- come from the package's own member table FIRST (they ship together),
// --- ahead of a same-named unit file on the search path.

void TestEntryPackageMembersFirst() {
    const auto dir = scenarioDir("entry_pkg");
    fs::create_directories(dir / "elsewhere");

    NcuPackageWriter pkg;
    for (const char* mod : { "main", "alib" }) {
        NcuMember member;
        member.modulePath = mod;
        CompiledModule u = MakeUnit(mod);
        if (std::string(mod) == "main") {
            AddFunc(u, "main.main", 0);
            AddFuncImport(u, "alib", "alib.real", 0);
        } else {
            AddFunc(u, "alib.real", 0);
        }
        std::ostringstream out;
        WriteCompiledModule(out, u, std::string(mod) == "main" ? "main.main" : "");
        member.bytes = out.str();
        pkg.AddMember(std::move(member));
    }
    NcuEntryRecord entry;
    entry.modulePath = "main";
    entry.functionName = "main";
    std::string pkgError;
    CHECK(pkg.Write((dir / "prog.npkg").string(), "prog", &entry, &pkgError),
          "program package written");

    //Decoy: a standalone alib.ncu on the search path offering a DIFFERENT
    //symbol — the package's own member must win.
    CompiledModule decoy = MakeUnit("alib");
    AddFunc(decoy, "alib.decoy", 0);
    WriteUnit(dir / "elsewhere", decoy);

    NcuLoader::Options opts;
    opts.searchDirs = { (dir / "elsewhere").string() };
    const NcuLoader::Result r =
        NcuLoader::LoadClosure((dir / "prog.npkg").string(), opts);
    CHECK(r.units.size() == 2, "entry member + sibling member");
    CHECK(r.units[0].modulePath == "main", "entry record selected main");
    CHECK(r.entryKey == "main.main", "entry key derived from the record");
    const CompiledModule& alibUnit = r.units[1];
    CHECK(alibUnit.FindFunction("alib.real") >= 0,
          "sibling came from the entry package");
    CHECK(alibUnit.FindFunction("alib.decoy") < 0,
          "search-path decoy did not shadow the package member");
}

// --- shape 6: missing modules all reported at once, with the searched
// --- locations listed (design section 6).

void TestMissingModulesAllReported() {
    const auto dir = scenarioDir("missing");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "ghost1", "ghost1.f", 0);
    AddFuncImport(main, "ghost2", "ghost2.g", 0);
    WriteUnit(dir, main, "main.main");

    const FailResult fr = MustFail((dir / "main.ncu").string(),
                                   { dir.string() });
    CHECK(fr.failed, "missing modules fail the load");
    CHECK(Contains(fr.msg, "ghost1"), "first missing module named");
    CHECK(Contains(fr.msg, "ghost2"), "second missing module named");
    CHECK(Contains(fr.msg, dir.string()),
          "searched locations listed");
}

// --- shape 7: within one search dir, <path>.ncu beats package members
// --- (the explicit file form outranks the ambient member lookup).

void TestSearchOrderNcuBeforePackage() {
    const auto dir = scenarioDir("order");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "c", "c.f", 0);
    WriteUnit(dir, main, "main.main");

    NcuPackageWriter pkg;
    NcuMember member;
    member.modulePath = "c";
    {
        CompiledModule fromPkg = MakeUnit("c");
        AddFunc(fromPkg, "c.fromPackage", 0);
        std::ostringstream out;
        WriteCompiledModule(out, fromPkg, "");
        member.bytes = out.str();
    }
    pkg.AddMember(std::move(member));
    std::string pkgError;
    pkg.Write((dir / "holder.npkg").string(), "holder", nullptr, &pkgError);

    CompiledModule fromFile = MakeUnit("c");
    AddFunc(fromFile, "c.fromFile", 0);
    WriteUnit(dir, fromFile);

    NcuLoader::Options opts;
    opts.searchDirs = { dir.string() };
    const NcuLoader::Result r =
        NcuLoader::LoadClosure((dir / "main.ncu").string(), opts);
    CHECK(r.units.size() == 2, "one c unit either way");
    CHECK(r.units[1].FindFunction("c.fromFile") >= 0,
          "unit file won over the package member");
}

// --- shape 8: corrupted package member bytes -> checksum diagnostic
// --- naming the package and the member, collected in the one report.
//
// The corruption flips one byte inside a marker string that exists ONLY in
// the member's serialized function records — never in the package's member
// table (which carries the module path, not function names).

void TestChecksumMismatchReported() {
    const auto entryDir = scenarioDir("cksum_entry");
    const auto libDir = scenarioDir("cksum_lib");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "io", "io.println", 1);
    WriteUnit(entryDir, main, "main.main");

    const std::string marker = "corruption_marker_fn";
    NcuPackageWriter pkg;
    NcuMember member;
    member.modulePath = "io";
    {
        CompiledModule io = MakeUnit("io");
        AddFunc(io, "io." + marker, 0);
        std::ostringstream out;
        WriteCompiledModule(out, io, "");
        member.bytes = out.str();
    }
    pkg.AddMember(std::move(member));
    std::string pkgError;
    CHECK(pkg.Write((libDir / "lib.npkg").string(), "lib",
                    nullptr, &pkgError),
          "package written");

    //Flip one byte of the marker inside the archive file.
    const fs::path pkgFile = libDir / "lib.npkg";
    std::string image;
    {
        std::ifstream in(pkgFile, std::ios::binary);
        std::ostringstream buf;
        buf << in.rdbuf();
        image = buf.str();
    }
    const size_t at = image.find(marker);
    CHECK(at != std::string::npos, "marker found in the archive");
    if (at != std::string::npos) {
        image[at] = static_cast<char>(image[at] == 'X' ? 'Y' : 'X');
        std::ofstream out(pkgFile, std::ios::binary | std::ios::trunc);
        out.write(image.data(), static_cast<std::streamsize>(image.size()));
    }

    const FailResult fr = MustFail((entryDir / "main.ncu").string(),
                                   { libDir.string() });
    CHECK(fr.failed, "checksum mismatch fails the load");
    CHECK(Contains(fr.msg, "failed its checksum"),
          "checksum diagnostic present");
    CHECK(Contains(fr.msg, "io"), "member module named");
}

// --- shape 9: outdated .ncu version -> collected once with the file named
// --- (the entry unit still loads; the broken sibling is the problem).

void TestVersionMismatchReported() {
    const auto dir = scenarioDir("version");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "old", "old.f", 0);
    WriteUnit(dir, main, "main.main");
    CompiledModule old = MakeUnit("old");
    AddFunc(old, "old.f", 0);
    WriteUnit(dir, old);

    //Patch the sibling's version fields (magic is 8 bytes, then major/minor
    //u16 per the .ncu header layout) down to 1.9 — an "outdated" image.
    const fs::path oldFile = dir / "old.ncu";
    std::string image;
    {
        std::ifstream in(oldFile, std::ios::binary);
        std::ostringstream buf;
        buf << in.rdbuf();
        image = buf.str();
    }
    image[8] = 1; image[9] = 0;   //major = 1
    image[10] = 9; image[11] = 0; //minor = 9
    {
        std::ofstream out(oldFile, std::ios::binary | std::ios::trunc);
        out.write(image.data(), static_cast<std::streamsize>(image.size()));
    }

    const FailResult fr = MustFail((dir / "main.ncu").string(),
                                   { dir.string() });
    CHECK(fr.failed, "version mismatch fails the load");
    CHECK(Contains(fr.msg, "outdated"), "version diagnostic present");
    CHECK(Contains(fr.msg, "old.ncu"), "offending file named");
}

// --- shape 9b: the exact minor-version floor. The literals 8/10 pin the
// --- v2.10 boundary by value (not NCU_FORMAT_MINOR +/- 1) so a future
// --- bump must consciously re-affirm this test instead of silently
// --- sliding the floor out from under the format contract.

void TestMinorBelowFloorRejected() {
    const auto dir = scenarioDir("version_below");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "old", "old.f", 0);
    WriteUnit(dir, main, "main.main");
    CompiledModule old = MakeUnit("old");
    AddFunc(old, "old.f", 0);
    WriteUnit(dir, old);
    PatchMinorVersion(dir / "old.ncu", 9);   //one below the v2.10 floor

    const FailResult fr = MustFail((dir / "main.ncu").string(),
                                   { dir.string() });
    CHECK(fr.failed, "below-floor minor version fails the load");
    CHECK(Contains(fr.msg, "outdated"), "outdated diagnostic present");
    CHECK(Contains(fr.msg, "old.ncu"), "offending file named");
}

void TestMinorAboveFloorRejected() {
    const auto dir = scenarioDir("version_above");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "old", "old.f", 0);
    WriteUnit(dir, main, "main.main");
    CompiledModule old = MakeUnit("old");
    AddFunc(old, "old.f", 0);
    WriteUnit(dir, old);
    PatchMinorVersion(dir / "old.ncu", NCU_FORMAT_MINOR + 1);  //above the current floor

    const FailResult fr = MustFail((dir / "main.ncu").string(),
                                   { dir.string() });
    CHECK(fr.failed, "above-floor minor version fails the load");
    CHECK(Contains(fr.msg, "newer ncc"), "newer-ncc diagnostic present");
    CHECK(Contains(fr.msg, "old.ncu"), "offending file named");
}

// --- v2.9 (0.10.14): the per-enum member-method tables survive the
// --- saver/loader round-trip — indices, access bytes, and the empty
// --- table of a method-less enum (Review Focus #4). Also pins the
// --- format-minor constant at this feature's floor (spec §7
// --- "NCU_FORMAT_MINOR constant check") — a relative form, so later
// --- bumps never touch it.

void TestEnumMethodTablesRoundTrip() {
    CHECK(NCU_FORMAT_MINOR == 37, "format minor is 37 (v2.37)");
    CompiledModule cm = MakeUnit("enumtbl");
    cm.enumNames.push_back({"Red", "Green"});
    cm.enumKeys.push_back("enumtbl.Color");
    cm.enumMethodIndices.push_back({3, 7});
    cm.enumMethodAccess.push_back({0, 1});   //arbitrary bytes; round-trip only
    cm.enumNames.push_back({});              //method-less enum
    cm.enumKeys.push_back("enumtbl.Empty");
    cm.enumMethodIndices.push_back({});
    cm.enumMethodAccess.push_back({});
    //v2.20: the type-level access table joins the writer's parallel guard
    //(a forge missing it is refused — the guard caught this test before
    //the fix).
    cm.enumAccess.push_back(FA_Public);
    cm.enumAccess.push_back(FA_Public);
    const auto dir = scenarioDir("enum_method_tables");
    WriteUnit(dir, cm);

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "enumtbl.ncu").string(), &entryKey);
    CHECK(loaded.enumMethodIndices.size() == 2, "two enum method rows");
    CHECK(loaded.enumMethodIndices[0].size() == 2, "two methods on Color");
    CHECK(loaded.enumMethodIndices[0][0] == 3, "method index 0");
    CHECK(loaded.enumMethodIndices[0][1] == 7, "method index 1");
    CHECK(loaded.enumMethodAccess[0][0] == 0, "public access byte");
    CHECK(loaded.enumMethodAccess[0][1] == 1, "private access byte");
    CHECK(loaded.enumMethodIndices[1].empty(), "Empty enum: no indices");
    CHECK(loaded.enumMethodAccess[1].empty(), "Empty enum: no access");
}

// --- v2.12 (v0.12.4 D10): the const-aggregate marker rides every class
// --- and struct record — one byte after the leading scalars. A const
// --- record round-trips true, a plain record stays false (the consumer
// --- stub rebuilds SetConstAggregate() from it, so a lost byte silently
// --- unseals every imported const class).

void TestConstAggregateMarkerRoundTrip() {
    const auto dir = scenarioDir("const_marker");
    CompiledModule cm = MakeUnit("constmod");
    CompiledClass cc;
    cc.name = "constmod.Note";
    cc.isConstAggregate = true;
    cm.classes.push_back(std::move(cc));
    CompiledClass plain;
    plain.name = "constmod.Plain";
    cm.classes.push_back(std::move(plain));
    CompiledStruct st;
    st.name = "constmod.Point";
    st.isConstAggregate = true;
    cm.structs.push_back(std::move(st));
    WriteUnit(dir, cm);

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "constmod.ncu").string(), &entryKey);
    CHECK(loaded.classes.size() == 2, "two class records loaded");
    CHECK(loaded.classes[0].isConstAggregate,
          "class const marker round-trips");
    CHECK(!loaded.classes[1].isConstAggregate,
          "plain class stays mutable");
    CHECK(loaded.structs.size() == 1, "one struct record loaded");
    CHECK(loaded.structs[0].isConstAggregate,
          "struct const marker round-trips");
}

// --- v2.15 (v0.13.1): the module descriptor table — one row per generic
// --- instantiation descriptor the unit registers (canonical name +
// --- composition record bytes; empty composition = static spelling, non-empty = runtime
// --- composition record, see Task 5's encoding). Sits between the
// --- string-constant and function sections; a v2.14 image has no section
// --- and misparses at the first record, so the floor refuses it.

void TestDescriptorTableRoundTrip() {
    CHECK(NCU_FORMAT_MINOR == 37, "format minor is 37 (v2.37)");
    const auto dir = scenarioDir("descriptor_table");
    CompiledModule cm = MakeUnit("descmod");
    AddFunc(cm, "descmod.main", 0);
    cm.descriptorTable.push_back({"Box<int>", {}});      //static spelling
    cm.descriptorTable.push_back({"Box<int[]>", {}});    //array argument
    DescriptorEntry withComposition;
    withComposition.spelling = "Box<Box<int>>";
    withComposition.composition = {0x01, 0x00, 0x02, 'B', 'x', 0x02, 0x00};
    cm.descriptorTable.push_back(std::move(withComposition));
    WriteUnit(dir, cm);

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "descmod.ncu").string(), &entryKey);
    CHECK(loaded.descriptorTable.size() == 3, "three descriptor rows");
    CHECK(loaded.descriptorTable[0].spelling == "Box<int>",
          "static row spelling round-trips");
    CHECK(loaded.descriptorTable[0].composition.empty(),
          "static row carries no composition");
    CHECK(loaded.descriptorTable[1].spelling == "Box<int[]>",
          "array-argument spelling round-trips");
    CHECK(loaded.descriptorTable[2].spelling == "Box<Box<int>>",
          "composition record row spelling round-trips");
    CHECK(loaded.descriptorTable[2].composition.size() == 7,
          "composition byte count round-trips");
    CHECK(loaded.descriptorTable[2].composition[3] == 'B',
          "composition payload survives verbatim");

    //Version floor: a v2.14 image predates the section and is refused.
    PatchMinorVersion(dir / "descmod.ncu", 14);
    const FailResult fr = MustFail((dir / "descmod.ncu").string(), {});
    CHECK(fr.failed, "v2.14 image is refused");
    CHECK(Contains(fr.msg, "outdated"), "floor diagnostic present");
}

// --- v2.20 (0.13.8 item 5): declaration access bytes ride the wire — a
// --- free function's and each top-level type's declared access, plus the
// --- per-enum access table. They round-trip verbatim; a FA_Default or
// --- out-of-range byte refuses the image (the consumer stub rebuilds
// --- visibility from these bytes, so a wild value would mis-gate
// --- members instead of failing loudly).

void TestAccessBytesRoundTrip() {
    CHECK(NCU_FORMAT_MINOR == 37, "format minor is 37 (v2.37)");
    CompiledModule cm = MakeUnit("accmod");
    AddFunc(cm, "accmod.hide", 0);
    cm.functions[0].access = FA_Private;
    CompiledClass cc;
    cc.name = "accmod.Base";
    cc.access = FA_Protected;
    cm.classes.push_back(std::move(cc));
    CompiledStruct st;
    st.name = "accmod.Impl";
    st.access = FA_Private;
    cm.structs.push_back(std::move(st));
    CompiledInterface iface;
    iface.name = "accmod.Handler";
    iface.access = FA_Protected;
    cm.interfaces.push_back(std::move(iface));
    cm.enumNames.push_back({"Off", "On"});
    cm.enumKeys.push_back("accmod.Mode");
    cm.enumMethodIndices.push_back({});
    cm.enumMethodAccess.push_back({});
    cm.enumAccess.push_back(FA_Private);
    const auto dir = scenarioDir("access_bytes");
    WriteUnit(dir, cm);

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "accmod.ncu").string(), &entryKey);
    CHECK(loaded.functions[0].access == FA_Private,
          "free-function access byte round-trips");
    CHECK(loaded.classes[0].access == FA_Protected,
          "class type access byte round-trips");
    CHECK(loaded.structs[0].access == FA_Private,
          "struct type access byte round-trips");
    CHECK(loaded.interfaces[0].access == FA_Protected,
          "interface type access byte round-trips");
    CHECK(loaded.enumAccess.size() == 1
          && loaded.enumAccess[0] == FA_Private,
          "enum access row round-trips");
}

void TestAccessByteOutOfRangeRejected() {
    //FA_Default never reaches the wire (OnAddedToParent resolves it at
    //registration) and anything above FA_Public is not an access level —
    //both are corrupt-image refusals, not silent public.
    for (uint8_t bad : {static_cast<uint8_t>(FA_Default),
                        static_cast<uint8_t>(FA_Public + 1)}) {
        const auto dir = scenarioDir("access_bad");
        CompiledModule cm = MakeUnit("badacc");
        AddFunc(cm, "badacc.f", 0);
        cm.functions[0].access = bad;
        WriteUnit(dir, cm);
        FailResult fr;
        try {
            ModuleLoader::Load((dir / "badacc.ncu").string());
        } catch (const std::exception& e) {
            fr.failed = true;
            fr.msg = e.what();
        }
        CHECK(fr.failed, "wild function access byte refuses the image");
        CHECK(Contains(fr.msg, "Invalid module"),
              "corrupt-image diagnostic present");
    }
}

void TestEnumAccessParallelGuard() {
    const auto dir = scenarioDir("enum_access_guard");
    CompiledModule cm = MakeUnit("guardmod");
    cm.enumNames.push_back({"Only"});
    cm.enumKeys.push_back("guardmod.E");
    cm.enumMethodIndices.push_back({});
    cm.enumMethodAccess.push_back({});
    //enumAccess left empty: the writer is the single chokepoint that
    //refuses a diverging module (the reader consumes exactly enumCount
    //access rows, so a short table would desync every later section).
    std::ofstream out(dir / "guardmod.ncu", std::ios::binary);
    CHECK(!WriteCompiledModule(out, cm, ""),
          "saver refuses enumAccess/enumNames divergence");
}

// --- shape 10: a unit file found for module X whose header names Y is
// --- rejected loudly (a mislabeled artifact would silently bind imports
// --- to the wrong identity).

void TestMislabeledUnitRejected() {
    const auto dir = scenarioDir("mislabeled");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "ghosty", "ghosty.f", 0);
    WriteUnit(dir, main, "main.main");
    CompiledModule impostor = MakeUnit("impostor");
    AddFunc(impostor, "impostor.f", 0);
    WriteUnit(dir, impostor);
    fs::rename(dir / "impostor.ncu", dir / "ghosty.ncu");

    const FailResult fr = MustFail((dir / "main.ncu").string(),
                                   { dir.string() });
    CHECK(fr.failed, "mislabeled unit fails the load");
    CHECK(Contains(fr.msg, "ghosty"), "requested module named");
    CHECK(Contains(fr.msg, "impostor"), "actual header module named");
}

// --- shape 11: one target imported by two units loads exactly once ---

void TestDuplicateTargetLoadedOnce() {
    const auto dir = scenarioDir("dedup");
    CompiledModule a = MakeUnit("a");
    AddFunc(a, "a.main", 0);
    AddFuncImport(a, "c", "c.f", 0);
    AddFuncImport(a, "b", "b.g", 0);
    WriteUnit(dir, a, "a.main");
    CompiledModule b = MakeUnit("b");
    AddFunc(b, "b.g", 0);
    AddFuncImport(b, "c", "c.f", 0);
    WriteUnit(dir, b);
    CompiledModule c = MakeUnit("c");
    AddFunc(c, "c.f", 0);
    WriteUnit(dir, c);

    NcuLoader::Options opts;
    opts.searchDirs = { dir.string() };
    const NcuLoader::Result r =
        NcuLoader::LoadClosure((dir / "a.ncu").string(), opts);
    CHECK(r.units.size() == 3, "shared target appears once");
}

// --- shape 12: a corrupt .npkg in a searched dir is named alongside the
// --- not-found target — the archive might have held it (design section 6).

void TestUnreadablePackageNamed() {
    const auto entryDir = scenarioDir("unreadable_entry");
    const auto libDir = scenarioDir("unreadable_lib");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "ghost", "ghost.f", 0);
    WriteUnit(entryDir, main, "main.main");

    //Garbage bytes: the archive fails its magic/format check on open.
    {
        std::ofstream out(libDir / "broken.npkg", std::ios::binary);
        out << "this is not a package";
    }

    const FailResult fr = MustFail((entryDir / "main.ncu").string(),
                                   { libDir.string() });
    CHECK(fr.failed, "missing target with a corrupt archive fails");
    CHECK(Contains(fr.msg, "ghost"), "missing target named");
    CHECK(Contains(fr.msg, "unreadable packages"),
          "unreadable-package note present");
    CHECK(Contains(fr.msg, "broken.npkg"), "corrupt archive named");
}

// --- shape 13: entry .npkg without an entry record — the FIRST member is
// --- the entry unit and its own serialized key becomes the entry key.

void TestEntryPackageNoRecordFirstMember() {
    const auto dir = scenarioDir("pkg_no_record");
    NcuPackageWriter pkg;
    for (const char* mod : { "aaa", "zzz" }) {
        NcuMember member;
        member.modulePath = mod;
        CompiledModule u = MakeUnit(mod);
        AddFunc(u, std::string(mod) + ".main", 0);
        std::ostringstream out;
        WriteCompiledModule(out, u,
            std::string(mod) == "aaa" ? "aaa.main" : "");
        member.bytes = out.str();
        pkg.AddMember(std::move(member));
    }
    std::string pkgError;
    CHECK(pkg.Write((dir / "anon.npkg").string(), "anon",
                    nullptr, &pkgError),
          "record-less package written");

    NcuLoader::Options opts;
    const NcuLoader::Result r =
        NcuLoader::LoadClosure((dir / "anon.npkg").string(), opts);
    CHECK(r.units[0].modulePath == "aaa",
          "first member is the entry unit");
    CHECK(r.entryKey == "aaa.main",
          "serialized entry key used without a record");
}

// --- shape 14: entry package whose entry member cannot be extracted — the
// --- walk has nowhere to start, so the one-shot fires immediately.

void TestEntryMemberFailureOneShot() {
    const auto dir = scenarioDir("pkg_bad_entry");
    NcuPackageWriter pkg;
    NcuMember member;
    member.modulePath = "other";
    {
        CompiledModule other = MakeUnit("other");
        AddFunc(other, "other.f", 0);
        std::ostringstream out;
        WriteCompiledModule(out, other, "");
        member.bytes = out.str();
    }
    pkg.AddMember(std::move(member));
    NcuEntryRecord entry;
    entry.modulePath = "main";   //names a module the package does not hold
    entry.functionName = "main";
    std::string pkgError;
    CHECK(pkg.Write((dir / "prog.npkg").string(), "prog", &entry, &pkgError),
          "package with a dangling entry record written");

    const FailResult fr = MustFail((dir / "prog.npkg").string(), {});
    CHECK(fr.failed, "dangling entry record fails the load");
    CHECK(Contains(fr.msg, "main"), "record's module named");
    CHECK(Contains(fr.msg, "is not a member"),
          "member-missing diagnostic present");
    CHECK(Contains(fr.msg, "nloader failed"),
          "reported through the one-shot prefix");
}

// --- shape 15: an import slot carrying a traversal-shaped module path is
// --- refused as a corrupt image instead of reaching the filesystem probes.

void TestMalformedModulePathRefused() {
    const auto dir = scenarioDir("bad_path");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddFuncImport(main, "..\\evil", "evil.f", 0);
    WriteUnit(dir, main, "main.main");
    fs::create_directories(dir / "outside");

    const FailResult fr = MustFail((dir / "main.ncu").string(),
                                   { (dir / "outside").string() });
    CHECK(fr.failed, "traversal-shaped target fails the load");
    CHECK(Contains(fr.msg, "malformed module path"),
          "malformed-path diagnostic present");
}

// --- shape 15 (v2.13): the static-slot section round-trips — module
// --- staticSlots, the class staticFields block + staticInitFuncIdx,
// --- interface constant slotIdx + staticInitFuncIdx, and the fifth
// --- import section; a minor below the floor is still refused.

void TestStaticSlotRoundTripAndVersionFloor() {
    const auto dir = scenarioDir("static_slots");
    CompiledModule cm = MakeUnit("statmod");
    AddFunc(cm, "statmod.$Counter$staticInit", 0);
    AddFunc(cm, "statmod.$IFace$staticInit", 0);

    CompiledClass cc;
    cc.name = "statmod.Counter";
    CompiledStaticField folded;
    folded.name = "Limit";
    folded.type = TypeDesc{RTK_Int32};
    folded.access = FA_Public;
    folded.isConst = true;
    folded.slotIdx = 0xFFFF;               //compile-time-folded
    folded.foldedValue.tag = RTK_Int32;
    folded.foldedValue.intValue = 42;
    cc.staticFields.push_back(folded);
    CompiledStaticField mutableField;
    mutableField.name = "total";
    mutableField.type = TypeDesc{RTK_Int32};
    mutableField.access = FA_Public;
    mutableField.slotIdx = 0;              //first module slot
    cc.staticFields.push_back(mutableField);
    cc.staticInitFuncIdx = 0;
    cm.classes.push_back(std::move(cc));

    CompiledStaticSlot slot;
    slot.name = "total";
    slot.ownerKey = "statmod.Counter";
    slot.ownerKind = 0;                    //class
    slot.hasInitializer = 1;
    slot.type = TypeDesc{RTK_Int32};
    cm.staticSlots.push_back(slot);
    CompiledStaticSlot constSlot;
    constSlot.name = "K";
    constSlot.ownerKey = "statmod.IFace";
    constSlot.ownerKind = 1;               //interface
    constSlot.isRuntimeConst = 1;          //D11's runtime-initialized arm
    constSlot.hasInitializer = 1;
    constSlot.type = TypeDesc{RTK_Int32};
    cm.staticSlots.push_back(constSlot);

    CompiledInterface iface;
    iface.name = "statmod.IFace";
    CompiledInterfaceConstant constant;
    constant.name = "K";
    constant.type = TypeDesc{RTK_Int32};
    constant.value.tag = RTK_Int32;
    constant.value.intValue = 7;
    constant.slotIdx = 1;                  //runtime-initialized static const
    iface.constants.push_back(constant);
    iface.staticInitFuncIdx = 1;
    cm.interfaces.push_back(std::move(iface));

    cm.staticSlotImports.push_back({"othermod", "count",
                                    0, "othermod.Counter"});
    WriteUnit(dir, cm);

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "statmod.ncu").string(), &entryKey);
    CHECK(loaded.classes.size() == 1, "one class record loaded");
    CHECK(loaded.classes[0].staticFields.size() == 2,
          "both static fields round-trip");
    const auto& lf = loaded.classes[0].staticFields[0];
    CHECK(lf.name == "Limit" && lf.isConst && lf.slotIdx == 0xFFFF,
          "folded constant field round-trips");
    CHECK(lf.foldedValue.tag == RTK_Int32
          && lf.foldedValue.intValue == 42,
          "folded value payload round-trips");
    CHECK(lf.type.kind == RTK_Int32 && lf.access == FA_Public,
          "folded field type and access round-trip");
    const auto& lm = loaded.classes[0].staticFields[1];
    CHECK(lm.name == "total" && !lm.isConst && lm.slotIdx == 0,
          "slotted mutable field round-trips");
    CHECK(loaded.classes[0].staticInitFuncIdx == 0,
          "class static-init function index round-trips");
    CHECK(loaded.staticSlots.size() == 2, "both static slots loaded");
    CHECK(loaded.staticSlots[0].name == "total"
          && loaded.staticSlots[0].ownerKey == "statmod.Counter"
          && loaded.staticSlots[0].ownerKind == 0
          && loaded.staticSlots[0].isRuntimeConst == 0
          && loaded.staticSlots[0].hasInitializer == 1
          && loaded.staticSlots[0].type.kind == RTK_Int32,
          "static slot record round-trips");
    CHECK(loaded.staticSlots[1].name == "K"
          && loaded.staticSlots[1].ownerKind == 1
          && loaded.staticSlots[1].isRuntimeConst == 1,
          "interface-owned runtime-const slot round-trips");
    CHECK(loaded.interfaces.size() == 1, "one interface record loaded");
    CHECK(loaded.interfaces[0].constants.size() == 1,
          "interface constant round-trips");
    CHECK(loaded.interfaces[0].constants[0].slotIdx == 1,
          "interface constant slot index round-trips");
    CHECK(loaded.interfaces[0].constants[0].value.intValue == 7,
          "interface constant value round-trips");
    CHECK(loaded.interfaces[0].staticInitFuncIdx == 1,
          "interface static-init function index round-trips");
    CHECK(loaded.staticSlotImports.size() == 1,
          "static-slot import round-trips");
    CHECK(loaded.staticSlotImports[0].modulePath == "othermod"
          && loaded.staticSlotImports[0].name == "count"
          && loaded.staticSlotImports[0].ownerClassKey == "othermod.Counter",
          "static-slot import fields round-trip");

    //Version floor: the same image with a decremented minor is refused.
    PatchMinorVersion(dir / "statmod.ncu", NCU_FORMAT_MINOR - 1);
    const FailResult fr = MustFail((dir / "statmod.ncu").string(), {});
    CHECK(fr.failed, "patched-down minor version is refused");
    CHECK(Contains(fr.msg, "outdated"), "floor diagnostic names the cause");
}

// --- shape 16: the fifth import table independently grows the closure ---

void TestStaticSlotImportDiscoversDependency() {
    const auto dir = scenarioDir("static_slot_closure");
    CompiledModule main = MakeUnit("main");
    AddFunc(main, "main.main", 0);
    AddStaticSlotImport(main, "dep");
    WriteUnit(dir, main, "main.main");

    CompiledModule dep = MakeUnit("dep");
    CompiledStaticSlot ownSlot;
    ownSlot.name = "value";
    ownSlot.ownerKey = "dep.Box";
    ownSlot.ownerKind = 0;
    ownSlot.type = TypeDesc{RTK_Int32};
    dep.staticSlots.push_back(std::move(ownSlot));
    WriteUnit(dir, dep);

    NcuLoader::Options opts;
    opts.searchDirs = {dir.string()};
    const NcuLoader::Result r =
        NcuLoader::LoadClosure((dir / "main.ncu").string(), opts);
    CHECK(r.units.size() == 2,
          "static-slot import alone grows the closure");
    CHECK(r.units.size() > 1 && r.units[1].modulePath == "dep",
          "static-slot dependency follows the entry unit");
}

// --- shape 17: native members never answer at load time (format 1.1) ---
// A native library member rides the archive under its file name, but no
// module resolution may see it: a record-less package's entry fallback
// takes the first UNIT member, and neither the entry package's own table
// nor a search-dir package answers an import target that only a native
// member carries. Every case pins the honest diagnostic: the module is
// not found — never a unit-image parse failure out of the native bytes.

void TestNativeMembersNeverAnswer() {
    const std::string dllBytes = "MZ fake native library payload";

    // (a) Record-less package whose native member sorts FIRST: the entry
    // is the first unit member, not the native file name.
    {
        const auto dir = scenarioDir("pkg_native_first");
        NcuPackageWriter pkg;
        {
            NcuMember native;
            native.modulePath = "0native.dll";   // sorts before "app.main"
            native.kind = NcuMemberKind::Native;
            native.bytes = dllBytes;
            CHECK(pkg.AddMember(std::move(native)), "native member packed");
        }
        {
            NcuMember member;
            member.modulePath = "app.main";
            CompiledModule u = MakeUnit("app.main");
            AddFunc(u, "app.main.main", 0);
            std::ostringstream out;
            WriteCompiledModule(out, u, "app.main.main");
            member.bytes = out.str();
            CHECK(pkg.AddMember(std::move(member)), "entry member packed");
        }
        std::string pkgError;
        CHECK(pkg.Write((dir / "anon.npkg").string(), "anon", nullptr,
                        &pkgError),
              "record-less package with a leading native member written");

        NcuLoader::Options opts;
        try {
            const NcuLoader::Result r =
                NcuLoader::LoadClosure((dir / "anon.npkg").string(), opts);
            CHECK(r.units.size() == 1
                      && r.units[0].modulePath == "app.main",
                  "first UNIT member is the entry unit");
            CHECK(r.entryKey == "app.main.main",
                  "the unit's own serialized entry key is used");
        } catch (const std::exception& e) {
            CHECK(false, (std::string("native-first entry load failed: ")
                + e.what()).c_str());
        }
    }

    // (b) The entry package's own native member must not answer an import
    // target: "dep.dll" rides as a native file, the import wants a unit.
    {
        const auto dir = scenarioDir("pkg_native_member");
        NcuPackageWriter pkg;
        {
            CompiledModule u = MakeUnit("main");
            AddFunc(u, "main.main", 0);
            AddFuncImport(u, "dep.dll", "dep.dll.f", 0);
            NcuMember member;
            member.modulePath = "main";
            std::ostringstream out;
            WriteCompiledModule(out, u, "main.main");
            member.bytes = out.str();
            CHECK(pkg.AddMember(std::move(member)), "entry unit packed");
        }
        {
            NcuMember native;
            native.modulePath = "dep.dll";
            native.kind = NcuMemberKind::Native;
            native.bytes = dllBytes;
            CHECK(pkg.AddMember(std::move(native)), "native member packed");
        }
        NcuEntryRecord entry;
        entry.modulePath = "main";
        entry.functionName = "main";
        std::string pkgError;
        CHECK(pkg.Write((dir / "prog.npkg").string(), "prog", &entry,
                        &pkgError),
              "entry package carrying a native member written");

        const FailResult fr = MustFail((dir / "prog.npkg").string(), {});
        CHECK(fr.failed, "the native-member import target fails the load");
        CHECK(Contains(fr.msg, "module 'dep.dll' not found"),
              "reported as not found, not as a broken unit image");
    }

    // (c) A search-dir package whose only member is native: same report.
    {
        const auto entryDir = scenarioDir("native_search_entry");
        const auto libDir = scenarioDir("native_search_lib");
        CompiledModule main = MakeUnit("main");
        AddFunc(main, "main.main", 0);
        AddFuncImport(main, "ghost.dll", "ghost.dll.f", 0);
        WriteUnit(entryDir, main, "main.main");

        NcuPackageWriter pkg;
        NcuMember native;
        native.modulePath = "ghost.dll";
        native.kind = NcuMemberKind::Native;
        native.bytes = dllBytes;
        CHECK(pkg.AddMember(std::move(native)), "native-only member packed");
        std::string pkgError;
        CHECK(pkg.Write((libDir / "ghost.npkg").string(), "ghost", nullptr,
                        &pkgError),
              "native-only package written");

        const FailResult fr = MustFail((entryDir / "main.ncu").string(),
                                       { libDir.string() });
        CHECK(fr.failed, "the native-only package fails the target");
        CHECK(Contains(fr.msg, "module 'ghost.dll' not found"),
              "native-only member reported as not found");
    }
}

} // namespace

// --- v2.24 (0.13.14 T1/S3): the generic-instance TypeDesc leaves carry
// --- template-table row references, so the post-load bounds pass must own
// --- them per family (class rows vs interface rows), and the static-field
// --- descriptors — the one descriptor surface the validation pass never
// --- covered — join it in the same batch. A row past the table is writable
// --- by the real saver (bounds are a load-side contract), so the fixtures
// --- go through the genuine WriteCompiledModule / ModuleLoader::Load path.

namespace {

void TestGenericInstDescBoundsRejected() {
    const auto dir = scenarioDir("ginst_bounds");
    CompiledModule cm = MakeUnit("ginst");
    AddFunc(cm, "ginst.main", 0);

    //One class whose field descriptor is a class-family instantiation leaf
    //pointing past the classes table (the module has exactly one class).
    {
        CompiledClass cc;
        cc.name = "ginst.Host";
        cc.fieldCount = 1;
        cc.fieldNames.push_back("boxed");
        cc.fieldTypeKinds.push_back(RTK_GenericClassInst);
        cc.fieldStructIndices.push_back(0xFFFF);
        cc.fieldClassIndices.push_back(0xFFFF);
        cc.fieldAccess.push_back(FA_Public);
        TypeDesc oob;
        oob.kind = RTK_GenericClassInst;
        oob.typeIdx = 5;   //no row 5: one class, indices 0..0
        oob.headSpelling = "ginst.Box";
        oob.elems.push_back(TypeDesc{RTK_Int32});
        cc.fieldTypeDescs.push_back(oob);
        cm.classes.push_back(std::move(cc));
    }
    WriteUnit(dir, cm, "ginst.main");
    const FailResult fr = MustFail((dir / "ginst.ncu").string(), {});
    CHECK(fr.failed, "class-family instantiation row past the table is refused");
    CHECK(Contains(fr.msg, "out of range"),
          "bounds diagnostic present (class family)");
}

void TestGenericInterfaceInstDescBoundsRejected() {
    const auto dir = scenarioDir("ginst_iface_bounds");
    CompiledModule cm = MakeUnit("giface");
    AddFunc(cm, "giface.main", 0);

    //One class with an interface-family instantiation leaf whose row index
    //names no interfaces-table row (the module has no interfaces at all).
    {
        CompiledClass cc;
        cc.name = "giface.Host";
        cc.fieldCount = 1;
        cc.fieldNames.push_back("shape");
        cc.fieldTypeKinds.push_back(RTK_GenericInterfaceInst);
        cc.fieldStructIndices.push_back(0xFFFF);
        cc.fieldClassIndices.push_back(0xFFFF);
        cc.fieldAccess.push_back(FA_Public);
        TypeDesc oob;
        oob.kind = RTK_GenericInterfaceInst;
        oob.typeIdx = 0;   //no interfaces table exists at all
        oob.headSpelling = "giface.Wrap";
        oob.elems.push_back(TypeDesc{RTK_Int32});
        cc.fieldTypeDescs.push_back(oob);
        cm.classes.push_back(std::move(cc));
    }
    WriteUnit(dir, cm, "giface.main");
    const FailResult fr = MustFail((dir / "giface.ncu").string(), {});
    CHECK(fr.failed, "interface-family instantiation row past the table is refused");
    CHECK(Contains(fr.msg, "out of range"),
          "bounds diagnostic present (interface family)");
}

void TestStaticFieldDescBoundsRejected() {
    const auto dir = scenarioDir("sfdesc_bounds");
    CompiledModule cm = MakeUnit("sfdesc");
    AddFunc(cm, "sfdesc.main", 0);

    //A static field whose descriptor names a class row that does not
    //exist. Before the validation pass covered static-field descriptors
    //this loaded silently; the bounds pass must refuse it like every
    //other descriptor surface.
    CompiledClass cc;
    cc.name = "sfdesc.Host";
    CompiledStaticField bad;
    bad.name = "shared";
    TypeDesc oob;
    oob.kind = RTK_Class;
    oob.typeIdx = 9;   //no row 9: the only class is sfdesc.Host at 0
    bad.type = oob;
    bad.access = FA_Public;
    bad.slotIdx = 0xFFFF;               //compile-time-folded arm
    bad.foldedValue.tag = RTK_Int32;
    bad.foldedValue.intValue = 42;
    cc.staticFields.push_back(bad);
    cc.staticInitFuncIdx = 0xFFFF;
    cm.classes.push_back(std::move(cc));
    WriteUnit(dir, cm, "sfdesc.main");
    const FailResult fr = MustFail((dir / "sfdesc.ncu").string(), {});
    CHECK(fr.failed, "static-field descriptor row past the table is refused");
    CHECK(Contains(fr.msg, "out of range"),
          "bounds diagnostic present (static field)");
}

//v0.13.14 (T8): the implements-edge tail is the one descriptor surface
//whose rejection had no fixture — the v2.24 validation arm joined the
//surface pass in T1, and this pins its verdict for the wire-forgery
//family (D5): a forged edge row must die at the loader with the family
//bounds diagnostic, never flow into the consumer's stub rebuild.
void TestImplementsEdgeDescBoundsRejected() {
    const auto dir = scenarioDir("impl_edge_bounds");
    CompiledModule cm = MakeUnit("iedge");
    AddFunc(cm, "iedge.main", 0);

    //One class whose implements edge names an interface row past the
    //table (the module has no interfaces at all). The edge is the
    //record's true tail — the saver writes it unvalidated, so the
    //bounds contract lives entirely on this side.
    {
        CompiledClass cc;
        cc.name = "iedge.Host";
        TypeDesc edge;
        edge.kind = RTK_Interface;
        edge.typeIdx = 2;   //no interfaces table exists at all
        cc.implementsEdges.push_back(edge);
        cm.classes.push_back(std::move(cc));
    }
    WriteUnit(dir, cm, "iedge.main");
    const FailResult fr = MustFail((dir / "iedge.ncu").string(), {});
    CHECK(fr.failed, "implements-edge row past the interface table is refused");
    CHECK(Contains(fr.msg, "out of range"),
          "bounds diagnostic present (implements edge)");
}

// --- v2.30 (v0.13.16 D-3wire): the RTK_Enum descriptor arm carries the
// --- enum identity (a u16 enumKeys row) instead of degrading enum-typed
// --- declarations to a bare RTK_Int32. The round-trip pins the verbatim
// --- readback through the real wire: the storage-tier fieldTypeKinds byte
// --- stays RTK_Int32 (the value tier erases identity) while the
// --- descriptor leaf carries the enum row. The bounds fixture forges a
// --- leaf naming an enum row in a module with no enums at all (an
// --- empty-table verdict where the index 0 < bound arithmetic would
// --- otherwise pass) — it must die at the loader like every other
// --- family bounds miss.

void TestEnumDescRoundTrip() {
    const auto dir = scenarioDir("enum_desc_roundtrip");
    CompiledModule cm = MakeUnit("enumdesc");
    AddFunc(cm, "enumdesc.main", 0);
    cm.enumNames.push_back({"Red", "Green"});
    cm.enumKeys.push_back("enumdesc.Color");
    cm.enumMethodIndices.push_back({});
    cm.enumMethodAccess.push_back({});
    cm.enumAccess.push_back(FA_Public);
    cm.enumNames.push_back({"On", "Off"});
    cm.enumKeys.push_back("enumdesc.Switch");
    cm.enumMethodIndices.push_back({});
    cm.enumMethodAccess.push_back({});
    cm.enumAccess.push_back(FA_Public);
    {
        CompiledClass cc;
        cc.name = "enumdesc.Host";
        cc.fieldCount = 1;
        cc.fieldNames.push_back("mode");
        cc.fieldTypeKinds.push_back(RTK_Int32);   //storage tier: erased
        cc.fieldStructIndices.push_back(0xFFFF);
        cc.fieldClassIndices.push_back(0xFFFF);
        cc.fieldAccess.push_back(FA_Public);
        TypeDesc ed;
        ed.kind = RTK_Enum;
        ed.typeIdx = 1;   //second enumKeys row: enumdesc.Switch
        cc.fieldTypeDescs.push_back(ed);
        cm.classes.push_back(std::move(cc));
    }
    WriteUnit(dir, cm);

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "enumdesc.ncu").string(), &entryKey);
    CHECK(loaded.enumKeys.size() == 2, "two enum rows round-trip");
    CHECK(loaded.enumKeys[1] == "enumdesc.Switch", "enum name row survives");
    CHECK(loaded.classes.size() == 1, "one class record loaded");
    CHECK(loaded.classes[0].fieldTypeDescs.size() == 1,
          "field descriptor survives");
    CHECK(loaded.classes[0].fieldTypeDescs[0].kind == RTK_Enum,
          "enum identity round-trips as RTK_Enum (not RTK_Int32)");
    CHECK(loaded.classes[0].fieldTypeDescs[0].typeIdx == 1,
          "enum row index round-trips verbatim");
    CHECK(loaded.classes[0].fieldTypeKinds[0] == RTK_Int32,
          "storage-tier kind stays RTK_Int32");
}

void TestEnumDescBoundsRejected() {
    const auto dir = scenarioDir("enum_desc_bounds");
    CompiledModule cm = MakeUnit("edesc");
    AddFunc(cm, "edesc.main", 0);

    //Forged field descriptor naming enumKeys row 0 while the module has
    //no enums at all (enumKeys.size() == 0 is a real table, not the
    //kNoEnumCount sentinel: the bound check must fire).
    {
        CompiledClass cc;
        cc.name = "edesc.Host";
        cc.fieldCount = 1;
        cc.fieldNames.push_back("mode");
        cc.fieldTypeKinds.push_back(RTK_Int32);
        cc.fieldStructIndices.push_back(0xFFFF);
        cc.fieldClassIndices.push_back(0xFFFF);
        cc.fieldAccess.push_back(FA_Public);
        TypeDesc oob;
        oob.kind = RTK_Enum;
        oob.typeIdx = 0;   //no enumKeys table exists at all
        cc.fieldTypeDescs.push_back(oob);
        cm.classes.push_back(std::move(cc));
    }
    WriteUnit(dir, cm);
    const FailResult fr = MustFail((dir / "edesc.ncu").string(), {});
    CHECK(fr.failed, "enum row past an empty enum table is refused");
    CHECK(Contains(fr.msg, "out of range"),
          "bounds diagnostic present (enum)");
}

// --- v2.27 (0.13.15): the generic-base edge — a flagged TypeDesc after
// --- the erased superClassIdx that carries the base's declaration shape
// --- (an RTK_GenericClassInst leaf anchored on the template row) across
// --- the .ncu boundary. The round-trip pins the verbatim read-back for
// --- a closed edge and the empty default for a plain base; a v2.26
// --- image refuses at the floor.

void TestGenericBaseEdgeRoundTrip() {
    CHECK(NCU_FORMAT_MINOR == 37, "format minor is 37 (v2.37)");
    const auto dir = scenarioDir("generic_base_edge");
    CompiledModule cm = MakeUnit("gbedge");
    AddFunc(cm, "gbedge.main", 0);

    //Row 0: the Box template; row 1: a plain-base subclass; row 2: the
    //closed generic base (Box<int>) — the edge anchors the Box row with
    //one scalar argument.
    {
        CompiledClass box;
        box.name = "gbedge.Box";
        box.isTemplate = true;
        box.typeParamNames = {"T"};
        cm.classes.push_back(std::move(box));
    }
    {
        CompiledClass plain;
        plain.name = "gbedge.Plain";
        plain.superClassIdx = 0;
        cm.classes.push_back(std::move(plain));
    }
    {
        CompiledClass sub;
        sub.name = "gbedge.Sub";
        sub.superClassIdx = 0;
        sub.superClassEdge.kind = RTK_GenericClassInst;
        sub.superClassEdge.typeIdx = 0;
        sub.superClassEdge.headSpelling = "gbedge.Box";
        sub.superClassEdge.elems.push_back(TypeDesc{RTK_Int32});
        cm.classes.push_back(std::move(sub));
    }
    WriteUnit(dir, cm, "gbedge.main");

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "gbedge.ncu").string(), &entryKey);
    CHECK(loaded.classes.size() == 3, "three class rows");
    CHECK(loaded.classes[1].superClassIdx == 0, "plain base row link");
    CHECK(loaded.classes[1].superClassEdge.kind == RTK_NonSerialized,
          "plain base carries no edge");
    CHECK(loaded.classes[2].superClassIdx == 0, "generic base row link");
    CHECK(loaded.classes[2].superClassEdge.kind == RTK_GenericClassInst,
          "generic base edge survives the boundary");
    CHECK(loaded.classes[2].superClassEdge.typeIdx == 0,
          "edge anchors the template row");
    CHECK(loaded.classes[2].superClassEdge.elems.size() == 1
              && loaded.classes[2].superClassEdge.elems[0].kind
                  == RTK_Int32,
          "edge argument round-trips");

    //Version floor: a v2.26 image predates the flagged edge — its
    //reader would take the flag byte for the const-aggregate marker of
    //the next record and misparse from the first generic-base class.
    PatchMinorVersion(dir / "gbedge.ncu", 26);
    const FailResult fr = MustFail((dir / "gbedge.ncu").string(), {});
    CHECK(fr.failed, "v2.26 image is refused");
    CHECK(Contains(fr.msg, "outdated"), "floor diagnostic present");
}

// --- v2.32 (0.13.16 M-1): the generic-instantiation arms carry the
// --- qualified head spelling (a u16 length prefix after the argument
// --- count) — class rows are erasure-bare by the two-key contract, so
// --- the cast edge converter can no longer rebuild the descriptor key
// --- from the row name alone. Round-trips for both families; a v2.31
// --- image misreads the first nested descriptor's kind byte as the
// --- length prefix's low byte, so the floor refuses it.

void TestGenericInstHeadSpellingRoundTrip() {
    CHECK(NCU_FORMAT_MINOR == 37, "format minor is 37 (v2.37)");
    const auto dir = scenarioDir("ginst_head_spelling");
    CompiledModule cm = MakeUnit("spmod");
    AddFunc(cm, "spmod.main", 0);

    //Row 0: the class template; row 1: a subclass whose generic base
    //edge is the class-family arm with one scalar argument.
    {
        CompiledClass box;
        box.name = "spmod.Box";
        box.isTemplate = true;
        box.typeParamNames = {"T"};
        cm.classes.push_back(std::move(box));
    }
    {
        CompiledClass sub;
        sub.name = "spmod.Sub";
        sub.superClassIdx = 0;
        sub.superClassEdge.kind = RTK_GenericClassInst;
        sub.superClassEdge.typeIdx = 0;
        sub.superClassEdge.headSpelling = "spmod.Box";
        sub.superClassEdge.elems.push_back(TypeDesc{RTK_Int32});
        cm.classes.push_back(std::move(sub));
    }
    //The interface family rides a field descriptor: an instantiated
    //interface face with one argument on the second class's field.
    {
        CompiledInterface wrap;
        wrap.name = "spmod.Wrap";
        wrap.isTemplate = true;
        wrap.typeParamNames = {"T"};
        cm.interfaces.push_back(std::move(wrap));
    }
    {
        CompiledClass host;
        host.name = "spmod.Host";
        host.fieldCount = 1;
        host.fieldNames.push_back("shape");
        host.fieldTypeKinds.push_back(RTK_GenericInterfaceInst);
        host.fieldStructIndices.push_back(0xFFFF);
        host.fieldClassIndices.push_back(0xFFFF);
        host.fieldAccess.push_back(FA_Public);
        TypeDesc ifaceInst;
        ifaceInst.kind = RTK_GenericInterfaceInst;
        ifaceInst.typeIdx = 0;
        ifaceInst.headSpelling = "spmod.Wrap";
        ifaceInst.elems.push_back(TypeDesc{RTK_Int32});
        host.fieldTypeDescs.push_back(ifaceInst);
        cm.classes.push_back(std::move(host));
    }
    WriteUnit(dir, cm, "spmod.main");

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "spmod.ncu").string(), &entryKey);
    const TypeDesc& edge = loaded.classes[1].superClassEdge;
    CHECK(edge.kind == RTK_GenericClassInst,
          "class-family edge survives the boundary");
    CHECK(edge.headSpelling == "spmod.Box",
          "class-family head spelling round-trips");
    CHECK(edge.elems.size() == 1 && edge.elems[0].kind == RTK_Int32,
          "edge argument round-trips behind the spelling");
    const TypeDesc& field = loaded.classes[2].fieldTypeDescs[0];
    CHECK(field.kind == RTK_GenericInterfaceInst,
          "interface-family descriptor survives the boundary");
    CHECK(field.headSpelling == "spmod.Wrap",
          "interface-family head spelling round-trips");
    CHECK(field.elems.size() == 1 && field.elems[0].kind == RTK_Int32,
          "interface argument round-trips behind the spelling");

    //Version floor: a v2.31 image predates the spelling field.
    PatchMinorVersion(dir / "spmod.ncu", 31);
    const FailResult floorFr =
        MustFail((dir / "spmod.ncu").string(), {});
    CHECK(floorFr.failed, "v2.31 image is refused");
    CHECK(Contains(floorFr.msg, "outdated"),
          "floor diagnostic present");
}

// --- The carried spelling is a hard requirement, and the writer is the
// --- first gate: an instantiation arm with an empty spelling throws at
// --- serialization time by name (the loader's zero-length refusal is
// --- the backstop for images no ncc wrote).

void TestGenericInstEmptyHeadSpellingRefusedByWriter() {
    const auto dir = scenarioDir("ginst_empty_spelling");
    CompiledModule cm = MakeUnit("esmod");
    AddFunc(cm, "esmod.main", 0);
    {
        CompiledClass box;
        box.name = "esmod.Box";
        box.isTemplate = true;
        box.typeParamNames = {"T"};
        cm.classes.push_back(std::move(box));
    }
    CompiledClass sub;
    sub.name = "esmod.Sub";
    sub.superClassIdx = 0;
    sub.superClassEdge.kind = RTK_GenericClassInst;
    sub.superClassEdge.typeIdx = 0;
    //No headSpelling: the writer must refuse the arm by name.
    sub.superClassEdge.elems.push_back(TypeDesc{RTK_Int32});
    cm.classes.push_back(std::move(sub));

    std::ofstream out(dir / "esmod.ncu", std::ios::binary);
    bool threw = false;
    try {
        WriteCompiledModule(out, cm, "esmod.main");
    } catch (const std::exception& e) {
        threw = Contains(e.what(), "head spelling is empty");
    }
    CHECK(threw, "writer refuses an empty head spelling by name");
}

// --- v2.27 loader verdict: the flagged edge must anchor the SAME row
// --- the erased superClassIdx names (the C1 wire invariant — the edge
// --- is the declaration-shape witness OF that link), and only on a
// --- linked record. A forged pair dies at load.

void TestGenericBaseEdgeAnchorVerdict() {
    //Shape 1: the edge names a different in-range row than the erased
    //link (row 1 while superClassIdx says row 0).
    {
        const auto dir = scenarioDir("generic_base_edge_cross_anchor");
        CompiledModule cm = MakeUnit("gbanchor");
        AddFunc(cm, "gbanchor.main", 0);
        {
            CompiledClass box;
            box.name = "gbanchor.Box";
            box.isTemplate = true;
            box.typeParamNames = {"T"};
            cm.classes.push_back(std::move(box));
        }
        {
            CompiledClass other;
            other.name = "gbanchor.Other";
            cm.classes.push_back(std::move(other));
        }
        {
            CompiledClass sub;
            sub.name = "gbanchor.Sub";
            sub.superClassIdx = 0;
            sub.superClassEdge.kind = RTK_GenericClassInst;
            sub.superClassEdge.typeIdx = 1;   //not the linked row
            sub.superClassEdge.headSpelling = "gbanchor.Box";
            sub.superClassEdge.elems.push_back(TypeDesc{RTK_Int32});
            cm.classes.push_back(std::move(sub));
        }
        WriteUnit(dir, cm, "gbanchor.main");
        const FailResult fr = MustFail((dir / "gbanchor.ncu").string(), {});
        CHECK(fr.failed, "edge anchored on a foreign row is refused");
        CHECK(Contains(fr.msg, "base edge"),
              "anchor diagnostic present");
    }
    //Shape 2: an edge on a record with no superclass link at all.
    {
        const auto dir = scenarioDir("generic_base_edge_orphan");
        CompiledModule cm = MakeUnit("gborphan");
        AddFunc(cm, "gborphan.main", 0);
        {
            CompiledClass box;
            box.name = "gborphan.Box";
            box.isTemplate = true;
            box.typeParamNames = {"T"};
            cm.classes.push_back(std::move(box));
        }
        {
            CompiledClass sub;
            sub.name = "gborphan.Sub";
            sub.superClassIdx = -1;
            sub.superClassEdge.kind = RTK_GenericClassInst;
            sub.superClassEdge.typeIdx = 0;
            sub.superClassEdge.headSpelling = "gborphan.Box";
            sub.superClassEdge.elems.push_back(TypeDesc{RTK_Int32});
            cm.classes.push_back(std::move(sub));
        }
        WriteUnit(dir, cm, "gborphan.main");
        const FailResult fr = MustFail((dir / "gborphan.ncu").string(), {});
        CHECK(fr.failed, "edge without a superclass link is refused");
        CHECK(Contains(fr.msg, "base edge"),
              "orphan diagnostic present");
    }
}

// --- v0.13.15 D-F loader-side pin: the second level under the
// --- compile-time template graph. The generic-base wire shape lands
// --- superClassIdx links the compiler proved acyclic; a forged image
// --- whose chain loops must still die at load in the depth-bounded
// --- superclass walk — the v2.27 edge machinery must not bypass it.
// --- Each shape carries one healthy generic-base row (linked record
// --- with a consistent edge) so the refusal is the chain walk's, not
// --- the anchor verdict's.

void TestGenericBaseCycleChainRejected() {
    //Shape 1: a self-loop — a plain row names itself as superclass.
    {
        const auto dir = scenarioDir("generic_base_cycle_self");
        CompiledModule cm = MakeUnit("gbcycle_self");
        AddFunc(cm, "gbcycle_self.main", 0);
        {
            CompiledClass box;
            box.name = "gbcycle_self.Box";
            box.isTemplate = true;
            box.typeParamNames = {"T"};
            cm.classes.push_back(std::move(box));
        }
        {
            CompiledClass sub;
            sub.name = "gbcycle_self.Sub";
            sub.superClassIdx = 0;
            sub.superClassEdge.kind = RTK_GenericClassInst;
            sub.superClassEdge.typeIdx = 0;
            sub.superClassEdge.headSpelling = "gbcycle_self.Box";
            sub.superClassEdge.elems.push_back(TypeDesc{RTK_Int32});
            cm.classes.push_back(std::move(sub));
        }
        {
            CompiledClass loop;
            loop.name = "gbcycle_self.Loop";
            loop.superClassIdx = 2;   //names itself
            cm.classes.push_back(std::move(loop));
        }
        WriteUnit(dir, cm, "gbcycle_self.main");
        const FailResult fr = MustFail(
            (dir / "gbcycle_self.ncu").string(), {});
        CHECK(fr.failed, "self-loop superclass chain is refused");
        CHECK(Contains(fr.msg, "corrupt class superclass chain"),
              "chain diagnostic present");
    }
    //Shape 2: a mutual loop across two rows.
    {
        const auto dir = scenarioDir("generic_base_cycle_mutual");
        CompiledModule cm = MakeUnit("gbcycle_mutual");
        AddFunc(cm, "gbcycle_mutual.main", 0);
        {
            CompiledClass box;
            box.name = "gbcycle_mutual.Box";
            box.isTemplate = true;
            box.typeParamNames = {"T"};
            cm.classes.push_back(std::move(box));
        }
        {
            CompiledClass sub;
            sub.name = "gbcycle_mutual.Sub";
            sub.superClassIdx = 0;
            sub.superClassEdge.kind = RTK_GenericClassInst;
            sub.superClassEdge.typeIdx = 0;
            sub.superClassEdge.headSpelling = "gbcycle_mutual.Box";
            sub.superClassEdge.elems.push_back(TypeDesc{RTK_Int32});
            cm.classes.push_back(std::move(sub));
        }
        {
            CompiledClass loopA;
            loopA.name = "gbcycle_mutual.LoopA";
            loopA.superClassIdx = 3;
            cm.classes.push_back(std::move(loopA));
        }
        {
            CompiledClass loopB;
            loopB.name = "gbcycle_mutual.LoopB";
            loopB.superClassIdx = 2;
            cm.classes.push_back(std::move(loopB));
        }
        WriteUnit(dir, cm, "gbcycle_mutual.main");
        const FailResult fr = MustFail(
            (dir / "gbcycle_mutual.ncu").string(), {});
        CHECK(fr.failed, "mutual superclass chain is refused");
        CHECK(Contains(fr.msg, "corrupt class superclass chain"),
              "chain diagnostic present");
    }
}

// --- v2.28 (0.13.15): the opcode set grew OP_UnboxStruct (u16 structIdx,
// --- accumulator channel — the struct out-cast) and OP_Box_ObjectTypeArg
// --- (u8 ordinal — the generic-body Object entry's descriptor-dispatched
// --- box). No record layout moved; the hazard is the walk: a v2.27
// --- executor takes the new opcodes for unknown ops and misstrides
// --- mid-stream, so the floor refuses older images instead of decoding
// --- them. The round-trip pins that the new instructions' bytes survive
// --- the boundary verbatim.

void TestUnboxStructOpcodeVersionFloor() {
    CHECK(NCU_FORMAT_MINOR == 37, "format minor is 37 (v2.37)");
    const auto dir = scenarioDir("unbox_struct_floor");
    CompiledModule cm = MakeUnit("ubfloor");
    AddFunc(cm, "ubfloor.main", 0);
    //One OP_UnboxStruct (struct row 0) + one OP_Box_ObjectTypeArg
    // (ordinal 0) + OP_Return — the image a v2.27 nvm could not walk.
    const uint8_t op = static_cast<uint8_t>(OpCode::OP_UnboxStruct);
    const uint8_t opEntry =
        static_cast<uint8_t>(OpCode::OP_Box_ObjectTypeArg);
    cm.functions[0].bytecode = {op, 0x00, 0x00,
                                opEntry, 0x00,
                                static_cast<uint8_t>(OpCode::OP_Return)};
    WriteUnit(dir, cm, "ubfloor.main");

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "ubfloor.ncu").string(), &entryKey);
    CHECK(loaded.functions.size() == 1, "one function row");
    CHECK(loaded.functions[0].bytecode.size() == 6,
          "the six instruction bytes survive the boundary");
    CHECK(!loaded.functions[0].bytecode.empty()
              && loaded.functions[0].bytecode[0] == op,
          "OP_UnboxStruct's byte round-trips verbatim");
    CHECK(loaded.functions[0].bytecode[3] == opEntry,
          "OP_Box_ObjectTypeArg's byte round-trips verbatim");

    //Version floor: stamp the same image v2.27 — its executor would take
    //the new opcodes for unknown ops and misstride mid-stream; the
    //floor refuses it up front instead.
    PatchMinorVersion(dir / "ubfloor.ncu", 27);
    const FailResult fr = MustFail((dir / "ubfloor.ncu").string(), {});
    CHECK(fr.failed, "v2.27 image is refused");
    CHECK(Contains(fr.msg, "outdated"), "floor diagnostic present");
}

// --- v2.29 (0.13.15): the Object-slot outbound cast pair joins the
// --- opcode set — OP_CheckCastInterface (u16 interfaceIdx, accumulator
// --- channel) and OP_CheckCastFunc (u16 typeDescIdx into the new TypeDesc
// --- constant pool). A v2.28 executor takes either for an unknown op and
// --- misstrides mid-stream, so the floor refuses older images; the pool's
// --- rows join the family bounds pass, so a forged leaf dies at load
// --- like every other descriptor surface.
// --- v2.31 (0.13.16 Task 7): OP_CheckCastInterface carries a second u16
// --- (the target's instantiation descriptor row; 0xFFFF = the bare face)
// --- so a v2.30 executor now misstrides it too — the floor covers both.

void TestOutboundCastPoolRoundTrip() {
    CHECK(NCU_FORMAT_MINOR == 37, "format minor is 37 (v2.37)");
    {
        const auto dir = scenarioDir("outbound_cast_pool");
        CompiledModule cm = MakeUnit("obpool");
        AddFunc(cm, "obpool.main", 0);
        //One interface row + one struct row so the pool leaves validate.
        {
            CompiledInterface gi;
            gi.name = "obpool.Greeter";
            cm.interfaces.push_back(std::move(gi));
        }
        {
            CompiledStruct pt;
            pt.name = "obpool.Point";
            cm.structs.push_back(std::move(pt));
        }
        //Row 0: a func signature (one int param, int return — wire order
        //is params first, return last, qualifier flags ride after every
        //element; param 0 carries the v2.21 ref mark). Row 1: a struct
        //leaf anchored on row 0.
        TypeDesc sig;
        sig.kind = RTK_Func;
        sig.elems = {TypeDesc{RTK_Int32}, TypeDesc{RTK_Int32}};
        sig.elemFlags = {PTDF_Ref, 0};
        cm.typeDescConstants.push_back(std::move(sig));
        TypeDesc leaf;
        leaf.kind = RTK_Struct;
        leaf.typeIdx = 0;
        cm.typeDescConstants.push_back(std::move(leaf));
        //The image a v2.28 nvm could not walk: the two new accumulator
        //ops addressing interface row 0 and pool row 0 (the 0xFFFF
        //word is the v2.31 bare-face skip).
        const uint8_t opFace =
            static_cast<uint8_t>(OpCode::OP_CheckCastInterface);
        const uint8_t opFunc =
            static_cast<uint8_t>(OpCode::OP_CheckCastFunc);
        cm.functions[0].bytecode = {opFace, 0x00, 0x00, 0xFF, 0xFF,
                                    opFunc, 0x00, 0x00,
                                    static_cast<uint8_t>(OpCode::OP_Return)};
        WriteUnit(dir, cm, "obpool.main");

        std::string entryKey;
        CompiledModule loaded = ModuleLoader::Load(
            (dir / "obpool.ncu").string(), &entryKey);
        CHECK(loaded.typeDescConstants.size() == 2, "two pool rows");
        CHECK(loaded.typeDescConstants[0].kind == RTK_Func,
              "func row kind round-trips");
        CHECK(loaded.typeDescConstants[0].elems.size() == 2
                  && loaded.typeDescConstants[0].elems[0].kind == RTK_Int32
                  && loaded.typeDescConstants[0].elems[1].kind == RTK_Int32,
              "func row signature round-trips");
        CHECK(loaded.typeDescConstants[0].elemFlags.size() == 2
                  && loaded.typeDescConstants[0].elemFlags[0] == PTDF_Ref,
              "func row ref mark round-trips");
        CHECK(loaded.typeDescConstants[1].kind == RTK_Struct
                  && loaded.typeDescConstants[1].typeIdx == 0,
              "struct leaf row round-trips");
        CHECK(loaded.functions[0].bytecode.size() == 9,
              "the nine instruction bytes survive the boundary");
        CHECK(loaded.functions[0].bytecode[0] == opFace,
              "OP_CheckCastInterface's byte round-trips verbatim");
        CHECK(loaded.functions[0].bytecode[5] == opFunc,
              "OP_CheckCastFunc's byte round-trips verbatim");

        //Version floor: stamp the same image v2.28 — its executor would
        //take the new opcodes for unknown ops and misstride mid-stream;
        //the floor refuses it up front instead (a v2.30 executor now
        //misstrides the v2.31 desc word — the floor's job either way).
        PatchMinorVersion(dir / "obpool.ncu", 28);
        const FailResult fr = MustFail((dir / "obpool.ncu").string(), {});
        CHECK(fr.failed, "v2.28 image is refused");
        CHECK(Contains(fr.msg, "outdated"), "floor diagnostic present");
    }
    //Forged-leaf arm: a pool row naming a struct row past the table
    //dies at the family bounds pass like every other descriptor surface.
    {
        const auto dir = scenarioDir("outbound_cast_pool_bounds");
        CompiledModule cm = MakeUnit("obbounds");
        AddFunc(cm, "obbounds.main", 0);
        TypeDesc leaf;
        leaf.kind = RTK_Struct;
        leaf.typeIdx = 3;   //the struct table is empty
        cm.typeDescConstants.push_back(std::move(leaf));
        WriteUnit(dir, cm, "obbounds.main");
        const FailResult fr = MustFail((dir / "obbounds.ncu").string(), {});
        CHECK(fr.failed, "forged pool leaf is refused");
        CHECK(Contains(fr.msg, "struct index out of range"),
              "family bounds diagnostic present");
    }
}

// --- v0.13.16 Task 12 (D-4): a func-element arrayTypes row references
// --- its signature's TypeDesc pool row, so the family bounds pass extends
// --- to the array-type table. A forged func row dies at load like every
// --- other descriptor surface; the 0xFFFF sentinel stays legal only for
// --- the kinds with no named element (a bare func element is not
// --- expressible — the grammar always spells func<...>, so every legal
// --- func row carries its pool row).

void TestArrayTypeFuncRowsValidated() {
    //Forged arm: the sentinel — a func row with no pool reference.
    {
        const auto dir = scenarioDir("array_func_sentinel");
        CompiledModule cm = MakeUnit("afsent");
        AddFunc(cm, "afsent.main", 0);
        cm.arrayTypes.push_back({RTK_Func, 0xFFFF, 1});
        WriteUnit(dir, cm, "afsent.main");
        const FailResult fr = MustFail((dir / "afsent.ncu").string(), {});
        CHECK(fr.failed, "func row without its pool row is refused");
        CHECK(Contains(fr.msg, "array type func row"),
              "func row diagnostic present");
    }
    //Forged arm: a pool row index past the table.
    {
        const auto dir = scenarioDir("array_func_bounds");
        CompiledModule cm = MakeUnit("afbounds");
        AddFunc(cm, "afbounds.main", 0);
        cm.arrayTypes.push_back({RTK_Func, 3, 1});   //the pool is empty
        WriteUnit(dir, cm, "afbounds.main");
        const FailResult fr = MustFail((dir / "afbounds.ncu").string(), {});
        CHECK(fr.failed, "func row past the pool is refused");
        CHECK(Contains(fr.msg, "array type func row"),
              "func row diagnostic present");
    }
    //Forged arm: a valid pool index that names a non-func row — the
    //runtime func arm rebuilds its comparison target from the row, so
    //anything but a func signature is corrupt here. The pool row itself
    //is a valid scalar leaf: the func row's kind is the only reason to
    //refuse the image.
    {
        const auto dir = scenarioDir("array_func_kind");
        CompiledModule cm = MakeUnit("afkind");
        AddFunc(cm, "afkind.main", 0);
        cm.typeDescConstants.push_back(TypeDesc{RTK_Int32});
        cm.arrayTypes.push_back({RTK_Func, 0, 1});
        WriteUnit(dir, cm, "afkind.main");
        const FailResult fr = MustFail((dir / "afkind.ncu").string(), {});
        CHECK(fr.failed, "func row naming a leaf row is refused");
        CHECK(Contains(fr.msg, "does not name a func signature"),
              "func-signature diagnostic present");
    }
    //Clean control: a legal func row round-trips with its pool ref.
    {
        const auto dir = scenarioDir("array_func_row_ok");
        CompiledModule cm = MakeUnit("afok");
        AddFunc(cm, "afok.main", 0);
        TypeDesc sig;
        sig.kind = RTK_Func;
        sig.elems = {TypeDesc{RTK_Int32}, TypeDesc{RTK_Int32}};
        cm.typeDescConstants.push_back(std::move(sig));
        cm.arrayTypes.push_back({RTK_Func, 0, 1});
        WriteUnit(dir, cm, "afok.main");
        std::string entryKey;
        CompiledModule loaded = ModuleLoader::Load(
            (dir / "afok.ncu").string(), &entryKey);
        CHECK(loaded.arrayTypes.size() == 1, "the func array row loads");
        CHECK(loaded.arrayTypes[0].elemKind == RTK_Func
                  && loaded.arrayTypes[0].elemTypeIdx == 0
                  && loaded.arrayTypes[0].rank == 1,
              "the func array row round-trips");
    }
    //Sentinel pin: the kinds with no named element keep 0xFFFF — the
    //new arm must not reach past func rows.
    {
        const auto dir = scenarioDir("array_scalar_sentinel_ok");
        CompiledModule cm = MakeUnit("assent");
        AddFunc(cm, "assent.main", 0);
        cm.arrayTypes.push_back({RTK_Int32, 0xFFFF, 1});
        WriteUnit(dir, cm, "assent.main");
        std::string entryKey;
        CompiledModule loaded = ModuleLoader::Load(
            (dir / "assent.ncu").string(), &entryKey);
        CHECK(loaded.arrayTypes.size() == 1
                  && loaded.arrayTypes[0].elemTypeIdx == 0xFFFF,
              "the scalar sentinel row still loads");
    }
}

// --- v2.33 (0.13.19 Task 8): the type-parameter constraint block rides
// --- all three template row kinds — classes, interfaces, free
// --- functions. The block is one u8 entry count (0 = the row carries no
// --- constraints of its own; member function records stay 0 — the
// --- owner row's block is the authority) + per-entry bytes (u8 kind;
// --- Nominal -> length-prefixed TypeDesc; Family -> u8 family). The
// --- round-trip reads the entries back field-by-field on all three
// --- row kinds; four forged corruptions die at the loader or the
// --- family bounds pass.
// --- v2.36 (0.13.21 Task 9): each entry became one parameter's
// --- conjunction LIST (u8 count + that many records); an unconstrained
// --- parameter writes the empty list instead of a None record.

void TestTypeParamConstraintBlockRoundTrip() {
    CHECK(NCU_FORMAT_MINOR == 37, "format minor is 37 (v2.37)");
    const auto dir = scenarioDir("tp_constraints");
    CompiledModule cm = MakeUnit("tpmod");
    AddFunc(cm, "tpmod.main", 0);

    //Row 0: the nominal target row. Row 1: the template class — three
    //parameters exercising all three entry kinds (family, nominal,
    //unconstrained), index-aligned with the declared names.
    {
        CompiledClass marker;
        marker.name = "tpmod.Marker";
        cm.classes.push_back(std::move(marker));
    }
    {
        CompiledClass tmpl;
        tmpl.name = "tpmod.Holder";
        tmpl.isTemplate = true;
        tmpl.typeParamNames = {"T", "U", "V"};
        TypeParamConstraintDesc family;
        family.kind = TypeParamConstraintKind::Family;
        family.family = TypeParamConstraintFamily::Number;
        tmpl.typeParamConstraints.push_back({family});
        TypeParamConstraintDesc nominal;
        nominal.kind = TypeParamConstraintKind::Nominal;
        nominal.target.kind = RTK_Class;
        nominal.target.typeIdx = 0;
        tmpl.typeParamConstraints.push_back({nominal});
        tmpl.typeParamConstraints.emplace_back();  //V: unconstrained
        cm.classes.push_back(std::move(tmpl));
    }
    //The interface row: one ordered-family entry.
    {
        CompiledInterface tmpl;
        tmpl.name = "tpmod.IHolder";
        tmpl.isTemplate = true;
        tmpl.typeParamNames = {"T"};
        TypeParamConstraintDesc family;
        family.kind = TypeParamConstraintKind::Family;
        family.family = TypeParamConstraintFamily::Ordered;
        tmpl.typeParamConstraints.push_back({family});
        cm.interfaces.push_back(std::move(tmpl));
    }
    //The free function row: a nominal entry targeting the interface
    //row — the record that OWNS its parameters (the dangerous Round 1
    //Critical-1 row: a missing block silently drops the consumer's
    //call-site check).
    AddFunc(cm, "tpmod.nameOf", 1);
    {
        CompiledFunction& f = cm.functions.back();
        f.isGeneric = true;
        f.typeParamNames = {"T"};
        TypeParamConstraintDesc nominal;
        nominal.kind = TypeParamConstraintKind::Nominal;
        nominal.target.kind = RTK_Interface;
        nominal.target.typeIdx = 0;
        f.typeParamConstraints.push_back({nominal});
    }
    WriteUnit(dir, cm, "tpmod.main");

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "tpmod.ncu").string(), &entryKey);
    CHECK(loaded.classes.size() == 2, "both class rows load");
    const auto& classBlock = loaded.classes[1].typeParamConstraints;
    CHECK(classBlock.size() == 3,
          "class block keeps dense index alignment");
    CHECK(classBlock[0].size() == 1
              && classBlock[0][0].kind == TypeParamConstraintKind::Family
              && classBlock[0][0].family
                  == TypeParamConstraintFamily::Number,
          "family list round-trips");
    CHECK(classBlock[1].size() == 1
              && classBlock[1][0].kind == TypeParamConstraintKind::Nominal
              && classBlock[1][0].target.kind == RTK_Class
              && classBlock[1][0].target.typeIdx == 0,
          "nominal list round-trips with its target");
    CHECK(classBlock[2].empty(),
          "unconstrained parameter's list round-trips empty");
    CHECK(loaded.interfaces.size() == 1
              && loaded.interfaces[0].typeParamConstraints.size() == 1
              && loaded.interfaces[0].typeParamConstraints[0].size() == 1
              && loaded.interfaces[0].typeParamConstraints[0][0].kind
                  == TypeParamConstraintKind::Family
              && loaded.interfaces[0].typeParamConstraints[0][0].family
                  == TypeParamConstraintFamily::Ordered,
          "interface block round-trips");
    CHECK(loaded.functions.size() == 2
              && loaded.functions.back().typeParamConstraints.size() == 1
              && loaded.functions.back().typeParamConstraints[0].size() == 1
              && loaded.functions.back().typeParamConstraints[0][0].kind
                  == TypeParamConstraintKind::Nominal
              && loaded.functions.back().typeParamConstraints[0][0].target
                  .kind == RTK_Interface
              && loaded.functions.back().typeParamConstraints[0][0].target
                  .typeIdx == 0,
          "free-function block round-trips");
    CHECK(loaded.classes[0].typeParamConstraints.empty()
              && loaded.functions.front().typeParamConstraints.empty(),
          "non-template and non-generic rows keep empty blocks");
}

void TestTypeParamConstraintCorruptionRejected() {
    const auto dir = scenarioDir("tp_constraints_bad");
    //One template class row with the given names/constraints; the
    //corruption is what the caller forges into the entries (one list
    //per parameter since v2.36).
    const auto forge = [&](std::vector<std::string> names,
                           TypeParamConstraintLists constraints) {
        CompiledModule cm = MakeUnit("tpbad");
        AddFunc(cm, "tpbad.main", 0);
        CompiledClass tmpl;
        tmpl.name = "tpbad.Holder";
        tmpl.isTemplate = true;
        tmpl.typeParamNames = std::move(names);
        tmpl.typeParamConstraints = std::move(constraints);
        cm.classes.push_back(std::move(tmpl));
        WriteUnit(dir, cm, "tpbad.main");
    };

    //Bad category byte — the loader rejects anything past Family(2).
    {
        TypeParamConstraintDesc bad;
        bad.kind = static_cast<TypeParamConstraintKind>(3);
        forge({"T"}, {{bad}});
        const FailResult fr = MustFail((dir / "tpbad.ncu").string(), {});
        CHECK(fr.failed, "wild category byte is refused");
        CHECK(Contains(fr.msg, "bad type-parameter constraint category"),
              "category diagnostic present");
    }
    //Bad family byte — Number(0)/Ordered(1) is the whole domain.
    {
        TypeParamConstraintDesc bad;
        bad.kind = TypeParamConstraintKind::Family;
        bad.family = static_cast<TypeParamConstraintFamily>(9);
        forge({"T"}, {{bad}});
        const FailResult fr = MustFail((dir / "tpbad.ncu").string(), {});
        CHECK(fr.failed, "wild family byte is refused");
        CHECK(Contains(fr.msg, "bad type-parameter constraint family"),
              "family diagnostic present");
    }
    //Nominal target row out of the module's tables — the family bounds
    //pass (ValidateTypeDescIndices) is the reject site.
    {
        TypeParamConstraintDesc bad;
        bad.kind = TypeParamConstraintKind::Nominal;
        bad.target.kind = RTK_Class;
        bad.target.typeIdx = 999;
        forge({"T"}, {{bad}});
        const FailResult fr = MustFail((dir / "tpbad.ncu").string(), {});
        CHECK(fr.failed, "out-of-range nominal target is refused");
        CHECK(Contains(fr.msg,
                    "type descriptor class index out of range"),
              "bounds diagnostic present");
    }
    //Entry count disagreeing with the declared parameters — a dense
    //block must be all-or-none (0, or exactly one list per parameter).
    {
        forge({"T", "U"}, {{}});
        const FailResult fr = MustFail((dir / "tpbad.ncu").string(), {});
        CHECK(fr.failed, "partial dense block is refused");
        CHECK(Contains(fr.msg,
                    "type-parameter constraint entry count does not match"),
              "count-mismatch diagnostic present");
    }
}

// --- v2.36 (0.13.21 Task 9): the struct row's tail channels — the cell
// --- layout table (u16 offsets + u8 widths in two blocks, run-sum
// --- validated; the loader derives totalCells from the widths) and the
// --- template declaration tail (flag, parameter names, one conjunction
// --- list per parameter — the class tail's shape). The discriminating
// --- channel is a width that disagrees with the loader's old recompute
// --- (the 2.34 back-fill): it must ride verbatim.

void TestStructRowTailRoundTrip() {
    CHECK(NCU_FORMAT_MINOR >= 35, "the struct row layout table and template tail need wire v2.36");
    const auto dir = scenarioDir("struct_tail");
    CompiledModule cm = MakeUnit("stail");
    AddFunc(cm, "stail.main", 0);
    //Row 0: a closed row with a 2-cell field before a 1-cell field.
    {
        CompiledStruct st;
        st.name = "stail.Closed";
        st.fieldCount = 2;
        st.fieldNames = {"a", "b"};
        st.fieldTypeKinds = {RTK_Int32, RTK_Float};
        st.fieldStructIndices = {0xFFFF, 0xFFFF};
        st.fieldClassIndices = {0xFFFF, 0xFFFF};
        st.fieldCellOffsets = {0, 2};
        st.fieldCellWidths = {2, 1};
        cm.structs.push_back(std::move(st));
    }
    //Row 1: the template declaration row — the placeholder width (2)
    //disagrees with the kind's quota (1), so a loader that recomputed
    //instead of reading the table would fail this row. The three
    //parameters cover all conjunction faces: a nominal target (row 0),
    //a family entry, and the unconstrained empty list.
    {
        CompiledStruct tmpl;
        tmpl.name = "stail.Box";
        tmpl.fieldCount = 1;
        tmpl.fieldNames = {"v"};
        tmpl.fieldTypeKinds = {RTK_Int32};
        tmpl.fieldStructIndices = {0xFFFF};
        tmpl.fieldClassIndices = {0xFFFF};
        tmpl.fieldCellOffsets = {0};
        tmpl.fieldCellWidths = {2};
        tmpl.typeParamNames = {"K", "V", "W"};
        TypeParamConstraintDesc nominal;
        nominal.kind = TypeParamConstraintKind::Nominal;
        nominal.target.kind = RTK_Struct;
        nominal.target.typeIdx = 0;
        tmpl.typeParamConstraints.push_back({nominal});
        TypeParamConstraintDesc family;
        family.kind = TypeParamConstraintKind::Family;
        family.family = TypeParamConstraintFamily::Number;
        tmpl.typeParamConstraints.push_back({family});
        tmpl.typeParamConstraints.emplace_back();  //W: unconstrained
        cm.structs.push_back(std::move(tmpl));
    }
    WriteUnit(dir, cm, "stail.main");

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "stail.ncu").string(), &entryKey);
    CHECK(loaded.structs.size() == 2, "both struct rows load");
    const auto& closed = loaded.structs[0];
    CHECK(closed.fieldCellOffsets.size() == 2
              && closed.fieldCellOffsets[0] == 0
              && closed.fieldCellOffsets[1] == 2
              && closed.fieldCellWidths.size() == 2
              && closed.fieldCellWidths[0] == 2
              && closed.fieldCellWidths[1] == 1
              && closed.totalCells == 3,
          "the closed row's layout table round-trips verbatim");
    CHECK(closed.typeParamNames.empty()
              && closed.typeParamConstraints.empty(),
          "the closed row keeps the default tail");
    const auto& tmpl = loaded.structs[1];
    CHECK(tmpl.typeParamNames.size() == 3
              && tmpl.typeParamNames[0] == "K"
              && tmpl.typeParamNames[2] == "W",
          "the template row's parameter names round-trip");
    CHECK(tmpl.fieldCellWidths[0] == 2 && tmpl.totalCells == 2,
          "the placeholder width rides verbatim (totalCells derives)");
    CHECK(tmpl.typeParamConstraints.size() == 3,
          "the template tail keeps one list per parameter");
    CHECK(tmpl.typeParamConstraints[0].size() == 1
              && tmpl.typeParamConstraints[0][0].kind
                  == TypeParamConstraintKind::Nominal
              && tmpl.typeParamConstraints[0][0].target.kind == RTK_Struct
              && tmpl.typeParamConstraints[0][0].target.typeIdx == 0,
          "the nominal conjunction entry round-trips");
    CHECK(tmpl.typeParamConstraints[1].size() == 1
              && tmpl.typeParamConstraints[1][0].kind
                  == TypeParamConstraintKind::Family
              && tmpl.typeParamConstraints[1][0].family
                  == TypeParamConstraintFamily::Number,
          "the family conjunction entry round-trips");
    CHECK(tmpl.typeParamConstraints[2].empty(),
          "the unconstrained parameter's list round-trips empty");
}

//The reachable forgeries die at the loader: a layout table that does
//not run sum, and a constraint block whose entry count disagrees with
//the declared parameters. (Names without the flag and a None record
//inside a list are writer-side invariants — the saver derives the flag
//and asserts the category — so no image can carry them.)

void TestStructRowTailCorruptionRejected() {
    const auto dir = scenarioDir("struct_tail_bad");
    //One closed struct row with the caller's layout table forged in.
    const auto forgeLayout = [&](std::vector<uint32_t> offsets,
                                 std::vector<uint8_t> widths) {
        CompiledModule cm = MakeUnit("stailbad");
        AddFunc(cm, "stailbad.main", 0);
        CompiledStruct st;
        st.name = "stailbad.Closed";
        st.fieldCount = 2;
        st.fieldNames = {"a", "b"};
        st.fieldTypeKinds = {RTK_Int32, RTK_Float};
        st.fieldStructIndices = {0xFFFF, 0xFFFF};
        st.fieldClassIndices = {0xFFFF, 0xFFFF};
        st.fieldCellOffsets = std::move(offsets);
        st.fieldCellWidths = std::move(widths);
        cm.structs.push_back(std::move(st));
        WriteUnit(dir, cm, "stailbad.main");
    };
    {
        forgeLayout({0, 5}, {1, 2});
        const FailResult fr = MustFail((dir / "stailbad.ncu").string(), {});
        CHECK(fr.failed, "a non-run-sum layout table is refused");
        CHECK(Contains(fr.msg, "struct cell layout table does not run sum"),
              "run-sum diagnostic present");
    }
    {
        CompiledModule cm = MakeUnit("stailbad2");
        AddFunc(cm, "stailbad2.main", 0);
        CompiledStruct tmpl;
        tmpl.name = "stailbad2.Box";
        tmpl.typeParamNames = {"K", "V"};
        tmpl.typeParamConstraints.emplace_back();  //one list, two names
        cm.structs.push_back(std::move(tmpl));
        WriteUnit(dir, cm, "stailbad2.main");
        const FailResult fr = MustFail((dir / "stailbad2.ncu").string(), {});
        CHECK(fr.failed, "a partial struct constraint block is refused");
        CHECK(Contains(fr.msg,
                    "type-parameter constraint entry count does not match"),
              "count-mismatch diagnostic present");
    }
}

// --- v2.36 (0.13.21 Task 9): the struct family of the instantiation
// --- leaves — RTK_GenericClassStructInst anchors the template's struct
// --- row, carries the qualified head spelling and the argument
// --- descriptors (the class/interface leaves' wire form). Round-trips
// --- through a signature; a forged out-of-range anchor dies at the
// --- family bounds pass.

void TestStructInstantiationLeafRoundTrip() {
    CHECK(NCU_FORMAT_MINOR >= 35, "the struct instantiation leaf needs wire v2.36");
    const auto dir = scenarioDir("struct_inst");
    CompiledModule cm = MakeUnit("sinst");
    AddFunc(cm, "sinst.main", 0);
    {
        CompiledStruct tmpl;
        tmpl.name = "sinst.Pair";
        tmpl.typeParamNames = {"K", "V"};
        cm.structs.push_back(std::move(tmpl));
    }
    {
        CompiledFunction& f = cm.functions.back();
        f.returnTypeDesc.kind = RTK_GenericClassStructInst;
        f.returnTypeDesc.typeIdx = 0;
        f.returnTypeDesc.headSpelling = "sinst.Pair";
        f.returnTypeDesc.elems = {TypeDesc{RTK_Int32}, TypeDesc{RTK_String}};
    }
    WriteUnit(dir, cm, "sinst.main");

    std::string entryKey;
    CompiledModule loaded = ModuleLoader::Load(
        (dir / "sinst.ncu").string(), &entryKey);
    const auto& td = loaded.functions.back().returnTypeDesc;
    CHECK(td.kind == RTK_GenericClassStructInst && td.typeIdx == 0,
          "the struct instantiation leaf anchors the template row");
    CHECK(td.headSpelling == "sinst.Pair",
          "the qualified head spelling round-trips");
    CHECK(td.elems.size() == 2
              && td.elems[0].kind == RTK_Int32
              && td.elems[1].kind == RTK_String,
          "the argument descriptors round-trip in order");

    //The forged anchor dies at the family bounds pass.
    {
        CompiledModule bad = MakeUnit("sinstbad");
        AddFunc(bad, "sinstbad.main", 0);
        CompiledStruct tmpl;
        tmpl.name = "sinstbad.Pair";
        tmpl.typeParamNames = {"K", "V"};
        bad.structs.push_back(std::move(tmpl));
        CompiledFunction& f = bad.functions.back();
        f.returnTypeDesc.kind = RTK_GenericClassStructInst;
        f.returnTypeDesc.typeIdx = 999;
        f.returnTypeDesc.headSpelling = "sinstbad.Pair";
        f.returnTypeDesc.elems = {TypeDesc{RTK_Int32}};
        WriteUnit(dir, bad, "sinstbad.main");
        const FailResult fr = MustFail((dir / "sinstbad.ncu").string(), {});
        CHECK(fr.failed, "an out-of-range struct anchor is refused");
        CHECK(Contains(fr.msg,
                    "type descriptor generic struct index out of range"),
              "bounds diagnostic present");
    }
}

// --- v2.37 contract summaries (0.16.31 design §3) -------------------------
// The summary is a per-record trailing block bound to its record by an
// FNV fingerprint over (modulePath, name, signature kinds, bytecode,
// payload). Any mismatch degrades to no-summary: load continues and the
// verification consumer reports an unknown call for that function.

// The shared round-trip module: clib.f carries a full summary, clib.g
// carries none (the absence path every consumer must tolerate).
CompiledModule MakeSummaryUnit() {
    CompiledModule cm = MakeUnit("clib");
    AddFunc(cm, "clib.f", 1);
    cm.functions[0].bytecode = {0x01, 0x02, 0x03};
    ContractSummary s;
    s.present = true;
    s.signature = "int f(int x)";
    ContractSummaryClause req;
    req.mode = 1; // SnAssertStmt::Mode::Requires
    req.rootIndex = 2;
    req.rows = {
        {SummaryExprIdent, 0, 0, 0, "x"},
        {SummaryExprIntLiteral, 0, 0, 0, "0"},
        {SummaryExprBinary,
         static_cast<uint8_t>(SnBinaryExpr::Operator::OP_Greater), 0, 1, ""},
    };
    s.clauses.push_back(std::move(req));
    ContractSummaryClause ens;
    ens.mode = 2; // SnAssertStmt::Mode::Ensures
    ens.rootIndex = 2;
    ens.rows = {
        {SummaryExprIdent, 0, 0, 0, "result"},
        {SummaryExprIntLiteral, 0, 0, 0, "0"},
        {SummaryExprBinary,
         static_cast<uint8_t>(SnBinaryExpr::Operator::OP_GreaterEqual), 0, 1, ""},
    };
    s.clauses.push_back(std::move(ens));
    s.blocking = false;
    s.writes = {"table"};
    cm.functions[0].summary = std::move(s);
    AddFunc(cm, "clib.g", 0);
    return cm;
}

void TestContractSummaryRoundTrip() {
    CHECK(NCU_FORMAT_MINOR == 37, "format minor is 37 (v2.37)");
    const auto dir = scenarioDir("contract_summary_rt");
    WriteUnit(dir, MakeSummaryUnit());

    CompiledModule loaded = ModuleLoader::Load((dir / "clib.ncu").string());
    CHECK(loaded.functions.size() == 2, "both records load");
    const CompiledFunction& f = loaded.functions[0];
    CHECK(f.summary.present, "summary present after round-trip");
    CHECK(f.summary.signature == "int f(int x)",
          "signature spelling round-trips");
    CHECK(f.summary.clauses.size() == 2, "both clauses round-trip");
    CHECK(f.summary.clauses[0].mode == 1
          && f.summary.clauses[0].rootIndex == 2
          && f.summary.clauses[0].rows.size() == 3
          && f.summary.clauses[0].rows[0].text == "x"
          && f.summary.clauses[0].rows[2].op
              == static_cast<uint8_t>(SnBinaryExpr::Operator::OP_Greater),
          "requires row tree round-trips");
    CHECK(f.summary.clauses[1].mode == 2
          && f.summary.clauses[1].rows[0].text == "result",
          "ensures clause names result");
    CHECK(!f.summary.blocking && f.summary.writes.size() == 1
          && f.summary.writes[0] == "table",
          "blocking flag and shared-state writes round-trip");
    CHECK(!loaded.functions[1].summary.present,
          "record without a summary stays absent");
}

// Patch one byte of a saved image at the given offset, in place.
void PatchImageByte(const fs::path& file, std::size_t offset, uint8_t value) {
    std::fstream io(file, std::ios::binary | std::ios::in | std::ios::out);
    io.seekg(offset);
    char old = 0;
    io.read(&old, 1);
    io.seekp(offset);
    io.put(static_cast<char>(value));
}

std::string ReadImage(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in),
                       std::istreambuf_iterator<char>());
}

// Locate the summary payload through its signature spelling: the image
// carries the text exactly once (the payload opens with u32 sigLen + the
// spelling), so the payload, the u32 length and the u64 fingerprint sit
// at fixed distances before it.
std::size_t FindSignatureOffset(const std::string& image) {
    return image.find("int f(int x)");
}

void TestContractSummaryPayloadCorruptionDegrades() {
    const auto dir = scenarioDir("contract_summary_corrupt");
    const fs::path file = dir / "clib.ncu";
    WriteUnit(dir, MakeSummaryUnit());
    const std::string image = ReadImage(file);
    const std::size_t sig = FindSignatureOffset(image);
    CHECK(sig != std::string::npos, "signature spelling found in image");
    PatchImageByte(file, sig, 'X'); // flip one payload byte

    CompiledModule loaded = ModuleLoader::Load(file.string());
    CHECK(loaded.functions.size() == 2, "load survives payload corruption");
    CHECK(!loaded.functions[0].summary.present,
          "corrupt payload degrades to no summary");
    CHECK(!loaded.functions[1].summary.present,
          "sibling record untouched by the degrade");
}

void TestContractSummaryBytecodeBinding() {
    const auto dir = scenarioDir("contract_summary_code");
    const fs::path file = dir / "clib.ncu";
    WriteUnit(dir, MakeSummaryUnit());
    const std::string image = ReadImage(file);
    const std::size_t code = image.find(std::string("\x01\x02\x03", 3));
    CHECK(code != std::string::npos, "bytecode bytes found in image");
    PatchImageByte(file, code, 0x7F); // the body the digest was taken over

    CompiledModule loaded = ModuleLoader::Load(file.string());
    CHECK(loaded.functions.size() == 2, "load survives bytecode change");
    CHECK(!loaded.functions[0].summary.present,
          "summary is bound to the bytecode it was captured from");
}

void TestContractSummaryFingerprintFlipDegrades() {
    const auto dir = scenarioDir("contract_summary_fp");
    const fs::path file = dir / "clib.ncu";
    WriteUnit(dir, MakeSummaryUnit());
    const std::string image = ReadImage(file);
    const std::size_t sig = FindSignatureOffset(image);
    CHECK(sig != std::string::npos, "signature spelling found in image");
    CHECK(sig >= 4 + 8, "room for payloadLen and fingerprint before payload");
    PatchImageByte(file, sig - 4 - 8, 0xFF); // flip the stamped fingerprint

    CompiledModule loaded = ModuleLoader::Load(file.string());
    CHECK(loaded.functions.size() == 2, "load survives fingerprint flip");
    CHECK(!loaded.functions[0].summary.present,
          "stamped-fingerprint mismatch degrades to no summary");
}

} // namespace

int main() {
    std::fprintf(stderr, "=== NcuLoader Closure Tests ===\n");
    TestSiblingDiscoveredFromDir();
    TestTransitiveChain();
    TestCycleLoads();
    TestPackageMemberFromSearchDir();
    TestEntryPackageMembersFirst();
    TestMissingModulesAllReported();
    TestSearchOrderNcuBeforePackage();
    TestChecksumMismatchReported();
    TestVersionMismatchReported();
    TestMinorBelowFloorRejected();
    TestMinorAboveFloorRejected();
    TestEnumMethodTablesRoundTrip();
    TestConstAggregateMarkerRoundTrip();
    TestAccessBytesRoundTrip();
    TestAccessByteOutOfRangeRejected();
    TestEnumAccessParallelGuard();
    TestStaticSlotRoundTripAndVersionFloor();
    TestStaticSlotImportDiscoversDependency();
    TestDescriptorTableRoundTrip();
    TestMislabeledUnitRejected();
    TestDuplicateTargetLoadedOnce();
    TestUnreadablePackageNamed();
    TestEntryPackageNoRecordFirstMember();
    TestEntryMemberFailureOneShot();
    TestMalformedModulePathRefused();
    TestNativeMembersNeverAnswer();
    TestGenericInstDescBoundsRejected();
    TestGenericInterfaceInstDescBoundsRejected();
    TestStaticFieldDescBoundsRejected();
    TestImplementsEdgeDescBoundsRejected();
    TestEnumDescRoundTrip();
    TestEnumDescBoundsRejected();
    TestGenericBaseEdgeRoundTrip();
    TestGenericInstHeadSpellingRoundTrip();
    TestGenericInstEmptyHeadSpellingRefusedByWriter();
    TestGenericBaseEdgeAnchorVerdict();
    TestGenericBaseCycleChainRejected();
    TestUnboxStructOpcodeVersionFloor();
    TestOutboundCastPoolRoundTrip();
    TestArrayTypeFuncRowsValidated();
    TestTypeParamConstraintBlockRoundTrip();
    TestTypeParamConstraintCorruptionRejected();
    TestStructRowTailRoundTrip();
    TestStructRowTailCorruptionRejected();
    TestStructInstantiationLeafRoundTrip();
    TestContractSummaryRoundTrip();
    TestContractSummaryPayloadCorruptionDegrades();
    TestContractSummaryBytecodeBinding();
    TestContractSummaryFingerprintFlipDegrades();
    std::fprintf(stderr, "=== Results: %d passed, %d failed ===\n",
                 g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
