// Per-unit codegen + nlink integration tests (phase 6 Step 3/4).
//
// Multi-file programs are compiled per translation unit
// (ModuleBuilder::BuildUnitImages -> VmBackend::GenerateUnits), linked by
// NcuLinker from the unit images (+ any loaded external .ncu images), and
// really executed by VmExecutor. Nothing is baked in at compile time: every
// cross-unit reference leaves a placeholder slot that only the linker
// resolves, so each test pins one cross-unit shape end to end (one test,
// one shape). Source-library scenarios (inlined library TUs, discovery
// wording) live in test_library_source.cpp on the same per-unit path.
#include "test_support/test_scratch.h"

#include "nlang/compiler/ModuleBuilder.h"
#include "nlang/compiler/CastInfo.h"
#include "nlang/compiler/BuildEnvironment.h"
#include "nlang/compiler/Logger.h"
#include "nlang/runtime/Runtime.h"
#include "nlang/core/CompiledModule.h"
#include "nlang/core/NcuPackage.h"
#include "VmExecutor.h"
#include "NcuLinker.h"
#include "NcuLoader.h"
#include "IHostIo.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

using namespace nlang;

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg) \
    do { if (cond) ++g_pass; else { ++g_fail; std::fprintf(stderr, "FAIL: %s\n", msg); } } while (0)

