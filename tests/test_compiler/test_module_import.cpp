/*---
test_module_import.cpp - module registry unit tests.

In-process ModuleBuilder coverage of the compile-time module registry
(module import visibility plan): per-TU module path computation
relative to BuildParams::m_sProjectDir, the single-file stem fallback,
the reserved path-segment gate, the per-TU import gates with their
external .ncu stub tables, and the owner tags MergeTransUnits stamps
on every merged TU member (top-level and container members).
---*/
#include "test_support/test_scratch.h"
#include <QtTest/QtTest>
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/Logger.h>
#include <nlang/compiler/CastInfo.h>
#include <nlang/compiler/SyntaxTree.h>
//Internal header: the registry is an opaque type in the public API, so
//the test adds src/compiler to its include path (same pattern as
//test_vm reaching into src/vm).
#include "builder/ModuleRegistry.h"
#include "builder/BindingTable.h"
#include "BuiltinPrelude.h"
#include "builder/CompiledModuleNodeBuilder.hpp"
#include "builder/CompiledModuleStubMembers.hpp"
#include "builder/TemplateSignatureLeaves.h"
//Execute-level coverage (review C1): qualifying a call that returns a
//func<...> must not be emitted as a bound method reference, so the tests
//below link and run the built package (same pattern as test_stdlib).
#include <nlang/core/CompiledModule.h>
#include <nlang/core/Intrinsics.h>
#include <nlang/core/NcuPackage.h>
#include <nlang/core/ModuleLoader.h>
#include "NcuLoader.h"
#include "NcuLinker.h"
#include "VmExecutor.h"
#include <cstdio>
#include <cstdint>
#ifndef Q_MOC_RUN
#include <filesystem>
#endif
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

using namespace nlang;

namespace {

//Collects error diagnostics in memory; the overridable hook of
//CompileLogger is WriteLog (same shape as test_import_parse.cpp).
//Each error also records whether the diagnostic carried a source
//location: the message text alone cannot prove navigability (the
//IDE compile log jumps on the "(line, char)" header a location
//produces, not on the bare message).
class MemLogger : public CompileLogger
{
public:
    const std::vector<std::string>& errorsText() const
    {
        return m_errors;
    }

    //True when the FIRST error containing szNeedle carried a location.
    bool locatedError(const char* szNeedle) const
    {
        for (size_t i = 0; i < m_errors.size(); ++i)
        {
            if (m_errors[i].find(szNeedle) != std::string::npos)
                return i < m_located.size() && m_located[i];
        }
        return false;
    }

protected:
    void WriteLog(CompileLogLevel level, const ISourceLocation* pLocation,
        const char* szMessage) override
    {
        if (level == CLL_Error || level == CLL_Fatal)
        {
            m_errors.emplace_back(szMessage);
            m_located.push_back(pLocation != nullptr);
        }
    }

private:
    std::vector<std::string> m_errors;
    std::vector<bool> m_located;
};

//Write one source file; returns an empty string when the file could not
//be created (the caller fails the test instead of testing nothing).
std::string writeTempSource(const char* szName, const char* szBody)
{
    const std::filesystem::path dir = nlang::test::ScratchDir("nlang_module_import_tests");
    std::error_code fsError;
    std::filesystem::create_directories(dir, fsError);
    const std::filesystem::path file = dir / szName;
    std::ofstream stream(file, std::ios::binary);
    if (fsError || !stream)
        return std::string();
    stream << szBody;
    return stream.good() ? file.string() : std::string();
}

//Outcome of one in-process compile: build ok, collected error texts,
//and the registry's per-TU view, so every test drives this same helper
//instead of hand-rolling BuildParams/MemLogger/ModuleBuilder boilerplate.
struct CompileOutcome
{
    bool ok = false;
    std::vector<std::string> errors;
    std::vector<std::string> modulePaths;   //ModulePathOf, TU order
    std::vector<std::string> directories;   //DirectoryOf, TU order
    std::vector<CompiledModule> units;      //BuildUnitImages unit images (stub-rebuild checks)
};

//Compile the given sources with an optional project root.
CompileOutcome compile(const std::string& tag,
    const std::vector<std::string>& sources,
    const std::string& projectDir)
{
    const auto outDir = nlang::test::ScratchDir("nlang_module_import_tests");
    BuildParams params;
    for (const auto& source : sources)
        params.m_SourceFiles.push_back(source);
    params.m_sProjectDir = projectDir;
    params.m_sOutputModule = tag;
    params.m_sOutputDir = outDir.string();
    params.m_sTempDir = outDir.string();
    //Signatures resolve from stdlib/*.n (STDLIB_DIR is a compile def).
    params.m_sStdLibDir = STDLIB_DIR;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    CompileOutcome outcome;
    //Exception boundary (same contract as ncc main): codegen internal
    //errors throw; without the catch the abort would kill the test run.
    //BuildUnitImages: the multi-source registry shape without writing an
    //artifact — these tests assert on the registry and diagnostics only.
    ModuleBuilder::UnitImages images;
    try { images = builder.BuildUnitImages(); }
    catch (const std::exception&) { }
    outcome.ok = !images.units.empty();
    //Move after the ok computation — reading the moved-from vector
    //would pin ok to false.
    outcome.units = std::move(images.units);
    outcome.errors = logger.errorsText();
    const ModuleRegistry& reg = builder.Registry();
    for (uint32_t i = 0; i < reg.ModuleCount(); ++i)
    {
        outcome.modulePaths.push_back(reg.ModulePathOf(i));
        outcome.directories.push_back(reg.DirectoryOf(i));
    }
    return outcome;
}

bool containsError(const std::vector<std::string>& errors,
    const char* szNeedle)
{
    for (const auto& error : errors)
    {
        if (error.find(szNeedle) != std::string::npos)
            return true;
    }
    return false;
}

//True when szNoteLine is the diagnostic logged directly after the first
//one matching szMissNeedle. MemLogger stores one message per log call
//with no location prefix, so an exact compare pins the advice text whole
//— quotes, semicolons and the "(note: …)" wrapper included — while the
//adjacency requirement is what makes it the miss's remedy rather than
//another line of the same compile log.
bool noteFollowsVerbatim(const std::vector<std::string>& errors,
    const char* szMissNeedle, const char* szNoteLine)
{
    for (size_t i = 0; i + 1 < errors.size(); ++i)
    {
        if (errors[i].find(szMissNeedle) != std::string::npos)
            return errors[i + 1] == szNoteLine;
    }
    return false;
}

//Registry index of the module with the given path; NO_OWNER when the
//path is not registered.
uint32_t moduleIndexOfPath(const ModuleRegistry& reg,
    const std::string& path)
{
    for (uint32_t i = 0; i < reg.ModuleCount(); ++i)
    {
        if (reg.ModulePathOf(i) == path)
            return i;
    }
    return ModuleRegistry::NO_OWNER;
}

//First member of the given kind and name in a member list;
//null when absent.
const SnField* findMember(
    const SnFunctionParentField::MemberList& members,
    NodeKind kind, const char* szName)
{
    for (const auto& member : members)
    {
        if (member.Kind() == kind && member.Name() == szName)
            return &member;
    }
    return nullptr;
}

//Write szBody to a source file (binary mode); false when the file
//could not be written.
bool writeSourceFile(const std::filesystem::path& file, const char* szBody)
{
    std::ofstream stream(file, std::ios::binary);
    if (!stream)
        return false;
    stream << szBody;
    return stream.good();
}

//v0.13.14 (T8): the forged-wire fixture channel (D5) — serialize one
//unit (a real compile product, possibly with struct-level surgery on
//its record fields: both byte values of the template flag and every
//in-bounds ordinal are legal wire bytes the genuine writer emits
//unchanged) and load it back through the genuine loader, so every
//consumer verdict below observes the real wire path, not the in-memory
//struct. Returns false with the loader diagnostic when the load refuses.
bool loadUnitThroughWire(const std::string& tag, const CompiledModule& unit,
    CompiledModule& loadedOut, std::string& errorOut)
{
    const auto dir = nlang::test::ScratchDir("nlang_module_import_tests");
    std::error_code fsError;
    std::filesystem::create_directories(dir, fsError);
    const std::filesystem::path file = dir / (tag + ".ncu");
    {
        std::ofstream out(file, std::ios::binary);
        if (!out)
        {
            errorOut = "wire write failed";
            return false;
        }
        WriteCompiledModule(out, unit, "");
    }
    try
    {
        loadedOut = ModuleLoader::Load(file.string());
        return true;
    }
    catch (const std::exception& e)
    {
        errorOut = e.what();
        return false;
    }
}

//Index of the class row whose key leaf is szLeaf (LinkKeyOf keeps
//package-qualified keys; prelude/erased rows key bare — the leaf matches
//both); -1 when no such row.
int findClassRowByLeaf(const std::vector<CompiledClass>& classes,
    const char* szLeaf)
{
    for (size_t i = 0; i < classes.size(); ++i)
        if (LeafNameOfKey(classes[i].name) == szLeaf)
            return static_cast<int>(i);
    return -1;
}

//Compile one standalone source into <outDir>/<name>.ncu (single-file
//mode): stage 1 of the gate scaffold below, and the unit-file fixtures.
//Returns the build's errors (empty on success).
std::vector<std::string> compileUnit(const std::filesystem::path& source,
    const std::string& name, const std::filesystem::path& outDir,
    const std::string& stdlibDir)
{
    BuildParams params;
    //Drop the working-directory entry BuildParams seeds by default:
    //the gate resolves every name through absolute paths only, so a
    //stray same-named .n in the process CWD can never shadow the
    //external artifact under test.
    params.m_ImportDirs.clear();
    params.m_SourceFiles.push_back(source.string());
    params.m_sOutputModule = name;
    params.m_sOutputDir = outDir.string();
    params.m_sTempDir = outDir.string();
    params.m_sStdLibDir = stdlibDir;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    bool ok = false;
    try { ok = builder.BuildArtifacts(); }
    catch (const std::exception&) { ok = false; }
    return ok ? std::vector<std::string>() : logger.errorsText();
}

//Packs one library package in project mode: the sources listed with
//absolute paths all belong to one project rooted at projectDir, the
//package name (and so the <name>.npkg file name) is packageName, and
//each unit's member path is its source path relative to projectDir —
//which is why a package file may hold members no project of its own
//is named after. Empty import dirs, like every fixture here, so a
//stray same-named .n in the process CWD can never shadow the artifact.
//False when the build failed or the package is missing.
bool packProjectPackage(const std::filesystem::path& projectDir,
    const std::vector<std::filesystem::path>& sources,
    const std::string& packageName, const std::filesystem::path& pkgOut)
{
    BuildParams params;
    params.m_bProjectMode = true;
    params.m_sProjectDir = projectDir.string();
    for (const std::filesystem::path& source : sources)
        params.m_SourceFiles.push_back(source.string());
    params.m_ImportDirs.clear();
    params.m_sOutputModule = packageName;
    params.m_sOutputDir = pkgOut.string();
    params.m_sTempDir = pkgOut.string();
    params.m_sStdLibDir = STDLIB_DIR;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    bool ok = false;
    try { ok = builder.BuildArtifacts(); }
    catch (const std::exception&) { ok = false; }
    return ok
        && std::filesystem::exists(pkgOut / (packageName + ".npkg"));
}

//The third-party package under test in artifact form: pkgsrc/tp.n,
//pkgsrc/tp/core.n, pkgsrc/tp/helper.n and pkgsrc/tp/sub.n (package tp;
//tp calls its helper; core is the transitive surface — sub's
//signatures use its Marker — and sub is the dotted-import surface)
//compile in project mode into <pkgOut>/<szPackageFile> — one member
//per unit, no entry record. No tp source stays on a search path, so a
//consumer reaches tp through a member table only. False when the
//build failed or the package is missing.
bool buildThirdPartyPackage(const std::filesystem::path& pkgOut,
    const char* szPackageFile)
{
    namespace fs = std::filesystem;
    const fs::path src =
        nlang::test::ScratchDir("nlang_import_gate") / "pkgsrc";
    std::error_code fsError;
    fs::remove_all(src, fsError);
    fs::create_directories(src / "tp", fsError);
    if (!writeSourceFile(src / "tp.n",
            "import tp.helper;\n"
            "public int top() { return tp.helper.Fn.f(); }\n") ||
        !writeSourceFile(src / "tp" / "core.n",
            "public class Marker\n"
            "{\n"
            "    public Marker() {}\n"
            "    public int tag() { return 1; }\n"
            "}\n") ||
        !writeSourceFile(src / "tp" / "helper.n",
            "public class Fn { public static int f() { return 42; } }\n") ||
        !writeSourceFile(src / "tp" / "sub.n",
            "import tp.core;\n"
            "public Marker make() { return Marker(); }\n"
            "public int use(Marker m) { return m.tag(); }\n"
            "public int x() { return 7; }\n"))
    {
        return false;
    }
    if (!packProjectPackage(src,
            {src / "tp.n", src / "tp" / "core.n",
             src / "tp" / "helper.n", src / "tp" / "sub.n"},
            "tp", pkgOut))
    {
        return false;
    }
    if (std::string(szPackageFile) != "tp.npkg")
        fs::rename(pkgOut / "tp.npkg", pkgOut / szPackageFile, fsError);
    return !fsError && fs::exists(pkgOut / szPackageFile);
}

//The two-sub-module package under test in artifact form. Sibling units
//of one project share a single global scope, so two sub-modules of one
//package may not declare the same top-level name — the plural-candidate
//shape therefore needs TWO package files on one search dir:
//pkgsrc2/d.n + pkgsrc2/d/one.n pack to d.npkg (project d, members d and
//d.one) while pkgsrc2more/d/two.n packs to dmore.npkg (project dmore,
//member d.two — member paths follow the source path under the project
//dir, not the project name). Both sub-modules declare the SAME names, a
//class Widget and a free make(), so the member miss has two candidates
//and the advice has to enumerate instead of naming one import. No d
//source stays on a search path. False when either build failed or a
//package is missing.
bool buildSplitTwoSubPackage(const std::filesystem::path& pkgOut)
{
    namespace fs = std::filesystem;
    const fs::path src =
        nlang::test::ScratchDir("nlang_import_gate") / "pkgsrc2";
    const fs::path srcMore =
        nlang::test::ScratchDir("nlang_import_gate") / "pkgsrc2more";
    std::error_code fsError;
    fs::remove_all(src, fsError);
    fs::remove_all(srcMore, fsError);
    fs::create_directories(src / "d", fsError);
    fs::create_directories(srcMore / "d", fsError);
    if (!writeSourceFile(src / "d.n",
            "public int top() { return 1; }\n") ||
        !writeSourceFile(src / "d" / "one.n",
            "public class Widget { public int w() { return 1; } }\n"
            "public int make() { return 2; }\n") ||
        !writeSourceFile(srcMore / "d" / "two.n",
            "public class Widget { public int w() { return 3; } }\n"
            "public int make() { return 4; }\n"))
    {
        return false;
    }
    return packProjectPackage(src, {src / "d.n", src / "d" / "one.n"},
            "d", pkgOut)
        && packProjectPackage(srcMore, {srcMore / "d" / "two.n"},
            "dmore", pkgOut);
}

//The access-shaped package under test in artifact form: pkgsrc3/pv.n +
//pkgsrc3/pv/inner.n (package pv, one sub-module pv.inner). inner declares
//every top-level member kind TWICE, once private and once public, because the
//sub-module note has to tell the two apart, and carries the name `Hidden`
//twice more — private in the package root, public in the sub-module — for the
//case where the package prefix answers with the root's unreachable name
//(qualifiedMissOnPrivateRootNamesakeStillAdvises). A root declaration and a
//sub-module declaration of one name pack side by side (probed: a private
//`Gear` in `q.n` beside a public `Gear` in `q/parts.n` packs rc=0), while two
//sub-modules of one project may not share a top-level name. Packing and
//binding were once different here: while the root owned the leaf name, the
//consumer could not bind the sub-module's *type* through the dotted spelling
//(the dev line's R10-1 nameExistsInRoot stub skip). The 0.13.14 v2.26
//import-collision policy — same-named type stubs coexist in root, owner-
//tagged — merged into the dev line at 0.13.17 and closed that gap: the
//dotted spelling binds past the root namesake and resolves to the sub-
//module's class (qualifiedSubModuleTypeBindsPastRootNamesake), and the same
//namesake on the free-function table always bound (probed: `temp/d9_probe10/`
//case D packs a private `fn` in `pd.n` beside a public `fn` in `pd/inner.n` and
//the consumer's `pd.inner.fn()` compiles rc=0).
//Importing the sub-module admits
//the module, not a member the language keeps from a foreign package
//(ModuleRegistry::ForeignNamespaceAccessDenied admits a foreign
//namespace-level member only when it was declared public), so advising a
//private one sends the consumer to a qualified spelling that is still the same
//miss — while the public sibling in the very same unit keeps its advice. Those
//kinds are exactly the declaration tables the reverse lookup reads (free
//functions, classes, structs, enums, interfaces), each of which carries the
//declared access on the wire. No pv source stays on a search path, so a note
//here can only come out of the packaged tables. False when the build failed
//or the package is missing.
bool buildPrivateMemberPackage(const std::filesystem::path& pkgOut)
{
    namespace fs = std::filesystem;
    const fs::path src =
        nlang::test::ScratchDir("nlang_import_gate") / "pkgsrc3";
    std::error_code fsError;
    fs::remove_all(src, fsError);
    fs::create_directories(src / "pv", fsError);
    if (!writeSourceFile(src / "pv.n",
            "public int top() { return 1; }\n"
            "private class Hidden { public int h() { return 5; } }\n") ||
        !writeSourceFile(src / "pv" / "inner.n",
            "private class Secret { public int s() { return 1; } }\n"
            "public class Hidden { public int h() { return 6; } }\n"
            "public class Visible { public int v() { return 2; } }\n"
            "private struct Shape { int s; }\n"
            "public struct Figure { int f; }\n"
            "private enum Mode { Left, Right }\n"
            "public enum Kind { On, Off }\n"
            "private interface Speakable { public string say(); }\n"
            "public interface Sayable { public string say(); }\n"
            "private int hidden() { return 3; }\n"
            "public int shown() { return 4; }\n"))
    {
        return false;
    }
    return packProjectPackage(src, {src / "pv.n", src / "pv" / "inner.n"},
            "pv", pkgOut);
}

//Task 4 (D-2): the same access-shaped package in PROTECTED form — package
//pv with root pv and sub-module pv.inner. The sub-module declares each
//top-level kind the reverse lookup reads once protected (the tier D-2
//relaxes for same-package siblings) and once public (the control proving a
//silent arm is the access filter and not a missed candidate), plus a
//second protected pair (PShield/pforge) so the cross-branch consumer's
//miss keeps its own needles apart from the direct sibling's. Module
//variables carry the initializer the corpus declaration shape requires
//(tests/e2e/module_var_protected_same.n). The function headers keep the
//brace on the declaration line: the reverse lookup's source arm reads the
//declaration index, and that index saw a function only where the header
//line ended at ';' or '{' (SymbolIndex's kDecl — see the k/inner.n note in
//the gate scaffold); the continuation joining that closes this shape gap
//lands with this task's step 3 and is pinned in
//tests/test_langservice/test_symbol_index.cpp, not smuggled through these
//fixtures.
constexpr const char* kProtectedRootBody =
    "public int top() { return 1; }\n";
constexpr const char* kProtectedInnerBody =
    "protected class PGuard {\n    public int g() { return 7; }\n}\n"
    "protected class PShield {\n    public int s() { return 8; }\n}\n"
    "public class Visible { public int v() { return 2; } }\n"
    "protected int pmake() {\n    return 11;\n}\n"
    "protected int pforge() {\n    return 15;\n}\n"
    "public int shown() {\n    return 12;\n}\n"
    "protected int secret = 13;\n"
    "public int openVal = 14;\n";

//The protected-member package in artifact form: pkgsrc4/pv.n +
//pkgsrc4/pv/inner.n packed as pv.npkg. A package-outside consumer reaches
//it through the member tables only (no pv source stays on a search path);
//the same-package consumers are the members of a second package packed
//against it (buildProtectedConsumerPackage). The pack itself is green
//before AND after D-2 — declaring protected members was always legal,
//only the foreign consumer's verdict moves. False when the build failed
//or the package is missing.
bool buildProtectedMemberPackage(const std::filesystem::path& pkgOut)
{
    namespace fs = std::filesystem;
    const fs::path src =
        nlang::test::ScratchDir("nlang_import_gate") / "pkgsrc4";
    std::error_code fsError;
    fs::remove_all(src, fsError);
    fs::create_directories(src / "pv", fsError);
    if (!writeSourceFile(src / "pv.n", kProtectedRootBody) ||
        !writeSourceFile(src / "pv" / "inner.n", kProtectedInnerBody))
    {
        return false;
    }
    return packProjectPackage(src, {src / "pv.n", src / "pv" / "inner.n"},
            "pv", pkgOut);
}

//The string-prefix-trap provider of the same protected surface: package
//net (pkgsrc6/net.n + pkgsrc6/net/inner.n packed as net.npkg). The
//consumer lives in package network — its first segment shares net's
//spelling as a STRING PREFIX while sharing no segment, so only the
//full-segment rule keeps that consumer outside
//(bareProtectedNameOutsidePackageGetsNamedExplanation's trap leg). False
//when the build failed or the package is missing.
bool buildProtectedNetPackage(const std::filesystem::path& pkgOut)
{
    namespace fs = std::filesystem;
    const fs::path src =
        nlang::test::ScratchDir("nlang_import_gate") / "pkgsrc6";
    std::error_code fsError;
    fs::remove_all(src, fsError);
    fs::create_directories(src / "net", fsError);
    if (!writeSourceFile(src / "net.n",
            "public int netTop() { return 1; }\n") ||
        !writeSourceFile(src / "net" / "inner.n",
            "protected int trapFn() {\n    return 17;\n}\n"))
    {
        return false;
    }
    return packProjectPackage(src, {src / "net.n", src / "net" / "inner.n"},
            "net", pkgOut);
}

//Pack one library package with an extra import dir on the search path:
//the consumer split of Task 4 packs its project while the provider
//package whose member tables the candidate arm must read already sits in
//pkgOut. The consumer pack is expected to FAIL (the miss is the arm's
//assertion and the note is its content), so the diagnostics must survive
//the false return — packProjectPackage's bool would throw them away.
struct PackOutcome { bool ok = false; std::vector<std::string> errors; };
PackOutcome packProjectPackageImporting(
    const std::filesystem::path& projectDir,
    const std::vector<std::filesystem::path>& sources,
    const std::string& packageName, const std::filesystem::path& pkgOut)
{
    BuildParams params;
    params.m_bProjectMode = true;
    params.m_sProjectDir = projectDir.string();
    for (const std::filesystem::path& source : sources)
        params.m_SourceFiles.push_back(source.string());
    //Hermetic except for pkgOut: the provider package is the only library
    //the consumer project may consult (same rule as packProjectPackage's
    //empty dirs, relaxed only for the artifact under test).
    params.m_ImportDirs.clear();
    params.m_ImportDirs.push_back(pkgOut.string());
    params.m_sOutputModule = packageName;
    params.m_sOutputDir = pkgOut.string();
    params.m_sTempDir = pkgOut.string();
    params.m_sStdLibDir = STDLIB_DIR;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    bool ok = false;
    try { ok = builder.BuildArtifacts(); }
    catch (const std::exception&) { ok = false; }
    PackOutcome res;
    res.ok = ok && std::filesystem::exists(pkgOut / (packageName + ".npkg"));
    res.errors = logger.errorsText();
    return res;
}

//The same-package consumer package in artifact form: pkgsrc5/pv/peer.n
//and pkgsrc5/pv/peer/deep.n packed as pvmore.npkg. Member paths pv.peer
//and pv.peer.deep make both consumers pv-package members (first segment
//pv) — one direct sibling, one cross-branch grandchild — while their
//qualified miss spellings target pv.PGuard/pv.pmake and
//pv.PShield/pv.pforge (distinct names keep each miss's needles separable
//across the one build). The caller pre-builds buildProtectedMemberPackage
//into the same pkgOut, which is also the consumer's only import dir. The
//pack fails before AND after D-2 (the members live in pv.inner, not at
//the pv root); only the candidate note moves.
PackOutcome buildProtectedConsumerPackage(
    const std::filesystem::path& pkgOut)
{
    namespace fs = std::filesystem;
    const fs::path src =
        nlang::test::ScratchDir("nlang_import_gate") / "pkgsrc5";
    std::error_code fsError;
    fs::remove_all(src, fsError);
    fs::create_directories(src / "pv" / "peer", fsError);
    if (!writeSourceFile(src / "pv" / "peer.n",
            "import pv;\n"
            "int peerType() {\n    pv.PGuard m;\n    return 0;\n}\n"
            "int peerFn() {\n    return pv.pmake();\n}\n") ||
        !writeSourceFile(src / "pv" / "peer" / "deep.n",
            "import pv;\n"
            "int deepType() {\n    pv.PShield m;\n    return 0;\n}\n"
            "int deepFn() {\n    return pv.pforge();\n}\n"))
    {
        PackOutcome res;
        res.errors.push_back("consumer fixture source could not be written");
        return res;
    }
    return packProjectPackageImporting(src,
        {src / "pv" / "peer.n", src / "pv" / "peer" / "deep.n"},
        "pvmore", pkgOut);
}

//In-process project compile of a written file map (project-relative path
//-> body): the D-2 bare-name and source-face arms need real dotted module
//paths, and neither the gate scaffold's fixed project nor the flat e2e
//staging can host a pv.* consumer module — the project root makes every
//unit register with its dotted path (DeriveModulePath), which is exactly
//what the same-package comparison reads. useSearchRoot additionally puts
//the project dir on the import path, so the reverse lookup's disk walk
//sees the same files as loose library sources (the source face of the
//candidate arm; passing the project root is sound because already-
//registered units answer their imports before any disk discovery could
//inline a duplicate).
CompileOutcome compilePackageProject(const std::string& tag,
    const std::vector<std::pair<std::string, const char*>>& files,
    bool useSearchRoot = false)
{
    namespace fs = std::filesystem;
    const auto dir =
        nlang::test::ScratchDir("nlang_module_import_tests") / ("pkg_" + tag);
    const auto outDir = nlang::test::ScratchDir("nlang_module_import_tests");
    std::error_code fsError;
    fs::remove_all(dir, fsError);
    std::vector<std::string> sources;
    for (const auto& file : files)
    {
        const fs::path path = dir / file.first;
        fs::create_directories(path.parent_path(), fsError);
        if (!writeSourceFile(path, file.second))
            return CompileOutcome{};
        sources.push_back(path.string());
    }
    BuildParams params;
    params.m_bProjectMode = true;
    params.m_sProjectDir = dir.string();
    for (const std::string& source : sources)
        params.m_SourceFiles.push_back(source);
    params.m_ImportDirs.clear();
    if (useSearchRoot)
        params.m_ImportDirs.push_back(dir.string());
    params.m_sOutputModule = tag;
    params.m_sOutputDir = outDir.string();
    params.m_sTempDir = outDir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    CompileOutcome outcome;
    //Full artifact build (not BuildUnitImages): these arms assert on the
    //resolved verdict — the bare-name arms must stay green after D-2, and
    //the note arms need the artifact-import candidate face a stub-only
    //pass would skip.
    try { outcome.ok = builder.BuildArtifacts(); }
    catch (const std::exception&) { outcome.ok = false; }
    outcome.errors = logger.errorsText();
    return outcome;
}

//A PROGRAM package whose run-time closure carries tp.sub. Program
//packages have an entry record and are not a compile-time import
//surface: their member table is the executable closure, so dependencies
//may duplicate members of real library packages in the same directory.
//False when the package failed to build or carries no entry record.
bool buildProgramPackageCarryingTpSub(const std::filesystem::path& pkgOut,
    const char* szPackageFile)
{
    namespace fs = std::filesystem;
    const fs::path src =
        nlang::test::ScratchDir("nlang_import_gate") / "program_pkg_src";
    std::error_code fsError;
    fs::remove_all(src, fsError);
    fs::create_directories(src / "tp", fsError);
    if (!writeSourceFile(src / "main.n",
            "int main() { return 0; }\n") ||
        !writeSourceFile(src / "tp" / "sub.n",
            "public int x() { return 99; }\n"))
    {
        return false;
    }
    BuildParams params;
    params.m_bProjectMode = true;
    params.m_sProjectDir = src.string();
    params.m_SourceFiles.push_back((src / "main.n").string());
    params.m_SourceFiles.push_back((src / "tp" / "sub.n").string());
    params.m_ImportDirs.clear();
    params.m_sOutputModule = "carrier";
    params.m_sOutputDir = pkgOut.string();
    params.m_sTempDir = pkgOut.string();
    params.m_sStdLibDir = STDLIB_DIR;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    bool ok = false;
    try { ok = builder.BuildArtifacts(); }
    catch (const std::exception&) { ok = false; }
    const fs::path built = pkgOut / "carrier.npkg";
    if (ok && std::string(szPackageFile) != "carrier.npkg")
        fs::rename(built, pkgOut / szPackageFile, fsError);
    NcuPackageReader reader;
    std::string error;
    return ok && !fsError
        && reader.Open((pkgOut / szPackageFile).string(), &error)
        && reader.EntryRecord() != nullptr;
}

//Damage the first member's image inside the package. The writer packs
//the members sorted by module path (tp first, ahead of tp.core) back
//to back, so the byte before the second image's magic is the last byte
//of the first member: the container stays readable and tp fails its
//checksum. False when the second image was not found.
bool corruptFirstMember(const std::filesystem::path& package)
{
    std::ifstream stream(package, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(stream)),
        std::istreambuf_iterator<char>());
    const std::string magic(NCU_MAGIC, 8);
    const size_t first = bytes.find(magic);
    const size_t second = first == std::string::npos
        ? std::string::npos : bytes.find(magic, first + magic.size());
    if (second == std::string::npos || second == 0)
        return false;
    bytes[second - 1] = static_cast<char>(bytes[second - 1] ^ 0x7F);
    std::ofstream out(package, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

//Two packages whose members name each other in their import records —
//the delivery shape of a mutual dependency built in versions: each
//producer compiled against an acyclic stub source of the other side
//(a source-level mutual pair could never compile — the cycle ban
//rejects it), so no producing build saw a cycle. cyc_pa builds with
//the pb.m stub on its search path, cyc_pb with the pa.m stub; the
//stub sources ship nowhere. False when a stage build failed or a
//package is missing.
bool buildMutualPackages(const std::filesystem::path& pkgOut)
{
    namespace fs = std::filesystem;
    const fs::path root = nlang::test::ScratchDir("nlang_import_gate");
    const fs::path srcsA = root / "cyc_pa";
    const fs::path srcsB = root / "cyc_pb";
    const fs::path stubA = root / "cyc_stub_pa";
    const fs::path stubB = root / "cyc_stub_pb";
    std::error_code fsError;
    for (const fs::path* dir : {&srcsA, &srcsB, &stubA, &stubB})
    {
        fs::remove_all(*dir, fsError);
        fs::create_directories(*dir / "pa", fsError);
        fs::create_directories(*dir / "pb", fsError);
    }
    if (!writeSourceFile(srcsA / "pa.n",
            "public int aroot() { return 1; }\n") ||
        !writeSourceFile(srcsA / "pa" / "m.n",
            "import pb.m;\n"
            "public int a() { return pb.m.b(); }\n") ||
        !writeSourceFile(stubB / "pb" / "m.n",
            "public int b() { return 0; }\n") ||
        !writeSourceFile(srcsB / "pb.n",
            "public int broot() { return 2; }\n") ||
        !writeSourceFile(srcsB / "pb" / "m.n",
            "import pa.m;\n"
            "public int b() { return pa.m.a(); }\n") ||
        !writeSourceFile(stubA / "pa" / "m.n",
            "public int a() { return 0; }\n"))
    {
        return false;
    }
    //One stage build: a project tree plus the other side's stub on the
    //search path (the stub stays a library TU — excluded from codegen,
    //so the package carries only the project's own members).
    const auto buildStage = [&pkgOut](const fs::path& project,
        const std::vector<fs::path>& sources,
        const std::string& outputModule, const fs::path& importDir)
    {
        BuildParams params;
        params.m_bProjectMode = true;
        params.m_sProjectDir = project.string();
        for (const fs::path& source : sources)
            params.m_SourceFiles.push_back(source.string());
        params.m_ImportDirs.clear();
        params.m_ImportDirs.push_back(importDir.string());
        params.m_sOutputModule = outputModule;
        params.m_sOutputDir = pkgOut.string();
        params.m_sTempDir = pkgOut.string();
        params.m_sStdLibDir = STDLIB_DIR;
        MemLogger logger;
        ModuleBuilder builder(params, logger);
        bool ok = false;
        try { ok = builder.BuildArtifacts(); }
        catch (const std::exception&) { ok = false; }
        std::error_code fsError;
        return ok && fs::exists(pkgOut / (outputModule + ".npkg"), fsError);
    };
    return buildStage(srcsA, {srcsA / "pa.n", srcsA / "pa" / "m.n"},
               "pa", stubB)
        && buildStage(srcsB, {srcsB / "pb.n", srcsB / "pb" / "m.n"},
               "pb", stubA);
}

//A package whose one member imports an absent module by record: the
//member compiles against a stub source of "ghost" that ships nowhere,
//so the produced image names ghost in its import records while no
//artifact answers for it (the homeless-mirror shape). False when the
//stage build failed.
bool buildGhostImportPackage(const std::filesystem::path& pkgOut)
{
    namespace fs = std::filesystem;
    const fs::path root = nlang::test::ScratchDir("nlang_import_gate");
    const fs::path srcs = root / "ghosty_src";
    const fs::path stub = root / "ghost_stub";
    std::error_code fsError;
    fs::remove_all(srcs, fsError);
    fs::remove_all(stub, fsError);
    fs::create_directories(srcs, fsError);
    fs::create_directories(stub, fsError);
    if (!writeSourceFile(srcs / "ghosty.n",
            "import ghost;\n"
            "public int g() { return ghost.gstub(); }\n") ||
        !writeSourceFile(stub / "ghost.n",
            "public int gstub() { return 0; }\n"))
    {
        return false;
    }
    BuildParams params;
    params.m_bProjectMode = true;
    params.m_sProjectDir = srcs.string();
    params.m_SourceFiles.push_back((srcs / "ghosty.n").string());
    params.m_ImportDirs.clear();
    params.m_ImportDirs.push_back(stub.string());
    params.m_sOutputModule = "ghosty";
    params.m_sOutputDir = pkgOut.string();
    params.m_sTempDir = pkgOut.string();
    params.m_sStdLibDir = STDLIB_DIR;
    MemLogger logger;
    ModuleBuilder builder(params, logger);
    bool ok = false;
    try { ok = builder.BuildArtifacts(); }
    catch (const std::exception&) { ok = false; }
    std::error_code fsError2;
    return ok && fs::exists(pkgOut / "ghosty.npkg", fsError2);
}

//Shared scaffold of the import-gate tests: a two-stage build. Stage 1
//compiles the external lib(s) into out/; stage 2 compiles the main
//project that reaches them through m_ImportDirs. An infrastructure
//failure (source could not be written, stage 1 failed) returns a
//result with a null builder — callers assert ok before touching it.
//
//Directory layout (<tmp>/nlang_import_gate):
//  libsrc/lib.n           external lib source (int add(int,int))
//  libsrc/lib2.n          twin lib exporting the same name (opt-in)
//  libsrc/rlib.n          rich lib: class/struct/interface surface (opt-in)
//  out/lib.ncu           external lib artifact (stage 1)
//  dist/gate_test_N.npkg this call's project package (stage 2; never on
//                         the import path — see the dist declaration)
//  proj/main.n            main project (content injected)
//  proj/utils/helper.n    cross-directory module
//  proj/utils/sub/deep.n  recursive wildcard target
//  proj/extra.n           root-directory peer (same-dir auto-import)
//  proj/utils.n           root module named "utils" (D11 opt-in)
//  proj/utils2/MyClass.n  module sharing a class name (Task 5 opt-in)
//  pkgout/                third-party package artifacts (opt-in; filled
//                         by preparePackageDir per test)
struct GateResult
{
    bool ok = false;
    std::vector<std::string> errors;
    //Own the inputs: ModuleBuilder/BuildEnvironment hold REFERENCES to
    //the params & logger, so they must outlive the builder — declared
    //before it, destroyed after it.
    std::unique_ptr<BuildParams> params;
    std::unique_ptr<MemLogger> logger;
    std::unique_ptr<ModuleBuilder> builder;
};

//Variants of the gate scaffold: a named struct instead of a bool
//parameter wall, so every new variant lands here with its default
//visible at the declaration.
struct GateProjectOptions
{
    const char* szMainBody;
    bool withTwinLib = false;        //also build libsrc/lib2.n
    bool withRootUtils = false;      //also register root utils.n
    const char* szRootUtilsBody = nullptr;  //explicit utils.n body
    bool helperImportsLib = false;   //helper.n imports the external lib
    const char* szHelperBody = nullptr;   //explicit helper.n body
    const char* szExtraBody = nullptr;    //explicit extra.n body
    bool withUtils2MyClass = false;  //also register utils2/MyClass.n
    bool withCoreHelper = false;     //also register core/helper.n (same stem, other dir)
    const char* szCoreHelperBody = nullptr; //explicit core/helper.n body
    bool withRichLib = false;        //also build libsrc/rlib.n (type surface lib)
    bool withAccessLib = false;      //also build libsrc/xlib.n (0.13.8 Task 4 access-surface lib)
    //v0.13.25 B2: also pack libsrc/tmlib.n into pkgout/tmlib.npkg (the
    //type-member candidate lib in ARTIFACT form — one class per candidate
    //arm, plus the two-layer-gate negatives). The reverse lookup's
    //artifact arm enumerates package member tables, so the fixture must
    //be a package, not a bare .ncu.
    bool withTypeMemberPackage = false;
    //D-29: library packages need a package with a real subtree, which no
    //shipped package has yet — mirror the test stdlib dir and add package k
    //(k.n) with module k/inner.n on top of it.
    bool withLibraryTree = false;
    //Low 2: a third-party SOURCE root on the import path (tplib/tp.n +
    //tplib/tp/sub.n, package tp with submodule tp.sub) that the project
    //imports selectively — the never-inlined submodule is exactly the
    //package no knowability table held before.
    bool withThirdPartySource = false;
    //Package artifacts: pkgout/ joins the import path after out/ and
    //preparePackageDir fills it (a package, a unit file, a damaged
    //member) — the artifact-form counterpart of the source root above.
    //It runs after the per-call cleanup and before stage 2.
    bool withThirdPartyPackage = false;
    std::function<void(const std::filesystem::path& pkgOut)> preparePackageDir;
};

GateResult buildGateProject(const GateProjectOptions& opts)
{
    namespace fs = std::filesystem;
    GateResult failure;
    const fs::path root = nlang::test::ScratchDir("nlang_import_gate");
    const fs::path libSrc = root / "libsrc";
    const fs::path out = root / "out";
    const fs::path proj = root / "proj";
    const fs::path libTree = root / "libtree";
    const fs::path tplib = root / "tplib";
    const fs::path pkgOut = root / "pkgout";
    //Stage 2's output package lands here, NOT in out/: the import dirs
    //below carry out/ (shared, reused across calls of this process), and
    //the artifact lookup consults package MEMBER tables — an earlier
    //call's project package left in out/ would answer for its members
    //(utils, extra) in every later build, turning a not-found test into
    //a silent success. out/ keeps only the stage-1 external .ncu libs.
    const fs::path dist = root / "dist";
    //A mirrored library tree replaces the test stdlib dir everywhere, so
    //the gate under test differs from every other gate test only by the
    //extra subtree package written below.
    const bool useLibraryTree = opts.withLibraryTree
        && !std::string(STDLIB_DIR).empty();
    const std::string stdlibDir =
        useLibraryTree ? libTree.string() : STDLIB_DIR;
    std::error_code fsError;
    //A fresh process starts from a clean root; later calls refresh the
    //per-call subtrees only. The external libs are built once per
    //process and their .ncu artifacts reused from disk.
    static bool firstCall = true;
    if (firstCall)
    {
        fs::remove_all(root, fsError);
        firstCall = false;
    }
    fs::remove_all(proj, fsError);
    fs::remove_all(pkgOut, fsError);
    fs::create_directories(libSrc, fsError);
    fs::create_directories(out, fsError);
    fs::create_directories(dist, fsError);
    fs::create_directories(proj / "utils" / "sub", fsError);
    fs::create_directories(proj / "utils2", fsError);
    fs::create_directories(proj / "core", fsError);
    if (opts.withThirdPartySource)
        fs::create_directories(tplib / "tp", fsError);
    if (opts.withThirdPartyPackage)
    {
        fs::create_directories(pkgOut, fsError);
        if (opts.preparePackageDir)
            opts.preparePackageDir(pkgOut);
    }
    if (useLibraryTree)
    {
        //One mirror per process (the scratch root is wiped on the first
        //call only): copy the library sources and its package artifacts,
        //after which the k.n / k/inner.n writes below add the subtree.
        fs::create_directories(libTree / "k", fsError);
        if (!fs::exists(libTree / "io.n"))
        {
            std::error_code walkError;
            fs::recursive_directory_iterator it(
                STDLIB_DIR, fs::directory_options::skip_permission_denied,
                walkError);
            for (; !walkError && it != fs::recursive_directory_iterator();
                 it.increment(walkError))
            {
                if (!it->is_regular_file(walkError))
                    continue;
                fs::copy_file(it->path(),
                    libTree / fs::relative(it->path(), STDLIB_DIR, walkError),
                    fs::copy_options::overwrite_existing, walkError);
            }
        }
    }
    const auto writeFile = writeSourceFile;
    //Explicit helper body wins (owner-tag tests need a custom one);
    //otherwise the lib-importing variant or the default body.
    const char* szHelper = opts.szHelperBody;
    if (szHelper == nullptr)
        szHelper = opts.helperImportsLib
            ? "import lib;\nint help() { return 3; }\n"
            : "int help() { return 3; }\n";
    const bool written =
        writeFile(libSrc / "lib.n",
            "int add(int a, int b) { return a + b; }\n") &&
        (!opts.withTwinLib ||
            writeFile(libSrc / "lib2.n",
                "int add(int a, int b) { return a + b; }\n")) &&
        writeFile(proj / "utils" / "helper.n", szHelper) &&
        writeFile(proj / "utils" / "sub" / "deep.n",
            "int deep() { return 4; }\n"
            "int deepFn() { return 41; }\n") &&
        writeFile(proj / "extra.n", opts.szExtraBody
            ? opts.szExtraBody : "int extra() { return 9; }\n") &&
        (!opts.withRootUtils ||
            writeFile(proj / "utils.n", opts.szRootUtilsBody
                ? opts.szRootUtilsBody : "int rootUtil() { return 6; }\n")) &&
        (!opts.withUtils2MyClass ||
            writeFile(proj / "utils2" / "MyClass.n",
                "int m() { return 8; }\n")) &&
        (!opts.withCoreHelper ||
            writeFile(proj / "core" / "helper.n", opts.szCoreHelperBody
                ? opts.szCoreHelperBody
                : "int help() { return 5; }\n"
                  "struct Cfg { int c; }\n")) &&
        (!opts.withRichLib ||
            writeFile(libSrc / "rlib.n",
                "class Widget {\n"
                "    private int secret;\n"
                "    public int size;\n"
                "    public Widget(int s) { secret = 7; size = s; }\n"
                "    private Widget() { secret = 0; size = 0; }\n"
                "    public int getSize() { return size; }\n"
                "    public static int count() { return 1; }\n"
                "    public virtual int speak() { return 2; }\n"
                "}\n"
                "struct Point {\n"
                "    int x;\n"
                "    int y;\n"
                "    public Point(int a, int b) { x = a; y = b; }\n"
                "}\n"
                "interface Greeter {\n"
                "    public string greet(string name);\n"
                "}\n")) &&
        (!opts.withAccessLib ||
            writeFile(libSrc / "xlib.n",
                "private int hiddenHelper() { return 1; }\n"
                "protected int familyHelper() { return 2; }\n"
                "public int openHelper() { return 3; }\n"
                "private class Vault { int f() { return 4; } }\n"
                "public class OpenBox { int f() { return 5; } }\n"
                "public int helper() { return 9; }\n")) &&
        //v0.13.25 B2: the type-member candidate library. One class per
        //record arm of SubModulesDeclaringTypeMember's candidate surface
        //(spec D-B), the two-layer-gate negatives, and the never-a-member
        //arms; members are reached through the ARTIFACT arm (the fixture
        //packs into pkgout/tmlib.npkg — the reverse lookup's artifact arm
        //enumerates package member tables, so a bare .ncu is invisible to
        //it) and the SOURCE arm (the tp/ third-party source root, the
        //existing withThirdPartySource fixture, carries Fn for that arm).
        (!opts.withTypeMemberPackage ||
            writeFile(libSrc / "tmlib.n",
                "public class Holder {\n"
                "    public static int total = 1;\n"
                "    public static int bump() { return total; }\n"
                "    private static int hiddenStatic = 2;\n"
                "    public int instanceFn() { return 3; }\n"
                "    public int instanceField = 9;\n"
                "    public Holder() { }\n"
                "}\n"
                "protected class Family {\n"
                "    public static int kin = 10;\n"
                "}\n"
                "private class Sealed {\n"
                "    public static int openMember = 4;\n"
                "}\n"
                "enum Tone {\n"
                "    Low,\n"
                "    High;\n"
                "    public int code() { return 5; }\n"
                "}\n"
                "interface ICalc {\n"
                "    static int twice(int v) { return v * 2; }\n"
                "    static const int base = 6;\n"
                "    int sign(int v);\n"
                "}\n"
                "class Box<T> {\n"
                "    public static int stamp() { return 8; }\n"
                "}\n"
                "struct Dot {\n"
                "    int dx;\n"
                "}\n"
                "public int tmlibTop() { return 7; }\n")) &&
        //The sub-module's function header keeps its brace on the declaration
        //line: the reverse lookup behind the sub-module note reads the
        //declaration index, and that index sees a function only where the
        //header line ends at ';' or '{' (SymbolIndex's kDecl) — a one-line
        //body and an allman brace are both invisible to it. The library
        //sources follow the same rule for the same reason (stdlib/io.n:51-58).
        (!useLibraryTree ||
            (writeFile(libTree / "k.n",
                "int top() { return 1; }\n") &&
             writeFile(libTree / "k" / "inner.n",
                "int deepTwo() {\n    return 2;\n}\n"
                "private int deepHidden() {\n    return 3;\n}\n"))) &&
        (!opts.withThirdPartySource ||
            (writeFile(tplib / "tp.n",
                //A type in the ROOT unit file itself: the source arm's
                //root-file probe (the ledgered package-root ruling's
                //source half) answers from here — SubtreeUnitModulePaths
                //walks sub-directories only, so deleting that probe
                //reddens this leg.
                "public class Root {\n"
                "    public static int flag = 21;\n"
                "}\n"
                //v0.13.25 B3: the root half of the Relay fixture — the
                //chain `tp.Relay.off` must ADMIT Relay from the root (a
                //member miss, never a type miss) while `off` lives only
                //in the sub-module's Relay.
                "public class Relay {\n"
                "    public static int on = 1;\n"
                "}\n"
                "int top() { return 11; }\n") &&
             writeFile(tplib / "tp" / "sub.n",
                //Multi-line class body: the source arm's member scan
                //harvests type members only from a braced body's direct
                //level, so the one-line shape would be a conservative
                //miss there (the artifact arm still answers it).
                "public class Fn {\n"
                "    public static int f() { return 42; }\n"
                "}\n"
                //v0.13.25 B3: the note-emission pair's fixture — Relay
                //exists in the root AND the sub-module with disjoint
                //statics, so `tp.Relay.off` misses on the root type while
                //the sub-module's Relay declares it (the candidate the
                //note must name; the once-count leg lives in
                //typeMemberNoteEmittedOnce).
                "public class Relay {\n"
                "    public static int off = 2;\n"
                "}\n"))) &&
        writeFile(proj / "main.n", opts.szMainBody);
    if (!written)
    {
        failure.errors.push_back(
            "gate scaffold: temp source could not be written");
        return failure;
    }
    if (opts.withTypeMemberPackage)
    {
        //Packs the tmlib source just written under libsrc/ into the
        //package dir under the name the member table enumerates.
        fs::create_directories(pkgOut, fsError);
        if (!packProjectPackage(libSrc, {libSrc / "tmlib.n"}, "tmlib",
                pkgOut))
        {
            failure.errors.push_back(
                "gate scaffold: tmlib package could not be built");
            return failure;
        }
    }

    //Stage 1: compile the external .ncu(s) into out/ (skip the ones an
    //earlier call of this process already produced).
    const char* libNames[] = {"lib", "lib2", "rlib", "xlib", "tmlib"};
    int libCount = opts.withTwinLib ? 2 : 1;
    if (opts.withRichLib)
        libNames[libCount++] = "rlib";
    if (opts.withAccessLib)
        libNames[libCount++] = "xlib";
    if (opts.withTypeMemberPackage)
        libNames[libCount++] = "tmlib";
    for (int i = 0; i < libCount; ++i)
    {
        if (fs::exists(out / (std::string(libNames[i]) + ".ncu")))
            continue;
        failure.errors = compileUnit(
            libSrc / (std::string(libNames[i]) + ".n"), libNames[i],
            out, stdlibDir);
        if (!failure.errors.empty())
            return failure;
    }

    //Stage 2: compile the main project with out/ importable. The
    //output module name carries a per-call counter (its package never
    //collides with an earlier call's in dist/), and the package itself
    //goes to dist/, which no import dir lists (see the dist declaration).
    //Project mode: the multi-source build packs one member per unit into
    //dist/<gate_test_N>.npkg (single-file mode would refuse a multi-unit
    //image); runGateProject links that package at load time.
    static uint32_t gateRunCount = 0;
    GateResult res;
    res.params = std::make_unique<BuildParams>();
    res.params->m_bProjectMode = true;
    res.params->m_sProjectDir = proj.string();
    for (const char* szRel : {"main.n", "utils/helper.n",
            "utils/sub/deep.n", "extra.n"})
        res.params->m_SourceFiles.push_back((proj / szRel).string());
    //Appended last so module 0 (main) and the TU order of every other
    //test stay unchanged; utils.n is registered after extra.n.
    if (opts.withRootUtils)
        res.params->m_SourceFiles.push_back((proj / "utils.n").string());
    if (opts.withUtils2MyClass)
        res.params->m_SourceFiles.push_back(
            (proj / "utils2" / "MyClass.n").string());
    if (opts.withCoreHelper)
        res.params->m_SourceFiles.push_back(
            (proj / "core" / "helper.n").string());
    //Same hermeticity rule as stage 1 (see above): out/ is the only
    //library dir, never the process CWD.
    res.params->m_ImportDirs.clear();
    res.params->m_ImportDirs.push_back(out.string());
    //The third-party source root joins AFTER out/: its .n sources are the
    //library under test, and out/ holds no same-named artifact.
    if (opts.withThirdPartySource)
        res.params->m_ImportDirs.push_back(tplib.string());
    //The package dir is last: the artifacts under test are found only
    //when no source and no unit file of the name precedes them.
    if (opts.withThirdPartyPackage || opts.withTypeMemberPackage)
        res.params->m_ImportDirs.push_back(pkgOut.string());
    res.params->m_sOutputModule =
        "gate_test_" + std::to_string(++gateRunCount);
    res.params->m_sOutputDir = dist.string();
    res.params->m_sTempDir = dist.string();
    res.params->m_sStdLibDir = stdlibDir;
    res.logger = std::make_unique<MemLogger>();
    res.builder = std::make_unique<ModuleBuilder>(*res.params, *res.logger);
    try { res.ok = res.builder->BuildArtifacts(); }
    catch (const std::exception& e)
    {
        res.ok = false;
        //Codegen internal errors throw (same boundary as ncc main);
        //surface the text or a failing test reports "<none>".
        res.errors.push_back(e.what());
    }
    res.errors = res.logger->errorsText();
    return res;
}

//Outcome of one executed gate project: everything GateResult carries
//plus the main() return value of the loaded module.
struct GateRunResult
{
    bool ok = false;
    std::vector<std::string> errors;
    int exitValue = -1;
    //Text of the exception VmExecutor::Execute rethrew (NLang-level
    //throw or VM error); empty on a clean run.
    std::string runtimeError;
};

//Join collected diagnostics for a failure message (an empty vector
//means the build reported nothing).
std::string joinErrors(const std::vector<std::string>& errors)
{
    std::string joined;
    for (const auto& error : errors)
    {
        if (!joined.empty())
            joined += " | ";
        joined += error;
    }
    return joined.empty() ? "<none>" : joined;
}

//Failure message for an executed gate test: everything the run captured
//(compile diagnostics and the runtime exception text).
std::string runFailureText(const GateRunResult& run, const char* szWhat)
{
    return std::string(szWhat) + "; errors: " + joinErrors(run.errors)
        + "; runtimeError: " + run.runtimeError;
}

//Render a module-path vector for a comparison failure message.
std::string joinStringList(const std::vector<std::string>& names)
{
    std::string joined;
    for (const auto& name : names)
    {
        if (!joined.empty())
            joined += ", ";
        joined += name;
    }
    return joined.empty() ? "<empty>" : joined;
}

//buildGateProject + resolve the produced .npkg's closure and run its
//main(): the review demanded executed (not compile-only) coverage for
//the qualified paths, because the C1 bug compiled cleanly and only
//crashed at runtime. The load-time path mirrors nvm — NcuLoader over
//the output dir, the stdlib package and the opt-in extra dirs (all of
//the build's import dirs, in order), NcuLinker merges the images.
//VmExecutor::Execute throws on runtime errors, so the call is wrapped
//and the message surfaced instead of aborting the test binary.
GateRunResult runGateProject(const GateProjectOptions& opts)
{
    GateRunResult run;
    GateResult res = buildGateProject(opts);
    if (res.builder == nullptr || !res.ok)
    {
        run.errors = res.errors;
        return run;
    }
    const std::filesystem::path pkg =
        std::filesystem::path(res.params->m_sOutputDir)
        / (res.params->m_sOutputModule + ".npkg");
    try
    {
        NcuLoader::Options loaderOpts;
        loaderOpts.searchDirs.assign(res.params->m_ImportDirs.begin(),
            res.params->m_ImportDirs.end());
        loaderOpts.searchDirs.push_back(res.params->m_sStdLibDir);
        NcuLoader::Result loaded =
            NcuLoader::LoadClosure(pkg.string(), loaderOpts);
        CompiledModule mod = NcuLinker::Link(std::move(loaded.units),
                                             loaded.entryKey);
        VmExecutor executor;
        run.exitValue = executor.Execute(mod);
        run.ok = true;
    }
    catch (const std::exception& e)
    {
        run.runtimeError = e.what();
    }
    return run;
}

} //namespace

class TestModuleImport : public QObject
{
    Q_OBJECT
private slots:
    //Runtime tables (IdString etc.) must exist before any Build().
    void initTestCase() {
        Runtime::StaticInit();
        TypeCastInfo::StaticInit();   //cast table (0.7.5: no longer inside Runtime::StaticInit)
    }

    //nproj layout: root/main.n, root/utils/helper.n,
    //root/utils/sub/deep.n -> module paths main / utils.helper /
    //utils.sub.deep, directory strings "" / "utils" / "utils.sub".
    void projectModulePaths()
    {
        auto dir = nlang::test::ScratchDir("nlang_proj_paths");
        std::filesystem::create_directories(dir / "utils" / "sub");
        auto write = [&dir](const char* szRel, const char* szBody)
        {
            std::ofstream stream(dir / szRel, std::ios::binary);
            QVERIFY2(bool(stream), "temp source could not be written");
            stream << szBody;
        };
        write("main.n", "int main() { return 0; }\n");
        write("utils/helper.n", "int help() { return 1; }\n");
        write("utils/sub/deep.n", "int deep() { return 2; }\n");

        const auto outcome = compile("proj_paths_test",
            {(dir / "main.n").string(),
             (dir / "utils/helper.n").string(),
             (dir / "utils/sub/deep.n").string()},
            dir.string());
        QVERIFY2(outcome.ok,
            "three-file project layout must build clean");

        QCOMPARE(outcome.modulePaths[0], std::string("main"));
        QCOMPARE(outcome.modulePaths[1], std::string("utils.helper"));
        QCOMPARE(outcome.modulePaths[2], std::string("utils.sub.deep"));
        QCOMPARE(outcome.directories[0], std::string(""));
        QCOMPARE(outcome.directories[1], std::string("utils"));
        QCOMPARE(outcome.directories[2], std::string("utils.sub"));
    }

    //Single-file mode has no project root: the module path degenerates
    //to the file stem.
    void singleFileModeUsesStem()
    {
        auto path = writeTempSource("solo.n",
            "int main() { return 0; }\n");
        QVERIFY2(!path.empty(), "temp source could not be written");
        const auto outcome = compile("solo_test", {path}, std::string());
        QVERIFY2(outcome.ok, "single-file build must succeed");
        QCOMPARE(outcome.modulePaths[0], std::string("solo"));
    }

    //Two units resolving to the same dotted package in one build are a
    //compile error naming the source paths — the reserved-name table's
    //replacement. A project directory named `io` is legal now; what is
    //still illegal is ONE package name coming from TWO units.
    void duplicatePackagePathRejected()
    {
        auto dir = nlang::test::ScratchDir("nlang_proj_dup_pkg");
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "main.n", std::ios::binary)
            << "int main() { return 0; }\n";
        std::ofstream(dir / "helper.n", std::ios::binary)
            << "int f() { return 1; }\n";
        //The same file listed twice registers package "helper" twice.
        const auto outcome = compile("dup_pkg_test",
            {(dir / "main.n").string(), (dir / "helper.n").string(),
             (dir / "helper.n").string()},
            dir.string());
        QVERIFY2(!outcome.ok, "duplicate package path must fail the build");
        QVERIFY2(containsError(outcome.errors,
            "Duplicate package 'helper'"),
            "duplicate package must get the collision diagnostic");
    }

    //The shared helper keeps the single-file contract: an empty project
    //dir yields the stem-only module path.
    void compileHelperKeepsStemContract()
    {
        auto path = writeTempSource("helper_solo.n",
            "int main() { return 0; }\n");
        QVERIFY2(!path.empty(), "temp source could not be written");
        const auto outcome = compile("helper_solo_test", {path},
            std::string());
        QVERIFY2(outcome.ok, "helper compile must build clean");
        QCOMPARE(outcome.modulePaths[0], std::string("helper_solo"));
        QVERIFY2(!containsError(outcome.errors, "syntax error"),
            "helper compile must stay syntax clean");
    }

    //One gate per TU (main.n = module 0): builtin / project / external
    //imports each land in the gate; an unimported project module stays
    //out.
    void importGateBuiltinAndProjectAndExternal()
    {
        auto res = buildGateProject({
            "import io;\n"
            "import utils.helper;\n"
            "import lib;\n"
            "int main() { return 0; }\n"});
        QVERIFY2(res.ok, "gated project with valid imports must build");
        const ModuleRegistry& reg = res.builder->Registry();
        //Unified mechanism: stdlib io is inlined from stdlib/io.n and opens
        //the same exact gate a project or third-party module does; it is no
        //longer routed through a special "builtin" gate.
        QVERIFY(reg.IsModuleImported(0, "io"));
        QVERIFY(reg.IsModuleImported(0, "utils.helper"));
        QVERIFY(reg.IsModuleImported(0, "lib"));
        QVERIFY(!reg.IsModuleImported(0, "utils.sub.deep"));
    }