namespace {

namespace fs = std::filesystem;
using Files = std::vector<std::pair<std::string, std::string>>;

// A fresh, isolated scenario directory under the temp tree.
fs::path scenarioDir(const char* name) {
    auto d = nlang::test::ScratchDir("nlang_test_perunit") / name;
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

void writeFiles(const fs::path& dir, const Files& files) {
    for (const auto& entry : files) {
        fs::path target = dir / entry.first;
        fs::create_directories(target.parent_path());
        std::ofstream out(target, std::ios::binary);
        out << entry.second;
    }
}

struct CapturingIo : IHostIo {
    std::string text;
    void OnOutput(std::string_view v) override { text += v; }
};

// Result of one per-unit build (+ run when the program links).
struct PerUnitRun {
    bool ok = false;      //front-end + per-unit codegen + link succeeded
    int rc = -1;          //program exit code (valid when ok)
    std::string log;      //build diagnostics (empty tail = silent success)
    ModuleBuilder::UnitImages images;   //pre-link unit images (when ok)
};

// Build sources as per-unit images, link the closure, execute the entry.
// One build entry point for the whole file (unique output per scenario:
// the process-wide module registry keeps names across build runs).
PerUnitRun perUnitRun(const fs::path& dir, CapturingIo& cap,
                      const std::vector<std::string>& sources) {
    PerUnitRun out;
    BuildParams params;
    for (const auto& s : sources)
        params.m_SourceFiles.push_back((dir / s).string());
    params.m_sProjectDir = dir.string();
    params.m_sOutputModule = dir.filename().string();
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    params.m_ImportDirs = { dir.string(), STDLIB_DIR };

    ListCompileLogger logger;
    ModuleBuilder::UnitImages imgs;
    try {
        ModuleBuilder builder(params, logger);
        imgs = builder.BuildUnitImages();
    } catch (const std::exception& e) {
        out.log = std::string("internal error: ") + e.what();
        return out;
    }
    for (auto it = logger.cbegin(); it != logger.cend(); ++it)
        out.log += (*it)->Message() + "\n";
    if (imgs.units.empty())
        return out;   //front-end errors are already in the log

    std::vector<CompiledModule> closure = std::move(imgs.units);
    for (auto& ext : imgs.external)
        closure.push_back(std::move(ext));
    CompiledModule linked;
    try {
        linked = NcuLinker::Link(std::move(closure), imgs.entryKey);
    } catch (const std::exception& e) {
        out.log += std::string("link error: ") + e.what();
        return out;
    }
    //Re-derive the pre-link shapes for the structural assertions: the
    //link consumed the images, so keep a copy before linking next time
    //the caller needs them (perUnitBuild below serves that role).
    VmExecutor exec;
    exec.AddNativeSearchDir(dir.string());
    exec.SetHostIo(&cap);
    try {
        out.rc = exec.Execute(linked);
    } catch (const std::exception& e) {
        out.log += std::string("runtime error: ") + e.what();
        return out;
    }
    out.ok = true;
    out.images.entryKey = imgs.entryKey;
    return out;
}

// Front-end + per-unit codegen only (no link, no run): for structural
// assertions on the unit images themselves.
struct PerUnitBuild {
    bool ok = false;
    std::string log;
    ModuleBuilder::UnitImages images;
};

PerUnitBuild perUnitBuild(const fs::path& dir,
                          const std::vector<std::string>& sources) {
    PerUnitBuild out;
    BuildParams params;
    for (const auto& s : sources)
        params.m_SourceFiles.push_back((dir / s).string());
    params.m_sProjectDir = dir.string();
    params.m_sOutputModule = dir.filename().string();
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    params.m_ImportDirs = { dir.string(), STDLIB_DIR };
    ListCompileLogger logger;
    try {
        ModuleBuilder builder(params, logger);
        out.images = builder.BuildUnitImages();
    } catch (const std::exception& e) {
        out.log = std::string("internal error: ") + e.what();
        return out;
    }
    for (auto it = logger.cbegin(); it != logger.cend(); ++it)
        out.log += (*it)->Message() + "\n";
    out.ok = !out.images.units.empty();
    return out;
}

// --- shape 1: cross-unit free-function call (invoke arm) ---

void TestFreeFunctionCrossUnit() {
    const auto dir = scenarioDir("free_fn");
    writeFiles(dir, {
        { "alib.n",
          "int add(int a, int b) {\n"
          "  return a + b;\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  return alib.add(20, 3);\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(dir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "cross-unit free call builds and links");
    CHECK(r.rc == 23, "cross-unit free call returns 23");
}

// --- shape 2: cross-unit class — new + ctor + direct method ---

void TestClassCtorMethodCrossUnit() {
    const auto dir = scenarioDir("class_ctor");
    writeFiles(dir, {
        { "alib.n",
          "class Calc {\n"
          "  public int base;\n"
          "  public Calc(int b) {\n"
          "    base = b;\n"
          "  }\n"
          "  public int twice() {\n"
          "    return base * 2;\n"
          "  }\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  alib.Calc c = alib.Calc(21);\n"
          "  return c.twice();\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(dir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "cross-unit class new/ctor/method builds and links");
    CHECK(r.rc == 42, "cross-unit ctor ran (21*2)");
}

// --- shape 3: cross-unit inheritance — super(args) into the parent ctor ---

void TestSuperCtorCrossUnit() {
    const auto dir = scenarioDir("super_ctor");
    writeFiles(dir, {
        { "alib.n",
          "class Base {\n"
          "  public int v;\n"
          "  public Base(int x) {\n"
          "    v = x;\n"
          "  }\n"
          "  public int get() {\n"
          "    return v + 1;\n"
          "  }\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "class D : alib.Base {\n"
          "  public D(int x) {\n"
          "    super(x);\n"
          "  }\n"
          "}\n"
          "int main() {\n"
          "  D d = D(40);\n"
          "  return d.get();\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(dir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "cross-unit super() builds and links");
    CHECK(r.rc == 41, "parent ctor ran through super(40)");
}

// --- shape 4: cross-unit struct — value copies at decl/assign/param ---

void TestStructDeepCopyCrossUnit() {
    const auto dir = scenarioDir("struct_copy");
    writeFiles(dir, {
        { "alib.n",
          "struct Vec {\n"
          "  int a;\n"
          "  int b;\n"
          "}\n"
          "int sum(Vec v) {\n"
          "  v.a = 100;\n"   //callee mutation must not leak back
          "  return v.a + v.b;\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  alib.Vec v;\n"
          "  v.a = 3; v.b = 4;\n"
          "  if (alib.sum(v) != 104) return 1;\n"
          "  if (v.a != 3) return 2;\n"    //param deep copy isolated it
          "  alib.Vec w = v;\n"
          "  w.a = 50;\n"
          "  if (v.a != 3) return 3;\n"    //assign deep copy isolated it
          "  return 0;\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(dir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "cross-unit struct copies build and link");
    CHECK(r.rc == 0, "cross-unit struct value semantics hold");
}

// --- shape 5: cross-unit enum method (enclosure-qualified function key) ---

void TestEnumMethodCrossUnit() {
    const auto dir = scenarioDir("enum_method");
    writeFiles(dir, {
        { "alib.n",
          "enum Color {\n"
          "  Red,\n"
          "  Green;\n"
          "  public int rank() { return 7; }\n"
          "}\n"
          "enum Shape {\n"
          "  Circle,\n"
          "  Square;\n"
          "  public int rank() { return 9; }\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  alib.Color c = alib.Color.Red;\n"
          "  alib.Shape s = alib.Shape.Circle;\n"
          "  return c.rank() * 10 + s.rank();\n"
          "}\n" } });   //7*10 + 9 = 79 — both same-named enum methods
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(dir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "cross-unit enum method builds and links");
    CHECK(r.rc == 79, "both same-named enum methods ran (7*10+9)");
}

// --- shape 6: unit-image structure — own tables stay own, imports recorded ---

void TestUnitImageShape() {
    const auto dir = scenarioDir("shape");
    writeFiles(dir, {
        { "alib.n",
          "int add(int a, int b) {\n"
          "  return a + b;\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  return alib.add(1, 2);\n"
          "}\n" } });
    const PerUnitBuild b = perUnitBuild(dir, { "main.n", "alib.n" });
    CHECK(b.ok, "shape scenario builds");
    if (!b.ok) return;
    CHECK(b.images.units.size() == 2, "one image per translation unit");
    if (b.images.units.size() != 2) return;
    const CompiledModule& mainUnit = b.images.units[0];
    const CompiledModule& libUnit = b.images.units[1];
    CHECK(mainUnit.modulePath == "main", "entry unit carries its path");
    CHECK(libUnit.modulePath == "alib", "library unit carries its path");
    CHECK(libUnit.FindFunction("alib.add") >= 0,
          "library unit owns alib.add");
    bool libHasMain = false;
    for (const auto& fn : libUnit.functions)
        if (fn.name == "main") libHasMain = true;
    CHECK(!libHasMain, "library unit has no main record");
    bool importRecorded = false;
    for (const auto& imp : mainUnit.functionImports) {
        if (imp.modulePath == "alib" && imp.name == "alib.add"
            && imp.paramCount == 2 && imp.ownerClassKey.empty()) {
            importRecorded = true;
        }
    }
    CHECK(importRecorded,
          "consumer unit records the alib.add import slot");
    CHECK(b.images.entryKey == "main.main",
          "program entry key is the qualified name");
}

// --- shape 7: two project mains — the per-unit path must diagnose it ---

void TestTwoMainsPerUnitRejected() {
    const auto dir = scenarioDir("two_mains");
    writeFiles(dir, {
        { "alib.n",
          "int main() {\n"
          "  return 1;\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  return 0;\n"
          "}\n" } });
    const PerUnitBuild b = perUnitBuild(dir, { "main.n", "alib.n" });
    CHECK(!b.ok, "two mains rejected (per-unit)");
    //The merged-namespace front end owns this diagnosis: duplicate
    //top-level names across units conflict at resolve, before any
    //per-unit codegen — so the build fails with the duplicate-
    //definition error, not a codegen ambiguity.
    CHECK(b.log.find("conflicts with an existing definition")
              != std::string::npos,
          "diagnosis names the duplicate definition");
}

// --- shape 7b: mains in different directories — the build-level gate ---
//
// Distinct directories are distinct package names (x/main.n is x.main,
// y/main.n is y.main), so the merged-namespace front end sees no duplicate
// and accepts both units. The per-unit owner gate in FindEntryCandidate
// hides each sibling's candidate, so the whole unit set is judged by the
// RejectAmbiguousUnitEntries pre-check before any image is built (the
// d1 per-unit flip, before this pre-check, silently kept the last
// unit's entry here).

void TestTwoMainsDifferentDirsRejected() {
    const auto dir = scenarioDir("two_mains_dirs");
    writeFiles(dir, {
        { "x/main.n",
          "int main() {\n"
          "  return 1;\n"
          "}\n" },
        { "y/main.n",
          "int main() {\n"
          "  return 2;\n"
          "}\n" } });
    const PerUnitBuild b = perUnitBuild(dir, { "x/main.n", "y/main.n" });
    CHECK(!b.ok, "mains in different directories rejected");
    CHECK(b.log.find("entry point is ambiguous") != std::string::npos,
          "diagnosis names the ambiguity");
    CHECK(b.log.find("x.main") != std::string::npos
              && b.log.find("y.main") != std::string::npos,
          "diagnosis names both candidate keys");
}

// --- shape 8: foreign-typed fields — placeholder appends mid-registration ---
//
// A unit's OWN struct/class may carry FOREIGN field types and bases. Each
// such field slots as an import placeholder, which APPENDS to the very
// table the registration loops walk — the loops must re-index per
// statement instead of holding element references (RegisterStructs pass 2,
// ResolveStructClassRefs descs, ResolveClassMetadata/ResolveClassFieldRefs).
// Pair: two foreign fields so the second write follows the first append;
// Holder: foreign base + foreign class field; ix(): an own struct with a
// foreign-typed field passed across the unit boundary.

void TestForeignTypedFieldsCrossUnit() {
    const auto dir = scenarioDir("foreign_fields");
    writeFiles(dir, {
        { "alib.n",
          "struct Inner {\n"
          "  int x;\n"
          "}\n"
          "int ix(Inner i) {\n"
          "  return i.x;\n"
          "}\n"
          "class Point {\n"
          "  public int px;\n"
          "  public int py;\n"
          "  public Point(int x, int y) {\n"
          "    px = x;\n"
          "    py = y;\n"
          "  }\n"
          "}\n"
          "class Base {\n"
          "  public int bonus;\n"
          "  public Base() {\n"
          "    bonus = 5;\n"
          "  }\n"
          "  public int extra() {\n"
          "    return bonus;\n"
          "  }\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "struct Pair {\n"
          "  alib.Inner a;\n"
          "  alib.Inner b;\n"
          "}\n"
          "class Holder : alib.Base {\n"
          "  public alib.Point p;\n"
          "  public Holder() {\n"
          "    super();\n"
          "    p = alib.Point(30, 4);\n"
          "  }\n"
          "}\n"
          "int main() {\n"
          "  Pair q;\n"
          "  q.a.x = 4;\n"
          "  q.b.x = 2;\n"
          "  Holder h = Holder();\n"
          "  if (h.p.px != 30) return 1;\n"
          "  if (h.p.py != 4) return 2;\n"
          "  if (h.extra() != 5) return 3;\n"
          "  if (alib.ix(q.a) != 4) return 4;\n"
          "  return q.a.x * 10 + q.b.x;\n"
          "}\n" } });   //4*10 + 2 = 42
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(dir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "foreign-typed fields build and link");
    CHECK(r.rc == 42, "foreign-typed fields resolve and copy (4*10+2)");
}

// --- shape 9: external .ncu image joins the link closure as a peer ---
//
// The library is compiled FIRST through the production artifact build
// (ModuleBuilder::BuildArtifacts — its artifact is the library's own
// unit image), then a second program imports it as an external .ncu.
// The consumer unit leaves `lib.add` as an import slot; the loaded image
// rides in UnitImages.external and resolves at link time. This is the
// whole phase 6 story end to end: compile-time separation, load-time
// closure.

void TestExternalNcuPeerImage() {
    //Stage 1: produce lib.ncu via the production path.
    const auto libDir = scenarioDir("ext_lib");
    writeFiles(libDir, {
        { "lib.n",
          "int add(int a, int b) {\n"
          "  return a + b;\n"
          "}\n" } });
    {
        BuildParams params;
        params.m_SourceFiles.push_back((libDir / "lib.n").string());
        params.m_sProjectDir = libDir.string();
        params.m_sOutputModule = "lib";
        params.m_sOutputDir = libDir.string();
        params.m_sTempDir = libDir.string();
        params.m_sStdLibDir = STDLIB_DIR;
        params.m_ImportDirs = { STDLIB_DIR };
        ListCompileLogger logger;
        ModuleBuilder builder(params, logger);
        CHECK(builder.BuildArtifacts(), "external library unit image built");
    }
    const fs::path libArtifact = libDir / "lib.ncu";
    CHECK(fs::exists(libArtifact), "library artifact written");
    //Single-file builds pack no package (design section 3: .npkg is
    //project-mode only — inlined library units must not tip a
    //single-file build into packing).
    CHECK(!fs::exists(libDir / "lib.npkg"),
          "single-file builds write no package");

    //Stage 2: consumer imports it; closure = consumer units + lib image.
    const auto appDir = scenarioDir("ext_app");
    fs::copy_file(libArtifact, appDir / "lib.ncu");
    writeFiles(appDir, {
        { "main.n",
          "import lib;\n"
          "int main() {\n"
          "  return lib.add(40, 2);\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(appDir, cap, { "main.n" });
    CHECK(r.ok, "external .ncu consumer builds and links");
    CHECK(r.rc == 42, "external function ran through the link (40+2)");

    //Structural: the consumer records the cross-module call as an import
    //slot naming the external module — nothing of lib is baked in, and
    //the lib image rides along for the linker.
    const auto shapeDir = scenarioDir("ext_shape");
    fs::copy_file(libArtifact, shapeDir / "lib.ncu");
    writeFiles(shapeDir, {
        { "main.n",
          "import lib;\n"
          "int main() {\n"
          "  return lib.add(1, 2);\n"
          "}\n" } });
    const PerUnitBuild b = perUnitBuild(shapeDir, { "main.n" });
    CHECK(b.ok, "shape scenario builds");
    if (!b.ok) return;
    bool importRecorded = false;
    for (const auto& imp : b.images.units[0].functionImports)
        if (imp.modulePath == "lib" && imp.name == "lib.add"
            && imp.paramCount == 2 && imp.ownerClassKey.empty())
            importRecorded = true;
    CHECK(importRecorded, "consumer records the lib.add import slot");
    CHECK(!b.images.external.empty(),
          "loaded lib image rides in external");
    //The placeholder slot record itself is named "lib.add" (that is its
    //job); "baked in" means a record with that name carries LIBRARY
    //BYTECODE — which would mean codegen copied the body over.
    bool bakedIn = false;
    for (const auto& fn : b.images.units[0].functions)
        if (fn.name == "lib.add" && !fn.bytecode.empty())
            bakedIn = true;
    CHECK(!bakedIn, "consumer unit contains no lib code");
}

// --- shape 10: foreign methods compile only into their owning unit ---
//
// Class/enum METHODS carry no owner tag (TagUnitMembers tags namespace
// members), so a flat owner lookup saw NO_OWNER and IsOwnUnit's fallback
// registered — and fully bytecode-compiled — every foreign method into
// EVERY unit image (ghost registration). Calls then bound to the local
// ghost, so nlink's owner-keyed import validation never ran for methods
// or constructors. This shape pins the per-unit invariant: the consumer
// image holds no foreign bodies, and the cross-unit ctor/method/enum-
// method calls are real import records.
void TestForeignMethodsNotGhostCompiled() {
    const Files payload = {
        { "alib.n",
          "class Calc {\n"
          "  public int base;\n"
          "  public Calc(int b) {\n"
          "    base = b;\n"
          "  }\n"
          "  public int twice() {\n"
          "    return base * 2;\n"
          "  }\n"
          "}\n"
          "enum Color {\n"
          "  Red,\n"
          "  Green;\n"
          "  public int rank() { return 7; }\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  alib.Calc c = alib.Calc(21);\n"
          "  alib.Color col = alib.Color.Red;\n"
          "  return c.twice() + col.rank();\n"
          "}\n" } };   //42 + 7 = 49
    const auto dir = scenarioDir("no_ghost");
    writeFiles(dir, payload);
    const PerUnitBuild b = perUnitBuild(dir, { "main.n", "alib.n" });
    CHECK(b.ok, "no-ghost scenario builds");
    if (!b.ok) return;
    bool ghostMethod = false, ghostEnumMethod = false;
    for (const auto& fn : b.images.units[0].functions) {
        if (fn.name == "twice" && !fn.bytecode.empty())
            ghostMethod = true;
        if (fn.name == "rank" && !fn.bytecode.empty())
            ghostEnumMethod = true;
    }
    CHECK(!ghostMethod, "consumer image holds no foreign method body");
    CHECK(!ghostEnumMethod,
          "consumer image holds no foreign enum-method body");
    bool ctorImport = false, methodImport = false, enumMethodImport = false;
    for (const auto& imp : b.images.units[0].functionImports) {
        if (imp.modulePath == "alib" && imp.name == "Calc"
            && imp.paramCount == 2 && imp.ownerClassKey == "alib.Calc")
            ctorImport = true;   //2 = formal + this, table convention
        if (imp.modulePath == "alib" && imp.name == "twice"
            && imp.paramCount == 1 && imp.ownerClassKey == "alib.Calc")
            methodImport = true;
        if (imp.modulePath == "alib" && imp.name == "alib.Color.rank"
            && imp.paramCount == 1 && imp.ownerClassKey.empty())
            enumMethodImport = true;
    }
    CHECK(ctorImport, "cross-unit ctor call is an import slot");
    CHECK(methodImport, "cross-unit method call is an import slot");
    CHECK(enumMethodImport,
          "cross-unit enum-method call is an import slot");
    //Fresh scenario for the run: the process-wide runtime ModuleManager
    //keeps module names across builds, so a second build of the same
    //module name would be rejected ("already exists").
    const auto runDir = scenarioDir("no_ghost_run");
    writeFiles(runDir, payload);
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(runDir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "import-resolved methods link");
    CHECK(r.rc == 49, "ctor/method/enum-method imports run (42+7)");
}

// --- shape 11: cross-unit enum -> string keeps the value name ---
//
// The three enum-to-string emit sites read m_enumIndexMap directly; a
// foreign enum missed the map and the sites either degraded to the
// numeric int->string spelling (cast site) or emitted nothing while
// claiming success (member sites — raw int32 left where a string
// handle belongs). Routing through EnumSlotFor leaves a placeholder
// the linker resolves; toString then prints the value name ("Red").
void TestCrossUnitEnumToString() {
    const auto dir = scenarioDir("enum_tostring");
    writeFiles(dir, {
        { "alib.n",
          "enum Color {\n"
          "  Red,\n"
          "  Green;\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  alib.Color c = alib.Color.Red;\n"
          "  string s = c.toString();\n"
          "  if (s != \"Red\") return 1;\n"
          "  s = alib.Color.Green.toString();\n"
          "  if (s != \"Green\") return 2;\n"
          "  string t = \"v=\" + c;\n"
          "  if (t != \"v=Red\") return 3;\n"
          "  return 0;\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(dir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "cross-unit enum toString builds and links");
    CHECK(r.rc == 0,
          "enum toString variable/literal/concat all keep value names");
}

// --- shape 12: project package artifact — identity and entry naming ---
//
// A multi-unit project build packs the .npkg as its ONLY artifact (no
// linked .ncu). Every member is a unit image named by its own module
// path, and the entry record must name the REAL entry unit: the
// runtime loader's identity rule refuses a member whose header names
// anything else, and the record's <module>.<function> override must
// hit a function that unit owns. Pinned with the entry unit listed
// SECOND — a library unit leading the source list must not claim the
// entry — by driving the package through NcuLoader + nlink +
// execution, exactly as nvm runs a program package from the command
// line.
void TestProjectPackageArtifactIdentity() {
    const auto dir = scenarioDir("pkg_artifact");
    writeFiles(dir, {
        { "helper.n",
          "int helper(int x) {\n"
          "  return x * 2;\n"
          "}\n" },
        { "main.n",
          "import helper;\n"
          "int main() {\n"
          "  return helper.helper(21);\n"
          "}\n" } });
    BuildParams params;
    params.m_SourceFiles.push_back((dir / "helper.n").string());
    params.m_SourceFiles.push_back((dir / "main.n").string());
    params.m_sProjectDir = dir.string();
    params.m_bProjectMode = true;   //project mode ships the package
    params.m_sOutputModule = "prog";
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    params.m_ImportDirs = { dir.string(), STDLIB_DIR };
    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);
    CHECK(builder.BuildArtifacts(), "project packs the package");
    const fs::path pkg = dir / "prog.npkg";
    CHECK(fs::exists(pkg), "package artifact written");
    //Project mode writes ONLY the package — linking is the loader's job
    //at run time (design section 3: no linked .ncu beside it).
    CHECK(!fs::exists(dir / "prog.ncu"),
          "project builds write no linked .ncu");

    NcuLoader::Options loaderOpts;
    NcuLoader::Result loaded;
    try {
        loaded = NcuLoader::LoadClosure(pkg.string(), loaderOpts);
    } catch (const std::exception& e) {
        CHECK(false, (std::string("package load failed: ") + e.what()).c_str());
        return;
    }
    CHECK(loaded.units.size() == 2, "one member per unit, both loaded");
    CHECK(loaded.units[0].modulePath == "main",
          "entry record selects the entry unit first");
    CHECK(loaded.units[1].modulePath == "helper",
          "own member table yields the library unit");
    CHECK(loaded.entryKey == "main.main",
          "entry record names the real entry function");
    CompiledModule linked;
    try {
        linked = NcuLinker::Link(std::move(loaded.units), loaded.entryKey);
    } catch (const std::exception& e) {
        CHECK(false, (std::string("link failed: ") + e.what()).c_str());
        return;
    }
    CapturingIo cap;
    VmExecutor exec;
    exec.SetHostIo(&cap);
    CHECK(exec.Execute(linked) == 42, "package entry runs (21*2)");
}

// --- shape 13: cross-unit struct constructor (source peer) ---
//
// 0.9.11 v2.6: a struct constructor reached across a unit boundary is a
//real import record (owner key + ordinal addressing, not a name scan).
//The consumer allocates through the merged record and calls the
//producer's ctor body; the imported reader then sees the constructed
//value (3 + 4 = 7).
void TestStructCtorCrossUnit() {
    const auto dir = scenarioDir("sctor_xunit");
    writeFiles(dir, {
        { "alib.n",
          "struct Vec {\n"
          "  int x;\n"
          "  int y;\n"
          "  public Vec(int a, int b) {\n"
          "    x = a;\n"
          "    y = b;\n"
          "  }\n"
          "}\n"
          "int sum(Vec v) {\n"
          "  return v.x + v.y;\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  alib.Vec v = alib.Vec(3, 4);\n"
          "  return alib.sum(v);\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(dir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "cross-unit struct ctor builds and links");
    CHECK(r.rc == 7, "imported struct ctor ran (3+4)");
}

// Stage 1 of the external .ncu ctor scenarios: compile one library
// source into <name>.ncu through the production BuildArtifacts path.
// Returns the artifact path (empty = the build failed).
fs::path buildExternalLibNcu(const fs::path& libDir, const char* name,
                             const std::string& source) {
    const std::string srcName = std::string(name) + ".n";
    writeFiles(libDir, { { srcName, source } });
    BuildParams params;
    params.m_SourceFiles.push_back((libDir / srcName).string());
    params.m_sProjectDir = libDir.string();
    params.m_sOutputModule = name;
    params.m_sOutputDir = libDir.string();
    params.m_sTempDir = libDir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    params.m_ImportDirs = { STDLIB_DIR };
    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);
    if (!builder.BuildArtifacts())
        return {};
    return libDir / (std::string(name) + ".ncu");
}

// --- shape 14: external .ncu struct constructor + field default ---
//
// The real .ncu byte round trip: the consumer sees only the v2.6 stub
// (ctor member rebuilt from constructorIndices). The ctor body runs from
// the producer image; y's constant default materializes from the merged
// record at the consumer's allocation — 1 + 7 = 8. Field access stays
// inside the library (external struct field access is out of scope).
void TestStructCtorExternalNcu() {
    const auto libDir = scenarioDir("sctor_lib");
    const fs::path libArtifact = buildExternalLibNcu(libDir, "slib",
        "struct Vec {\n"
        "  int x;\n"
        "  int y = 7;\n"
        "  public Vec() {\n"
        "    x = 1;\n"
        "  }\n"
        "}\n"
        "int sum(Vec v) {\n"
        "  return v.x + v.y;\n"
        "}\n");
    CHECK(fs::exists(libArtifact), "struct-ctor library image written");
    if (!fs::exists(libArtifact)) return;

    const auto appDir = scenarioDir("sctor_app");
    fs::copy_file(libArtifact, appDir / "slib.ncu");
    writeFiles(appDir, {
        { "main.n",
          "import slib;\n"
          "int main() {\n"
          "  slib.Vec v = slib.Vec();\n"
          "  return slib.sum(v);\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(appDir, cap, { "main.n" });
    CHECK(r.ok, "external struct ctor consumer builds and links");
    CHECK(r.rc == 8, "imported struct ctor + field default ran (1+7)");
}

// --- shape 15: external .ncu class constructor parity ---
//
// The class side of the same imported-ctor infrastructure: the stub
// class answers its rebuilt ctor member to the CtorSlotFor scan, the
// import record carries ownerKind=1 + ownerOrdinal, and the producer's
// ctor body runs on the consumer-allocated object (21 * 2 = 42).
void TestClassCtorExternalNcuParity() {
    const auto libDir = scenarioDir("cctor_lib");
    const fs::path libArtifact = buildExternalLibNcu(libDir, "clib",
        "class Calc {\n"
        "  public int base;\n"
        "  public Calc(int b) {\n"
        "    base = b;\n"
        "  }\n"
        "}\n"
        "int twice(Calc c) {\n"
        "  return c.base * 2;\n"
        "}\n");
    CHECK(fs::exists(libArtifact), "class-ctor library image written");
    if (!fs::exists(libArtifact)) return;

    const auto appDir = scenarioDir("cctor_app");
    fs::copy_file(libArtifact, appDir / "clib.ncu");
    writeFiles(appDir, {
        { "main.n",
          "import clib;\n"
          "int main() {\n"
          "  clib.Calc c = clib.Calc(21);\n"
          "  return clib.twice(c);\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(appDir, cap, { "main.n" });
    CHECK(r.ok, "external class ctor consumer builds and links");
    CHECK(r.rc == 42, "imported class ctor ran through the link (21*2)");
}

// --- shape 16: struct ctor import shape, no ghost body in consumer ---
//
// The per-unit invariant for struct ctors (the class twin is shape 10):
// the consumer image carries no foreign ctor bytecode, and the import
// record is the v2.6 owner-keyed ctor record — ownerKind=2 (struct) +
// ownerOrdinal=0, the linker's authoritative ctor selector.
void TestStructCtorNoGhostCompilation() {
    const auto dir = scenarioDir("sctor_noghost");
    writeFiles(dir, {
        { "alib.n",
          "struct Vec {\n"
          "  int x;\n"
          "  int y;\n"
          "  public Vec(int a, int b) {\n"
          "    x = a;\n"
          "    y = b;\n"
          "  }\n"
          "}\n"
          "int sum(Vec v) {\n"
          "  return v.x + v.y;\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  alib.Vec v = alib.Vec(3, 4);\n"
          "  return alib.sum(v);\n"
          "}\n" } });
    const PerUnitBuild b = perUnitBuild(dir, { "main.n", "alib.n" });
    CHECK(b.ok, "no-ghost struct-ctor scenario builds");
    if (!b.ok) return;
    bool ghostCtor = false;
    for (const auto& fn : b.images.units[0].functions)
        if (fn.name == "Vec" && !fn.bytecode.empty())
            ghostCtor = true;
    CHECK(!ghostCtor, "consumer image holds no foreign struct-ctor body");
    bool ctorImport = false;
    for (const auto& imp : b.images.units[0].functionImports) {
        if (imp.modulePath == "alib" && imp.name == "Vec"
            && imp.paramCount == 3 && imp.ownerClassKey == "alib.Vec"
            && imp.ownerKind == 2 && imp.ownerOrdinal == 0)
            ctorImport = true;   //3 = 2 formals + this, table convention
    }
    CHECK(ctorImport, "struct ctor import carries ownerKind + ordinal");
}

// --- shape 17: cross-module static method overloads (0.9.12 D-new-8) ---
//
// Two static overloads of one name and arity share every field of the
// old name-matching linkage identity (name+paramCount+staticness), so
// the linker saw two matching records and refused the link as
// ambiguous. The member ordinal — the callee's position in the owner's
// method table, ctor entries excluded — is the authoritative selector:
// each overload links to its own record (1 + 2 = 3).
void TestClassStaticOverloadCrossUnit() {
    const auto dir = scenarioDir("static_ovl");
    writeFiles(dir, {
        { "alib.n",
          "class Mix {\n"
          "  public static int f(int x) {\n"
          "    return 1;\n"
          "  }\n"
          "  public static int f(string s) {\n"
          "    return 2;\n"
          "  }\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  return alib.Mix.f(1) + alib.Mix.f(\"x\");\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(dir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "static-overload consumer builds and links");
    CHECK(r.rc == 3, "both static overloads link to their own records (1+2)");
}

// --- shape 18: member-ordinal record shape (0.9.12 D-new-8) ---
//
// The ordinal counts REGISTERED non-ctor members in declaration order,
// mirroring the producer's methodIndices push and the stub rebuild
// filter: a same-name ctor owns no method-table entry (its record rides
// constructorIndices and the stub rebuild filters it out of the method
// walk), while a same-name static method is a method entry, not a ctor.
// (0.13.1c: the former body-less ctor spelling here is rejected at
// declaration time — see err_abstract_ctor — so the ctor carries a
// body; the ordinal leg it exercises is unchanged.) The method table
// here is [Mix(int) static, f(int), f(string)] — the two f import
// records must carry ordinals 1 and 2.
void TestMemberOrdinalRecordShape() {
    const auto dir = scenarioDir("ord_shape");
    writeFiles(dir, {
        { "alib.n",
          "class Mix {\n"
          "  Mix() {}\n"
          "  public static int Mix(int z) {\n"
          "    return 1;\n"
          "  }\n"
          "  public static int f(int x) {\n"
          "    return 1;\n"
          "  }\n"
          "  public static int f(string s) {\n"
          "    return 2;\n"
          "  }\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  return alib.Mix.f(1) + alib.Mix.f(\"x\");\n"
          "}\n" } });
    const PerUnitBuild b = perUnitBuild(dir, { "main.n", "alib.n" });
    CHECK(b.ok, "ordinal-shape scenario builds");
    if (!b.ok) return;
    int seen1 = 0, seen2 = 0;
    for (const auto& imp : b.images.units[0].functionImports) {
        if (imp.modulePath == "alib" && imp.name == "f"
            && imp.paramCount == 1 && imp.isStatic
            && imp.ownerClassKey == "alib.Mix" && imp.ownerKind == 1) {
            if (imp.ownerOrdinal == 1) ++seen1;
            if (imp.ownerOrdinal == 2) ++seen2;
        }
    }
    CHECK(seen1 == 1 && seen2 == 1,
        "the two f overloads carry distinct member ordinals (1, 2)");
}

// --- shape 19: abstract member occupies a method-table row ---
//
// An abstract class member (bodyless declaration, NF_Abstract — 0.13.1c)
// gets a signature-only function record, so the producer's methodIndices
// hold a row for it and every later member's ordinal counts it. The
// consumer replays that order from the library source (the stdlib flow),
// where the member has no body: dropping it from the replay shifts every
// later ordinal down by one, and a non-virtual (slot-dispatched) call then
// names the wrong row — nlink reports a signature miss. Virtual members
// dodge the path (name-based dispatch, no import record), which is why the
// shape needs a final method after the abstract one. Method table here is
// [area (abstract), twice] — the twice import record must carry ordinal 1.
void TestAbstractMemberMethodOrdinal() {
    const char* const libSrc =
        "class Shape {\n"
        "  public virtual int area();\n"
        "  public int twice() {\n"
        "    return 8;\n"
        "  }\n"
        "}\n"
        "class Square : Shape {\n"
        "  public override int area() {\n"
        "    return 4;\n"
        "  }\n"
        "}\n";
    const char* const mainSrc =
        "import alib;\n"
        "int main() {\n"
        "  alib.Square s = alib.Square();\n"
        "  if (s.area() != 4) {\n"
        "    return 7;\n"
        "  }\n"
        "  return s.twice();\n"
        "}\n";

    const auto shapeDir = scenarioDir("ord_abs_shape");
    writeFiles(shapeDir, { { "alib.n", libSrc }, { "main.n", mainSrc } });
    const PerUnitBuild b = perUnitBuild(shapeDir, { "main.n", "alib.n" });
    CHECK(b.ok, "abstract-member scenario compiles per unit");
    if (b.ok) {
        bool ordinalOne = false;
        for (const auto& imp : b.images.units[0].functionImports) {
            if (imp.modulePath == "alib" && imp.name == "twice"
                && imp.paramCount == 1 && !imp.isStatic
                && imp.ownerClassKey == "alib.Shape" && imp.ownerKind == 1
                && imp.ownerOrdinal == 1)
                ordinalOne = true;
        }
        CHECK(ordinalOne,
            "the member after an abstract one carries ordinal 1");
    }

    //Run leg: distinct names (the process-wide registry keeps earlier
    //builds' names), same shape — the final call must reach the producer.
    const auto runDir = scenarioDir("ord_abs_run");
    writeFiles(runDir, {
        { "alib.n",
          "class Form {\n"
          "  public virtual int side() {\n"
          "    return 0;\n"
          "  }\n"
          "  public virtual int measure();\n"
          "  public int twice() {\n"
          "    return 8;\n"
          "  }\n"
          "}\n"
          "class Quad : Form {\n"
          "  public override int measure() {\n"
          "    return 4;\n"
          "  }\n"
          "}\n" },
        { "main.n",
          "import alib;\n"
          "int main() {\n"
          "  alib.Quad q = alib.Quad();\n"
          "  if (q.measure() != 4) {\n"
          "    return 7;\n"
          "  }\n"
          "  return q.twice();\n"
          "}\n" } });
    CapturingIo cap;
    const PerUnitRun r = perUnitRun(runDir, cap, { "main.n", "alib.n" });
    CHECK(r.ok, "abstract-member consumer builds and links");
    if (!r.ok)
        std::fprintf(stderr, "log: %s\n", r.log.c_str());
    CHECK(r.rc == 8, "the final method runs the producer's body (8)");
}

// --- shape 20: project package carries native library members (1.1) ---
//
// The .nproj's native members ride the packed .npkg beside the unit
// images: keyed by FILE NAME, kind Native, bytes read at pack time —
// and invisible to module resolution (the closure below still sees
// only the two units). Pinned end to end: pack, reopen the archive,
// then load, link and execute the program package exactly as nvm
// runs it from the command line.
void TestProjectPackageNativeMembers() {
    const auto dir = scenarioDir("pkg_native_member");
    writeFiles(dir, {
        { "helper.n",
          "int helper(int x) {\n"
          "  return x * 2;\n"
          "}\n" },
        { "main.n",
          "import helper;\n"
          "int main() {\n"
          "  return helper.helper(21);\n"
          "}\n" } });
    const fs::path nativeFile = dir / "nlang_net.dll";
    const std::string nativeBytes = "MZ fake native payload 0123456789";
    {
        std::ofstream out(nativeFile, std::ios::binary);
        out << nativeBytes;
    }
    BuildParams params;
    params.m_SourceFiles.push_back((dir / "helper.n").string());
    params.m_SourceFiles.push_back((dir / "main.n").string());
    params.m_sProjectDir = dir.string();
    params.m_bProjectMode = true;   //project mode ships the package
    params.m_sOutputModule = "natprog";
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    params.m_ImportDirs = { dir.string(), STDLIB_DIR };
    params.m_nativeMembers.push_back(nativeFile.string());
    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);
    CHECK(builder.BuildArtifacts(), "project packs the package");
    const fs::path pkg = dir / "natprog.npkg";
    CHECK(fs::exists(pkg), "package artifact written");

    //The archive carries the native member under its file name, marked
    //Native, byte-identical — and the unit members keep their own kind.
    {
        NcuPackageReader reader;
        std::string error;
        CHECK(reader.Open(pkg.string(), &error), "package reopens");
        const auto& paths = reader.MemberPaths();
        const auto& kinds = reader.MemberKinds();
        CHECK(paths.size() == 3 && kinds.size() == 3
                  && paths[0] == "helper" && kinds[0] == NcuMemberKind::Unit
                  && paths[1] == "main" && kinds[1] == NcuMemberKind::Unit
                  && paths[2] == "nlang_net.dll"
                  && kinds[2] == NcuMemberKind::Native,
              "native member keyed by file name, kind Native");
        std::string bytes;
        CHECK(reader.ExtractMember("nlang_net.dll", &bytes, &error),
              "native member extracts");
        CHECK(bytes == nativeBytes, "native bytes are the file's own");
    }

    //The run-time closure sees only the units; the program still runs.
    NcuLoader::Options loaderOpts;
    NcuLoader::Result loaded;
    try {
        loaded = NcuLoader::LoadClosure(pkg.string(), loaderOpts);
    } catch (const std::exception& e) {
        CHECK(false, (std::string("package load failed: ") + e.what()).c_str());
        return;
    }
    CHECK(loaded.units.size() == 2,
          "native member does not join the closure");
    CompiledModule linked;
    try {
        linked = NcuLinker::Link(std::move(loaded.units), loaded.entryKey);
    } catch (const std::exception& e) {
        CHECK(false, (std::string("link failed: ") + e.what()).c_str());
        return;
    }
    CapturingIo cap;
    VmExecutor exec;
    exec.SetHostIo(&cap);
    CHECK(exec.Execute(linked) == 42, "package entry runs (21*2)");
}

} // namespace

int main() {
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();   //cast table (0.7.5: no longer inside Runtime::StaticInit)
    std::fprintf(stderr, "=== Per-Unit Link Integration Tests ===\n");
    TestFreeFunctionCrossUnit();
    TestClassCtorMethodCrossUnit();
    TestSuperCtorCrossUnit();
    TestStructDeepCopyCrossUnit();
    TestEnumMethodCrossUnit();
    TestUnitImageShape();
    TestTwoMainsPerUnitRejected();
    TestTwoMainsDifferentDirsRejected();
    TestForeignTypedFieldsCrossUnit();
    TestExternalNcuPeerImage();
    TestForeignMethodsNotGhostCompiled();
    TestCrossUnitEnumToString();
    TestProjectPackageArtifactIdentity();
    TestStructCtorCrossUnit();
    TestStructCtorExternalNcu();
    TestClassCtorExternalNcuParity();
    TestStructCtorNoGhostCompilation();
    TestClassStaticOverloadCrossUnit();
    TestMemberOrdinalRecordShape();
    TestAbstractMemberMethodOrdinal();
    TestProjectPackageNativeMembers();
    std::fprintf(stderr, "=== Results: %d passed, %d failed ===\n",
                 g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