    //Gates are per TU: helper.n imports the external lib, main.n does
    //not — 'lib' must be inside helper's gate only. helperIdx comes
    //from the registry path table (never a hardcoded position), which
    //also pins the gateModuleIndex <-> TU order alignment that
    //LoadImports' two same-order loops rely on constructively.
    void perTUGateIsolation()
    {
        GateProjectOptions opts;
        opts.szMainBody = "int main() { return 0; }\n";
        opts.helperImportsLib = true;
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok, "helper-only external import must build");
        const ModuleRegistry& reg = res.builder->Registry();
        const uint32_t helperIdx = moduleIndexOfPath(reg, "utils.helper");
        QVERIFY(helperIdx != ModuleRegistry::NO_OWNER);
        QVERIFY(reg.IsModuleImported(helperIdx, "lib"));
        QVERIFY(!reg.IsModuleImported(0, "lib"));
    }

    //D5: the wildcard is a recursive prefix match — nested
    //subdirectory modules are inside the gate too.
    void wildcardIsRecursivePrefix()
    {
        auto res = buildGateProject({
            "import utils.*;\n"
            "int main() { return 0; }\n"});
        QVERIFY2(res.ok, "wildcard-only project must build");
        const ModuleRegistry& reg = res.builder->Registry();
        QVERIFY(reg.IsModuleImported(0, "utils.helper"));
        QVERIFY(reg.IsModuleImported(0, "utils.sub.deep"));
    }

    //D-29 rule 2 (replaces D10's builtinWildcardRejected): a wildcard on a
    //library package is legal — the package joins the gate like any other
    //module path does. Both halves are pinned: the build succeeds, and the
    //removed sentence is no longer produced.
    void libraryWildcardUnionsFlatPackage()
    {
        auto res = buildGateProject({
            "import io.*;\n"
            "int main() { return 0; }\n"});
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(res.ok, ("flat library package wildcard must build; errors: "
            + joinErrors(res.errors)).c_str());
        const ModuleRegistry& reg = res.builder->Registry();
        QVERIFY(reg.IsModuleImported(0, "io"));
        QVERIFY2(!containsError(res.errors,
            "Wildcard import cannot target library package 'io'."),
            "the removed diagnostic must not be produced any more");
    }

    //D10 (wording per D-29 rule 3, ruling 45): a wildcard matching no
    //compiled-in module path is almost certainly a typo — external .ncu
    //names are single-segment (§3.3) and never count as matches, and the
    //advice now names both sources a module path can come from (project
    //Sources list, library search path), the same tail the unimported
    //module path diagnostic uses.
    void wildcardZeroMatchRejected()
    {
        auto res = buildGateProject({
            "import nosuch.*;\n"
            "int main() { return 0; }\n"});
        QVERIFY2(!res.ok, "zero-match wildcard must fail the build");
        QVERIFY2(containsError(res.errors,
            "No modules matched import 'nosuch.*'. Check the project "
            "Sources list or -I import path."),
            "zero-match wildcard must get the dedicated diagnostic");
    }

    //The D11 union's exact face reaches an external .ncu name too:
    //'lib' exists only as an external module, and a wildcard over the
    //base name imports that member exactly, as a compiled-in package
    //root would be imported (D7.2: the two shapes agree — the retired
    //pre-package rule had this wildcard fail with a zero-match error).
    //'lib' has no subtree, so the prefix face adds nothing here.
    void wildcardMatchesExternalExactMember()
    {
        auto res = buildGateProject({
            "import lib.*;\n"
            "int main() { return add(2, 3); }\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(res.ok, "the union's exact face must import the external "
            "module (the zero-match rule was pre-package and is retired)");
        const ModuleRegistry& reg = res.builder->Registry();
        QVERIFY2(reg.IsModuleImported(0, "lib"),
            "the external module must be imported through the wildcard");
        QVERIFY2(!reg.IsModuleImported(0, "lib.something"),
            "a single external member has no subtree for the prefix face");
    }

    //D11: 'import utils.*;' is a union — the exact module "utils"
    //(root utils.n) AND the recursive "utils." prefix both join the
    //gate. The prefix side is the discriminating assertion: before D11
    //the exact hit silently degraded the wildcard to exact-only. The
    //exact side is additionally (and unavoidably) covered by D7 here,
    //since main.n and utils.n share the root directory.
    void wildcardIncludesExactModule()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import utils.*;\n"
            "int main() { return 0; }\n";
        opts.withRootUtils = true;
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok, "wildcard over exact module + tree must build");
        const ModuleRegistry& reg = res.builder->Registry();
        QVERIFY(reg.IsModuleImported(0, "utils"));
        QVERIFY(reg.IsModuleImported(0, "utils.helper"));
        QVERIFY(reg.IsModuleImported(0, "utils.sub.deep"));
    }

    //=== D-29: qualified names and library-package wildcards ===
    //One rule replaces three project/library splits: dispatch the longest
    //known module path first and the type second, at any depth, with every
    //member kind treated alike. Legs whose correctness is only visible once
    //the machine actually runs go through runGateProject (compile + link +
    //execute), because the C1 bug compiled cleanly and only crashed later.

    //Rule 2 on a library package that owns a real subtree: `import k.*;`
    //opens the package itself AND every module under it — the shape the
    //multi-module web package (Task 8) is built on.
    void libraryWildcardUnionsSubtree()
    {
        GateProjectOptions opts;
        opts.withLibraryTree = true;
        opts.szMainBody =
            "import k.*;\n"
            "int main() { return 0; }\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(res.ok, ("subtree library wildcard must build; errors: "
            + joinErrors(res.errors)).c_str());
        const ModuleRegistry& reg = res.builder->Registry();
        QVERIFY(reg.IsModuleImported(0, "k"));
        QVERIFY(reg.IsModuleImported(0, "k.inner"));
    }

    //=== A qualified member miss names the missing sub-module import ===
    //The multi-module package shape makes "package prefix resolved, member
    //not found" the common miss: the member still exists, the consumer file
    //is one import short. The advice line is user-visible copy, so every
    //case below pins it whole and in place — a substring assert would let
    //the wording, the semicolon or the quote shape drift unnoticed.

    //Source face: the member lives in the library source k/inner.n, which
    //the compiler can read without any artifact.
    void qualifiedFuncMissInSubmoduleNamesImport()
    {
        GateProjectOptions opts;
        opts.withLibraryTree = true;
        opts.szMainBody =
            "import k;\n"
            "int main()\n"
            "{\n"
            "    return k.deepTwo();\n"
            "}\n";
        const GateResult res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "an unimported sub-module member must fail");
        QVERIFY2(noteFollowsVerbatim(res.errors,
            "The function \"deepTwo\" does not exist or is not accessible.",
            "(note: \"deepTwo\" is provided by module 'k.inner'; write "
            "'k.inner.deepTwo' and add 'import k.inner;' "
            "(or 'import k.*');)"),
            ("the miss must be followed by the import that admits it; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //Artifact face: the consumer reaches tp through a member table only,
    //so the class name has to be read out of tp.helper's own type table —
    //the shape an installed third-party package gives.
    void qualifiedTypeMissInSubmoduleNamesImport()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp;\n"
            "int main()\n"
            "{\n"
            "    tp.Fn f = tp.Fn.f();\n"
            "    return 0;\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk,
            "the third-party package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "an unimported sub-module class must fail");
        QVERIFY2(noteFollowsVerbatim(res.errors,
            "Type 'Fn' is not a member of package 'tp'.",
            "(note: \"Fn\" is provided by module 'tp.helper'; write "
            "'tp.helper.Fn' and add 'import tp.helper;' "
            "(or 'import tp.*');)"),
            ("the miss must be followed by the import that admits it; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //Reverse case: the advice may not generalize. A member no sub-module
    //declares keeps the bare miss wording and gains no advice line. One
    //case per face: QTest stops at the first failing check, so a single
    //two-face body would lose the surviving face's signal exactly when the
    //other face regresses.
    void qualifiedFuncMissWithNoSubmoduleHitKeepsOriginal()
    {
        GateProjectOptions opts;
        opts.withLibraryTree = true;
        opts.szMainBody =
            "import k;\n"
            "int main()\n"
            "{\n"
            "    return k.nope();\n"
            "}\n";
        const GateResult res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "an unknown qualified function must fail");
        QVERIFY2(containsError(res.errors,
            "The function \"nope\" does not exist or is not accessible."),
            ("the function-miss wording must stay verbatim; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "provided by module"),
            ("a zero-hit function miss must gain no advice; errors: "
             + joinErrors(res.errors)).c_str());
    }

    void qualifiedTypeMissWithNoSubmoduleHitKeepsOriginal()
    {
        GateProjectOptions opts;
        opts.withLibraryTree = true;
        opts.szMainBody =
            "import k;\n"
            "int main()\n"
            "{\n"
            "    k.Nope n;\n"
            "    return 0;\n"
            "}\n";
        const GateResult res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "an unknown qualified type must fail");
        QVERIFY2(containsError(res.errors,
            "Type 'Nope' is not a member of package 'k'."),
            ("the type-miss wording must stay verbatim; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "provided by module"),
            ("a zero-hit type miss must gain no advice; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //Two sub-modules declaring the same member name: the advice cannot
    //name one import, so it enumerates. The candidate order is the module
    //path's lexicographic order — pinned verbatim here so it may not
    //follow the module table's insertion order instead (which would make
    //this case depend on which package happened to be opened first).
    void qualifiedMissInTwoSubmodulesEnumerates()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import d;\n"
            "int main()\n"
            "{\n"
            "    d.Widget w;\n"
            "    return 0;\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk && buildSplitTwoSubPackage(pkgOut);
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk,
            "the two-sub-module package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "an ambiguous unimported member must fail");
        QVERIFY2(noteFollowsVerbatim(res.errors,
            "Type 'Widget' is not a member of package 'd'.",
            "(note: \"Widget\" is provided by modules 'd.one', 'd.two'; "
            "write '<module>.Widget' and add 'import <module>;' "
            "(or 'import d.*');)"),
            ("the miss must be followed by both candidate imports; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //The same ambiguity on the function face — the miss a user of the
    //split stdlib actually hits when a moved free function is still
    //written with the old package prefix.
    void qualifiedFuncMissInTwoSubmodulesEnumerates()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import d;\n"
            "int main()\n"
            "{\n"
            "    return d.make();\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk && buildSplitTwoSubPackage(pkgOut);
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk,
            "the two-sub-module package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "an ambiguous unimported member must fail");
        QVERIFY2(noteFollowsVerbatim(res.errors,
            "The function \"make\" does not exist or is not accessible.",
            "(note: \"make\" is provided by modules 'd.one', 'd.two'; "
            "write '<module>.make' and add 'import <module>;' "
            "(or 'import d.*');)"),
            ("the miss must be followed by both candidate imports; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //The advice's import clause tracks the import gate: a candidate this TU
    //can already reach needs no import line, so only the unimported
    //candidates are listed with one. Here d.one is imported and d.two is
    //not, so the note names d.two alone — the reachable candidate must not
    //show up asking for an import the file already has.
    void qualifiedMissWithOneSubmoduleImportedNamesTheOther()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import d;\n"
            "import d.one;\n"
            "int main()\n"
            "{\n"
            "    return d.make();\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk && buildSplitTwoSubPackage(pkgOut);
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk,
            "the two-sub-module package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("the package prefix never reaches a sub-module "
             "member, even beside an import of the other one; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(res.errors,
            "The function \"make\" does not exist or is not accessible.",
            "(note: \"make\" is provided by module 'd.two'; write "
            "'d.two.make' and add 'import d.two;' (or 'import d.*');)"),
            ("only the unimported candidate may be advised with an import; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //The consumer who already followed the advice is the one the note must
    //still answer: with the sub-module imported the package prefix keeps
    //resolving to the root module's own members, so the miss stays — and the
    //only thing left to say is the qualified spelling. The import clause
    //would repeat the line the file already has, so it drops out.
    //Both import spellings admit the sub-module — the module named exactly
    //and the package wildcard (spec D-29 rule 2) — and neither folds its
    //member names into the `k.` prefix, so both arms report the same note.
    //The wildcard arm is what pins the wildcard half of the admission filter:
    //an admitted candidate loses the import clause whichever spelling
    //admitted it, not only the one that matches the module path verbatim.
    void qualifiedFuncMissWithSubmoduleImportedNamesSpellingOnly()
    {
        static const char* const imports[] = {
            "import k.inner;",   // named exactly
            "import k.*;",       // admitted through the package wildcard
        };
        std::string unanswered;
        std::string lastErrors;
        for (const char* szImport : imports)
        {
            const std::string body =
                std::string("import k;\n") + szImport + "\n"
                "int main()\n"
                "{\n"
                "    return k.deepTwo();\n"
                "}\n";
            GateProjectOptions opts;
            opts.withLibraryTree = true;
            opts.szMainBody = body.c_str();
            const GateResult res = buildGateProject(opts);
            QVERIFY2(res.builder != nullptr,
                ("gate scaffold failed before the gate stage; errors: "
                 + joinErrors(res.errors)).c_str());
            QVERIFY2(!res.ok, ("importing the sub-module must not make the "
                 "package-prefix spelling resolve; errors: "
                 + joinErrors(res.errors)).c_str());
            if (!noteFollowsVerbatim(res.errors,
                "The function \"deepTwo\" does not exist or is not "
                "accessible.",
                "(note: \"deepTwo\" is provided by module 'k.inner'; write "
                "'k.inner.deepTwo';)"))
            {
                unanswered += std::string(szImport) + " ";
                lastErrors = joinErrors(res.errors);
            }
        }
        QVERIFY2(unanswered.empty(),
            ("an already-admitted candidate must still be named with its "
             "qualified spelling and no import clause; unanswered: "
             + unanswered + "; errors: " + lastErrors).c_str());
    }

    //With every candidate already imported there is no import left to
    //advise, and the miss is still there (the package prefix stays the root
    //module's own member list). What the consumer is missing is the
    //qualified spelling, so the note says exactly that and nothing about
    //imports — a bare silent miss here is what sends the reader to the
    //compiler source.
    void qualifiedMissWithAllSubmodulesImportedNamesSpellingOnly()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import d;\n"
            "import d.one;\n"
            "import d.two;\n"
            "int main()\n"
            "{\n"
            "    d.Widget w;\n"
            "    return 0;\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk && buildSplitTwoSubPackage(pkgOut);
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk,
            "the two-sub-module package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("importing the sub-modules must not make the "
             "package-prefix spelling resolve; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(res.errors,
            "Type 'Widget' is not a member of package 'd'.",
            "(note: \"Widget\" is provided by modules 'd.one', 'd.two'; "
            "write '<module>.Widget';)"),
            ("an all-imported miss still names the qualified spelling; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //=== The advice may not name a member the consumer cannot reach ===
    //The note's whole promise is "write this spelling, add this import, and
    //the name resolves". A sub-module's private member breaks that promise
    //twice over: the package prefix never reaches a sub-module member, and
    //even with 'import pv.inner;' already in the file the qualified spelling
    //stays the same miss, because a foreign module sees a namespace-level
    //member only when it was declared public
    //(ModuleRegistry::ForeignNamespaceAccessDenied; a package is foreign to
    //its consumer, and there is no same-package protected rule to relax it).
    //A note that cannot land sends the reader back to the compiler source, so
    //the reverse lookup reports only candidates the consumer could use.

    //Artifact face, one kind per table: pv.inner's private class, struct and
    //enum. Every kind needs its own compile because each table is a separate
    //lookup, and every kind is reported even after one fails — the set of
    //still-advised kinds is what distinguishes the filter from a table the
    //lookup never reads at all (the public siblings below pin that each of
    //these tables does answer). The local-declaration position is the
    //plainest place a type name has to resolve, and the one every
    //artifact-face type pin above already uses.
    //The interface table stays out of both loops: a sub-module interface never
    //reaches the miss diagnostic in the first place, because the consumer
    //rebuilds the producer's foreign-interface placeholder rows as own stubs
    //(packageQualifiedSubModuleInterfaceBindsLeakilyToday pins that gap, and
    //the roadmap ledger entry on class/enum-qualified member-miss candidates
    //adds the interface import count the wire
    //still lacks). Probing an interface here would assert the note's absence
    //for a reason that has nothing to do with reachability.
    void qualifiedPrivateTypeMissInSubmoduleStaysSilent()
    {
        struct TypeProbe { const char* szName; const char* szSpelling; };
        static const TypeProbe probes[] = {
            {"Secret", "pv.Secret"},   // class table
            {"Shape", "pv.Shape"},     // struct table
            {"Mode", "pv.Mode"},       // enum table
        };
        std::string advised;
        for (const TypeProbe& probe : probes)
        {
            bool fixtureOk = true;
            GateProjectOptions opts;
            const std::string body =
                std::string("import pv;\n"
                    "int main()\n"
                    "{\n    ") + probe.szSpelling + " m;\n"
                    "    return 0;\n"
                    "}\n";
            opts.szMainBody = body.c_str();
            opts.withThirdPartyPackage = true;
            opts.preparePackageDir =
                [&fixtureOk](const std::filesystem::path& pkgOut)
                {
                    fixtureOk = fixtureOk && buildPrivateMemberPackage(pkgOut);
                };
            const GateResult res = buildGateProject(opts);
            QVERIFY2(fixtureOk,
                "the private-member package fixture could not be built");
            QVERIFY2(res.builder != nullptr,
                ("gate scaffold failed before the gate stage; errors: "
                 + joinErrors(res.errors)).c_str());
            QVERIFY2(!res.ok, ("an unimported private sub-module type must "
                 "fail; errors: " + joinErrors(res.errors)).c_str());
            if (containsError(res.errors, "provided by module"))
                advised += std::string(probe.szName) + " ";
        }
        QVERIFY2(advised.empty(),
            ("a private member is the one import cannot fix, so it must not "
             "be advised; still advised: " + advised).c_str());
    }

    //The same three tables with pv.inner's public sibling in the same position:
    //the reachability filter drops the unusable candidate and nothing else, so
    //each table still answers with its advice line.
    void qualifiedPublicTypeMissInSubmoduleStillAdvised()
    {
        struct TypeProbe { const char* szName; const char* szSpelling; };
        static const TypeProbe probes[] = {
            {"Visible", "pv.Visible"},   // class table
            {"Figure", "pv.Figure"},     // struct table
            {"Kind", "pv.Kind"},         // enum table
        };
        std::string unanswered;
        std::string lastErrors;
        for (const TypeProbe& probe : probes)
        {
            bool fixtureOk = true;
            GateProjectOptions opts;
            const std::string body =
                std::string("import pv;\n"
                    "int main()\n"
                    "{\n    ") + probe.szSpelling + " m;\n"
                    "    return 0;\n"
                    "}\n";
            opts.szMainBody = body.c_str();
            opts.withThirdPartyPackage = true;
            opts.preparePackageDir =
                [&fixtureOk](const std::filesystem::path& pkgOut)
                {
                    fixtureOk = fixtureOk && buildPrivateMemberPackage(pkgOut);
                };
            const GateResult res = buildGateProject(opts);
            QVERIFY2(fixtureOk,
                "the private-member package fixture could not be built");
            QVERIFY2(res.builder != nullptr,
                ("gate scaffold failed before the gate stage; errors: "
                 + joinErrors(res.errors)).c_str());
            QVERIFY2(!res.ok, ("an unimported public sub-module type must "
                 "still fail; errors: " + joinErrors(res.errors)).c_str());
            const std::string miss =
                std::string("Type '") + probe.szName +
                "' is not a member of package 'pv'.";
            const std::string note =
                std::string("(note: \"") + probe.szName +
                "\" is provided by module 'pv.inner'; write 'pv.inner." +
                probe.szName + "' and add 'import pv.inner;' "
                "(or 'import pv.*');)";
            if (!noteFollowsVerbatim(res.errors, miss.c_str(), note.c_str()))
            {
                unanswered += std::string(probe.szName) + " ";
                lastErrors = joinErrors(res.errors);
            }
        }
        QVERIFY2(unanswered.empty(),
            ("every table must still advise its public member; unanswered: "
             + unanswered + "; errors: " + lastErrors).c_str());
    }

    //The interface table's own gap, pinned so its future fix cannot land
    //silently: a sub-module interface name binds through the package prefix
    //whether it is public or private. The producer's image pushes contentless
    //placeholder rows for the interfaces of every foreign unit in its tree
    //(VmBackend::RegisterForeignInterfacePlaceholders), and the interface
    //table is the one member table whose import count never reaches the wire
    //(CompiledModule has functionImports/structImports/classImports/
    //enumImports and no interface counterpart), so the consumer's stub rebuild
    //has no own-range cut to apply and registers those rows as if the
    //importing unit owned them. The bound stub carries no members, which is
    //why a later member access on such a variable reports a missing member
    //rather than an unreachable type. The roadmap entry that puts the
    //interface import count on the wire flips this pin to the
    //miss-plus-advice shape of the two loops above.
    void packageQualifiedSubModuleInterfaceBindsLeakilyToday()
    {
        static const char* const spellings[] = {
            "pv.Sayable",     // declared public in pv.inner
            "pv.Speakable",   // declared private in pv.inner
        };
        std::string reported;
        for (const char* szSpelling : spellings)
        {
            bool fixtureOk = true;
            GateProjectOptions opts;
            const std::string body =
                std::string("import pv;\n"
                    "int main()\n"
                    "{\n    ") + szSpelling + " m;\n"
                    "    return 0;\n"
                    "}\n";
            opts.szMainBody = body.c_str();
            opts.withThirdPartyPackage = true;
            opts.preparePackageDir =
                [&fixtureOk](const std::filesystem::path& pkgOut)
                {
                    fixtureOk = fixtureOk && buildPrivateMemberPackage(pkgOut);
                };
            const GateResult res = buildGateProject(opts);
            QVERIFY2(fixtureOk,
                "the private-member package fixture could not be built");
            QVERIFY2(res.builder != nullptr,
                ("gate scaffold failed before the gate stage; errors: "
                 + joinErrors(res.errors)).c_str());
            if (!res.ok)
                reported += std::string(szSpelling) + " ";
        }
        QVERIFY2(reported.empty(),
            ("the pin says today's compiler accepts a package-qualified "
             "sub-module interface name; a change here is the roadmap fix, "
             "not this task: " + reported).c_str());
    }

    //The one miss shape where the member WAS found: the package root declares
    //the name privately, so the prefix answers, the foreign-access rule denies
    //it, and the denial folds into the same "not a member of package" line.
    //A review asked to suppress the note on that fold, reasoning that the
    //advised import leaves `pv.Hidden` unresolved. The advice stays: the
    //root's private name is unreachable by construction and the folded miss
    //names no candidate of its own, so pv.inner is the only module the note
    //can point at, and pointing there is what the note is for. Silencing it
    //would trade an actionable line for the silent miss the feature exists to
    //remove. Whether the advised spelling itself binds is a separate question,
    //pinned beside this test rather than folded into it: the 0.13.14 v2.26
    //import-collision policy — merged into the dev line at 0.13.17 — binds the
    //dotted `pv.inner.Hidden` to the sub-module's class, so the note's remedy
    //walks end to end (qualifiedSubModuleTypeBindsPastRootNamesake; the dev
    //line's measurements from before that policy landed are recorded in
    //docs/dev/http_pkg_split_design.md D-10).

    //Compiles `body` against the private-member package `pv`, so a shadowing
    //pin spells out only the body it is about. `fixtureOk` reports whether the
    //package built: a missing artifact would otherwise read as a member miss
    //in the caller. Reported through a reference because a test macro cannot
    //return a value, which is how the other package fixtures in this file
    //carry the same guard.
    GateResult compileOnPrivateMemberPackage(const char* body, bool& fixtureOk)
    {
        GateProjectOptions opts;
        opts.szMainBody = body;
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir =
            [&fixtureOk](const std::filesystem::path& pkgOut)
            {
                fixtureOk = fixtureOk && buildPrivateMemberPackage(pkgOut);
            };
        return buildGateProject(opts);
    }

    //Compiles `body` against the protected-member package `pv` (the D-2
    //fixture), same guard shape as compileOnPrivateMemberPackage above.
    GateResult compileOnProtectedMemberPackage(const char* body,
        bool& fixtureOk)
    {
        GateProjectOptions opts;
        opts.szMainBody = body;
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir =
            [&fixtureOk](const std::filesystem::path& pkgOut)
            {
                fixtureOk = fixtureOk && buildProtectedMemberPackage(pkgOut);
            };
        return buildGateProject(opts);
    }

    void qualifiedMissOnPrivateRootNamesakeStillAdvises()
    {
        //The miss: the prefix resolves to the root's private class.
        bool fixtureOk = true;
        const GateResult miss = compileOnPrivateMemberPackage(
            "import pv;\n"
            "int main()\n"
            "{\n    pv.Hidden m;\n"
            "    return 0;\n"
            "}\n", fixtureOk);
        QVERIFY2(fixtureOk,
            "the private-member package fixture could not be built");
        QVERIFY2(miss.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(miss.errors)).c_str());
        QVERIFY2(!miss.ok, ("the root's private class must stay unbindable "
            "through the prefix; errors: " + joinErrors(miss.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(miss.errors,
            "Type 'Hidden' is not a member of package 'pv'.",
            "(note: \"Hidden\" is provided by module 'pv.inner'; write "
            "'pv.inner.Hidden' and add 'import pv.inner;' "
            "(or 'import pv.*');)"),
            ("the folded denial must still name the reachable namesake; "
             "errors: " + joinErrors(miss.errors)).c_str());
    }

    //The dotted spelling across a root namesake. The dev line pinned this
    //shape as unreachable: the consumer-side type-stub skip
    //(CompiledModuleNodeBuilder's nameExistsInRoot guard, //R10-1) kept the
    //sub-module's class out of the consumer's scope while the package root
    //owned the leaf name, and the skip reached past the namesake — two
    //sibling packages declaring one type name also lost the second one in a
    //single TU (`temp/d9_probe12/` case K: `ka.Shared` binds, `kb.Shared`
    //reports the miss) — while the free-function table, resolving through the
    //package-qualified table keys instead of the shared root scope, was
    //unaffected either way. The 0.13.14 v2.26 import-collision policy that
    //arrived with the 0.13.17 merge removes that skip: same-named type stubs
    //coexist in root, owner-tagged by RegisterExternalStubs, and
    //FindModuleType's owner-filtered scan resolves the dotted spelling to the
    //sub-module's class. The runtime leg below is the contract: the dotted
    //ctor-invoke constructs and the dotted declaration dispatches to the
    //sub-module's Hidden (h() = 6), not the root's private namesake
    //(h() = 5, and a private foreign type would not even admit the ctor).
    //The bare spelling's rules (own unit wins,
    //foreign-only collisions go ambiguous) ride that same 0.13.14 wire work
    //and are not this pin's face.
    void qualifiedSubModuleTypeBindsPastRootNamesake()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import pv;\n"
            "import pv.inner;\n"
            "int main()\n"
            "{\n    pv.inner.Hidden m = pv.inner.Hidden();\n"
            "    return m.h();\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir =
            [&fixtureOk](const std::filesystem::path& pkgOut)
            {
                fixtureOk = fixtureOk && buildPrivateMemberPackage(pkgOut);
            };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk,
            "the private-member package fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "the dotted spelling must bind past the root namesake").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 6, runFailureText(run,
            "the dotted spelling must dispatch to the sub-module's Hidden "
            "(h() = 6), not the root's private namesake (h() = 5)").c_str());

        //The control: the same dotted spelling, on a name the root does not
        //own, binds — so the leg above is about the namesake, not about the
        //dotted form or the import.
        bool controlFixtureOk = true;
        const GateResult unshadowed = compileOnPrivateMemberPackage(
            "import pv;\n"
            "import pv.inner;\n"
            "int main()\n"
            "{\n    pv.inner.Visible m;\n"
            "    return 0;\n"
            "}\n", controlFixtureOk);
        QVERIFY2(controlFixtureOk,
            "the private-member package fixture could not be built");
        QVERIFY2(unshadowed.ok, ("a sub-module type the root does not shadow "
            "must bind through the dotted spelling; errors: "
            + joinErrors(unshadowed.errors)).c_str());
    }

    //The same reachability rule on the free-function table, private side.
    void qualifiedPrivateFuncMissInPackageTableStaysSilent()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import pv;\n"
            "int main()\n"
            "{\n"
            "    return pv.hidden();\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir =
            [&fixtureOk](const std::filesystem::path& pkgOut)
            {
                fixtureOk = fixtureOk && buildPrivateMemberPackage(pkgOut);
            };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk,
            "the private-member package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("an unimported private sub-module function must "
             "fail; errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors,
            "The function \"hidden\" does not exist or is not accessible."),
            ("the function-miss wording must stay verbatim; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "provided by module"),
            ("a private member must not be advised; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //…and public side: the sibling in the very same unit keeps its advice, so
    //the silence above is the access filter and not a missed candidate.
    void qualifiedPublicFuncMissInPackageTableStillAdvised()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import pv;\n"
            "int main()\n"
            "{\n"
            "    return pv.shown();\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir =
            [&fixtureOk](const std::filesystem::path& pkgOut)
            {
                fixtureOk = fixtureOk && buildPrivateMemberPackage(pkgOut);
            };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk,
            "the private-member package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("an unimported public sub-module function must "
             "fail; errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(res.errors,
            "The function \"shown\" does not exist or is not accessible.",
            "(note: \"shown\" is provided by module 'pv.inner'; write "
            "'pv.inner.shown' and add 'import pv.inner;' "
            "(or 'import pv.*');)"),
            ("the public sibling must keep its advice; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //The filter has to run before the import gate splits the candidates, not
    //only in the unadmitted branch: here pv.inner IS imported, so the
    //admitted-only branch is the one that answers, and its spelling-only form
    //("write 'pv.inner.Secret';") is the same dead end. With no usable
    //candidate left there is no advice at all, not a shorter one. The
    //protected sibling of this exact shape no longer stays silent — inside
    //the package it is advertised (qualifiedProtectedTypeAdvertisedToSamePackage
    //Consumer) — but this outsider keeps the silence, pinned by
    //qualifiedProtectedTypeSilentToOutsideConsumer.
    void qualifiedPrivateTypeMissWithSubmoduleImportedStaysSilentOutsidePackage()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import pv;\n"
            "import pv.inner;\n"
            "int main()\n"
            "{\n"
            "    pv.Secret m;\n"
            "    return 0;\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir =
            [&fixtureOk](const std::filesystem::path& pkgOut)
            {
                fixtureOk = fixtureOk && buildPrivateMemberPackage(pkgOut);
            };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk,
            "the private-member package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("importing the sub-module must not make the "
             "package-prefix spelling of a private member resolve; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "provided by module"),
            ("the spelling-only form must not advise a private member either; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //Source face (the declaration index, no artifact in sight): the same rule
    //for a private function in the library source k/inner.n.
    void qualifiedPrivateFuncMissInLibrarySourceStaysSilent()
    {
        GateProjectOptions opts;
        opts.withLibraryTree = true;
        opts.szMainBody =
            "import k;\n"
            "int main()\n"
            "{\n"
            "    return k.deepHidden();\n"
            "}\n";
        const GateResult res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("an unimported private sub-module function must "
             "fail; errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors,
            "The function \"deepHidden\" does not exist or is not accessible."),
            ("the function-miss wording must stay verbatim; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "provided by module"),
            ("a private member must not be advised; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //---- Task 4 (D-2): top-level protected admitted to same-package
    //---- siblings. Package identity is the first full dotted segment of
    //---- the module path (spec D-2 ruling 1, 2026-12-09 refinement):
    //---- net.tcp and net.udp share package net while network shares none
    //---- with net, and web.session and web.form.multipart share package
    //---- web without sharing a prefix or a tail. The visibility change
    //---- is one predicate (ForeignNamespaceAccessDenied); the candidate
    //---- arm, its two faces, and the bare-name hint fork ride the same
    //---- batch — every arm below pins one consumer verdict.

    //The protected twin of the private silent arm: a package-OUTSIDE
    //consumer of the protected sub-module member stays silent, exactly as
    //before the change (today's flat rule already treats protected as
    //private for a foreigner). Green before D-2 and green after — this is
    //the pin that the relaxation stops at the package boundary.
    void qualifiedProtectedTypeSilentToOutsideConsumer()
    {
        bool fixtureOk = true;
        const GateResult res = compileOnProtectedMemberPackage(
            "import pv;\n"
            "import pv.inner;\n"
            "int main()\n"
            "{\n"
            "    pv.PGuard m;\n"
            "    return 0;\n"
            "}\n", fixtureOk);
        QVERIFY2(fixtureOk,
            "the protected-member package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("importing the sub-module must not make the "
             "package-prefix spelling of a protected foreign member "
             "resolve; errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors,
            "Type 'PGuard' is not a member of package 'pv'."),
            ("the not-found wording must stay verbatim; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "provided by module"),
            ("a protected member of a foreign package must not be "
             "advised; errors: " + joinErrors(res.errors)).c_str());
    }

    void qualifiedProtectedFuncSilentToOutsideConsumer()
    {
        bool fixtureOk = true;
        const GateResult res = compileOnProtectedMemberPackage(
            "import pv;\n"
            "int main()\n"
            "{\n"
            "    return pv.pmake();\n"
            "}\n", fixtureOk);
        QVERIFY2(fixtureOk,
            "the protected-member package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("an unimported protected sub-module function "
             "must fail; errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors,
            "The function \"pmake\" does not exist or is not accessible."),
            ("the function-miss wording must stay verbatim; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "provided by module"),
            ("a protected member of a foreign package must not be "
             "advised; errors: " + joinErrors(res.errors)).c_str());
    }

    //The same-package consumer's qualified miss lists pv.inner as the
    //candidate: member paths pv.peer and pv.inner share the package root
    //segment, so the protected member IS reachable through the import the
    //note advises. Red before D-2 (the candidate arm read FA_Public only),
    //green after. The pack still fails — the root spelling itself is the
    //miss, and the note is the assertion (same shape as the public-advice
    //arms above).
    void qualifiedProtectedTypeAdvertisedToSamePackageConsumer()
    {
        const std::filesystem::path pkg =
            nlang::test::ScratchDir("nlang_module_import_tests")
                / "task4_type_pkg";
        std::error_code fsError;
        std::filesystem::remove_all(pkg, fsError);
        std::filesystem::create_directories(pkg, fsError);
        QVERIFY2(buildProtectedMemberPackage(pkg),
            "the protected-member package fixture could not be built");
        const PackOutcome pack = buildProtectedConsumerPackage(pkg);
        QVERIFY2(!pack.ok, ("the consumer pack must still fail on the root "
            "spelling; errors: " + joinErrors(pack.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(pack.errors,
            "Type 'PGuard' is not a member of package 'pv'.",
            "(note: \"PGuard\" is provided by module 'pv.inner'; write "
            "'pv.inner.PGuard' and add 'import pv.inner;' "
            "(or 'import pv.*');)"),
            ("the same-package consumer must see pv.inner as a candidate; "
             "errors: " + joinErrors(pack.errors)).c_str());
    }

    void qualifiedProtectedFuncAdvertisedToSamePackageConsumer()
    {
        const std::filesystem::path pkg =
            nlang::test::ScratchDir("nlang_module_import_tests")
                / "task4_fn_pkg";
        std::error_code fsError;
        std::filesystem::remove_all(pkg, fsError);
        std::filesystem::create_directories(pkg, fsError);
        QVERIFY2(buildProtectedMemberPackage(pkg),
            "the protected-member package fixture could not be built");
        const PackOutcome pack = buildProtectedConsumerPackage(pkg);
        QVERIFY2(!pack.ok, ("the consumer pack must still fail on the root "
            "spelling; errors: " + joinErrors(pack.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(pack.errors,
            "The function \"pmake\" does not exist or is not accessible.",
            "(note: \"pmake\" is provided by module 'pv.inner'; write "
            "'pv.inner.pmake' and add 'import pv.inner;' "
            "(or 'import pv.*');)"),
            ("the same-package consumer must see pv.inner as a candidate; "
             "errors: " + joinErrors(pack.errors)).c_str());
    }

    //The F1 discriminator, artifact face: pv.peer.deep shares no string
    //prefix and no tail-segment relation with pv.inner — the pre-2026-12-09
    //formalisations of the package rule had to leave this arm silent, and
    //under the first-segment rule both of its misses list pv.inner. The
    //distinct names (PShield/pforge) keep the needles separable from the
    //direct sibling's in the one build.
    void qualifiedProtectedAdvertisedToCrossBranchSubmoduleConsumer()
    {
        const std::filesystem::path pkg =
            nlang::test::ScratchDir("nlang_module_import_tests")
                / "task4_f1_pkg";
        std::error_code fsError;
        std::filesystem::remove_all(pkg, fsError);
        std::filesystem::create_directories(pkg, fsError);
        QVERIFY2(buildProtectedMemberPackage(pkg),
            "the protected-member package fixture could not be built");
        const PackOutcome pack = buildProtectedConsumerPackage(pkg);
        QVERIFY2(!pack.ok, ("the consumer pack must still fail on the root "
            "spelling; errors: " + joinErrors(pack.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(pack.errors,
            "Type 'PShield' is not a member of package 'pv'.",
            "(note: \"PShield\" is provided by module 'pv.inner'; write "
            "'pv.inner.PShield' and add 'import pv.inner;' "
            "(or 'import pv.*');)"),
            ("the cross-branch grandchild must see pv.inner as a "
             "candidate (first-segment rule); errors: "
             + joinErrors(pack.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(pack.errors,
            "The function \"pforge\" does not exist or is not accessible.",
            "(note: \"pforge\" is provided by module 'pv.inner'; write "
            "'pv.inner.pforge' and add 'import pv.inner;' "
            "(or 'import pv.*');)"),
            ("the cross-branch function miss must list pv.inner too; "
             "errors: " + joinErrors(pack.errors)).c_str());
    }

    //The source face of the same-package candidate arm: the project root
    //is also the library search root, so the reverse lookup reads
    //pv/inner.n from disk through the declaration index — the type-record
    //debt of that index (the source arm listed functions only) is pinned
    //end-to-end here: the protected FUNCTION miss and the protected TYPE
    //miss both have to list pv.inner. Red before D-2 (the source arm's
    //access filter read public-only AND knew no type records), green
    //after both step-3 items land. The consumer pv/adv.n sits in inner.n's
    //directory, so the D7 same-directory auto-import already lists
    //pv.inner in its gate: the note's 'and add' advice is keyed to the
    //consumer's own gate (ImportGateAllows), so the sibling arm spells the
    //qualified call only — unlike the cross-branch consumer above, whose
    //gate lacks the owner and keeps the advice.
    void qualifiedProtectedCandidateAdvertisedToSamePackageConsumerInSourceForm()
    {
        const CompileOutcome res = compilePackageProject("srcform", {
            {"pv.n", kProtectedRootBody},
            {"pv/inner.n", kProtectedInnerBody},
            {"pv/adv.n",
                "import pv;\n"
                "int advType() {\n    pv.PGuard m;\n    return 0;\n}\n"
                "int advFn() {\n    return pv.pforge();\n}\n"},
        }, true);
        QVERIFY2(!res.ok, ("the root spelling stays a miss; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(res.errors,
            "The function \"pforge\" does not exist or is not accessible.",
            "(note: \"pforge\" is provided by module 'pv.inner'; write "
            "'pv.inner.pforge';)"),
            ("the source face must list the protected function; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(noteFollowsVerbatim(res.errors,
            "Type 'PGuard' is not a member of package 'pv'.",
            "(note: \"PGuard\" is provided by module 'pv.inner'; write "
            "'pv.inner.PGuard';)"),
            ("the source face must list the protected type too (the "
             "symbol index's type-record gap closes in this batch); "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //…and the source face stays silent for a package-outside consumer of
    //the same loose sources (module consumer.main vs pv.inner): green
    //before (public-only filter) and green after (first segments differ).
    void qualifiedProtectedFuncSilentToOutsideConsumerInSourceForm()
    {
        const CompileOutcome res = compilePackageProject("srcform_out", {
            {"pv.n", kProtectedRootBody},
            {"pv/inner.n", kProtectedInnerBody},
            {"consumer/main.n",
                "import pv;\n"
                "int useForge() {\n    return pv.pforge();\n}\n"},
        }, true);
        QVERIFY2(!res.ok, ("the protected function stays a miss for an "
             "outsider; errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors,
            "The function \"pforge\" does not exist or is not accessible."),
            ("the function-miss wording must stay verbatim; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "provided by module"),
            ("the source face must not list a protected member to an "
             "outsider; errors: " + joinErrors(res.errors)).c_str());
    }

    //0.13.18 (regex split): the member forms the stdlib engine-face split
    //needs from a protected top-level class — a free function's return
    //type spelled with the class (own unit and a same-package sibling's),
    //and the class's static face qualified from a class body (own unit
    //and a same-package sibling's). §3.9.3 promises the protected tier
    //reaches a same-package consumer on every member form; these shapes
    //were still refused: the return type resolved with the root namespace
    //(NO_OWNER) as accessor context, so no module-tier arm could admit
    //the type, and the qualified static read re-judged the type's tier
    //through AllowPublicAccess's parent-chain class geometry. Red before
    //the paired fix (ExprResolver.cpp ResolveDataTypes return arm,
    //ExprResolver.h AccessAdmitted enclosing-type arm), green after.
    void protectedClassReachesReturnTypeAndStaticQualifierFormsSamePackage()
    {
        const CompileOutcome res = compilePackageProject("tier_forms", {
            {"pv.n", kProtectedRootBody},
            {"pv/inner.n",
                "protected class PGuard {\n"
                "    public static const int KTIER = 21;\n"
                "    public int g() { return 7; }\n"
                "}\n"
                "protected class PStatic {\n"
                "    public static const int KC = 9;\n"
                "    public static int stat() { return 23; }\n"
                "}\n"
                "protected PGuard pmk() {\n    return PGuard();\n}\n"
                "class PUsec {\n"
                "    public int readC() { return PStatic.KC; }\n"
                "}\n"},
            {"pv/peer.n",
                "import pv.inner;\n"
                "PGuard wrap() { return pmk(); }\n"
                "class PConsumer {\n"
                "    public int tier() { return PGuard.KTIER; }\n"
                "    public int callStat() { return PStatic.stat(); }\n"
                "}\n"
                "int useTier() { return PGuard.KTIER; }\n"
                "int readGuard() { return wrap().g(); }\n"},
        });
        QVERIFY2(res.ok, ("every protected-class member form must reach a "
            "same-package consumer (return types and qualified statics "
            "included); errors: " + joinErrors(res.errors)).c_str());
    }

    //The outsider control of the same arms: a package-outside consumer's
    //protected return type stays a miss (the type's tier is decided by the
    //module rule, and a foreign package fails the protected tier), with
    //the not-found wording the miss has always carried. Green before and
    //after the fix — it pins that the enclosing-type arm does not widen
    //the tier for outsiders.
    void protectedClassReturnTypeStaysDeniedToPackageOutsider()
    {
        const CompileOutcome res = compilePackageProject("tier_forms_out", {
            {"pv.n", kProtectedRootBody},
            {"pv/inner.n", kProtectedInnerBody},
            {"consumer/main.n",
                "import pv.inner;\n"
                "PGuard wrap() { return PGuard(); }\n"},
        }, true);
        QVERIFY2(!res.ok, ("a package-outside return type of a protected "
            "class stays a miss; errors: "
            + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors,
            "Cannot resolve the field: PGuard."),
            ("the protected foreign type must keep the not-found "
             "wording at the return-type position; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //The bare-name face of the same relaxation. Admission stays exactly
    //four channels (no owner / own module / exact import / same-directory
    //pool) — D-2 moves only the access tier behind them, so the import
    //channel arm and the pool arm below both pin "channel open AND same
    //package", and the zero-channel arm pins that no channel, however
    //same-package, admits the bare name.
    void bareProtectedNameVisibleToSamePackageSiblingAfterImport()
    {
        const CompileOutcome res = compilePackageProject("bare_import", {
            {"pv.n", kProtectedRootBody},
            {"pv/inner.n", kProtectedInnerBody},
            {"pv/peer.n",
                "import pv.inner;\n"
                "int peerUse() {\n    return pmake();\n}\n"},
        });
        QVERIFY2(res.ok, ("the same-package sibling's bare use after the "
            "owner import must build; errors: "
            + joinErrors(res.errors)).c_str());
    }

    //The same-directory bare-pool variant (spec D-2 ruling 2): sibling
    //units written in one directory pool their names without any import,
    //and the protected tier now rides that pool for same-package members.
    void bareProtectedNameVisibleToSamePackageSiblingViaSameDirectoryPool()
    {
        const CompileOutcome res = compilePackageProject("bare_pool", {
            {"pv.n", kProtectedRootBody},
            {"pv/inner.n", kProtectedInnerBody},
            {"pv/sibling.n",
                "int sibUse() {\n    return pmake();\n}\n"},
        });
        QVERIFY2(res.ok, ("the same-directory pool must carry the "
            "protected member to the same-package sibling; errors: "
            + joinErrors(res.errors)).c_str());
    }

    //The F1 discriminator, bare face (the N3-corrected shape): the
    //consumer TU lives in pv/peer/, a DIFFERENT directory from the owner
    //pv/, so its bare name reaches pv.inner only through the exact import
    //channel — pinning the admission channel, not the pool coincidence.
    //pv.peer.deep vs pv.inner defeats both old clause-formalisations
    //(no true prefix, no tail-drop equality), so this arm is red under
    //them and green under the first-segment rule.
    void bareProtectedNameVisibleToCrossBranchSubmoduleAfterImport()
    {
        const CompileOutcome res = compilePackageProject("bare_f1", {
            {"pv.n", kProtectedRootBody},
            {"pv/inner.n", kProtectedInnerBody},
            {"pv/peer/deep.n",
                "import pv.inner;\n"
                "int deepUse() {\n    return pforge();\n}\n"},
        });
        QVERIFY2(res.ok, ("the cross-branch grandchild's bare use after "
            "the owner import must build (first-segment rule); errors: "
            + joinErrors(res.errors)).c_str());
    }

    //…and the zero-channel control (N3): the same-position consumer
    //imports a different module (pv.peer.deep — same package, wrong
    //owner) and stays red: same package WITHOUT a channel does not
    //admit the bare name. Pinning this green would forge a fifth
    //admission channel and strip Task 7/8's import commitments of their
    //guard. Green before and after.
    void bareProtectedNameWithoutChannelStaysInvisible()
    {
        const CompileOutcome res = compilePackageProject("bare_nochan", {
            {"pv.n", kProtectedRootBody},
            {"pv/inner.n", kProtectedInnerBody},
            {"pv/peer/deep.n",
                "import pv.inner;\n"
                "int deepUse() {\n    return pforge();\n}\n"},
            {"pv/peer/deep2.n",
                "import pv.peer.deep;\n"
                "int deep2Use() {\n    return pmake();\n}\n"},
        });
        QVERIFY2(!res.ok, ("a same-package consumer with no channel to "
            "the owner must stay red; errors: "
            + joinErrors(res.errors)).c_str());
    }

    //The hint fork (N3's named scene): the outsider opened the channel —
    //the owner module is exactly imported and loaded — yet the access
    //tier refuses, so the diagnosis must name the owner instead of
    //advising an import that changes nothing. The two-slot sentence is
    //pinned whole (M4): module slot the full module path, package slot
    //the FIRST SEGMENT. Red before D-2 (the channel-open candidate was
    //excluded from the hidden set — silent not-found), green after.
    void bareProtectedNameOutsidePackageGetsNamedExplanation()
    {
        bool fixtureOk = true;
        const GateResult res = compileOnProtectedMemberPackage(
            "import pv.inner;\n"
            "int main()\n"
            "{\n"
            "    return pmake();\n"
            "}\n", fixtureOk);
        QVERIFY2(fixtureOk,
            "the protected-member package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("a protected foreign member must stay "
            "unreachable bare; errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors,
            "Function 'pmake' lives in module 'pv.inner' but is not "
            "public there; only modules of package 'pv' may use it "
            "unqualified."),
            ("the named explanation must be logged verbatim; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "Add an explicit import"),
            ("the explanation must not offer the import advice for a "
             "refusal an import cannot fix; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors,
            "does not exist or is not accessible"),
            ("the named explanation replaces the plain miss; errors: "
             + joinErrors(res.errors)).c_str());

        //The string-prefix trap, packaged: package network consumes
        //package net's protected name. Segment equality, not spelling
        //containment, is what keeps the consumer outside — and the
        //package slot must read the first segment 'net', proving the slot
        //derivation neither echoes the module path 'net.inner' nor drops
        //a tail segment.
        const std::filesystem::path pkg =
            nlang::test::ScratchDir("nlang_module_import_tests")
                / "task4_trap_pkg";
        std::error_code fsError;
        std::filesystem::remove_all(pkg, fsError);
        std::filesystem::create_directories(pkg, fsError);
        QVERIFY2(buildProtectedNetPackage(pkg),
            "the net provider package fixture could not be built");
        const std::filesystem::path trapSrc =
            nlang::test::ScratchDir("nlang_import_gate") / "pkgsrc7";
        std::filesystem::remove_all(trapSrc, fsError);
        std::filesystem::create_directories(trapSrc / "network", fsError);
        QVERIFY2(writeSourceFile(trapSrc / "network" / "consumer.n",
                "import net.inner;\n"
                "int useTrap() {\n    return trapFn();\n}\n"),
            "the network consumer fixture source could not be written");
        const PackOutcome trap = packProjectPackageImporting(trapSrc,
            {trapSrc / "network" / "consumer.n"}, "network", pkg);
        QVERIFY2(!trap.ok, ("the prefix-neighbor must stay outside "
            "package net; errors: " + joinErrors(trap.errors)).c_str());
        QVERIFY2(containsError(trap.errors,
            "Function 'trapFn' lives in module 'net.inner' but is not "
            "public there; only modules of package 'net' may use it "
            "unqualified."),
            ("the trap's explanation must read package 'net' as the "
             "first segment of net.inner; errors: "
             + joinErrors(trap.errors)).c_str());
    }

    //The wildcard must not flip green with the tier change: the bare
    //function never rides the wildcard union, so the verdict stays red —
    //and the D-2 explanation must not appear (the refusal is the channel,
    //not the tier, and the existing wording keeps that shape; its
    //sentence is pinned by the pre-existing bare-hint arms).
    void wildcardImportDoesNotAdmitProtectedFreeFunctionBareName()
    {
        bool fixtureOk = true;
        const GateResult res = compileOnProtectedMemberPackage(
            "import pv.*;\n"
            "int main()\n"
            "{\n"
            "    return pmake();\n"
            "}\n", fixtureOk);
        QVERIFY2(fixtureOk,
            "the protected-member package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, ("the wildcard must not admit the protected "
            "free function bare; errors: "
            + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "may use it unqualified"),
            ("the D-2 explanation belongs to the access refusal, not to "
             "the wildcard's channel refusal; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //The module-variable face (M5): the cross-unit bare read walks the
    //same four channels then AccessAdmitted, so ① relaxing makes the
    //same-package sibling green automatically — and automatic benefits
    //still need their pin. Both package-outside spellings (owner exactly
    //imported, package root imported without the owner) stay refused:
    //the channel opens but the tier does not move for a foreigner. Red
    //before D-2 through the same-package leg, green after.
    void moduleVarProtectedBareReadBySamePackageSibling()
    {
        const CompileOutcome inside = compilePackageProject("var_same", {
            {"pv.n", kProtectedRootBody},
            {"pv/inner.n", kProtectedInnerBody},
            {"pv/peer.n",
                "import pv.inner;\n"
                "int readSecret() {\n    return secret;\n}\n"},
        });
        QVERIFY2(inside.ok, ("the same-package sibling must read the "
            "protected module variable bare after the owner import; "
            "errors: " + joinErrors(inside.errors)).c_str());

        bool fixtureOk = true;
        const GateResult ownerImported = compileOnProtectedMemberPackage(
            "import pv.inner;\n"
            "int main()\n"
            "{\n"
            "    return secret;\n"
            "}\n", fixtureOk);
        QVERIFY2(fixtureOk,
            "the protected-member package fixture could not be built");
        QVERIFY2(!ownerImported.ok, ("the outsider's bare read must stay "
            "refused even with the owner imported; errors: "
            + joinErrors(ownerImported.errors)).c_str());

        bool rootFixtureOk = true;
        const GateResult rootImported = compileOnProtectedMemberPackage(
            "import pv;\n"
            "int main()\n"
            "{\n"
            "    return secret;\n"
            "}\n", rootFixtureOk);
        QVERIFY2(rootFixtureOk,
            "the protected-member package fixture could not be built");
        QVERIFY2(!rootImported.ok, ("the outsider's bare read must stay "
            "refused with only the package root imported; errors: "
            + joinErrors(rootImported.errors)).c_str());
    }

    //The package predicate itself, spelled at the string layer the
    //candidate arm consumes: first FULL segment, never a string prefix,
    //never a tail-segment drop. The false pairs are the trap in one
    //direction and the true pairs the F1 discriminator in the other.
    void samePackagePathsComparesFirstFullSegment()
    {
        QVERIFY2(!ModuleRegistry::SamePackagePaths("net.tcp", "network.x"),
            "net and network share a string prefix but no segment");
        QVERIFY2(!ModuleRegistry::SamePackagePaths("net", "network.x"),
            "a package root segment compares whole");
        QVERIFY2(!ModuleRegistry::SamePackagePaths("web", "webservice"),
            "containment is not a segment match");
        QVERIFY2(ModuleRegistry::SamePackagePaths("net.tcp", "net.udp"),
            "spec D-2 ruling 1 example");
        QVERIFY2(ModuleRegistry::SamePackagePaths("web", "web.app"),
            "a single-segment module is its own package root");
        QVERIFY2(ModuleRegistry::SamePackagePaths(
                "web.form.multipart", "web.session"),
            "cross-branch siblings share the package (F1)");
        QVERIFY2(ModuleRegistry::SamePackagePaths("pv.peer.deep", "pv.inner"),
            "the fixtures' own cross-branch pair");
        QVERIFY2(ModuleRegistry::SamePackagePaths("pv", "pv"),
            "identity stays same-package");
    }

    //Rule 1, static method of a library class: the qualified spelling must
    //resolve and run, not merely parse.
    void qualifiedLibraryStaticCallRuns()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import http;\n"
            "int main()\n"
            "{\n"
            "    string p = http.HttpResponse.reasonPhraseFor(404);\n"
            "    if (p == \"Not Found\") { return 3; }\n"
            "    return 1;\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "qualified library static call must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(),
            runFailureText(run, "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 3,
            runFailureText(run, "reasonPhraseFor(404) must answer").c_str());
    }

    //Rule 1, static constant of a library class: the v0.13.18 http split
    //moved HttpParser into http.wire, where the bare spelling
    //HttpParser.MODE_LENGTH already works under 'import http.wire;', so
    //the qualified one must match it instead of being refused (D-29 rule
    //3's remedy must itself work).
    void qualifiedLibraryStaticConstRuns()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import http.wire;\n"
            "int main()\n"
            "{\n"
            "    if (http.wire.HttpParser.MODE_LENGTH != 0) { return 5; }\n"
            "    return 4;\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "qualified library static const must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(),
            runFailureText(run, "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 5,
            runFailureText(run, "MODE_LENGTH must be the constant 1").c_str());
    }

    //Rule 1, a method call on a qualified enum member constant: the user
    //manual (04-types/enum.md §4.6.3/§4.6.4) promises a member constant's
    //toString(), and a project module already takes it while a library
    //package refused the chain one link past the member value.
    void qualifiedLibraryEnumMemberChainRuns()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import json;\n"
            "int main()\n"
            "{\n"
            "    if (json.JsonKind.Object.toString() == \"Object\")\n"
            "        { return 6; }\n"
            "    return 7;\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "qualified enum member chain must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(),
            runFailureText(run, "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 6, runFailureText(run,
            "an enum member's toString() returns the member name").c_str());
    }

    //Rule 3: a member the class does not have is a missing member, never an
    //unimported module. MAX_DEPTH lives on JsonText (stdlib/json.n:38), so
    //json.JsonValue.MAX_DEPTH must not be reported as 'json.JsonValue' being
    //missing — the advice the compiler gives was itself refused by the
    //compiler (probe temp/dlib/l7.n).
    void qualifiedMissingMemberNamesTheMember()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import json;\n"
            "int main()\n"
            "{\n"
            "    int d = json.JsonValue.MAX_DEPTH;\n"
            "    return d;\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "a member no class in the path has must fail");
        QVERIFY2(!containsError(res.errors, "is not imported"),
            ("a type member must not be diagnosed as an unimported module; "
             "errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors, "MAX_DEPTH"),
            ("the diagnostic must name the missing member; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //Rule 1 binds admission as well as lookup: the qualified spelling must
    //admit exactly what the bare spelling admits. READALL_WINDOW is a
    //private class static const (stdlib/http/body.n:19, the v0.13.18 http
    //split's body module), so both spellings must land on the member
    //lookup's own wording; a route that binds the member without the
    //access admission would accept the qualified form alone and widen the
    //language surface silently (measured with the pre-fix and post-fix ncc
    //on the same corpus, probe temp/t19_acc_src/).
    void qualifiedLibraryPrivateStaticStaysDenied()
    {
        GateProjectOptions qualifiedOpts;
        qualifiedOpts.szMainBody =
            "import http.body;\n"
            "int main()\n"
            "{\n"
            "    int w = http.body.HttpBodyReader.READALL_WINDOW;\n"
            "    return w;\n"
            "}\n";
        auto qualifiedRes = buildGateProject(qualifiedOpts);
        QVERIFY2(qualifiedRes.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(qualifiedRes.errors)).c_str());
        QVERIFY2(!qualifiedRes.ok,
            ("a private class static must not become reachable through the "
             "qualified spelling; errors: "
             + joinErrors(qualifiedRes.errors)).c_str());
        QVERIFY2(!containsError(qualifiedRes.errors, "is not imported"),
            ("an access denial is not an unimported module; errors: "
             + joinErrors(qualifiedRes.errors)).c_str());
        QVERIFY2(containsError(qualifiedRes.errors, "READALL_WINDOW"),
            ("the diagnostic must name the member; errors: "
             + joinErrors(qualifiedRes.errors)).c_str());

        //The bare spelling is the control leg: the two spellings must not
        //diverge in either direction.
        GateProjectOptions bareOpts;
        bareOpts.szMainBody =
            "import http.body;\n"
            "int main()\n"
            "{\n"
            "    int w = HttpBodyReader.READALL_WINDOW;\n"
            "    return w;\n"
            "}\n";
        auto bareRes = buildGateProject(bareOpts);
        QVERIFY2(bareRes.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(bareRes.errors)).c_str());
        QVERIFY2(!bareRes.ok,
            ("the bare spelling must keep rejecting the private class static; "
             "errors: " + joinErrors(bareRes.errors)).c_str());
        QVERIFY2(containsError(bareRes.errors, "READALL_WINDOW"),
            ("the diagnostic must name the member; errors: "
             + joinErrors(bareRes.errors)).c_str());
    }

    //Rule 1 at depth 2 in a project: the longest known module path
    //(utils.helper) wins over the shallower same-named shape, and a static
    //member resolves through it. The root utils.n (withRootUtils) is what
    //makes this the interesting shape — the same-named root module is
    //already in the gate, and today that is exactly where the member chain
    //breaks (probe temp/dmod_b/main_b.n, whose layout this mirrors).
    void qualifiedProjectDepth2StaticRuns()
    {
        GateProjectOptions opts;
        //The probe layout reproduced one for one: a root module named
        //utils that declares a class, plus the depth-2 module utils.helper.
        opts.withRootUtils = true;
        opts.szRootUtilsBody = "class Root { public int r() { return 1; } }\n";
        opts.szHelperBody =
            "class Widget { public static int answer() { return 42; } }\n";
        opts.szMainBody =
            "import utils.*;\n"
            "int main()\n"
            "{\n"
            "    int v = utils.helper.Widget.answer();\n"
            "    return v;\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "depth-2 qualified static call must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(),
            runFailureText(run, "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 42, runFailureText(run,
            "the static member's value must arrive").c_str());
    }

    //Declaring face of the same depth-2 shape (probe temp/dmod_b/main_c.n,
    //which already compiles today). It stays as the pin that rewriting the
    //member-access dispatch must not break the qualified type reference
    //behind it.
    void qualifiedProjectDepth2TypeDeclares()
    {
        GateProjectOptions opts;
        opts.withRootUtils = true;
        opts.szRootUtilsBody = "class Root { public int r() { return 1; } }\n";
        opts.szHelperBody = "class Widget { public int v = 7; }\n";
        opts.szMainBody =
            "import utils.*;\n"
            "int main()\n"
            "{\n"
            "    utils.helper.Widget w = utils.helper.Widget();\n"
            "    return w.v;\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "depth-2 qualified type declaration must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(),
            runFailureText(run, "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 7, runFailureText(run,
            "the field initializer value must arrive").c_str());
    }

    //m12 at a mid-chain namesake (D-29 ruling 45's tie rule): utils.n
    //declares class helper, the depth-2 module utils.helper sits beside
    //it, and both spellings of utils.helper offer an `answer` — a class
    //static (42) and a module-level function (7). The same-named type
    //keeps its priority over the same-named child package, so the
    //qualified call must reach the class static, exactly as the bare
    //class-member spelling would.
    void qualifiedNamesakeTypeShadowsSubmoduleCall()
    {
        GateProjectOptions opts;
        opts.withRootUtils = true;
        opts.szRootUtilsBody =
            "public class helper { public static int answer() { return 42; } }\n";
        opts.szHelperBody =
            "int answer() { return 7; }\n"
            "int helperFn() { return 5; }\n";
        opts.szMainBody =
            "import utils.*;\n"
            "int main()\n"
            "{\n"
            "    int v = utils.helper.answer();\n"
            "    return v;\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "the namesake-qualified call must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(),
            runFailureText(run, "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 42, runFailureText(run,
            "the class static must win the tie, not the module function")
            .c_str());
    }

    //The tie decides the reading of utils.helper wholesale: a member
    //that exists only in the shadowed submodule reads as missing from
    //the class through the qualified spelling — the collision is the
    //user's to resolve, not the resolver's to guess around.
    void qualifiedNamesakeCapturesSubmoduleOnlyMember()
    {
        GateProjectOptions opts;
        opts.withRootUtils = true;
        opts.szRootUtilsBody =
            "public class helper { public static int answer() { return 42; } }\n";
        opts.szHelperBody =
            "int answer() { return 7; }\n"
            "int helperFn() { return 5; }\n";
        opts.szMainBody =
            "import utils.*;\n"
            "int main()\n"
            "{\n"
            "    return utils.helper.helperFn();\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(!res.ok, ("the qualified spelling must read the tie as "
            "the class; errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors, "helperFn"),
            ("the diagnostic must name the missing member; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //Declaring face of the capture rule: a qualified type whose module
    //path overshoots into a type (utils.helper.Widget names the class
    //Widget of the module, so a further segment leaves module space)
    //must fail on that fact, not on an import remedy for a path that is
    //not a module.
    void qualifiedTypeThroughTypeRejected()
    {
        GateProjectOptions opts;
        opts.withRootUtils = true;
        opts.szRootUtilsBody = "class Root { public int r() { return 1; } }\n";
        opts.szHelperBody =
            "class Widget { public static int wv() { return 9; } }\n";
        opts.szMainBody =
            "import utils.*;\n"
            "int main()\n"
            "{\n"
            "    utils.helper.Widget.Deep v;\n"
            "    return 0;\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(!res.ok, ("a type qualified through a type must fail; "
            "errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors, "cannot be qualified through"),
            ("the diagnostic must say the segment leaves module space as "
             "a type, not offer an import remedy; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //=== Low 2 (0.13.12): knowability of a third-party source package ===
    //A package whose .n sits on an import dir is knowable even when no
    //import ever inlined it (the symbol index learns only the stdlib dir
    //at construction). Rule 3 demands a remedy the user can apply, so a
    //chain reaching into the submodule must fold onto tp.sub — never name
    //the class segment Fn as a module (import tp.sub.Fn is itself
    //refused: the dotted source lookup finds no tp/sub/Fn.n).

    //The call form with the parent imported: the fold is what changes —
    //the chain tp.sub.Fn.f is claimed at tp.sub, not at tp.
    void thirdPartySubmoduleCallFoldsToPackage()
    {
        GateProjectOptions opts;
        opts.withThirdPartySource = true;
        opts.szMainBody =
            "import tp;\n"
            "int main()\n"
            "{\n"
            "    return tp.sub.Fn.f();\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "an unimported third-party submodule must fail");
        QVERIFY2(containsError(res.errors,
            "Module 'tp.sub' is not imported. Add 'import tp.sub;' "
            "(or 'import tp.*;')"),
            ("the diagnostic must fold to the importable submodule; "
             "errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "'tp.sub.Fn' is not imported"),
            ("the class segment must not be named as a module; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //The same chain with no import at all: knowability from the search
    //dir alone must still claim the chain — the generic field diagnostic
    //names nothing the user can act on.
    void thirdPartySubmoduleWithoutImportFolds()
    {
        GateProjectOptions opts;
        opts.withThirdPartySource = true;
        opts.szMainBody =
            "int main()\n"
            "{\n"
            "    return tp.sub.Fn.f();\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "the unimported submodule chain must fail");
        QVERIFY2(containsError(res.errors,
            "Module 'tp.sub' is not imported. Add 'import tp.sub;' "
            "(or 'import tp.*;')"),
            ("the diagnostic must name the submodule, not the field; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //=== 0.13.12 package line: the knowability fold's artifact arm ===
    //The same fold with the third party present only as a package: a
    //member the package lists is knowable the same way a source on a
    //search dir is, so the fold claims the chain at the importable
    //member instead of dying as a generic field error on the whole
    //chain. The source arm's shape (thirdPartySubmoduleWithoutImportFolds)
    //and the artifact arm must agree.

    //No import at all: the chain tp.sub.x() folds onto tp.sub from the
    //member table alone.
    void artifactFormSubmoduleWithoutImportFolds()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "int main()\n"
            "{\n"
            "    return tp.sub.x();\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        auto res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "the unimported submodule chain must fail");
        QVERIFY2(containsError(res.errors,
            "Module 'tp.sub' is not imported. Add 'import tp.sub;' "
            "(or 'import tp.*;')"),
            ("the diagnostic must name the submodule, not the field; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //The parent imported, the child not: tp is a member too, so the
    //chain claims at tp.sub (the artifact sibling of
    //thirdPartySubmoduleCallFoldsToPackage).
    void artifactFormSubmoduleWithParentImportFolds()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp;\n"
            "int main()\n"
            "{\n"
            "    return tp.sub.x();\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        auto res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "an unimported submodule call must fail");
        QVERIFY2(containsError(res.errors,
            "Module 'tp.sub' is not imported. Add 'import tp.sub;' "
            "(or 'import tp.*;')"),
            ("the diagnostic must fold to the importable submodule; "
             "errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "Package 'tp' is not imported"),
            ("the imported parent is not the remedy for the child chain; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //A single-segment artifact package reads "Package" through the
    //artifact arm — the kind test the source form pins
    //(thirdPartySingleSegmentReadsPackage) must hold for the package
    //shape too: tp is knowable, so the blame is tp's own.
    void artifactFormSingleSegmentReadsPackage()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "int main()\n"
            "{\n"
            "    return tp.top();\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        auto res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "the unimported package call must fail");
        QVERIFY2(containsError(res.errors,
            "Package 'tp' is not imported. Add 'import tp;'"),
            ("a knowable single-segment package must read Package; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //Two packages in one search dir whose member tables both carry the
    //same name: a silent first-wins pick would bind the import to
    //whichever package the sorted scan hit first. The artifact form
    //gets the source form's duplicate-package rule (RejectsModulePath):
    //both package files named.
    void duplicatePackageMemberIsAHardError()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.sub;\n"
            "int main() { return tp.sub.x(); }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "aaa.npkg")
                && buildThirdPartyPackage(pkgOut, "bbb.npkg");
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the duplicate-package fixture could not be built");
        QVERIFY2(!res.ok,
            "two packages offering the same member must fail the build");
        QVERIFY2(containsError(res.errors, "Duplicate package 'tp.sub'"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors, "aaa.npkg' and"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors, "bbb.npkg'."),
            joinErrors(res.errors).c_str());
    }

    //A program package is a run-time closure, not a library import
    //surface. It may carry a copy of tp.sub beside the real library
    //package; compile-time discovery must ignore that copy rather than
    //diagnosing two independent providers.
    void programPackageDoesNotDuplicateLibraryMembers()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.sub;\n"
            "int main() { return tp.sub.x(); }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "aaa-library.npkg")
                && buildProgramPackageCarryingTpSub(
                    pkgOut, "zzz-program.npkg");
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the library/program package fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "a program closure must not duplicate a library provider").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "the library-backed program must execute cleanly").c_str());
        QVERIFY2(run.exitValue == 7, "the real library provider returns 7");
    }

    //Without a library package, the same member inside a program
    //package does not satisfy an import. This pins the classification
    //itself, rather than merely suppressing the duplicate diagnostic.
    void programPackageIsNotAnImportProvider()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.sub;\n"
            "int main() { return tp.sub.x(); }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildProgramPackageCarryingTpSub(pkgOut, "program.npkg");
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the program package fixture could not be built");
        QVERIFY2(!res.ok, "a program closure must not satisfy an import");
        QVERIFY2(containsError(res.errors, "Module 'tp.sub' not found"),
            joinErrors(res.errors).c_str());
    }

    //The wildcard collector shares the same role boundary. A program
    //closure carrying tp.sub contributes no candidates, so the wildcard
    //keeps the ordinary zero-match diagnosis.
    void programPackageDoesNotSatisfyWildcardImport()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.*;\n"
            "int main() { return 0; }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildProgramPackageCarryingTpSub(pkgOut, "program.npkg");
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the program package fixture could not be built");
        QVERIFY2(!res.ok, "a program closure must not satisfy a wildcard import");
        QVERIFY2(containsError(res.errors,
            "No modules matched import 'tp.*'."), joinErrors(res.errors).c_str());
    }

    //The diagnostic-fold probe also sees only library packages. Without an
    //import, a member copied into a program closure must not make tp.sub
    //look like an importable module and offer an unusable import remedy.
    void programPackageDoesNotMakeModuleKnowable()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "int main()\n"
            "{\n"
            "    return tp.sub.x();\n"
            "}\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildProgramPackageCarryingTpSub(pkgOut, "program.npkg");
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the program package fixture could not be built");
        QVERIFY2(!res.ok, "an unknown unimported chain must fail");
        QVERIFY2(!containsError(res.errors,
            "Module 'tp.sub' is not imported."), joinErrors(res.errors).c_str());
    }

    //A package on the search path that failed to open is the likeliest
    //reason a name has no home, so the not-found report names it: the
    //compile-time mirror of the run-time closure walk's unreadable-
    //package note (NoteTargetNotFound).
    void notFoundNotesUnreadablePackages()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import nosuch;\n"
            "int main() { return 0; }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            std::ofstream out(pkgOut / "bad.npkg",
                std::ios::binary | std::ios::trunc);
            out << "not a package";
            fixtureOk = out.good();
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the unreadable package fixture could not be built");
        QVERIFY2(!res.ok, "an import nothing answers for must fail the build");
        QVERIFY2(containsError(res.errors, "Module 'nosuch' not found"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors, "Note: package"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors, "bad.npkg' could not be opened."),
            joinErrors(res.errors).c_str());
    }

    //The same note on the discovery phase's homeless-mirror report: a
    //package member's records name a module no artifact answers for
    //(it compiled against a stub that ships nowhere), and the search
    //dir's other package failed to open — the report says so instead
    //of leaving the missing module unexplained.
    void homelessMirrorNameNotesUnreadablePackages()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import ghosty;\n"
            "int main() { return ghosty.g(); }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            std::ofstream out(pkgOut / "bad.npkg",
                std::ios::binary | std::ios::trunc);
            out << "not a package";
            fixtureOk = out.good() && buildGhostImportPackage(pkgOut);
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the ghost-import fixture could not be built");
        QVERIFY2(!res.ok,
            "a mirror name nothing answers for must fail the build");
        QVERIFY2(containsError(res.errors, "Module 'ghost' not found"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors, "bad.npkg' could not be opened."),
            joinErrors(res.errors).c_str());
    }

    //A single-segment third-party package reads "Package" (an external
    //.ncu reads "Module"): the kind test shares the knowability rule the
    //fold uses.
    void thirdPartySingleSegmentReadsPackage()
    {
        GateProjectOptions opts;
        opts.withThirdPartySource = true;
        opts.szMainBody =
            "int main()\n"
            "{\n"
            "    return tp.top();\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "the unimported package call must fail");
        QVERIFY2(containsError(res.errors,
            "Package 'tp' is not imported. Add 'import tp;'"),
            ("a source-provided package must read Package, not Module; "
             "errors: " + joinErrors(res.errors)).c_str());
    }

    //A misspelled child under an imported parent: nothing importable
    //ends at subb, so the chain is the parent's member problem — not an
    //import remedy for a package that does not exist.
    void thirdPartyTypoChildNamesTheMember()
    {
        GateProjectOptions opts;
        opts.withThirdPartySource = true;
        opts.szMainBody =
            "import tp;\n"
            "int main()\n"
            "{\n"
            "    return tp.subb.Fn.f();\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "the typo'd child chain must fail");
        QVERIFY2(!containsError(res.errors, "is not imported"),
            ("with the parent imported, a typo'd child is a member "
             "problem, not an import problem; errors: "
             + joinErrors(res.errors)).c_str());
        //The first error is the callee miss (a call-position miss fires
        //the invoke channel, not the member channel); the incompatible
        //type line carries the full chain, so the misspelled segment is
        //visible and the fold kept it out of import remedies.
        QVERIFY2(containsError(res.errors,
            "Incompatible type \"tp.subb.Fn.f()\"."),
            ("the diagnostic must carry the chain through the "
             "misspelled segment; errors: " + joinErrors(res.errors))
                .c_str());
    }

    //The declaration position through a class: the qualified type's
    //module path overshoots into Fn, and the fold must stop at tp.sub
    //(the exact-name advice import tp.sub.Fn is refused by the compiler
    //itself). Whether Fn is a type stays unknowable until the package is
    //imported, so the import remedy is the honest first answer.
    void thirdPartyTypeThroughClassFoldsToPackage()
    {
        GateProjectOptions opts;
        opts.withThirdPartySource = true;
        opts.szMainBody =
            "import tp;\n"
            "int main()\n"
            "{\n"
            "    tp.sub.Fn.Inner v;\n"
            "    return 0;\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok, "the through-class qualified type must fail");
        QVERIFY2(containsError(res.errors,
            "Module 'tp.sub' is not imported. Add 'import tp.sub;'"),
            ("the type-position diagnostic must fold to the submodule; "
             "errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(!containsError(res.errors, "'tp.sub.Fn' is not imported"),
            ("the class segment must not be named as a module; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //The remedy the fold suggests must itself work: the wildcard opens
    //the submodule subtree (discovery inlines tp/sub.n) and the class
    //static resolves through the qualified chain (compile-level pin; the
    //execute-level leg is the artifact packaging story, not this fix).
    void thirdPartySubmoduleWildcardRemedyBuilds()
    {
        GateProjectOptions opts;
        opts.withThirdPartySource = true;
        opts.szMainBody =
            "import tp;\n"
            "import tp.sub.*;\n"
            "int main()\n"
            "{\n"
            "    return tp.sub.Fn.f();\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(res.ok, ("the wildcard remedy must build; errors: "
            + joinErrors(res.errors)).c_str());
    }

    //D7: files of the TU's own directory are implicitly imported.
    void sameDirectoryAutoImported()
    {
        auto res = buildGateProject({
            "int main() { return 0; }\n"});
        QVERIFY2(res.ok, "import-free project must build");
        QVERIFY(res.builder->Registry().IsModuleImported(0, "extra"));
    }

    //§5.3: single-file mode has no project context, so a dotted import
    //can never resolve — spec §7 module-not-found wording.
    void dottedImportSingleFileModeFails()
    {
        auto path = writeTempSource("t_dotted.n",
            "import utils.helper;\n"
            "int main() { return 0; }\n");
        QVERIFY2(!path.empty(), "temp source could not be written");
        const auto outcome = compile("dotted_solo_test", {path},
            std::string());
        QVERIFY2(!outcome.ok, "dotted import must fail in single-file mode");
        QVERIFY2(containsError(outcome.errors,
            "Module 'utils.helper' not found. Check the project "
            "Sources list or -I import path."),
            "dotted import must get the module-not-found diagnostic");
    }

    //A single-segment import that is neither builtin, project module,
    //nor a loadable .ncu gets the spec §7 module-not-found wording.
    void unknownImportFails()
    {
        auto res = buildGateProject({
            "import nosuch;\n"
            "int main() { return 0; }\n"});
        //Rule out a scaffold infrastructure failure first, so the
        //needle check below cannot mask it.
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok, "unknown import must fail the build");
        QVERIFY2(containsError(res.errors,
            "Module 'nosuch' not found. Check the project "
            "Sources list or -I import path."),
            "unknown import must get the module-not-found diagnostic");
    }

    //A single-segment import whose name exists only as a directory
    //(utils/helper.n is on disk, but there is no utils.n) is not a
    //module: spec §7 module-not-found wording, naming the name.
    void directoryOnlyNameImportFails()
    {
        auto res = buildGateProject({
            "import utils;\n"
            "int main() { return 0; }\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok,
            "an import naming a bare directory must fail the build");
        QVERIFY2(containsError(res.errors,
            "Module 'utils' not found"),
            "the not-found diagnostic must name the directory-only name");
    }

    //Duplicate and overlapping imports are idempotent: exact, wildcard
    //and repeated forms union into one gate.
    void duplicateImportIdempotent()
    {
        auto res = buildGateProject({
            "import lib;\n"
            "import lib;\n"
            "import utils.*;\n"
            "import utils.helper;\n"
            "int main() { return 0; }\n"});
        QVERIFY2(res.ok, "duplicate imports must build");
        const ModuleRegistry& reg = res.builder->Registry();
        QVERIFY(reg.IsModuleImported(0, "lib"));
        QVERIFY(reg.IsModuleImported(0, "utils.helper"));
        //Registry-level idempotence: exactly ONE external entry exists
        //for 'lib' no matter how often the import is repeated.
        size_t libEntryCount = 0;
        for (uint32_t i = 0; i < reg.ModuleCount(); ++i)
        {
            if (reg.ModulePathOf(i) == "lib")
                ++libEntryCount;
        }
        QCOMPARE(libEntryCount, size_t(1));
    }

    //Importing one's own module path (self-import) and the same-directory
    //peer is harmless: the names just join the gate, resolution is
    //unchanged (spec §4 keeps duplicate/self references idempotent).
    void selfImportAndNeighborImportCoexist()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import main;\n"
            "import extra;\n"
            "int main() { return extra(); }\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "self-import plus same-directory import must build and "
            "execute").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 9,
            "extra() must still resolve to the same-directory peer (9)");
    }

    //IsKnownModule covers both kinds of registry entries — project
    //modules and external .ncu names — and nothing else.
    void knownModuleTruthTable()
    {
        auto res = buildGateProject({
            "import utils.helper;\n"
            "import lib;\n"
            "int main() { return 0; }\n"});
        QVERIFY2(res.ok, "project + external imports must build");
        const ModuleRegistry& reg = res.builder->Registry();
        QVERIFY(reg.IsKnownModule("utils.helper"));
        QVERIFY(reg.IsKnownModule("lib"));
        QVERIFY(!reg.IsKnownModule("nosuch"));
    }

    //C1 regression: the imported add() stub must be owned by an
    //EXTERNAL registry entry (never a TU directory).
    void externalStubOwnersTagged()
    {
        auto res = buildGateProject({
            "import lib;\n"
            "int main() { return 0; }\n"});
        QVERIFY2(res.ok, "external-import project must build");
        const ModuleRegistry& reg = res.builder->Registry();
        bool found = false;
        for (const auto& member : res.builder->TreeRootView().Members())
        {
            if (member.Name() == "add" && member.Kind() == NK_Function)
            {
                const uint32_t owner = reg.OwnerOf(member);
                QVERIFY(owner != ModuleRegistry::NO_OWNER);
                QVERIFY(reg.IsExternal(owner));
                found = true;
            }
        }
        QVERIFY2(found, "the imported add() stub must reach the root");
    }

    //Two external .ncu modules exporting the same function name: the
    //second module's stub must not gain a second root entry (one 'add'
    //stays) but must still land in its own module's stub table —
    //qualified calls resolve through the stub table, never through the
    //shared root.
    void externalStubTableCompleteOnNameClash()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import lib;\n"
            "import lib2;\n"
            "int main() { return 0; }\n";
        opts.withTwinLib = true;
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok, "twin-lib project must build");
        const ModuleRegistry& reg = res.builder->Registry();
        size_t rootAddCount = 0;
        for (const auto& member : res.builder->TreeRootView().Members())
        {
            if (member.Name() == "add" && member.Kind() == NK_Function)
                ++rootAddCount;
        }
        QCOMPARE(rootAddCount, size_t(1));

        const uint32_t libIdx = moduleIndexOfPath(reg, "lib");
        const uint32_t lib2Idx = moduleIndexOfPath(reg, "lib2");
        QVERIFY(libIdx != ModuleRegistry::NO_OWNER);
        QVERIFY(lib2Idx != ModuleRegistry::NO_OWNER);
        QVERIFY(reg.IsExternal(libIdx));
        QVERIFY(reg.IsExternal(lib2Idx));
        const std::vector<SnFunction*> libStubs =
            reg.ModuleFunctions("lib", "add");
        const std::vector<SnFunction*> lib2Stubs =
            reg.ModuleFunctions("lib2", "add");
        QVERIFY2(!libStubs.empty(), "lib must expose its own add stub");
        QVERIFY2(!lib2Stubs.empty(), "lib2 stub table must be complete");
        QVERIFY(libStubs.front() != lib2Stubs.front());
        QCOMPARE(reg.OwnerOf(*lib2Stubs.front()), lib2Idx);
    }

    //F18: MergeTransUnits tags every merged TU member with its owning
    //module BEFORE the merge erases the unit boundary — top-level
    //functions/classes and container members alike (a member's tag lands
    //at member level, not on the container alone). The resolver-context
    //view follows the parent chain: any descendant of main resolves to
    //main's index. (The nested-`namespace` half this slot used to carry
    //is gone with the shell syntax; the class is the surviving container.)
    void ownerTagsTopLevelAndMemberNodes()
    {
        //main.n: int main + class Cfg; helper.n: int help +
        //class widget { public int size }.
        GateProjectOptions opts;
        opts.szMainBody =
            "class Cfg {\n"
            "    public int size;\n"
            "}\n"
            "int main() { return 0; }\n";
        opts.szHelperBody =
            "int help() { return 3; }\n"
            "class widget {\n"
            "    public int size;\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok, "project with classes must build");
        const ModuleRegistry& reg = res.builder->Registry();
        const uint32_t mainIdx = moduleIndexOfPath(reg, "main");
        const uint32_t helperIdx = moduleIndexOfPath(reg, "utils.helper");
        QVERIFY(mainIdx != ModuleRegistry::NO_OWNER);
        QVERIFY(helperIdx != ModuleRegistry::NO_OWNER);

        const SnNamespace& rootView = res.builder->TreeRootView();
        const SnField* pMainFunc =
            findMember(rootView.Members(), NK_Function, "main");
        const SnField* pCfg =
            findMember(rootView.Members(), NK_ClassDecl, "Cfg");
        const SnField* pWidget =
            findMember(rootView.Members(), NK_ClassDecl, "widget");
        const SnField* pHelp =
            findMember(rootView.Members(), NK_Function, "help");
        QVERIFY2(pMainFunc != nullptr, "main must reach the merged root");
        QVERIFY2(pCfg != nullptr, "Cfg must reach the merged root");
        QVERIFY2(pWidget != nullptr, "widget must reach the merged root");
        QVERIFY2(pHelp != nullptr, "help must reach the merged root");
        QCOMPARE(reg.OwnerOf(*pMainFunc), mainIdx);
        QCOMPARE(reg.OwnerOf(*pCfg), mainIdx);
        QCOMPARE(reg.OwnerOf(*pWidget), helperIdx);
        QCOMPARE(reg.OwnerOf(*pHelp), helperIdx);

        //Member-level resolution inside a class container (the F18
        //point): the tag lives on the class itself — direct class members
        //carry no owner of their own (only namespace members were tagged
        //recursively, and the shell syntax is gone) — so the descendant
        //resolves through the ancestor chain.
        const auto& widget = static_cast<const SnClassDecl&>(*pWidget);
        const SnField* pSize =
            findMember(widget.Members(), NK_ClassField, "size");
        QVERIFY2(pSize != nullptr, "size must reach the widget class");
        QCOMPARE(reg.OwnerOf(*pWidget), helperIdx);
        QCOMPARE(reg.OwnerOfContext(*pSize), helperIdx);

        //Any node of main's body carries main's owner through the
        //ancestor chain.
        const auto& mainFunc = static_cast<const SnFunction&>(*pMainFunc);
        QVERIFY2(mainFunc.Body() != nullptr, "main must have a body");
        QCOMPARE(reg.OwnerOfContext(*mainFunc.Body()), mainIdx);
    }

    //Task 3 review follow-up: the project branch of ModuleFunctions
    //(dead production code until the owner tags landed) returns the
    //same-name functions OWNED by the module — a same-name function in
    //another module is excluded. helper's help() takes no parameters,
    //main's help(int) takes one (distinct signatures keep the duplicate
    //checker out of the picture; the param count tells them apart).
    void moduleFunctionsProjectBranch()
    {
        auto res = buildGateProject({
            "int help(int x) { return x; }\n"
            "int main() { return 0; }\n"});
        QVERIFY2(res.ok, "two-module overload project must build");
        const ModuleRegistry& reg = res.builder->Registry();
        const uint32_t mainIdx = moduleIndexOfPath(reg, "main");
        const uint32_t helperIdx = moduleIndexOfPath(reg, "utils.helper");
        QVERIFY(mainIdx != ModuleRegistry::NO_OWNER);
        QVERIFY(helperIdx != ModuleRegistry::NO_OWNER);

        const std::vector<SnFunction*> helperHelp =
            reg.ModuleFunctions("utils.helper", "help");
        QVERIFY2(helperHelp.size() == 1,
            "utils.helper must expose exactly its own help");
        QVERIFY(helperHelp.front()->Params().size() == 0);
        QCOMPARE(reg.OwnerOf(*helperHelp.front()), helperIdx);

        //Same name, other module: main gets its own overload only.
        const std::vector<SnFunction*> mainHelp =
            reg.ModuleFunctions("main", "help");
        QVERIFY2(mainHelp.size() == 1,
            "main must expose exactly its own help");
        QVERIFY(mainHelp.front()->Params().size() == 1);
        QCOMPARE(reg.OwnerOf(*mainHelp.front()), mainIdx);
    }

    //Task 4 review follow-up: the NO_OWNER contract has a positive side -
    //a node nobody tagged (the unit root is never a merge member) reports
    //NO_OWNER for both OwnerOf and OwnerOfContext instead of an index
    //that would silently pass a gate.
    void noOwnerForUntaggedNodes()
    {
        auto res = buildGateProject(
            {"int main() { return 0; }\n"});
        QVERIFY2(res.ok, "import-free project must build");
        const ModuleRegistry& reg = res.builder->Registry();
        const SnNamespace& rootView = res.builder->TreeRootView();
        QCOMPARE(reg.OwnerOf(rootView), ModuleRegistry::NO_OWNER);
        QCOMPARE(reg.OwnerOfContext(rootView), ModuleRegistry::NO_OWNER);
    }

    //Task 3 review follow-up: a source stem containing a dot ("my.lib.n")
    //would register as module path "my.lib" while DirectoryOf reports "my"
    //- the same-directory set and the `import my.*;` wildcard surface
    //would both silently mis-include it. Reject the file name up front.
    void dottedStemSourceRejected()
    {
        auto dir = nlang::test::ScratchDir("nlang_proj_dotted_stem");
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "main.n", std::ios::binary)
            << "int main() { return 0; }\n";
        std::ofstream(dir / "my.lib.n", std::ios::binary)
            << "int f() { return 1; }\n";
        const auto outcome = compile("dotted_stem_test",
            {(dir / "main.n").string(), (dir / "my.lib.n").string()},
            dir.string());
        QVERIFY2(!outcome.ok, "dotted stem must fail the build");
        QVERIFY2(containsError(outcome.errors, "my.lib"),
            "the diagnostic must name the offending stem");
    }

    //--- Task 5: module-qualified call resolution (spec section 6.2) ---

    //import utils.helper; makes utils.helper.help() resolve to helper's
    //own help() through the module table.
    void qualifiedCrossDirectoryCall()
    {
        auto res = buildGateProject({
            "import utils.helper;\n"
            "int main() { return utils.helper.help(); }\n"});
        QVERIFY2(res.ok, "qualified cross-directory call must build");
    }

    //import lib; makes lib.add(2,3) bind the external stub - the same
    //qualified form as project modules.
    void qualifiedExternalCall()
    {
        auto res = buildGateProject({
            "import lib;\n"
            "int main() { return lib.add(2, 3); }\n"});
        QVERIFY2(res.ok, "qualified external call must build");
    }

    //D7: the own directory is implicitly imported, so extra.f() resolves
    //without any import statement.
    void qualifiedSameDirectoryWithoutImport()
    {
        GateProjectOptions opts;
        opts.szMainBody = "int main() { return extra.f(); }\n";
        opts.szExtraBody = "int f() { return 7; }\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok, "same-directory qualified call must build");
    }

    //D5 recursion carries over to qualified calls: the wildcard covers
    //the nested module path, so utils.sub.deep.deep() resolves.
    void qualifiedWildcardReachable()
    {
        auto res = buildGateProject({
            "import utils.*;\n"
            "int main() { return utils.sub.deep.deep(); }\n"});
        QVERIFY2(res.ok, "wildcard-imported qualified call must build");
    }

    //Spec section 7 row 1: a known module path that this TU did not
    //import gets the not-imported wording - and nothing else, in
    //particular no spurious "Cannot resolve the field" for the path.
    void qualifiedWithoutImportRejected()
    {
        auto res = buildGateProject({
            "int main() { return utils.helper.help(); }\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok, "unimported qualified call must fail the build");
        QVERIFY2(containsError(res.errors,
            "Module 'utils.helper' is not imported. Add 'import "
            "utils.helper;' (or 'import utils.*;') at the top of this "
            "file."),
            "must get the spec section 7 not-imported diagnostic");
        QVERIFY2(!containsError(res.errors, "Cannot resolve the field"),
            "the module gate must consume the chain without a spurious "
            "identifier diagnostic");
    }

    //Spec section 7 row 1, three-segment shape (D12): the wildcard in the
    //suggestion is the PARENT prefix, not the full path and not the first
    //segment - utils.sub.deep.deepFn() without an import must point at
    //'import utils.sub.*;'.
    void qualifiedThreeSegmentWithoutImportRejected()
    {
        auto res = buildGateProject({
            "int main() { return utils.sub.deep.deepFn(); }\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok, "unimported three-segment call must fail");
        QVERIFY2(containsError(res.errors,
            "Module 'utils.sub.deep' is not imported"),
            "the diagnostic must name the full three-segment module path");
        QVERIFY2(containsError(res.errors,
            "(or 'import utils.sub.*;')"),
            "the wildcard suggestion must use the parent prefix (D12)");
    }

    //Spec section 6.2: a leftmost identifier resolving as a class keeps
    //the normal (class) path - the module fallback must not fire, even
    //with a module literally named after the class (utils2/MyClass.n,
    //same method name m) inside the build. 0.9.10: type-name-qualified
    //static calls compile and run, so the discriminating assertion is
    //that the class path owns the chain end to end - the build succeeds
    //and no module-table diagnostic is logged (a fallback capture would
    //either log one or bind the other module's m()).
    void classStaticWinsOverModule()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "class MyClass {\n"
            "    public static int m() { return 5; }\n"
            "}\n"
            "int main() { return MyClass.m(); }\n";
        opts.withUtils2MyClass = true;
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(res.ok,
            "a type-name-qualified static call must compile (0.9.10)");
        QVERIFY2(res.errors.empty(),
            "the class path must own the chain at resolve time: no "
            "module-table diagnostic may appear");
    }

    //Spec section 6.2 last line: a class shadowing a module path's first
    //segment owns the chain, and when the class path then fails the error
    //notes the conflicting module path. The class lacks the chained member
    //so the class path fails outright (a member that RESOLVES would let
    //the invoke fall through to the still-global bare pool - Task 6
    //narrows it - and the build would succeed).
    void classModuleConflictHint()
    {
        auto res = buildGateProject({
            "import utils.helper;\n"
            "class utils {\n"
            "    public int size;\n"
            "}\n"
            "int main() { return utils.helper.help(); }\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok, "class-shadowed chain must fail to resolve");
        QVERIFY2(containsError(res.errors,
            "(note: a module path 'utils.helper' exists; module access "
            "requires an import and qualification)"),
            "the class/module conflict note must be appended");
    }

    //0.9.12 D4: the note may only claim a path that IS a module path.
    //A failing name that is merely a strict prefix of one (bare "utils"
    //while the build knows "utils.helper") must stay silent — the prefix
    //match logged "a module path 'utils' exists", naming a path that
    //exists nowhere. The exact-match positive half is pinned by
    //classModuleConflictHint above (the chain "utils.helper" equals the
    //module path, so the note still fires there).
    void moduleHintOnlyForExactModulePath()
    {
        auto res = buildGateProject({
            "int main() { return utils.gone(); }\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok, "the unresolvable chain must fail the build");
        QVERIFY2(containsError(res.errors,
            "Cannot resolve the field: utils."),
            "the chain must die on the unresolvable head");
        QVERIFY2(!containsError(res.errors, "(note: a module path"),
            "a strict prefix of a module path must not fire the note");
    }

    //0.13.1a: an unresolved identifier's own rejection must carry the
    //source position. The not-found fallback used to log "Cannot
    //resolve the field" with NO location, so for `return
    //undefined_name;` the only positioned line was the return-check
    //echo; suppressing that echo as redundant (generic-creation
    //diagnostics) left the IDE compile log with nothing navigable —
    //error navigation degraded to nothing, and the journey test even
    //crashed building a cursor from the absent "(line" block. The
    //primary diagnostic must be positioned itself.
    void unresolvedNameErrorCarriesPosition()
    {
        auto res = buildGateProject({
            "int main() {\n"
            "    return undefined_name;\n"
            "}\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok, "the unresolved name must fail the build");
        QVERIFY2(containsError(res.errors,
            "Cannot resolve the field: undefined_name."),
            "the named diagnosis must be present");
        QVERIFY2(res.logger->locatedError(
            "Cannot resolve the field: undefined_name."),
            "the not-resolved diagnostic must carry the source position");
    }

    //--- Executed qualified paths (review I2) --------------------------
    //The qualified-path tests above are compile-only; the C1 review bug
    //(a module-qualified call returning func<...> was emitted as a bound
    //method reference and crashed at runtime) compiled cleanly, so these
    //siblings load the built .ncu and run main(). T1-T3 cover the three
    //shapes (int return / func return / void statement form); T4-T7 pin
    //the m12 shadowing rule and the diagnostic contracts.

    //T1: an int-returning qualified call executes and its value flows
    //into main's exit code.
    void qualifiedIntReturnCallExecuted()
    {
        auto run = runGateProject({
            "import utils.helper;\n"
            "int main() { return utils.helper.help(); }\n"});
        QVERIFY2(run.ok, runFailureText(run,
            "qualified int call must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 3, "main must return help()'s value");
    }

    //T2 (review C1): a qualified call whose callee returns func<int,int,int>
    //(params first, return last -> (int,int)->int) is a CALL in value
    //position. The Phase 13 bound-reference arm in VmBackend only fits
    //value-position references (Inner is an identifier), so this used to
    //emit OP_MakeBoundFunc over a never-emitted receiver and crashed with
    //"null receiver in method reference".
    void qualifiedFuncReturnCallExecuted()
    {
        GateProjectOptions opts;
        opts.szHelperBody =
            "int sub(int a, int b) { return a - b; }\n"
            "func<int, int, int> pick() { return sub; }\n";
        opts.szMainBody =
            "import utils.helper;\n"
            "int main()\n"
            "{\n"
            "    func<int, int, int> f = utils.helper.pick();\n"
            "    return f(2, 3) + 5;\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "qualified func-returning call must build and execute")
            .c_str());
        QVERIFY2(run.runtimeError.empty(),
            "a qualified call must be emitted as a call, not a bound "
            "reference");
        QVERIFY2(run.exitValue == 4, "(2-3)+5 must come back through f");
    }

    //T3: a void-returning qualified call in statement form (here with a
    //reference formal, the only way a void function can have an effect).
    void qualifiedVoidCallExecuted()
    {
        GateProjectOptions opts;
        opts.szHelperBody =
            "void set42(int& v) { v = 42; }\n";
        opts.szMainBody =
            "import utils.helper;\n"
            "int main()\n"
            "{\n"
            "    int v = 0;\n"
            "    utils.helper.set42(v);\n"
            "    return v;\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "qualified void call must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 42, "the reference write must be visible");
    }

    //T4 (review I1, m12 flagship): a FUNCTION named like the module
    //path's first segment (here same-dir utils() in extra.n, an implicit
    //import) must not shadow the path - m12 excludes function candidates
    //from the priority probe, so only class/local/field shapes decline.
    void moduleNameNotShadowedByFunction()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import utils.helper;\n"
            "int main() { return utils.helper.help(); }\n";
        opts.szExtraBody = "int utils() { return 5; }\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "a same-name function must not shadow the module path's "
            "first segment (m12)").c_str());
        QVERIFY2(run.exitValue == 3, "the call must reach helper.help()");
    }

    //T5 (review I3): overloads inside an imported module are selected by
    //the argument list, matching the bare-call contract.
    void sameModuleOverloadSelectedByArgs()
    {
        GateProjectOptions opts;
        opts.szHelperBody =
            "int pick(int a) { return a + 100; }\n"
            "int pick(int a, int b) { return a + b; }\n";
        opts.szMainBody =
            "import utils.helper;\n"
            "int main()\n"
            "{\n"
            "    return utils.helper.pick(7) + utils.helper.pick(2, 3);\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "qualified overload calls must build and execute").c_str());
        QVERIFY2(run.exitValue == 112, "107 + 5: each arity picks its own");
    }

    //T6 (review I3): wrong arguments against an imported module report
    //the same incompatibility diagnostic as the bare path.
    void qualifiedWrongArgsDiagnostic()
    {
        auto res = buildGateProject({
            "import utils.helper;\n"
            "int main() { return utils.helper.help(1, 2, 3); }\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok, "wrong-arg qualified call must fail the build");
        QVERIFY2(containsError(res.errors,
            "is not compatible with the declaration"),
            "the diagnostic must match the bare-path wording");
    }

    //T7 (review I3): a local variable named like the module path's first
    //segment DOES shadow it (m12 excludes only functions) - the chain
    //then resolves against the variable and must decline there.
    void localVariableShadowsModulePath()
    {
        auto res = buildGateProject({
            "import utils.helper;\n"
            "int main()\n"
            "{\n"
            "    int utils = 3;\n"
            "    return utils.helper.help();\n"
            "}\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok,
            "a local shadowing the first segment must decline the chain "
            "(a working shadow makes the call resolve and the build "
            "succeed)");
        QVERIFY2(!res.errors.empty(), "a diagnostic must be logged");
        QVERIFY2(!containsError(res.errors,
            "Module 'utils.helper' is not imported"),
            "the module gate must stay silent: the path IS imported, the "
            "decline happens in normal member resolution");
    }

    //--- Task 6: bare-pool narrowing (spec §7, D1/D7) -------------------

    //Spec §7: a bare call to a function that only exists in another
    //directory is rejected with the dedicated visibility wording - and
    //no second generic "does not exist" or "not compatible" report at
    //the invoke layer behind it. The unresolved call's type is the
    //upstream error itself: the return statement's cast check stays
    //silent on it (no follow-on "Incompatible type" echo), so the full
    //diagnostic set is exactly one line.
    void bareCrossDirectoryRejected()
    {
        auto res = buildGateProject({
            "int main() { return help(); }\n"});
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok, "bare cross-directory call must fail the build");
        QVERIFY2(containsError(res.errors,
            "Function 'help' is not visible here. It lives in module "
            "'utils.helper'. Add an explicit import "
            "('import utils.helper;') or qualify the call "
            "('utils.helper.help')."),
            "must get the spec section 7 visibility diagnostic");
        QVERIFY2(!containsError(res.errors,
            "does not exist or is not accessible"),
            "the hint must replace the generic not-found report");
        QVERIFY2(!containsError(res.errors,
            "is not compatible with the declaration"),
            "the hint must replace the generic incompatibility report");
        QVERIFY2(!containsError(res.errors, "Incompatible type"),
            "no follow-on echo for an expression whose type never "
            "resolved (the named diagnostic is the answer)");
        QVERIFY2(res.errors.size() == 1, joinErrors(res.errors).c_str());
    }

    //D7: the own directory stays bare-visible - two root files keep
    //calling each other without any import statement.
    void bareSameDirectoryStillWorks()
    {
        GateProjectOptions opts;
        opts.szMainBody = "int main() { return extra(); }\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "same-directory bare call must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 9, "extra() must return 9");
    }

    //v0.12.7 V1: an explicit import admits the external .ncu module's
    //members to the bare pool too (one rule for libraries, project
    //modules and externals alike) - the bare add(2, 3) now builds and
    //runs (the pre-V1 qualified-only expectation is superseded).
    void bareCrossModuleRejected()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import lib;\n"
            "int main() { return add(2, 3); }\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "bare external call must build and execute after the "
            "explicit import").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 5, "lib.add(2, 3) must compute 5");
    }

    //T4 sibling pinning m12 from the other side. extra.n is a
    //same-directory peer, so D7 keeps it bare-visible and the narrowing
    //does NOT remove it - the original T4 probe (module path vs same-name
    //function) still sees the function and declines into the module path.
    //This variant uses main's OWN same-name function instead, so the bare
    //pool composition is irrelevant: the probe sees a function candidate,
    //misses, and the module path must still win. Same mechanism as the
    //original T4, giving the rule double coverage from both sides.
    void moduleNameNotShadowedByOwnModuleFunction()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import utils.helper;\n"
            "int utils() { return 5; }\n"
            "int main()\n"
            "{\n"
            "    if (utils() != 5) { return 99; }\n"
            "    return utils.helper.help();\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "an own-module same-name function must not shadow the module "
            "path's first segment (m12)").c_str());
        QVERIFY2(run.exitValue == 3,
            "the bare utils() call must resolve to the own function (99 "
            "sentinel) and the qualified call must reach helper.help()");
    }

    //D6/spec section 7 row 2: built-in packages are gated like any
    //module - io/math/fs calls without the import are rejected with the
    //package wording, one representative call per package.
    void builtinPackageRequiresImport()
    {
        const struct GateCase
        {
            const char* szNs;
            const char* szCall;
        } cases[] = {
            {"io", "io.printLine(\"x\")"},
            {"math", "math.sqrt(4.0)"},
            {"fs", "fs.exists(\"a\")"},
        };
        for (const GateCase& gateCase : cases)
        {
            const std::string body = "int main() { " +
                std::string(gateCase.szCall) + "; return 0; }\n";
            auto res = buildGateProject({body.c_str()});
            QVERIFY2(res.builder != nullptr,
                "gate scaffold failed before the gate stage");
            QVERIFY2(!res.ok,
                "an unimported builtin package call must fail the build");
            const std::string needle = std::string("Package '") +
                gateCase.szNs + "' is not imported. Add 'import " +
                gateCase.szNs + ";' at the top of this file.";
            QVERIFY2(containsError(res.errors, needle.c_str()),
                ("missing not-imported diagnostic for " +
                    std::string(gateCase.szCall) + ": " +
                    joinErrors(res.errors)).c_str());
            QVERIFY2(!containsError(res.errors,
                    "Unknown standard library function"),
                "the gate must fire before the stdlib table lookup");
            QVERIFY2(!containsError(res.errors, "Cannot resolve the field"),
                "the builtin gate must consume the chain without a spurious "
                "identifier diagnostic");
        }
    }

    //D6: with the import the package call resolves and executes exactly
    //as before the gate - executed (not compile-only) so a consumed-but
    //-never-emitted member cannot silently pass.
    void builtinPackageImportedWorks()
    {
        auto run = runGateProject({
            "import io;\n"
            "import math;\n"
            "int main()\n"
            "{\n"
            "    io.printLine(\"x\");\n"
            "    if (math.sqrt(4.0) != 2.0) { return 7; }\n"
            "    return 0;\n"
            "}\n"});
        QVERIFY2(run.ok, runFailureText(run,
            "imported builtin package must build and run").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 0,
            "io.printLine must run and math.sqrt(4.0) must equal 2.0");
    }

    //--- Task 8: owner-aware duplicate check (spec section 3.2) --------

    //Same-name same-signature functions in DIFFERENT directories never
    //conflict: their qualified paths differ and the bare pools are
    //disjoint. Pinned by execution: the bare f(1) in main must bind its
    //own directory's f (x+1 -> 2); binding the helper's f would give 100.
    void crossDirectorySameNameCoexist()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "int f(int x) { return x + 1; }\n"
            "int main() { return f(1); }\n";
        opts.szHelperBody = "int f(int x) { return x + 99; }\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "cross-directory same-signature functions must coexist")
            .c_str());
        QVERIFY2(!containsError(run.errors,
                "conflicts with an existing definition"),
            "cross-directory same-signature functions must not be "
            "reported as duplicate definitions");
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 2,
            "the bare f(1) must bind the local f (1+1=2); the helper's "
            "f would return 100");
    }

    //A local function and an imported .ncu stub with the same name and
    //signature coexist. The bare call binds the LOCAL one (v0.12.7 V4
    //tie-break: this TU's own definitions shadow imported ones at equal
    //distance - asserted by execution); the qualified form compiles
    //alongside it, never executed here.
    void localAndImportedSameNameCoexist()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import lib;\n"
            "int add(int a, int b) { return a * 10 + b; }\n"
            "int main()\n"
            "{\n"
            "    if (add(1, 2) != 12) { return 7; }\n"
            "    return 0;\n"
            "}\n"
            "int useLib() { return lib.add(2, 3); }\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "a local function and an imported same-signature stub must "
            "coexist").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 0,
            "the bare add(1, 2) must bind the local add (12); the lib "
            "stub computes 3, tripping the 7 guard");
        QVERIFY2(!containsError(run.errors,
                "conflicts with an existing definition"),
            "the local/imported pair must not be reported as duplicates");
    }

    //The coexistence is scoped by directory: two same-signature same-name
    //functions in the SAME directory are still a real redefinition.
    //(Regression pin: green before AND after the owner-aware gate.)
    void sameDirectorySameNameStillConflicts()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "int f(int x) { return x + 1; }\n"
            "int main() { return 0; }\n";
        opts.szExtraBody = "int f(int x) { return x + 2; }\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            "gate scaffold failed before the gate stage");
        QVERIFY2(!res.ok,
            "same-directory duplicate signatures must fail the build");
        QVERIFY2(containsError(res.errors,
            "conflicts with an existing definition"),
            "the legacy duplicate-definition diagnostic must stay");
    }

    //FUNCTION-PAIR GATE: the exemption is for functions only. Classes
    //stay globally visible (spec section 5.5), so cross-directory
    //same-name classes keep the legacy name-equality conflict.
    //Phase 5 design §3 superseded the legacy spec-5.5 rule: two same-name
    //CLASSES in different packages coexist (utils.helper.widget vs
    //main.widget — qualified identity), each keeping its own layout. The
    //conflict this slot used to pin survives in the same bare pool only
    //(dup_type's same-TU pair; Task 5's rb3/Object pins).
    void crossDirectorySameNameClassesCoexist()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "class widget {\n"
            "    public int size;\n"
            "}\n"
            "int main() { return 0; }\n";
        opts.szHelperBody =
            "class widget {\n"
            "    public int size;\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok,
            "cross-directory same-name classes coexist (design §3)");
        const ModuleRegistry& reg = res.builder->Registry();
        const SnNamespace& rootView = res.builder->TreeRootView();
        bool sawMain = false, sawHelper = false;
        for (const auto& member : rootView.Members())
        {
            if (member.Kind() != NK_ClassDecl
                || member.Name() != "widget")
                continue;
            const uint32_t owner = reg.OwnerOf(member);
            if (reg.ModulePathOf(owner) == "main")
                sawMain = true;
            if (reg.ModulePathOf(owner) == "utils.helper")
                sawHelper = true;
        }
        QVERIFY2(sawMain && sawHelper,
            "both widgets are on root, each owned by its own package");
    }

    //Phase 5 R1/D8: the package name is the OWNING unit's path, not any
    //in-file scope chain. Untagged members (built-ins, synthetic generic
    //instantiations) have no package and stay bare.
    void packageOfIsOwnerDerived()
    {
        GateProjectOptions opts;
        opts.szMainBody = "int main() { return 0; }\n";
        opts.szHelperBody = "int help() { return 3; }\n";   //proj/utils/helper.n
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok, "gate project with a cross-directory module must build");
        const ModuleRegistry& reg = res.builder->Registry();
        const SnNamespace& rootView = res.builder->TreeRootView();

        //(a) project member in a nested directory: path "utils.helper",
        //    so the key is utils.helper.help -- the path, not any wrapper.
        QVERIFY(moduleIndexOfPath(reg, "utils.helper") != ModuleRegistry::NO_OWNER);
        const SnField* pHelp = findMember(rootView.Members(), NK_Function, "help");
        QVERIFY2(pHelp != nullptr, "help() must reach the merged root");
        QCOMPARE(reg.PackageOf(*pHelp), std::string("utils.helper"));
        QCOMPARE(reg.QualifiedName(*pHelp), std::string("utils.helper.help"));

        //(b) the root project unit is package "main" (stem of main.n),
        //    so its entry key is main.main -- D13's visible spelling.
        const SnField* pMain = findMember(rootView.Members(), NK_Function, "main");
        QVERIFY(pMain != nullptr);
        QCOMPARE(reg.QualifiedName(*pMain), std::string("main.main"));

        //(d) unowned member degrades to the unqualified name. The merged root
        //    container itself carries no owner tag, so this is the free
        //    NO_OWNER case (a synthetic generic instantiation would do
        //    too, but needs a compile to create). Runs BEFORE (c): that
        //    build resets the process-global AST (InitSyntaxTree), which
        //    frees the tree this rootView points into.
        QCOMPARE(reg.PackageOf(rootView), std::string());
        QCOMPARE(reg.QualifiedName(rootView), rootView.Name());

        //(c) D12 anchor: a stdlib member keeps today's key. `io.printLine`
        //    sits on the root (the shell syntax is gone; the unit root is
        //    the only container) and its owner tag is the unit whose path
        //    is "io" -- same string as the pre-Task-5 shell spelling, so
        //    the two assertions below are verbatim the D12 pin.
        //    Measured fix (round 4): the library unit only reaches the AST
        //    root when it is import-reachable (ModuleBuilder::PrepareUnits ->
        //    DiscoverLibraryUnits, ModuleBuilder.cpp:71), so this case needs
        //    its OWN gate project with `import io;` -- the shared `opts`
        //    above has no import and would leave `io` out of the root,
        //    making the QVERIFY2 below red for a reason unrelated to R1.
        //    ORDERING: this block runs LAST because its build resets the
        //    process-global AST (InitSyntaxTree), which frees the tree the
        //    (a)/(b)/(d) views point into.
        GateProjectOptions ioOpts;
        ioOpts.szMainBody = "import io;\n"
                            "int main() { io.printLine(1); return 0; }\n";
        auto ioRes = buildGateProject(ioOpts);
        QVERIFY2(ioRes.ok, "gate project importing stdlib io must build");
        const ModuleRegistry& ioReg = ioRes.builder->Registry();
        const SnNamespace& ioRoot = ioRes.builder->TreeRootView();
        const SnField* pPrint = findMember(
            ioRoot.Members(), NK_Function, "printLine");
        QVERIFY2(pPrint != nullptr, "io.printLine must be indexed on the root");
        QCOMPARE(ioReg.PackageOf(*pPrint), std::string("io"));
        QCOMPARE(ioReg.QualifiedName(*pPrint), std::string("io.printLine"));
    }

    //Phase 5 §3: two project units sharing a LAST path segment (utils/helper.n
    //and core/helper.n) are two packages, and each one's `help`/`Cfg` keeps
    //its own identity. Shell removal (this task) is what could merge them:
    //both members land on root with equal_range hits, and the only thing
    //telling them apart is the owner tag.
    void sameStemProjectUnitsStayIndependent()
    {
        GateProjectOptions opts;
        opts.withCoreHelper = true;
        opts.szMainBody =
            "import utils.helper;\n"
            "import core.helper;\n"
            "int main() { return utils.helper.help() + core.helper.help(); }\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok, "two same-stem project units must build together");
        const ModuleRegistry& reg = res.builder->Registry();
        QVERIFY(moduleIndexOfPath(reg, "utils.helper") != ModuleRegistry::NO_OWNER);
        QVERIFY(moduleIndexOfPath(reg, "core.helper") != ModuleRegistry::NO_OWNER);
        QVERIFY(moduleIndexOfPath(reg, "utils.helper")
                != moduleIndexOfPath(reg, "core.helper"));
        //Both `help` members are on root now, in the SAME name-dict bucket.
        //A single findMember() hit would be a coin flip -- collect the whole
        //equal_range and check the owner SET (same traversal shape as
        //CompiledInFunctions, ModuleRegistry.cpp:280-311).
        auto range = res.builder->TreeRootView().Members()
                         .NameDict().equal_range("help");
        std::set<std::string> owners;
        for (auto iField = range.first; iField != range.second; ++iField)
            if (iField->second->Kind() == NK_Function)
                owners.insert(reg.ModulePathOf(reg.OwnerOf(*iField->second)));
        QCOMPARE(owners.size(), static_cast<size_t>(2));
        QVERIFY(owners.count("utils.helper") == 1);
        QVERIFY(owners.count("core.helper") == 1);
        //Every hit's key starts with its own package -- no bare `help` left.
        for (auto iField = range.first; iField != range.second; ++iField)
            if (iField->second->Kind() == NK_Function)
                QVERIFY(reg.QualifiedName(*iField->second)
                            .rfind("help", 0) != 0);
    }

    //T2.11 (NCU v2.7): the external type stubs rebuilt from a v2.7 image
    //carry the full member surface the wire describes -- class fields
    //(private included, with access), the static/instance method split,
    //the virtual flag, constructor access, no ghost instance methods for
    //constructors, struct constructors AND struct fields (0.10.14), and
    //the interface instance signature. This pins the CompiledModuleStubMembers
    //rebuild shape against the rlib.n surface (the consumer only imports
    //the lib; member USE resolution is T3's contract).
    void importedTypeStubSurfaceRebuilt()
    {
        GateProjectOptions opts;
        opts.withRichLib = true;
        opts.szMainBody =
            "import rlib;\n"
            "int main() { return 0; }\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok, "project importing the rich lib must build");
        const SnNamespace& rootView = res.builder->TreeRootView();

        //--- class Widget: fields, methods, constructors ----------------
        const SnField* pWidget =
            findMember(rootView.Members(), NK_ClassDecl, "Widget");
        QVERIFY2(pWidget != nullptr, "Widget stub must reach the merged root");
        QVERIFY2(pWidget->ContainFlags(NF_Imported),
            "Widget must be the imported stub, not a source-parsed class");
        const auto& widget = static_cast<const SnClassDecl&>(*pWidget);

        //Own fields land on the stub with their declared access -- the
        //private one included (the consumer enforces visibility in T3).
        const SnField* pSecret =
            findMember(widget.Members(), NK_ClassField, "secret");
        QVERIFY2(pSecret != nullptr, "private field must reach the stub");
        QVERIFY(pSecret->AccessType() == FA_Private);
        const SnField* pSize =
            findMember(widget.Members(), NK_ClassField, "size");
        QVERIFY2(pSize != nullptr, "public field must reach the stub");
        QVERIFY(pSize->AccessType() == FA_Public);

        const SnField* pGetSize =
            findMember(widget.Members(), NK_Function, "getSize");
        QVERIFY2(pGetSize != nullptr, "instance method must reach the stub");
        QVERIFY(pGetSize->AccessType() == FA_Public);
        QVERIFY(!pGetSize->IsStatic());
        QVERIFY(!pGetSize->ContainFlags(NF_Virtual));

        const SnField* pCount =
            findMember(widget.Members(), NK_Function, "count");
        QVERIFY2(pCount != nullptr, "static method must reach the stub");
        QVERIFY(pCount->IsStatic());

        const SnField* pSpeak =
            findMember(widget.Members(), NK_Function, "speak");
        QVERIFY2(pSpeak != nullptr, "virtual method must reach the stub");
        QVERIFY(pSpeak->ContainFlags(NF_Virtual));
        QVERIFY(!pSpeak->IsStatic());

        //Both constructor overloads land exactly once each with their
        //declared access and arity (the method loop skips constructor
        //indices, so no ghost instance method named "Widget" exists).
        size_t ctorPublicOneArg = 0, ctorPrivateNoArg = 0;
        for (const auto& member : widget.Members())
        {
            if (member.Kind() != NK_Function || member.Name() != "Widget")
                continue;
            const auto& ctor = static_cast<const SnFunction&>(member);
            QVERIFY(ctor.Body() == nullptr);
            QVERIFY(!ctor.IsStatic());
            if (member.AccessType() == FA_Public
                && ctor.Params().size() == 1)
                ++ctorPublicOneArg;
            else if (member.AccessType() == FA_Private
                && ctor.Params().size() == 0)
                ++ctorPrivateNoArg;
        }
        QCOMPARE(ctorPublicOneArg, size_t(1));
        QCOMPARE(ctorPrivateNoArg, size_t(1));

        //--- struct Point: constructor stub + rebuilt fields ------------
        const SnField* pPoint =
            findMember(rootView.Members(), NK_StructDecl, "Point");
        QVERIFY2(pPoint != nullptr, "Point stub must reach the merged root");
        QVERIFY(pPoint->ContainFlags(NF_Imported));
        const auto& point = static_cast<const SnStructDecl&>(*pPoint);
        const SnField* pPointCtor =
            findMember(point.Members(), NK_Function, "Point");
        QVERIFY2(pPointCtor != nullptr, "struct constructor must reach the stub");
        QVERIFY(pPointCtor->AccessType() == FA_Public);
        QVERIFY(static_cast<const SnFunction&>(*pPointCtor).Params().size() == 2);
        //0.10.14: struct fields rebuild from the wire too — both fields
        //land on the stub, public (the declaration contract keeps struct
        //members public).
        const SnField* pPointX =
            findMember(point.Members(), NK_StructField, "x");
        QVERIFY2(pPointX != nullptr, "struct field x must reach the stub");
        QVERIFY(pPointX->AccessType() == FA_Public);
        const SnField* pPointY =
            findMember(point.Members(), NK_StructField, "y");
        QVERIFY2(pPointY != nullptr, "struct field y must reach the stub");

        //--- interface Greeter: instance signature ----------------------
        const SnField* pGreeter =
            findMember(rootView.Members(), NK_InterfaceDecl, "Greeter");
        QVERIFY2(pGreeter != nullptr, "Greeter stub must reach the merged root");
        QVERIFY(pGreeter->ContainFlags(NF_Imported));
        const auto& greeter = static_cast<const SnInterfaceDecl&>(*pGreeter);
        const SnField* pGreet =
            findMember(greeter.Members(), NK_Function, "greet");
        QVERIFY2(pGreet != nullptr, "interface signature must reach the stub");
        QVERIFY(pGreet->AccessType() == FA_Public);
        QVERIFY(!pGreet->IsStatic());
        //Interface signatures are not virtual methods of a class stub.
        QVERIFY(!pGreet->ContainFlags(NF_Virtual));
        const auto& greet = static_cast<const SnFunction&>(*pGreet);
        QVERIFY(greet.Body() == nullptr);
        QVERIFY(greet.Params().size() == 1);
        QVERIFY(greet.HasReturn());
    }

    //T5.2 (0.9.12 D-new-10 contract substrate): repeated qualified
    //references to one imported type must bind to the SAME stub node.
    //The contract checker's signature identity (TypeExprsIdentical)
    //compares resolved type-declaration pointers, so a per-occurrence
    //stub copy would silently break cross-module override and
    //implements checks (every consumer signature would differ from the
    //stub signature it is matched against).
    void importedTypeBindsToOneStubNode()
    {
        GateProjectOptions opts;
        opts.withRichLib = true;
        opts.szMainBody =
            "import rlib;\n"
            "int takeA(rlib.Widget w) { return 0; }\n"
            "int takeB(rlib.Widget w, rlib.Widget v) { return 0; }\n"
            "int main() { return 0; }\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.ok, "project importing the rich lib must build");
        const SnNamespace& rootView = res.builder->TreeRootView();

        const SnField* pWidget =
            findMember(rootView.Members(), NK_ClassDecl, "Widget");
        QVERIFY2(pWidget != nullptr, "Widget stub must reach the merged root");
        QVERIFY(pWidget->ContainFlags(NF_Imported));

        const SnField* pTakeA =
            findMember(rootView.Members(), NK_Function, "takeA");
        const SnField* pTakeB =
            findMember(rootView.Members(), NK_Function, "takeB");
        QVERIFY2(pTakeA && pTakeB, "consumer functions must reach the root");
        const auto& a = static_cast<const SnFunction&>(*pTakeA);
        const auto& b = static_cast<const SnFunction&>(*pTakeB);

        //Index-collect via range-for (the ChildFieldList pairing idiom
        //used by the contract checker itself).
        std::vector<const SnFormalParam*> pa, pb;
        for (const auto& p : a.Params()) pa.push_back(&p);
        for (const auto& p : b.Params()) pb.push_back(&p);
        QCOMPARE(pa.size(), size_t(1));
        QCOMPARE(pb.size(), size_t(2));

        //All three rlib.Widget formal types resolve to the one stub.
        const SnField* pW = pa[0]->Type()->Field();
        QVERIFY2(pW != nullptr, "the rlib.Widget formal type must resolve");
        QVERIFY(pW == pWidget);
        QVERIFY(pb[0]->Type()->Field() == pW);
        QVERIFY(pb[1]->Type()->Field() == pW);
    }

    //0.10.14: the struct stub rebuilds its own fields from the wire —
    //names, types, and declaration order (stub order = wire order =
    //producer declaration order, which is what FindFieldOffset counts).
    void importedStructStubRebuildsFields()
    {
        auto dir = nlang::test::ScratchDir("nlang_stub_struct_fields");
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "lib.n", std::ios::binary)
            << "struct Vec {\n"
               "    int x;\n"
               "    float y;\n"
               "    public Vec(int a, float b) { x = a; y = b; }\n"
               "}\n";
        const auto outcome = compile("stub_struct_fields",
            {(dir / "lib.n").string()}, dir.string());
        QVERIFY2(outcome.ok, "producer lib must build clean");
        QCOMPARE(outcome.units.size(), size_t(1));

        //Create the consumer stubs over a fresh runtime tree (the same
        //path ModuleBuilderImports takes for an imported .ncu).
        //v0.16.29 stack form (design §1.3): the consumer stubs live in
        //a LOCAL tree under a CurrentTreeGuard; the scalar
        //pre-binding inside SynthTypeExprFromDesc resolves through
        //the current tree, so a guarded local tree gives bound scalar
        //field types (the old comment's singleton reasons died with
        //the singleton).
        BuildParams params;
        MemLogger logger;
        BuildEnvironment env(params, logger);
        SyntaxTree tree;
        CurrentTreeGuard treeGuard(tree);
        tree.BuildFromRuntime(env);
        CompiledModuleNodeBuilder stubBuilder(tree, "lib");
        stubBuilder.BuildFromCompiledModule(outcome.units[0]);

        const SnField* pVec =
            findMember(tree.Root()->Members(), NK_StructDecl, "Vec");
        QVERIFY2(pVec != nullptr, "Vec stub must reach the consumer root");
        QVERIFY(pVec->ContainFlags(NF_Imported));
        const auto& vec = static_cast<const SnStructDecl&>(*pVec);

        //Type() lives on SnStructField, not the SnField base.
        std::vector<const SnStructField*> fields;
        for (const auto& member : vec.Members())
            if (member.Kind() == NK_StructField)
                fields.push_back(static_cast<const SnStructField*>(&member));
        QCOMPARE(fields.size(), size_t(2));
        QCOMPARE(fields[0]->Name(), std::string("x"));
        QCOMPARE(fields[1]->Name(), std::string("y"));
        //The created type expression is syntactic (SynthTypeExprFromDesc
        //mirrors the parser's shape; the consumer's ResolveDataTypes
        //pass binds named types later — e2e imported_struct_field_*
        //pin the end-to-end typed behavior). Scalars arrive pre-bound:
        //the builtin-kind SnIdentifierExpr ctor keeps the node kind at
        //NK_IdentifierExpr (the parser's shape for every type
        //reference) and points Field() at the builtin type node,
        //exactly like a parsed `int x;` once resolution has run.
        QVERIFY2(fields[0]->Type() != nullptr, "field x must carry a type");
        QVERIFY(fields[0]->Type()->Kind() == NK_IdentifierExpr);
        QVERIFY2(fields[0]->Type()->Field() != nullptr,
            "scalar stub type must be pre-bound to its builtin type");
        QVERIFY(fields[0]->Type()->Field()->Kind() == NK_Int32);
        QVERIFY(fields[1]->Type() != nullptr);
        QVERIFY(fields[1]->Type()->Kind() == NK_IdentifierExpr);
        QVERIFY(fields[1]->Type()->Field() != nullptr);
        QVERIFY(fields[1]->Type()->Field()->Kind() == NK_Float);
    }

    //0.10.14: the enum stub rebuilds value members (sparse gaps
    //skipped, member value = table index) and member methods with their
    //declared access — and the enum's methods are NOT promoted to free
    //stubs (the double creation the enum import corrects).
    void importedEnumStubRebuildsMembersAndMethods()
    {
        auto dir = nlang::test::ScratchDir("nlang_stub_enum");
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "lib.n", std::ios::binary)
            << "enum Color {\n"
               "    Red, Green = 5, Blue;\n"
               "    public int rank() { return this; }\n"
               "    private int hidden() { return 0; }\n"
               "}\n";
        const auto outcome = compile("stub_enum",
            {(dir / "lib.n").string()}, dir.string());
        QVERIFY2(outcome.ok, "producer lib must build clean");
        QCOMPARE(outcome.units.size(), size_t(1));

        //Local guarded tree, same reason as importedStructStubRebuildsFields.
        BuildParams params;
        MemLogger logger;
        BuildEnvironment env(params, logger);
        SyntaxTree tree;
        CurrentTreeGuard treeGuard(tree);
        tree.BuildFromRuntime(env);
        CompiledModuleNodeBuilder stubBuilder(tree, "lib");
        stubBuilder.BuildFromCompiledModule(outcome.units[0]);

        const SnField* pColor =
            findMember(tree.Root()->Members(), NK_EnumDecl, "Color");
        QVERIFY2(pColor != nullptr, "Color stub must reach the consumer root");
        QVERIFY(pColor->ContainFlags(NF_Imported));
        const auto& color = static_cast<const SnEnumDecl&>(*pColor);

        std::vector<const SnEnumMember*> values;
        for (const auto& member : color.Members())
            values.push_back(&member);
        QCOMPARE(values.size(), size_t(3));
        QCOMPARE(values[0]->Name(), std::string("Red"));
        QCOMPARE(values[0]->Value(), 0);
        QCOMPARE(values[1]->Name(), std::string("Green"));
        QCOMPARE(values[1]->Value(), 5);   //sparse gap: value = table index
        QCOMPARE(values[2]->Name(), std::string("Blue"));
        QCOMPARE(values[2]->Value(), 6);

        std::vector<const SnFunction*> methods;
        for (const auto& method : color.Methods())
            methods.push_back(&method);
        QCOMPARE(methods.size(), size_t(2));
        QCOMPARE(methods[0]->Name(), std::string("rank"));
        QCOMPARE(static_cast<int>(methods[0]->AccessType()),
            static_cast<int>(FA_Public));
        QCOMPARE(methods[1]->Name(), std::string("hidden"));
        QCOMPARE(static_cast<int>(methods[1]->AccessType()),
            static_cast<int>(FA_Private));

        //Free-stub filter: the enum's methods stay owned by the enum.
        QVERIFY2(findMember(tree.Root()->Members(), NK_Function, "rank")
            == nullptr, "enum method must not be promoted to a free stub");
    }

    //v0.13.1 D7: a template row's stub rebuilds as a generic declaration —
    //isTemplate and the type-parameter names ride the class record, and a
    //T-typed signature synthesizes the parameter-name identifier (not the
    //int32 placeholder), so the consumer can instantiate the template
    //without the producer source (e2e proj_generic_sourceless pins the
    //end-to-end shape).
    void importedTemplateStubCarriesTypeParams()
    {
        auto dir = std::filesystem::temp_directory_path()
            / "nlang_stub_template";
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "lib.n", std::ios::binary)
            << "class Box<T> {\n"
               "    public T item;\n"
               "    public Box(T v) { item = v; }\n"
               "    public T get() { return item; }\n"
               "}\n";
        const auto outcome = compile("stub_template",
            {(dir / "lib.n").string()}, dir.string());
        QVERIFY2(outcome.ok, "producer lib must build clean");
        QCOMPARE(outcome.units.size(), size_t(1));

        //Local guarded tree, same reason as
        //importedStructStubRebuildsFields.
        BuildParams params;
        MemLogger logger;
        BuildEnvironment env(params, logger);
        SyntaxTree tree;
        CurrentTreeGuard treeGuard(tree);
        tree.BuildFromRuntime(env);
        CompiledModuleNodeBuilder stubBuilder(tree, "lib");
        stubBuilder.BuildFromCompiledModule(outcome.units[0]);

        const SnField* pBox =
            findMember(tree.Root()->Members(), NK_ClassDecl, "Box");
        QVERIFY2(pBox != nullptr, "Box stub must reach the consumer root");
        QVERIFY(pBox->ContainFlags(NF_Imported));
        const auto& box = static_cast<const SnClassDecl&>(*pBox);
        QVERIFY2(box.IsGenericDeclaration(),
            "the template stub must rebuild as a generic declaration");
        QCOMPARE(box.TypeParamNames().size(), size_t(1));
        QCOMPARE(box.TypeParamNames().front(), std::string("T"));

        //The T-typed method's return type synthesizes the parameter-name
        //leaf in the PARSER-CANONICAL shape (SnNameExpr wrapping the
        //identifier, NamedLeafExpr) — one name-leaf shape for every
        //template member type, source or stub, so shape-sensitive
        //consumers (the generic creation's SubstituteTypeExpr, the
        //resolution passes) read a single surface. The consumer's
        //resolver binds the inner identifier to the placeholder through
        //the stub's own declaration (BindTypeParamPlaceholderIfAny).
        const SnFunction* pGet = nullptr;
        for (const auto& member : box.Members())
            if (member.Kind() == NK_Function && member.Name() == "get")
                pGet = static_cast<const SnFunction*>(&member);
        QVERIFY2(pGet != nullptr, "the get() stub must rebuild");
        QVERIFY2(pGet->HasReturn(), "get() must carry a return type");
        const auto* pRetName =
            dynamic_cast<const SnNameExpr*>(pGet->ReturnType());
        QVERIFY2(pRetName != nullptr,
            "the T return must rebuild in the parser-canonical name shape");
        const auto* pRetId =
            dynamic_cast<const SnIdentifierExpr*>(pRetName->Expr());
        QVERIFY2(pRetId != nullptr, "the name leaf must wrap an identifier");
        QCOMPARE(pRetId->Name(), std::string("T"));

        //Same for the T-typed field (the wire leaf carries the ordinal;
        //the stub names it from the owning row's typeParamNames).
        const SnClassField* pItem = nullptr;
        for (const auto& member : box.Members())
            if (member.Kind() == NK_ClassField && member.Name() == "item")
                pItem = static_cast<const SnClassField*>(&member);
        QVERIFY2(pItem != nullptr, "the item stub must rebuild");
        const auto* pFieldName =
            dynamic_cast<const SnNameExpr*>(pItem->Type());
        QVERIFY2(pFieldName != nullptr,
            "the T field type must rebuild in the parser-canonical shape");
        const auto* pFieldId =
            dynamic_cast<const SnIdentifierExpr*>(pFieldName->Expr());
        QVERIFY2(pFieldId != nullptr,
            "the field's name leaf must wrap an identifier");
        QCOMPARE(pFieldId->Name(), std::string("T"));
    }

    //v0.13.14 (T8, D5 shape: templateFlag cleared on a template row):
    //both flag bytes are legal wire bytes, so the loader must accept the
    //forged image and the consumer must behave DEFINED on it — the stub
    //rebuilds a plain class (no generic declaration), every T leaf in
    //the member signatures degrades to the int32 pre-bound placeholder
    //(the null typeParamNames arm of the stub synthesizer), and the
    //loader stamps no member record generic (the stamping loop follows
    //the flag, so no function value demands an instantiation row).
    void forgedTemplateFlagClearedDegradesMembers()
    {
        auto dir = std::filesystem::temp_directory_path()
            / "nlang_stub_forge_flag_clear";
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "lib.n", std::ios::binary)
            << "class Box<T> {\n"
               "    public T item;\n"
               "    public Box(T v) { item = v; }\n"
               "    public T get() { return item; }\n"
               "}\n";
        const auto outcome = compile("stub_forge_flag_clear",
            {(dir / "lib.n").string()}, dir.string());
        QVERIFY2(outcome.ok, "producer lib must build clean");
        QCOMPARE(outcome.units.size(), size_t(1));

        //Surgery on the real product: clear the template flag. The
        //type-parameter names ride the tail unconditionally and stay.
        CompiledModule forged = std::move(outcome.units[0]);
        const int boxIdx = findClassRowByLeaf(forged.classes, "Box");
        QVERIFY2(boxIdx >= 0, "the Box row must exist in the product");
        QVERIFY2(forged.classes[boxIdx].isTemplate,
            "the genuine product must carry the template flag set");
        forged.classes[boxIdx].isTemplate = false;

        CompiledModule loaded;
        std::string loadError;
        QVERIFY2(loadUnitThroughWire("stub_forge_flag_clear", forged,
                    loaded, loadError),
            "the loader must accept the cleared flag (a legal byte)");
        const int loadedBox = findClassRowByLeaf(loaded.classes, "Box");
        QVERIFY2(loadedBox >= 0, "the forged row must survive the wire");
        QVERIFY(!loaded.classes[loadedBox].isTemplate);

        //Stub rebuild over the loaded module (local guarded tree, same
        //reason as importedTemplateStubCarriesTypeParams).
        BuildParams params;
        MemLogger logger;
        BuildEnvironment env(params, logger);
        SyntaxTree tree;
        CurrentTreeGuard treeGuard(tree);
        tree.BuildFromRuntime(env);
        CompiledModuleNodeBuilder stubBuilder(tree, "lib");
        stubBuilder.BuildFromCompiledModule(loaded);

        const SnField* pBox =
            findMember(tree.Root()->Members(), NK_ClassDecl, "Box");
        QVERIFY2(pBox != nullptr, "Box stub must reach the consumer root");
        const auto& box = static_cast<const SnClassDecl&>(*pBox);
        QVERIFY2(!box.IsGenericDeclaration(),
            "the cleared flag must rebuild a plain class");

        //Every T leaf degrades to the int32 pre-bound placeholder: the
        //field type and the get() return are bare nodes of kind NK_Int32,
        //not the parser-canonical name shape the intact row rebuilds.
        const SnClassField* pItem = nullptr;
        const SnFunction* pGet = nullptr;
        for (const auto& member : box.Members())
        {
            if (member.Kind() == NK_ClassField && member.Name() == "item")
                pItem = static_cast<const SnClassField*>(&member);
            if (member.Kind() == NK_Function && member.Name() == "get")
                pGet = static_cast<const SnFunction*>(&member);
        }
        QVERIFY2(pItem != nullptr, "the item stub must rebuild");
        QVERIFY2(pItem->Type()->Kind() == NK_IdentifierExpr
              && pItem->Type()->Field() != nullptr
              && pItem->Type()->Field()->Kind() == NK_Int32,
            "the T field type must degrade to the int32 placeholder");
        QVERIFY2(pGet != nullptr, "the get() stub must rebuild");
        QVERIFY2(pGet->ReturnType()->Kind() == NK_IdentifierExpr
              && pGet->ReturnType()->Field() != nullptr
              && pGet->ReturnType()->Field()->Kind() == NK_Int32,
            "the T return must degrade to the int32 placeholder");

        //No member record loses its genericity: the function table
        //carries isGeneric per record (the v2.17 byte, stamped by the
        //producer's FillGenericRecordMeta) — a channel independent of
        //the class-row flag this surgery touched. The cleared row only
        //changes the STUB shape; a function value from the row still
        //demands an instantiation descriptor at the VM (a refusal, not
        //corruption).
        for (uint16_t idx : loaded.classes[loadedBox].methodIndices)
            QVERIFY2(loaded.functions[idx].isGeneric,
                "member records keep their own serialized generic flag");
        for (uint16_t idx : loaded.classes[loadedBox].constructorIndices)
            QVERIFY2(loaded.functions[idx].isGeneric,
                "ctor records keep their own serialized generic flag");
    }

    //v0.13.14 (T8, D5 shape: templateFlag set on a non-template row):
    //the forged row impersonates a template — the stub rebuilds a
    //generic declaration over the phantom parameter (the consumer treats
    //the row exactly as a template row), and the loader stamps every
    //member record generic with the phantom names (so any function value
    //from the row demands an instantiation row — a refusal, not
    //corruption). The concrete member signatures rebuild unchanged.
    void forgedTemplateFlagSetStampsPhantomTemplate()
    {
        auto dir = std::filesystem::temp_directory_path()
            / "nlang_stub_forge_flag_set";
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "lib.n", std::ios::binary)
            << "class Plain {\n"
               "    public int item;\n"
               "    public int get() { return item; }\n"
               "}\n";
        const auto outcome = compile("stub_forge_flag_set",
            {(dir / "lib.n").string()}, dir.string());
        QVERIFY2(outcome.ok, "producer lib must build clean");
        QCOMPARE(outcome.units.size(), size_t(1));

        //Surgery: raise the template flag and plant the phantom
        //parameter name — the tail a real template row carries.
        CompiledModule forged = std::move(outcome.units[0]);
        const int plainIdx = findClassRowByLeaf(forged.classes, "Plain");
        QVERIFY2(plainIdx >= 0, "the Plain row must exist in the product");
        QVERIFY2(!forged.classes[plainIdx].isTemplate,
            "the genuine product must carry the template flag clear");
        forged.classes[plainIdx].isTemplate = true;
        forged.classes[plainIdx].typeParamNames = {"T"};

        CompiledModule loaded;
        std::string loadError;
        QVERIFY2(loadUnitThroughWire("stub_forge_flag_set", forged,
                    loaded, loadError),
            "the loader must accept the raised flag (a legal byte)");
        const int loadedPlain = findClassRowByLeaf(loaded.classes, "Plain");
        QVERIFY2(loadedPlain >= 0, "the forged row must survive the wire");

        BuildParams params;
        MemLogger logger;
        BuildEnvironment env(params, logger);
        SyntaxTree tree;
        CurrentTreeGuard treeGuard(tree);
        tree.BuildFromRuntime(env);
        CompiledModuleNodeBuilder stubBuilder(tree, "lib");
        stubBuilder.BuildFromCompiledModule(loaded);

        const SnField* pPlain =
            findMember(tree.Root()->Members(), NK_ClassDecl, "Plain");
        QVERIFY2(pPlain != nullptr, "Plain stub must reach the consumer root");
        const auto& plain = static_cast<const SnClassDecl&>(*pPlain);
        QVERIFY2(plain.IsGenericDeclaration(),
            "the forged row must rebuild as a generic declaration");
        QCOMPARE(plain.TypeParamNames().size(), size_t(1));
        QCOMPARE(plain.TypeParamNames().front(), std::string("T"));

        //The concrete signatures stay concrete: int leaves rebuild as
        //the pre-bound int32, no phantom substitution.
        const SnClassField* pItem = nullptr;
        const SnFunction* pGet = nullptr;
        for (const auto& member : plain.Members())
        {
            if (member.Kind() == NK_ClassField && member.Name() == "item")
                pItem = static_cast<const SnClassField*>(&member);
            if (member.Kind() == NK_Function && member.Name() == "get")
                pGet = static_cast<const SnFunction*>(&member);
        }
        QVERIFY2(pItem != nullptr, "the item stub must rebuild");
        QVERIFY2(pItem->Type()->Kind() == NK_IdentifierExpr
              && pItem->Type()->Field() != nullptr
              && pItem->Type()->Field()->Kind() == NK_Int32,
            "the int field type must stay the pre-bound int32");
        QVERIFY2(pGet != nullptr, "the get() stub must rebuild");
        QVERIFY2(pGet->ReturnType()->Kind() == NK_IdentifierExpr
              && pGet->ReturnType()->Field() != nullptr
              && pGet->ReturnType()->Field()->Kind() == NK_Int32,
            "the int return must stay the pre-bound int32");

        //Every member record carries the generic stamp with the phantom
        //names — the runtime consequence of the impersonation.
        for (uint16_t idx : loaded.classes[loadedPlain].methodIndices)
        {
            QVERIFY2(loaded.functions[idx].isGeneric,
                "the raised flag must stamp member records generic");
            QCOMPARE(loaded.functions[idx].typeParamNames.size(), size_t(1));
        }
        for (uint16_t idx : loaded.classes[loadedPlain].constructorIndices)
        {
            QVERIFY2(loaded.functions[idx].isGeneric,
                "the raised flag must stamp ctor records generic");
            QCOMPARE(loaded.functions[idx].typeParamNames.size(), size_t(1));
        }
    }

    //v0.13.14 (T8, D5 shape: bad type-parameter ordinal): an ordinal
    //byte past the declared parameter count is a legal wire byte the
    //loader cannot reject (ordinal validity is consumer context), so the
    //stub synthesizer's bounds arm owns the verdict — the forged leaf
    //degrades to the int32 pre-bound placeholder while every intact
    //leaf of the same row keeps the parser-canonical name shape.
    void forgedTypeParamOrdinalDegradesLeafToPlaceholder()
    {
        auto dir = std::filesystem::temp_directory_path()
            / "nlang_stub_forge_ordinal";
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "lib.n", std::ios::binary)
            << "class Box<T> {\n"
               "    public T item;\n"
               "    public Box(T v) { item = v; }\n"
               "    public T get() { return item; }\n"
               "}\n";
        const auto outcome = compile("stub_forge_ordinal",
            {(dir / "lib.n").string()}, dir.string());
        QVERIFY2(outcome.ok, "producer lib must build clean");
        QCOMPARE(outcome.units.size(), size_t(1));

        //Surgery: push the item field's T leaf ordinal past the row's
        //one declared parameter.
        CompiledModule forged = std::move(outcome.units[0]);
        const int boxIdx = findClassRowByLeaf(forged.classes, "Box");
        QVERIFY2(boxIdx >= 0, "the Box row must exist in the product");
        const CompiledClass& boxRow = forged.classes[boxIdx];
        size_t itemSlot = boxRow.fieldNames.size();
        for (size_t i = 0; i < boxRow.fieldNames.size(); ++i)
            if (boxRow.fieldNames[i] == "item")
                itemSlot = i;
        QVERIFY2(itemSlot < boxRow.fieldNames.size(),
            "the item field must exist in the product");
        QVERIFY2(itemSlot < boxRow.fieldTypeDescs.size()
              && boxRow.fieldTypeDescs[itemSlot].kind == RTK_TypeParam
              && boxRow.fieldTypeDescs[itemSlot].typeParamOrdinal == 0,
            "the genuine product must carry the T leaf at ordinal 0");
        forged.classes[boxIdx].fieldTypeDescs[itemSlot].typeParamOrdinal = 7;

        CompiledModule loaded;
        std::string loadError;
        QVERIFY2(loadUnitThroughWire("stub_forge_ordinal", forged,
                    loaded, loadError),
            "the loader must accept the forged ordinal (a legal byte)");
        const int loadedBox = findClassRowByLeaf(loaded.classes, "Box");
        QVERIFY2(loadedBox >= 0, "the forged row must survive the wire");

        BuildParams params;
        MemLogger logger;
        BuildEnvironment env(params, logger);
        SyntaxTree tree;
        CurrentTreeGuard treeGuard(tree);
        tree.BuildFromRuntime(env);
        CompiledModuleNodeBuilder stubBuilder(tree, "lib");
        stubBuilder.BuildFromCompiledModule(loaded);

        const SnField* pBox =
            findMember(tree.Root()->Members(), NK_ClassDecl, "Box");
        QVERIFY2(pBox != nullptr, "Box stub must reach the consumer root");
        const auto& box = static_cast<const SnClassDecl&>(*pBox);
        QVERIFY2(box.IsGenericDeclaration(),
            "the intact row must still rebuild as a generic declaration");

        //Per-leaf degrade: the forged item leaf falls to the int32
        //placeholder while the intact get() return keeps the
        //parser-canonical T name shape.
        const SnClassField* pItem = nullptr;
        const SnFunction* pGet = nullptr;
        for (const auto& member : box.Members())
        {
            if (member.Kind() == NK_ClassField && member.Name() == "item")
                pItem = static_cast<const SnClassField*>(&member);
            if (member.Kind() == NK_Function && member.Name() == "get")
                pGet = static_cast<const SnFunction*>(&member);
        }
        QVERIFY2(pItem != nullptr, "the item stub must rebuild");
        QVERIFY2(pItem->Type()->Kind() == NK_IdentifierExpr
              && pItem->Type()->Field() != nullptr
              && pItem->Type()->Field()->Kind() == NK_Int32,
            "the forged-ordinal leaf must degrade to the int32 placeholder");
        QVERIFY2(pGet != nullptr, "the get() stub must rebuild");
        const auto* pRetName =
            dynamic_cast<const SnNameExpr*>(pGet->ReturnType());
        QVERIFY2(pRetName != nullptr,
            "the intact T return must keep the parser-canonical name shape");
        const auto* pRetId =
            dynamic_cast<const SnIdentifierExpr*>(pRetName->Expr());
        QVERIFY2(pRetId != nullptr,
            "the name leaf must wrap an identifier");
        QCOMPARE(pRetId->Name(), std::string("T"));
    }

    //The template-signature leaf contract, enforced by assertion at the
    //substitution entry and the stub creation (TemplateSignatureLeaves.h):
    //a bare identifier leaf in a template member type must be a pre-bound
    //builtin (resolved to an SnBuiltinDataType); a named reference
    //arrives wrapped in SnNameExpr (NamedLeafExpr). A bare UNRESOLVED
    //identifier is the divergent creation that once cloned every non-T
    //signature of a stub template as void — these tests pin the
    //contract predicate itself, shape by shape.
    void templateLeafContract_acceptsCanonicalShapes()
    {
        //v0.16.29 (design §1.3): the hand-built leaves ask the mirror
        //reverse lookups — the SnIdentifierExpr NodeKind ctor resolves
        //its builtin through the current tree — and no builder is in
        //scope in this slot, so it primes a local tree first (the
        //refNoOpClassification priming shape, Task 3). The priming
        //mirrors die at slot end; the slots after this one build real
        //builders whose lifetime guards install their own mirror sets.
        BuildParams primingParams;
        MemLogger primingLogger;
        BuildEnvironment primingEnv(primingParams, primingLogger);
        SyntaxTree primingTree;
        CurrentTreeGuard primingGuard(primingTree);
        primingTree.BuildFromRuntime(primingEnv);
        CompiledModuleNodeLocation loc(std::string("t"));
        //Pre-bound builtin leaves (the SnIdentifierExpr NodeKind ctor).
        auto* pPrebound = new SnIdentifierExpr(NK_Int32, loc);
        QVERIFY(TemplateSignatureLeavesAreCanonical(pPrebound));
        delete pPrebound;
        auto* pVoid = new SnIdentifierExpr(NK_Void, loc);
        QVERIFY(TemplateSignatureLeavesAreCanonical(pVoid));
        delete pVoid;
        //A wrapped name, resolved or not, is canonical — the parser
        //shape (NamedLeafExpr); resolution may legitimately still be
        //pending when the creation substitutes a template member.
        auto* pWrapped = new SnNameExpr(
            new SnIdentifierExpr(new std::string("T"), loc), loc);
        QVERIFY(TemplateSignatureLeavesAreCanonical(pWrapped));
        delete pWrapped;
        //A qualified path is a composite shape with its own documented
        //creation-failure diagnostic ("cannot carry") — not this contract.
        auto* pQualified = new SnQualifiedTypeExpr(
            std::string("c"), std::string("S"), loc);
        QVERIFY(TemplateSignatureLeavesAreCanonical(pQualified));
        delete pQualified;
        //Containers recurse: canonical leaves inside stay canonical.
        auto* pArgs = new std::vector<SnFieldExpr*>();
        pArgs->push_back(new SnIdentifierExpr(NK_Int32, loc));
        auto* pGeneric = new SnGenericTypeExpr(
            new SnNameExpr(
                new SnIdentifierExpr(new std::string("List"), loc), loc),
            pArgs, loc);
        QVERIFY(TemplateSignatureLeavesAreCanonical(pGeneric));
        delete pGeneric;
        auto* pArray = new SnArrayTypeExpr(
            new SnIdentifierExpr(NK_Int32, loc), loc, 1);
        QVERIFY(TemplateSignatureLeavesAreCanonical(pArray));
        delete pArray;
    }

    void templateLeafContract_rejectsDivergentBareLeaves()
    {
        CompiledModuleNodeLocation loc(std::string("t"));
        //THE bug class: an unqualified-name leaf is a divergent creation — the
        //substitution entry must never receive it (it once cloned every
        //non-T signature of a stub template as void).
        auto* pBare = new SnIdentifierExpr(new std::string("T"), loc);
        QVERIFY(!TemplateSignatureLeavesAreCanonical(pBare));
        delete pBare;
        //The contract reaches through containers too — a divergent leaf
        //nested in a generic argument or an array element is rejected.
        auto* pArgs = new std::vector<SnFieldExpr*>();
        pArgs->push_back(
            new SnIdentifierExpr(new std::string("T"), loc));
        auto* pGeneric = new SnGenericTypeExpr(
            new SnNameExpr(
                new SnIdentifierExpr(new std::string("List"), loc), loc),
            pArgs, loc);
        QVERIFY(!TemplateSignatureLeavesAreCanonical(pGeneric));
        delete pGeneric;
        auto* pArray = new SnArrayTypeExpr(
            new SnIdentifierExpr(new std::string("T"), loc), loc, 1);
        QVERIFY(!TemplateSignatureLeavesAreCanonical(pArray));
        delete pArray;
    }

    //0.10.14 (Review Focus #3): the producer-index clamp keeps a table
    //beyond the 16-bit index space on the 0xFFFF fallback — never a
    //wrap into a wrong record.
    void producerIdxClampKeepsFallback()
    {
        QCOMPARE(ProducerIdxClamp(0), uint16_t(0));
        QCOMPARE(ProducerIdxClamp(7), uint16_t(7));
        QCOMPARE(ProducerIdxClamp(0xFFFF), uint16_t(0xFFFF));
        QCOMPARE(ProducerIdxClamp(0x10000), uint16_t(0xFFFF));
    }

    //0.10.14 (spec §7): two overload calls create TWO namespace-level
    //slot records with distinct ownerOrdinals — the FunctionSymbolSlot
    //dedup key already carries the ordinal, so the pair must not
    //collapse into one record.
    void overloadCallsCreateDistinctOrdinalRecords()
    {
        namespace fs = std::filesystem;
        const fs::path root = nlang::test::ScratchDir("nlang_overload_ordinal_records");
        const fs::path src = root / "src";
        const fs::path out = root / "out";
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::create_directories(src, ec);
        fs::create_directories(out, ec);
        auto writeFile = [](const fs::path& file, const char* body)
        {
            std::ofstream s(file, std::ios::binary);
            s << body;
            return s.good();
        };
        //Sealed layout (mirrors the e2e directory-form runner): the
        //producer SOURCE lives in src/, its .ncu artifact in out/. The
        //consumer's only import dir is out/, which carries no .n source,
        //so the producer resolves through the external-stub path (the
        //cross-module package model the spec pins) — never through
        //library-source inlining, where the consumer cannot know the
        //producer's compiled table index and the 0xFFFF fallback keeps
        //today's ambiguity (spec section 6).
        QVERIFY(writeFile(src / "ovlib.n",
            "int ov(int v) { return v + 1; }\n"
            "int ov(double v) { return 100; }\n"));
        QVERIFY(writeFile(src / "main.n",
            "import ovlib;\n"
            "int main() { return ovlib.ov(1) + ovlib.ov(2.5); }\n"));
        //Stage 1: the producer .ncu (module name "ovlib" is unique in
        //this process, so the global ModuleManager never refuses it).
        {
            BuildParams lp;
            lp.m_ImportDirs.clear();
            lp.m_SourceFiles.push_back((src / "ovlib.n").string());
            lp.m_sOutputModule = "ovlib";
            lp.m_sOutputDir = out.string();
            lp.m_sTempDir = out.string();
            lp.m_sStdLibDir = STDLIB_DIR;
            MemLogger ll;
            ModuleBuilder lb(lp, ll);
            bool libOk = false;
            try { libOk = lb.BuildArtifacts(); }
            catch (const std::exception&) { libOk = false; }
            QVERIFY2(libOk, joinErrors(ll.errorsText()).c_str());
        }
        //Stage 2: the consumer — unit images in hand, no artifact write.
        //out/ is the sole import dir (only ovlib.ncu, no ovlib.n).
        BuildParams mp;
        mp.m_ImportDirs.clear();
        mp.m_ImportDirs.push_back(out.string());
        mp.m_SourceFiles.push_back((src / "main.n").string());
        mp.m_sProjectDir = src.string();
        mp.m_sOutputModule = "ovtest";
        mp.m_sOutputDir = out.string();
        mp.m_sTempDir = out.string();
        mp.m_sStdLibDir = STDLIB_DIR;
        MemLogger ml;
        ModuleBuilder mb(mp, ml);
        ModuleBuilder::UnitImages images;
        try { images = mb.BuildUnitImages(); }
        catch (const std::exception& e) { QFAIL(e.what()); }
        QVERIFY2(!images.units.empty(),
            joinErrors(ml.errorsText()).c_str());
        //Collect the ovlib.ov namespace records across every unit
        //image (only main creates them; name is the qualified key).
        int found = 0;
        uint16_t ordinals[2] = {0xFFFF, 0xFFFF};
        for (const auto& u : images.units)
            for (const auto& imp : u.functionImports)
                if (imp.name == "ovlib.ov" && imp.paramCount == 1)
                {
                    QVERIFY2(found < 2, "exactly two records expected");
                    ordinals[found++] = imp.ownerOrdinal;
                }
        QCOMPARE(found, 2);
        QVERIFY2(ordinals[0] != 0xFFFF && ordinals[1] != 0xFFFF,
            "both records carry a real producer table index");
        QVERIFY2(ordinals[0] != ordinals[1],
            "the two overload records carry distinct ordinals");
    }

    //v0.12.5 prelude split: the reserved table names both packages and
    //each embedded source carries its anchor declaration.
    void preludeTableNamesBothPackages()
    {
        QCOMPARE(int(kPreludePackageCount), 2);
        QCOMPARE(std::string(kPreludePackages[0].name),
                 std::string("lang"));
        QCOMPARE(std::string(kPreludePackages[1].name),
                 std::string("containers"));
        QVERIFY2(std::string(kPreludePackages[0].source)
                     .find("class Object") != std::string::npos,
                 "lang source must declare Object");
        QVERIFY2(std::string(kPreludePackages[1].source)
                     .find("class List<T>") != std::string::npos,
                 "containers source must declare List");
    }

    //Explicit prelude imports are legal and dedup against the implicit
    //registration (same contract `import builtins;` had).
    void explicitPreludeImportsDedup()
    {
        auto path = writeTempSource("prelude_dedup.n",
            "import lang;\n"
            "import containers;\n"
            "int main() {\n"
            "    List<int> l = {};\n"
            "    l.add(7);\n"
            "    Exception e = Exception(\"x\");\n"
            "    return l.get(0) + e.message.length();\n"
            "}\n");
        const auto outcome = compile("prelude_dedup_test", {path},
                                     std::string());
        QVERIFY2(outcome.ok, "explicit prelude imports must dedup cleanly");
    }

    //builtins.n retired: the old package name is unknown now.
    void importBuiltinsIsUnknownPackage()
    {
        auto path = writeTempSource("builtins_gone.n",
            "import builtins;\n"
            "int main() { return 0; }\n");
        const auto outcome = compile("builtins_gone_test", {path},
                                     std::string());
        QVERIFY2(!outcome.ok, "import builtins must fail after the split");
    }

    //A project source named lang.n serves as the prelude copy for that
    //build (project-source dedup): the implicit import must skip the
    //stdlib copy AND still reach the other prelude package (containers
    //inlines normally). The project copy must be the complete package
    //— a partial one lacks the String face the build needs — so the
    //embedded prelude source is written verbatim as the project file.
    void projectSourceNamedLangServesAsPrelude()
    {
        auto dir = nlang::test::ScratchDir("nlang_proj_lang");
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "main.n", std::ios::binary)
            << "int main() { Exception e = Exception(\"x\");\n"
               "    List<string> trace = e.backtrace;\n"
               "    return e.message.length() + trace.length(); }\n";
        std::ofstream(dir / "lang.n", std::ios::binary)
            << kLangPreludeSource;
        const auto outcome = compile("proj_lang_test",
            {(dir / "main.n").string(), (dir / "lang.n").string()},
            dir.string());
        QVERIFY2(outcome.ok, "project lang.n must dedup, not collide");
    }

    //v0.12.5 binding rows moved to their declaring packages: a row that
    //stayed under "builtins" compiles fine (the miss degrades to
    //CallNative) and dies only at run time, so pin the table directly.
    void exceptionBindingStaysBare()
    {
        QVERIFY2(LookupIntrinsicId("lang", "Exception/2") != INTR_None,
                 "Exception ctor must bind through the lang package");
        QVERIFY2(LookupIntrinsicId("lang", "Object.toString") != INTR_None,
                 "Object methods must bind through the lang package");
        QVERIFY2(LookupIntrinsicId("lang", "String.substring") != INTR_None,
                 "String methods must bind through the lang package");
        QVERIFY2(LookupIntrinsicId("containers", "List.add") != INTR_None,
                 "List methods must bind through the containers package");
        QVERIFY2(LookupIntrinsicId("containers", "Dict.get") != INTR_None,
                 "Dict methods must bind through the containers package");
        QCOMPARE(LookupIntrinsicId("builtins", "Exception/2"), INTR_None);
        QCOMPARE(LookupIntrinsicId("builtins", "List.add"), INTR_None);
    }

    //--- 0.13.8 Task 4: cross-module access enforcement -----------------
    //
    //The access-surface lib (out/xlib.ncu in the gate shape; two
    //same-directory project units in the source-inline shape) declares
    //private/protected/public free functions plus a private and a
    //public class. Task 1 carried the bytes on the wire (v2.20), Task 3
    //made the stubs carry them; these tests watch the consumer side
    //START admitting everything (RED) and then enforce (GREEN).

    //Source-inline RED witness: the two units share the root namespace,
    //so today the geometric sibling arm (accessor.Parent() ==
    //Parent()) admits the foreign private. After the gate: named
    //denial with the manifest wording.
    void sourceInlineForeignPrivateBareRejected()
    {
        namespace fs = std::filesystem;
        const auto dir = nlang::test::ScratchDir("nlang_access_inline_priv");
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "xlib.n", std::ios::binary)
            << "private int hiddenHelper() { return 1; }\n"
               "public int openHelper() { return 3; }\n";
        std::ofstream(dir / "main.n", std::ios::binary)
            << "int main() { return hiddenHelper(); }\n";
        const auto outcome = compile("access_inline_priv",
            {(dir / "main.n").string(), (dir / "xlib.n").string()},
            dir.string());
        QVERIFY2(!outcome.ok,
            "a bare foreign private call must fail the build");
        QVERIFY2(containsError(outcome.errors, "hiddenHelper"),
            joinErrors(outcome.errors).c_str());
        QVERIFY2(containsError(outcome.errors,
            "does not exist or is not accessible"),
            joinErrors(outcome.errors).c_str());
    }

    void sourceInlineForeignProtectedBareRejected()
    {
        namespace fs = std::filesystem;
        const auto dir = nlang::test::ScratchDir("nlang_access_inline_prot");
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "xlib.n", std::ios::binary)
            << "protected int familyHelper() { return 2; }\n";
        std::ofstream(dir / "main.n", std::ios::binary)
            << "int main() { return familyHelper(); }\n";
        const auto outcome = compile("access_inline_prot",
            {(dir / "main.n").string(), (dir / "xlib.n").string()},
            dir.string());
        QVERIFY2(!outcome.ok,
            "a bare foreign protected call must fail the build");
        QVERIFY2(containsError(outcome.errors, "familyHelper"),
            joinErrors(outcome.errors).c_str());
        //D-2 superseded the 0.13.8 wording here: the flat-directory pool
        //channel is open for the sibling unit, so the refusal is the tier
        //and the diagnosis names it (spec D-2: an out-of-package bare miss
        //gets the module+package explanation whether or not the owner is
        //imported). The private twin above keeps the classic wording.
        QVERIFY2(containsError(outcome.errors,
            "Function 'familyHelper' lives in module 'xlib' but is not "
            "public there; only modules of package 'xlib' may use it "
            "unqualified."),
            joinErrors(outcome.errors).c_str());
    }

    //A bare spelling of a foreign private type must not bind - the
    //root-walk path applies the same verdict (spec D5.2).
    void sourceInlineForeignPrivateTypeRejected()
    {
        namespace fs = std::filesystem;
        const auto dir = nlang::test::ScratchDir("nlang_access_inline_type");
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "xlib.n", std::ios::binary)
            << "private class Vault { int f() { return 4; } }\n";
        std::ofstream(dir / "main.n", std::ios::binary)
            << "int main() { Vault v; return 0; }\n";
        const auto outcome = compile("access_inline_type",
            {(dir / "main.n").string(), (dir / "xlib.n").string()},
            dir.string());
        QVERIFY2(!outcome.ok,
            "a bare foreign private type must fail the build");
        QVERIFY2(containsError(outcome.errors, "Vault"),
            joinErrors(outcome.errors).c_str());
    }

    //Case 7 + case 6 (bare): the gate is foreign-only - the lib's own
    //private use stays admitted, and a foreign PUBLIC member keeps
    //resolving bare. Must pass before AND after.
    void sourceInlineOwnPrivateAndForeignPublicAdmitted()
    {
        namespace fs = std::filesystem;
        const auto dir = nlang::test::ScratchDir("nlang_access_inline_ok");
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "xlib.n", std::ios::binary)
            << "private int hiddenHelper() { return 1; }\n"
               "public int openHelper() { return 3; }\n"
               "public int usePrivate() { return hiddenHelper(); }\n";
        std::ofstream(dir / "main.n", std::ios::binary)
            << "int main() { return usePrivate() + openHelper(); }\n";
        const auto outcome = compile("access_inline_ok",
            {(dir / "main.n").string(), (dir / "xlib.n").string()},
            dir.string());
        QVERIFY2(outcome.ok,
            "own-module private use and foreign public must stay "
            "admitted");
    }

    //v0.13.18 W2: WITHIN its own unit every namespace-scope member is
    //reachable from a class body at its declared tier (manual §3.9.3) —
    //the geometric sibling fallback used to refuse the private and the
    //protected sibling from ctor/method bodies (free bodies always
    //passed). The qualified spelling shares the one admission predicate
    //once a self-import opens the gate (the self edge drops in the cycle
    //pass); the module-variable carrier ($mod_) rides the same arm.
    //Witness: temp/g19/t6/probe_inline (compile rc=0 AND nvm rc=0 on the
    //exact spellings below).
    void sourceInlineOwnTiersFromClassBodyAdmitted()
    {
        namespace fs = std::filesystem;
        const auto dir = nlang::test::ScratchDir("nlang_access_inline_ownbody");
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "xlib.n", std::ios::binary)
            << "import xlib;\n"
               "private int hiddenHelper() { return 1; }\n"
               "protected int familyHelper() { return 2; }\n"
               "int counter = 0;\n"
               "public class Probe {\n"
               "    private int acc;\n"
               "    public Probe() { acc = hiddenHelper(); }\n"
               "    public int bump() {\n"
               "        counter = counter + 1;\n"
               "        return acc + familyHelper() + "
               "xlib.familyHelper() + counter;\n"
               "    }\n"
               "}\n";
        std::ofstream(dir / "main.n", std::ios::binary)
            << "int main() { Probe p = Probe(); return p.bump(); }\n";
        const auto outcome = compile("access_inline_ownbody",
            {(dir / "main.n").string(), (dir / "xlib.n").string()},
            dir.string());
        QVERIFY2(outcome.ok, joinErrors(outcome.errors).c_str());
    }

    //W2 must not widen the foreign side: the geometric-merge trap the
    //OwnerOf discriminator exists for — a source-inline sibling's class
    //body sees the merged root namespace, but OwnerOf says the units
    //differ, so the foreign private stays refused with the classic
    //not-accessible wording (the free-site twin at the top of this block
    //pins the same verdict from a top-level body).
    void sourceInlineForeignPrivateFromClassBodyRejected()
    {
        namespace fs = std::filesystem;
        const auto dir = nlang::test::ScratchDir("nlang_access_inline_forpriv");
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "xlib.n", std::ios::binary)
            << "private int hiddenHelper() { return 1; }\n";
        std::ofstream(dir / "main.n", std::ios::binary)
            << "public class Probe {\n"
               "    public int m() { return hiddenHelper(); }\n"
               "}\n"
               "int main() { Probe p = Probe(); return p.m(); }\n";
        const auto outcome = compile("access_inline_forpriv",
            {(dir / "main.n").string(), (dir / "xlib.n").string()},
            dir.string());
        QVERIFY2(!outcome.ok,
            "a foreign unit's class body must not reach the private");
        QVERIFY2(containsError(outcome.errors, "hiddenHelper"),
            joinErrors(outcome.errors).c_str());
        QVERIFY2(containsError(outcome.errors,
            "does not exist or is not accessible"),
            joinErrors(outcome.errors).c_str());
    }

    //The foreign protected class-body site keeps the D-2 tier wording
    //unchanged (the e2e pin xacc_classbody_foreign_protected covers the
    //package shape; this arm keeps the source-inline shape honest).
    void sourceInlineForeignProtectedFromClassBodyRejected()
    {
        namespace fs = std::filesystem;
        const auto dir = nlang::test::ScratchDir("nlang_access_inline_forprot");
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "xlib.n", std::ios::binary)
            << "protected int familyHelper() { return 2; }\n";
        std::ofstream(dir / "main.n", std::ios::binary)
            << "public class Probe {\n"
               "    public int m() { return familyHelper(); }\n"
               "}\n"
               "int main() { Probe p = Probe(); return p.m(); }\n";
        const auto outcome = compile("access_inline_forprot",
            {(dir / "main.n").string(), (dir / "xlib.n").string()},
            dir.string());
        QVERIFY2(!outcome.ok,
            "a foreign unit's class body must not reach the protected "
            "bare");
        QVERIFY2(containsError(outcome.errors,
            "Function 'familyHelper' lives in module 'xlib' but is not "
            "public there; only modules of package 'xlib' may use it "
            "unqualified."),
            joinErrors(outcome.errors).c_str());
    }

    //Case 1 (external): `import xlib;` admits the names to the bare
    //pool today via the exact-import branch - the gate must still
    //refuse a non-public one.
    void externalForeignPrivateBareRejected()
    {
        GateProjectOptions opts;
        opts.withAccessLib = true;
        opts.szMainBody =
            "import xlib;\n"
            "int main() { return hiddenHelper(); }\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok,
            "a bare imported private call must fail the build");
        QVERIFY2(containsError(res.errors, "hiddenHelper"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors,
            "does not exist or is not accessible"),
            joinErrors(res.errors).c_str());
    }

    //Case 2: the qualified path - ResolveModuleQualifiedCallee never
    //checked access today, so lib.hiddenHelper() compiled cleanly.
    void foreignQualifiedPrivateCallRejected()
    {
        GateProjectOptions opts;
        opts.withAccessLib = true;
        opts.szMainBody =
            "import xlib;\n"
            "int main() { return xlib.hiddenHelper(); }\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok,
            "a qualified foreign private call must fail the build");
        QVERIFY2(containsError(res.errors, "hiddenHelper"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors,
            "does not exist or is not accessible"),
            joinErrors(res.errors).c_str());
    }

    //D-29 rule 1 binds admission on every qualified route, and the module
    //function VALUE form reached ModuleFunctions without the access gate the
    //call form has had since 0.13.8 item 5: the same spelling compiled and
    //ran, returning the private body's value (measured pre-fix on both
    //import arms — the external .ncu stub and the inlined library source;
    //probe temp/t19_fnval_ext/, temp/t19_fnval_src/), while the bare spelling
    //of the same name refused to bind. The qualified spelling may reference
    //only what the bare spelling may reference.
    void foreignQualifiedPrivateFuncValueRejected()
    {
        GateProjectOptions opts;
        opts.withAccessLib = true;
        opts.szMainBody =
            "import xlib;\n"
            "int main()\n"
            "{\n"
            "    func<int> g = xlib.hiddenHelper;\n"
            "    return g();\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok,
            ("a qualified foreign private function value must fail the "
             "build; errors: " + joinErrors(res.errors)).c_str());
        QVERIFY2(containsError(res.errors, "hiddenHelper"),
            joinErrors(res.errors).c_str());
        //Control leg: the public function value keeps working (the gate must
        //not close the whole value route).
        GateProjectOptions openOpts;
        openOpts.withAccessLib = true;
        openOpts.szMainBody =
            "import xlib;\n"
            "int main()\n"
            "{\n"
            "    func<int> g = xlib.openHelper;\n"
            "    return g();\n"
            "}\n";
        auto openRes = buildGateProject(openOpts);
        QVERIFY2(openRes.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(openRes.errors)).c_str());
        QVERIFY2(openRes.ok,
            ("the public function value must still build; errors: "
             + joinErrors(openRes.errors)).c_str());
    }

    //Case 3 (qualified arm): protected follows the same rule.
    void foreignQualifiedProtectedCallRejected()
    {
        GateProjectOptions opts;
        opts.withAccessLib = true;
        opts.szMainBody =
            "import xlib;\n"
            "int main() { return xlib.familyHelper(); }\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok,
            "a qualified foreign protected call must fail the build");
        QVERIFY2(containsError(res.errors, "familyHelper"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors,
            "does not exist or is not accessible"),
            joinErrors(res.errors).c_str());
    }

    //Case 5: a qualified spelling of a foreign private type must not
    //bind (the FindModuleType admission).
    void foreignQualifiedPrivateTypeRejected()
    {
        GateProjectOptions opts;
        opts.withAccessLib = true;
        opts.szMainBody =
            "import xlib;\n"
            "int main()\n"
            "{\n"
            "    xlib.Vault v;\n"
            "    return 0;\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok,
            "a qualified foreign private type must fail the build");
        QVERIFY2(containsError(res.errors, "is not a member of package"),
            joinErrors(res.errors).c_str());
    }

    //Case 8: instance creation over a foreign private type. The
    //language spells construction as a ctor-invoke (no `new` keyword):
    //`xlib.Vault()` routes through TryResolveQualifiedCtorInvoke
    //(ExprResolverNew.cpp's FindModuleType arm), which must apply the
    //same admission.
    void foreignQualifiedCtorRejected()
    {
        GateProjectOptions opts;
        opts.withAccessLib = true;
        opts.szMainBody =
            "import xlib;\n"
            "int main()\n"
            "{\n"
            "    xlib.Vault v = xlib.Vault();\n"
            "    return 0;\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok,
            "new over a foreign private type must fail the build");
        QVERIFY2(containsError(res.errors, "is not a member of package"),
            joinErrors(res.errors).c_str());
    }

    //Case 6 (external): the public surface stays open end to end -
    //qualified type binding, new, and the qualified public call.
    //Must pass before AND after.
    void foreignPublicExternalStillWorks()
    {
        GateProjectOptions opts;
        opts.withAccessLib = true;
        opts.szMainBody =
            "import xlib;\n"
            "int main()\n"
            "{\n"
            "    xlib.OpenBox box = xlib.OpenBox();\n"
            "    return xlib.openHelper();\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "foreign public surface must build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 3, "openHelper() must return 3");
    }

    //Case 9: a consumer-owned declaration shadows the imported
    //namespace-level name - the gate must not touch the own-module
    //binding. Must pass before AND after.
    void ownDeclarationShadowsImportedHelper()
    {
        GateProjectOptions opts;
        opts.withAccessLib = true;
        opts.szMainBody =
            "import xlib;\n"
            "int helper() { return 10; }\n"
            "int main() { return helper(); }\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "the own helper() must shadow the imported one").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 10,
            "the consumer's own helper() must win (10, not 9)");
    }

    //--- 0.13.8 D8.4: same-name types across bare pools -----------------
    //
    //utils/helper.n and core/helper.n each declare the same-named
    //generic family (the DuplicateFieldChecker explicitly permits
    //cross-pool same-name: "utils.helper.Cfg vs core.helper.Cfg ...
    //each keeps its own identity"). Expression-position bare type
    //resolution (annotations, ctor invocations, casts, typeName) must
    //bind the ACCESSOR'S OWN unit's declaration first; the sibling
    //pool's same-name type is reachable only qualified. Today the
    //bare-pool scope hands back the FIRST-REGISTERED same-name child
    //regardless of origin, so the later unit silently binds the
    //earlier one.

    //Runtime witness: each package's tagPipe() folds ITS OWN
    //instantiation spelling, each makePipe() constructs its own, and
    //each castLen() accepts only its own instance.
    void sameNameGenericBindsOwnPoolAtRuntime()
    {
        GateProjectOptions opts;
        opts.withCoreHelper = true;
        //Identical source text in both packages except the len()
        //constant, so a conflation shows as a wrong value, not a
        //compile error.
        opts.szHelperBody =
            "class Pipe<T>\n"
            "{\n"
            "    public T item;\n"
            "    public Pipe(T v) { item = v; }\n"
            "    public int len() { return 3; }\n"
            "}\n"
            "string tagPipe() { return typeName(Pipe<int>); }\n"
            "Object makePipe() { Pipe<int> p = Pipe(3); return p; }\n"
            "int castLen(Object o)\n"
            "{\n"
            "    Pipe<int> p = o as Pipe<int>;\n"
            "    return p.len();\n"
            "}\n";
        opts.szCoreHelperBody =
            "class Pipe<T>\n"
            "{\n"
            "    public T item;\n"
            "    public Pipe(T v) { item = v; }\n"
            "    public int len() { return 4; }\n"
            "}\n"
            "string tagPipe() { return typeName(Pipe<int>); }\n"
            "Object makePipe() { Pipe<int> p = Pipe(4); return p; }\n"
            "int castLen(Object o)\n"
            "{\n"
            "    Pipe<int> p = o as Pipe<int>;\n"
            "    return p.len();\n"
            "}\n";
        opts.szMainBody =
            "import utils.helper;\n"
            "import core.helper;\n"
            "int main()\n"
            "{\n"
            "    string a = utils.helper.tagPipe();\n"
            "    string b = core.helper.tagPipe();\n"
            "    if (a != \"utils.helper.Pipe<int>\") { return 12; }\n"
            "    if (b != \"core.helper.Pipe<int>\") { return 13; }\n"
            "    Object oa = utils.helper.makePipe();\n"
            "    Object ob = core.helper.makePipe();\n"
            "    if (utils.helper.castLen(oa) != 3) { return 14; }\n"
            "    if (core.helper.castLen(ob) != 4) { return 15; }\n"
            "    try { core.helper.castLen(oa); return 16; }\n"
            "    catch (InvalidCastException e) { }\n"
            "    try { utils.helper.castLen(ob); return 17; }\n"
            "    catch (InvalidCastException e) { }\n"
            "    return 0;\n"
            "}\n";
        auto run = runGateProject(opts);
        QVERIFY2(run.ok, runFailureText(run,
            "same-name family must compile").c_str());
        QVERIFY2(run.runtimeError.empty(), "execution must be clean");
        QVERIFY2(run.exitValue == 0,
            ("each package must bind its own Pipe<int>; exit="
             + std::to_string(run.exitValue)).c_str());
    }

    //A bare use with NO own declaration and several imported foreign
    //candidates of the same name must diagnose the ambiguity (naming
    //both packages) instead of silently answering with the first
    //registered unit.
    void sameNameForeignBareUseDiagnosesAmbiguity()
    {
        GateProjectOptions opts;
        opts.withCoreHelper = true;
        opts.szHelperBody = "class Solo { public int v = 1; }\n";
        opts.szCoreHelperBody = "class Solo { public int v = 2; }\n";
        opts.szMainBody =
            "import utils.helper;\n"
            "import core.helper;\n"
            "int main()\n"
            "{\n"
            "    Solo s = Solo();\n"
            "    return 0;\n"
            "}\n";
        auto res = buildGateProject(opts);
        QVERIFY2(res.builder != nullptr,
            ("gate scaffold failed before the gate stage; errors: "
             + joinErrors(res.errors)).c_str());
        QVERIFY2(!res.ok,
            "a bare use of two foreign same-name types must be "
            "ambiguous, not first-registered-wins");
        QVERIFY2(containsError(res.errors, "utils.helper")
            && containsError(res.errors, "core.helper"),
            ("the ambiguity diagnostic must name both packages; errors: "
             + joinErrors(res.errors)).c_str());
    }

    //Package artifacts: a package is addressed by its member table, and
    //each member is an importable unit. The third-party package tp
    //ships as tp.npkg with four members — tp, which calls its helper,
    //tp.helper, tp.core (the transitive surface sub's signatures use)
    //and tp.sub (the dotted-import surface for the tests below) — and
    //no source of it is on the search path. `import tp;` compiles
    //against the tp member, and the load-time closure walk finds
    //tp.helper in the same package: 42 + 11.
    void multiMemberPackageUnitImportsAndRuns()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp;\n"
            "int main() { return tp.top() + 11; }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "a member of a multi-member package must import, build and "
            "execute").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 53, "tp.top() must return 42 here, plus 11");
    }

    //The member table addresses a member, not the package file's name:
    //the same members packed as other.npkg still satisfy `import tp;`.
    void unitImportMatchesMemberTableNotPackageFileName()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp;\n"
            "int main() { return tp.top(); }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "other.npkg");
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "a member must import whatever its package file is called").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 42, "tp.top() must return 42");
    }

    //A unit file named for the import must carry that module's image:
    //<dir>/tp.ncu holding module other is refused at compile time in
    //the failed-load family. This is the identity rule the run-time
    //loader applies to package members, moved ahead of a build that
    //would otherwise pass and fail only when the program runs.
    void unitFileWithForeignModulePathRejected()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp;\n"
            "int main() { return tp.top(); }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            //A unit's module path is its source's name under the project
            //root, so the image header names other — not the import.
            const std::filesystem::path source =
                nlang::test::ScratchDir("nlang_import_gate") / "other.n";
            std::error_code fsError;
            fixtureOk = fixtureOk
                && writeSourceFile(source, "int top() { return 1; }\n")
                && compileUnit(source, "other", pkgOut, STDLIB_DIR).empty();
            std::filesystem::rename(pkgOut / "other.ncu",
                pkgOut / "tp.ncu", fsError);
            fixtureOk = fixtureOk && !fsError;
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the foreign unit file fixture could not be built");
        QVERIFY2(!res.ok,
            "a unit file naming another module in its header must fail "
            "the build");
        QVERIFY2(containsError(res.errors, "Failed to load module 'tp'"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors, "names module 'other'"),
            joinErrors(res.errors).c_str());
    }

    //A member whose bytes no longer match their checksum is refused at
    //compile time in the failed-load family, naming package and member.
    void corruptMemberImageRejected()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp;\n"
            "int main() { return tp.top(); }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg")
                && corruptFirstMember(pkgOut / "tp.npkg");
        };
        const GateResult res = buildGateProject(opts);
        QVERIFY2(fixtureOk, "the damaged package fixture could not be built");
        QVERIFY2(!res.ok,
            "a member that fails its checksum must fail the build");
        QVERIFY2(containsError(res.errors, "Failed to load module 'tp'"),
            joinErrors(res.errors).c_str());
        QVERIFY2(containsError(res.errors, "member 'tp' failed its checksum"),
            joinErrors(res.errors).c_str());
    }

    //Dotted submodule imports resolve through the same member table:
    //`import tp.sub;` queues the tp.sub member of tp.npkg, the gate
    //records the member's module path, and the qualified call runs
    //through the load-time closure: 7 + 1.
    void dottedSubmoduleImportQualified()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.sub;\n"
            "int main() { return tp.sub.x() + 1; }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "a dotted submodule member must import, build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 8, "tp.sub.x() must return 7 here, plus 1");
    }

    //The exact dotted import admits the member's BARE use too (V1
    //continuation, the dotted sibling of the single-segment positive):
    //the importer's gate.exact carries the member's module path, which
    //is the external stub owner's path.
    void dottedSubmoduleBareContinuation()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.sub;\n"
            "int main() { return x() + 1; }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "an exact dotted import must admit the member's bare use").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 8, "x() must return 7 here, plus 1");
    }

    //The dotted direct unit file: <dir>/tp.sub.ncu. A source stem cannot
    //carry a dot (the registry rejects the shape), so the fixture builds
    //the package in a staging dir OUTSIDE the search path and offers
    //only the extracted member images as unit files — tp.sub and the
    //tp.core member its records name (sub's signatures use its Marker,
    //so the file arm must serve the transitive member too) — the file
    //arm answers, the package never sits on the path.
    void dottedUnitFileImport()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.sub;\n"
            "int main() { return tp.sub.x() + 1; }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            namespace fs = std::filesystem;
            const fs::path staging =
                nlang::test::ScratchDir("nlang_import_gate") / "stage_pkg";
            std::error_code fsError;
            fs::remove_all(staging, fsError);
            fs::create_directories(staging, fsError);
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(staging, "tp.npkg");
            const std::pair<const char*, const char*> members[] =
                {{"tp.core", "tp.core.ncu"}, {"tp.sub", "tp.sub.ncu"}};
            for (const auto& member : members)
            {
                std::string bytes;
                std::string error;
                nlang::NcuPackageReader reader;
                if (fixtureOk
                    && reader.Open(staging.string() + "/tp.npkg", &error))
                    fixtureOk = reader.ExtractMember(
                        member.first, &bytes, &error);
                else
                    fixtureOk = false;
                if (fixtureOk)
                {
                    std::ofstream out(pkgOut / member.second,
                        std::ios::binary | std::ios::trunc);
                    out.write(bytes.data(),
                        static_cast<std::streamsize>(bytes.size()));
                    fixtureOk = out.good();
                }
            }
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the dotted unit file fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "a dotted unit file must import, build and execute").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 8, "tp.sub.x() must return 7 here, plus 1");
    }

    //Transitive closure through a mirror's import records: nothing but
    //tp.sub's own records name tp.core (main imports one member), so the
    //discovery fixed point must read the loaded image's import records,
    //queue the tp.core member, and let sub's Marker-typed signatures
    //resolve — the transitive value crosses main's frame opaquely:
    //7 + 1.
    void transitiveSubmoduleImport()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.sub;\n"
            "int main() { return tp.sub.x() + tp.sub.use(tp.sub.make()); }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "a transitive member must resolve through the importer's"
            " image records").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 8, "x() is 7 and use(make()) is 1 here");
    }

    //The same records with no provider: only the extracted tp.sub unit
    //file sits on the search path (the package and its tp.core member
    //are staged away). The fixed point must report the module-not-found
    //family for the transitive name — one clean diagnostic, no
    //signature-resolution cascade behind it.
    void transitiveSubmoduleNotFound()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.sub;\n"
            "int main() { return tp.sub.x() + 1; }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            namespace fs = std::filesystem;
            const fs::path staging =
                nlang::test::ScratchDir("nlang_import_gate") / "stage_pkg";
            std::error_code fsError;
            fs::remove_all(staging, fsError);
            fs::create_directories(staging, fsError);
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(staging, "tp.npkg");
            std::string bytes;
            std::string error;
            nlang::NcuPackageReader reader;
            if (fixtureOk && reader.Open(staging.string() + "/tp.npkg", &error))
                fixtureOk = reader.ExtractMember("tp.sub", &bytes, &error);
            else
                fixtureOk = false;
            if (fixtureOk)
            {
                std::ofstream out(pkgOut / "tp.sub.ncu",
                    std::ios::binary | std::ios::trunc);
                out.write(bytes.data(),
                    static_cast<std::streamsize>(bytes.size()));
                fixtureOk = out.good();
            }
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the transitive unit file fixture could not be built");
        QVERIFY2(!run.ok, runFailureText(run,
            "a transitive name with no provider must fail the build").c_str());
        QVERIFY2(containsError(run.errors, "Module 'tp.core' not found"),
            joinErrors(run.errors).c_str());
        //One clean diagnostic: the pre-fix shape cascaded into
        //signature resolution ("Type 'Marker' is not a member of
        //package 'tp.core'" and worse).
        QVERIFY2(run.errors.size() == 1, joinErrors(run.errors).c_str());
    }

    //A mutual package pair: each member's records name the other side's
    //member (the versioned delivery shape — no producing build saw the
    //cycle). The fixed point loads the second member through the
    //first's records, and the compile-time cycle ban reports what the
    //delivery shape could not.
    void mutualPackagesImportCycle()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import pa.m;\n"
            "int main() { return 0; }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk && buildMutualPackages(pkgOut);
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the mutual package fixture could not be built");
        QVERIFY2(!run.ok, runFailureText(run,
            "a mutual package pair must fail the build").c_str());
        QVERIFY2(containsError(run.errors,
                "import cycle detected: pa.m -> pb.m -> pa.m"),
            joinErrors(run.errors).c_str());
    }

    //A wildcard over an artifact-only package: the union is the
    //package's member table (the exact member tp plus the prefix
    //members under tp.), not a disk subtree. Discovery queues every
    //union member, the gate's wildcard surface counts the registered
    //external entries, and both the package's own call and the
    //submodule call resolve — 42 + 7.
    void wildcardArtifactUnionImportsAndRuns()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.*;\n"
            "int main() { return tp.top() + tp.sub.x(); }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "a wildcard must import, build and execute through the "
            "package's member table").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 49, "tp.top() is 42 and tp.sub.x() is 7");
    }

    //The exact face of a wildcard union: the base name tp is itself a
    //member, so it joins gate.exact exactly as a compiled-in package
    //root would (IsCompiledInModule for the source shape) — the bare
    //name top() is visible without qualification. A prefix-only face
    //would leave the two shapes silently disagreeing about unqualified
    //visibility.
    void wildcardArtifactExactMemberGrantsBareVisibility()
    {
        bool fixtureOk = true;
        GateProjectOptions opts;
        opts.szMainBody =
            "import tp.*;\n"
            "int main() { return top() + 1; }\n";
        opts.withThirdPartyPackage = true;
        opts.preparePackageDir = [&fixtureOk](const std::filesystem::path& pkgOut)
        {
            fixtureOk = fixtureOk
                && buildThirdPartyPackage(pkgOut, "tp.npkg");
        };
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(fixtureOk, "the third-party package fixture could not be built");
        QVERIFY2(run.ok, runFailureText(run,
            "the exact member of a wildcard union must grant bare "
            "visibility, as the compiled-in shape does").c_str());
        QVERIFY2(run.runtimeError.empty(), runFailureText(run,
            "execution must be clean").c_str());
        QVERIFY2(run.exitValue == 43, "top() is 42 here, plus 1");
    }

    //The empty-union advice must survive the artifact arm joining the
    //match surface: a name nothing compiled-in, nothing on disk and no
    //package member answers for is still a typo, with the same advice
    //naming both places a module path comes from.
    void wildcardEmptyUnionAdviceUnchanged()
    {
        GateProjectOptions opts;
        opts.szMainBody =
            "import nosuchpkg.*;\n"
            "int main() { return 0; }\n";
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(!run.ok, "an empty union must fail the build");
        QVERIFY2(containsError(run.errors,
            "No modules matched import 'nosuchpkg.*'. Check the project "
            "Sources list or -I import path."),
            joinErrors(run.errors).c_str());
    }

    //---- v0.13.25 Task B2: SubModulesDeclaringTypeMember (the artifact
    //arm's row enumeration). The seam answers the owner-type dimension:
    //which sub-modules would have admitted `package.Type.member` as a
    //candidate. The tmlib fixture builds to out/tmlib.ncu, so every
    //probe below walks the artifact arm (the source-arm legs live in
    //the langservice suite; this file pins the seam over both).

    //Helper (NOT a test slot — Qt test slots take zero parameters, this
    //helper's parameters make isValidSlot silently skip it): build the
    //gate project and probe one member; the expected module list must
    //match exactly (lexicographic, deduped).
    void expectTypeMember(const GateProjectOptions &opts,
        const char* szPackage, const char* szType, const char* szMember,
        const std::vector<std::string> &expected)
    {
        const GateResult res = buildGateProject(opts);
        QVERIFY2(res.ok, joinErrors(res.errors).c_str());
        std::vector<std::string> got = res.builder->Environment().
            SubModulesDeclaringTypeMember(szPackage, szType, szMember, 0);
        const std::vector<std::string> want = expected;
        QVERIFY2(got == want,
            (std::string("SubModulesDeclaringTypeMember(") + szPackage
                + "." + szType + "." + szMember + "): got ["
                + joinStringList(got) + "] want ["
                + joinStringList(want) + "]").c_str());
    }

    void typeMemberCandidatesOverArtifact()
    {
        GateProjectOptions opts;
        opts.withTypeMemberPackage = true;
        opts.szMainBody = "import tmlib;\nint main() { return 0; }\n";
        //Record arms: class static field, class static method, enum
        //constant, enum method, interface static method, interface
        //constant, template-class row member.
        expectTypeMember(opts, "tmlib", "Holder", "total", {"tmlib"});
        expectTypeMember(opts, "tmlib", "Holder", "bump", {"tmlib"});
        expectTypeMember(opts, "tmlib", "Tone", "Low", {"tmlib"});
        //Enum methods are outside the surface (B3 review Medium): the
        //grammar's EnumMethod has no static arm — `Type.method` is
        //rejected for them, so advising that spelling would mislead.
        expectTypeMember(opts, "tmlib", "Tone", "code", {});
        expectTypeMember(opts, "tmlib", "ICalc", "twice", {"tmlib"});
        expectTypeMember(opts, "tmlib", "ICalc", "base", {"tmlib"});
        expectTypeMember(opts, "tmlib", "Box", "stamp", {"tmlib"});
    }

    void typeMemberNeverCandidates()
    {
        GateProjectOptions opts;
        opts.withTypeMemberPackage = true;
        opts.szMainBody = "import tmlib;\nint main() { return 0; }\n";
        //Never a candidate: class instance method, constructor, instance
        //field (the fieldNames table is a name shape the staticFields walk
        //must never read), private static member (layer 2), private class's
        //public member (layer 1), interface instance signature, struct
        //anything.
        expectTypeMember(opts, "tmlib", "Holder", "instanceFn", {});
        expectTypeMember(opts, "tmlib", "Holder", "instanceField", {});
        expectTypeMember(opts, "tmlib", "Holder", "Holder", {});
        expectTypeMember(opts, "tmlib", "Holder", "hiddenStatic", {});
        expectTypeMember(opts, "tmlib", "Sealed", "openMember", {});
        expectTypeMember(opts, "tmlib", "ICalc", "sign", {});
        expectTypeMember(opts, "tmlib", "Dot", "dx", {});
        //The protected owner (Family) is refused for the helper's default
        //accessor: index 0 names the consumer's own module, a foreign
        //package either way it resolves. The package comparison itself is
        //pinned in BOTH directions by typeMemberProtectedTierFollowsPackage.
        expectTypeMember(opts, "tmlib", "Family", "kin", {});
        //Unknown type / unknown member stay empty (no invention).
        expectTypeMember(opts, "tmlib", "Nope", "total", {});
        expectTypeMember(opts, "tmlib", "Holder", "nope", {});
    }

    void typeMemberOverSourceRoot()
    {
        //The source arm of the same seam: the third-party source root
        //carries tp/tp.sub as SOURCES (no .ncu built for it); the
        //probe's scratch index must answer the same candidate surface
        //(tp/sub.n declares public class Fn with a public static f).
        GateProjectOptions opts;
        opts.withThirdPartySource = true;
        opts.szMainBody = "import tp;\nint main() { return 0; }\n";
        expectTypeMember(opts, "tp", "Fn", "f", {"tp.sub"});
        //Package-root positive pin: Root.flag lives in the ROOT unit file
        //tp.n. SubtreeUnitModulePaths walks sub-directories only, so the
        //source arm's explicit root-file probe is the only face that can
        //answer this leg — deleting that probe reddens exactly this line.
        expectTypeMember(opts, "tp", "Root", "flag", {"tp"});
    }

    void typeMemberProtectedTierFollowsPackage()
    {
        //The protected tier of the two-layer gate, pinned in BOTH
        //directions over one build (B2 review Low 8): Family is a
        //protected class carrying a public static member, so the only
        //variable is the accessor's package — the same probe must flip
        //between a foreign accessor (refused) and a same-package one
        //(admitted). Neither direction alone distinguishes "tier rule
        //implemented" from "tier ignored".
        GateProjectOptions opts;
        opts.withTypeMemberPackage = true;
        opts.szMainBody = "import tmlib;\nint main() { return 0; }\n";
        const GateResult res = buildGateProject(opts);
        QVERIFY2(res.ok, joinErrors(res.errors).c_str());
        const ModuleRegistry& reg = res.builder->Registry();
        const uint32_t tmlibIdx = moduleIndexOfPath(reg, "tmlib");
        const uint32_t mainIdx = moduleIndexOfPath(reg, "main");
        QVERIFY2(tmlibIdx != ModuleRegistry::NO_OWNER,
            "imported package member must register its own module path");
        QVERIFY2(mainIdx != ModuleRegistry::NO_OWNER,
            "the project's main module must be registered");
        //Foreign accessor (package main): the protected owner refuses.
        const std::vector<std::string> foreign =
            res.builder->Environment().SubModulesDeclaringTypeMember(
                "tmlib", "Family", "kin", mainIdx);
        QVERIFY2(foreign.empty(),
            ("a foreign accessor must not name a protected owner, got ["
                + joinStringList(foreign) + "]").c_str());
        //Same-package accessor (package tmlib): the owner tier admits.
        const std::vector<std::string> kin =
            res.builder->Environment().SubModulesDeclaringTypeMember(
                "tmlib", "Family", "kin", tmlibIdx);
        const std::vector<std::string> want{"tmlib"};
        QVERIFY2(kin == want,
            (std::string("same-package accessor: got [") + joinStringList(kin)
                + "] want [tmlib]").c_str());
    }

    void typeMemberNoteEmittedOnce()
    {
        //v0.13.25 B3: the emission sites are terminal, but the resolver
        //RE-WALKS expressions and the class-level dedup key (the
        //member-expression node) must keep a re-walk from printing the
        //note twice. Only a unit can count: the e2e family pins
        //presence/absence, never occurrence counts. The Relay fixture
        //declares the missed member on the SUB-MODULE's same-named type,
        //so `tp.Relay.off` is a member miss whose candidate the note
        //must name.
        GateProjectOptions opts;
        opts.withThirdPartySource = true;
        opts.szMainBody = "import tp;\nint main() { return tp.Relay.off; }\n";
        const GateRunResult run = runGateProject(opts);
        QVERIFY2(!run.ok, "the member miss must fail the build");
        const std::string joined = joinErrors(run.errors);
        QVERIFY2(containsError(run.errors,
            "is a member of type 'Relay' in module 'tp.sub'"),
            "the note must name the candidate module");
        const std::string needle = "(note: \"off\" is a member of type";
        const size_t first = joined.find(needle);
        QVERIFY2(first != std::string::npos,
            "the note line must exist");
        QVERIFY2(joined.find(needle, first + 1) == std::string::npos,
            "the dedup key must yield exactly one note for the pair");
    }
};

QTEST_GUILESS_MAIN(TestModuleImport)
#include "test_module_import.moc"
