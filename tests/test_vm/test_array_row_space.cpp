/*--- 0.14.24 array-type row space: stream reads of shapes the reader
    module never declared (the cross-process defect class). Two
    programs compile as separate modules and meet through a real file
    (io FileStream intrinsics), so the reader's lookup can only succeed
    through the pre-registered overlay rows. Pins the rendering arms
    that such arrays first make reachable (nested ints, quoted strings,
    bool words), the row-index identity law (a reader that spells a
    shape resolves to its compile-time module row, not the overlay
    entry) and both reject faces: a stream kind outside the
    overlay whitelist keeps the exact historical diagnostic, and struct
    element rows stay strict (overlay covers scalar kinds + string
    only). Mirrors test_native_array_abi.cpp's in-process compile +
    load + link + execute pipeline. ---*/
#include "test_support/test_scratch.h"

#include "nlang/compiler/ModuleBuilder.h"
#include "nlang/compiler/BuildEnvironment.h"
#include "nlang/compiler/Logger.h"
#include <nlang/compiler/CastInfo.h>
#include "nlang/runtime/Runtime.h"
#include "nlang/core/CompiledModule.h"
#include "VmExecutor.h"
#include "NcuLoader.h"
#include "NcuLinker.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

using namespace nlang;

static int g_pass = 0, g_fail = 0;

#define TEST(name) \
    do { std::cerr << "  " << #name << " ... "; } while(0)
#define PASS() \
    do { ++g_pass; std::cerr << "OK\n"; } while(0)
#define FAIL(msg) \
    do { ++g_fail; std::cerr << "FAIL: " << msg << "\n"; } while(0)
#define CHECK(cond, msg) \
    do { if (!(cond)) { FAIL(msg); return; } } while(0)

static std::filesystem::path scratchDir()
{
    static const auto dir = nlang::test::ScratchDir("nlang_test_array_row_space");
    std::filesystem::create_directories(dir);
    return dir;
}

//File path embedded as a nlang string literal: forward slashes keep the
//literal backslash-free, and the stream layer accepts them on Windows.
static std::string fileLiteral(const char* name)
{
    std::string p = (scratchDir() / name).string();
    for (char& c : p)
        if (c == '\\') c = '/';
    return p;
}

struct BuildOutcome
{
    bool ok = false;
    std::string diagnostics;
};

static BuildOutcome buildSource(const std::string& tag,
    const std::string& source)
{
    const auto dir = scratchDir();
    const auto nPath = dir / (tag + ".n");
    const auto modPath = dir / (tag + ".ncu");
    std::filesystem::remove(modPath);

    {
        std::ofstream out(nPath, std::ios::binary);
        out << "import io;\n" << source;
    }

    BuildParams params;
    params.m_SourceFiles.push_back(nPath.string());
    params.m_sOutputModule = tag;
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;

    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);

    BuildOutcome outcome;
    bool built = false;
    try {
        built = builder.BuildArtifacts();
    } catch (const std::exception& e) {
        outcome.diagnostics += std::string("internal error: ") + e.what();
        return outcome;
    }

    outcome.ok = built && std::filesystem::exists(modPath);
    for (auto it = logger.cbegin(); it != logger.cend(); ++it)
        outcome.diagnostics += (*it)->Message() + "\n";
    return outcome;
}

//Compile + execute one program in-process. A build/pipeline failure or
//an escaping VM error reports threw with the message; otherwise rc
//carries main()'s value.
struct RunResult
{
    bool threw = false;
    int rc = -1;
    std::string message;
};

static RunResult runProgram(const std::string& tag, const std::string& source)
{
    RunResult r;
    BuildOutcome outcome = buildSource(tag, source);
    if (!outcome.ok) {
        r.threw = true;
        r.message = "build failed:\n" + outcome.diagnostics;
        return r;
    }
    try {
        const auto dir = scratchDir();
        const auto modPath = dir / (tag + ".ncu");
        NcuLoader::Options loaderOpts;
        loaderOpts.searchDirs = {dir.string(), STDLIB_DIR};
        NcuLoader::Result loaded =
            NcuLoader::LoadClosure(modPath.string(), loaderOpts);
        CompiledModule mod = NcuLinker::Link(std::move(loaded.units),
                                             loaded.entryKey);
        VmExecutor exec;
        r.rc = exec.Execute(mod);
    } catch (const std::exception& e) {
        r.threw = true;
        r.message = e.what();
    }
    return r;
}

static bool contains(const std::string& text, const std::string& needle)
{
    return text.find(needle) != std::string::npos;
}

//--- stream reads of shapes the reader never declared ---------------------

//Writer A declares a rank-3 int literal, a string[] and a bool[] and
//serializes all three; reader B declares NONE of those array shapes.
//Before the pre-registration, B's readArray threw on the first call;
//the three rc codes also pin the rendering arms (nested-int layout,
//string quoting, bool words) that only such rows can reach — bool
//words "true"/"false" and quoted strings stay distinguishable from a
//fallback-int32 rendering (0/1, bare text).
void test_stream_read_undeclared_shapes()
{
    TEST(stream_read_undeclared_shapes);
    const std::string file = fileLiteral("rows_roundtrip.bin");

    const std::string writer =
        "int main() {\n"
        "    FileStream fs = FileStream(\"" + file + "\", \"w\");\n"
        "    int[,,] m = [[[1, 2], [3, 4]], [[5, 6], [7, 8]]];\n"
        "    fs.writeObject(m);\n"
        "    string[] names = [\"alpha\", \"beta\"];\n"
        "    fs.writeObject(names);\n"
        "    bool[] flags = [true, false, true];\n"
        "    fs.writeObject(flags);\n"
        "    fs.close();\n"
        "    return 0;\n"
        "}\n";
    const RunResult w = runProgram("rows_writer", writer);
    CHECK(!w.threw, ("writer must succeed: " + w.message).c_str());
    CHECK(w.rc == 0, "writer main must return 0");

    const std::string reader =
        "int main() {\n"
        "    FileStream fs = FileStream(\"" + file + "\", \"r\");\n"
        "    Object m = fs.readArray();\n"
        "    if (m.toString() != \"[[[1, 2], [3, 4]], [[5, 6], [7, 8]]]\")\n"
        "        return 1;\n"
        "    Object names = fs.readArray();\n"
        "    if (names.toString() != \"[\\\"alpha\\\", \\\"beta\\\"]\")\n"
        "        return 2;\n"
        "    Object flags = fs.readArray();\n"
        "    if (flags.toString() != \"[true, false, true]\")\n"
        "        return 3;\n"
        "    fs.close();\n"
        "    return 0;\n"
        "}\n";
    const RunResult r = runProgram("rows_reader", reader);
    CHECK(!r.threw, ("reader with zero array declarations must read back: "
                     + r.message).c_str());
    CHECK(r.rc == 0, ("reader main must return 0, got "
                      + std::to_string(r.rc)).c_str());
    PASS();
}

//--- struct element rows stay strict --------------------------------------

//The overlay whitelist covers the streamable scalar kinds + string
//only. A struct element array still requires the reader's own
//declaration: the writer serializes a Point[2]; the reader declares
//the struct Point (so the header's struct name resolves) but never
//any Point[] spelling — the row lookup must throw the no-row
//diagnostic naming the struct element kind. Both programs share one
//module tag on purpose: the wire carries the module-qualified struct
//name, so a cross-tag reader would already fail the earlier name
//lookup and never reach the row face this pin is about.
void test_struct_element_row_stays_strict()
{
    TEST(struct_element_row_stays_strict);
    const std::string file = fileLiteral("rows_struct_strict.bin");
    const std::string decl =
        "struct Point {\n    int x;\n    int y;\n}\n";

    const std::string writer = decl +
        "int main() {\n"
        "    FileStream fs = FileStream(\"" + file + "\", \"w\");\n"
        "    Point[] ps = Point[2];\n"
        "    ps[1].x = 3;\n"
        "    ps[1].y = 4;\n"
        "    fs.writeObject(ps);\n"
        "    fs.close();\n"
        "    return 0;\n"
        "}\n";
    const RunResult w = runProgram("rows_strict", writer);
    CHECK(!w.threw, ("struct-array writer must succeed: " + w.message).c_str());
    CHECK(w.rc == 0, "struct-array writer main must return 0");

    const std::string reader = decl +
        "int main() {\n"
        "    FileStream fs = FileStream(\"" + file + "\", \"r\");\n"
        "    Object ps = fs.readArray();\n"
        "    fs.close();\n"
        "    return 0;\n"
        "}\n";
    const RunResult r = runProgram("rows_strict", reader);
    CHECK(r.threw, "an undeclared struct element row must stay rejected");
    CHECK(contains(r.message, "NLang VM: no array type registered"),
          ("struct reject must keep the no-row diagnostic: "
           + r.message).c_str());
    CHECK(contains(r.message, "elem kind 3"),
          ("struct reject must name the struct element kind: "
           + r.message).c_str());
    PASS();
}

//--- declared spelling wins the lookup: row-index identity ---------------

//The reader spells int[,,] — the local declaration and the `as` target
//each register that row at compile time (codegen's expression-side lazy
//registration), so the row space opens with the module row at its
//compile-time index. The stream mint must resolve to THAT row (the
//prefix scan hits it before the pre-registered tail): OP_CheckArrayType
//compares row indices, so an overlay row would turn the cast into an
//InvalidCastException. Reading a cell back pins the identity end to end.
void test_stream_read_declared_spelling_cast_identity()
{
    TEST(stream_read_declared_spelling_cast_identity);
    const std::string file = fileLiteral("rows_cast_identity.bin");

    const std::string writer =
        "int main() {\n"
        "    FileStream fs = FileStream(\"" + file + "\", \"w\");\n"
        "    int[,,] m = [[[1, 2], [3, 4]], [[5, 6], [7, 8]]];\n"
        "    fs.writeObject(m);\n"
        "    fs.close();\n"
        "    return 0;\n"
        "}\n";
    const RunResult w = runProgram("rows_cast_writer", writer);
    CHECK(!w.threw, ("writer must succeed: " + w.message).c_str());
    CHECK(w.rc == 0, "writer main must return 0");

    const std::string reader =
        "int main() {\n"
        "    FileStream fs = FileStream(\"" + file + "\", \"r\");\n"
        "    Object m = fs.readArray();\n"
        "    int[,,] t = m as int[,,];\n"
        "    fs.close();\n"
        "    if (t[1, 1, 0] != 7) return 1;\n"
        "    return 0;\n"
        "}\n";
    const RunResult r = runProgram("rows_cast_reader", reader);
    CHECK(!r.threw, ("reader's declared spelling must own the row: "
                     + r.message).c_str());
    CHECK(r.rc == 0, ("cast identity must hold, got "
                      + std::to_string(r.rc)).c_str());
    PASS();
}

//--- stream kind outside the whitelist: exact historical diagnostic --------

//Hand-crafted record (tag 3, kind 0xEE, rank 1, one zero dim) — the
//row space doubles as the accept whitelist, so an unknown kind must
//keep the exact pre-registration diagnostic text byte for byte.
void test_stream_kind_outside_whitelist_exact_message()
{
    TEST(stream_kind_outside_whitelist_exact_message);
    const std::string program =
        "int main() {\n"
        "    ByteStream bs = ByteStream();\n"
        //LE bytes [03][EE][01][00] then the [00000000] dim.
        "    bs.writeInt(0x0001EE03);\n"
        "    bs.writeInt(0);\n"
        "    bs.reset();\n"
        "    Object a = bs.readArray();\n"
        "    return 0;\n"
        "}\n";
    const RunResult r = runProgram("rows_whitelist", program);
    CHECK(r.threw, "a kind outside the whitelist must be rejected");
    CHECK(r.message == "NLang VM: no array type registered for elem kind "
                       "238 type idx 65535 rank 1",
          ("whitelist reject must keep the exact diagnostic, got: "
           + r.message).c_str());
    PASS();
}

int main()
{
    //Static tables before any compiler work (test_stdlib.cpp contract):
    //the IdString intern tables and the cast table have no lazy guards.
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();

    std::cerr << "=== array row space tests ===\n";
    try {
        test_stream_read_undeclared_shapes();
        test_struct_element_row_stays_strict();
        test_stream_read_declared_spelling_cast_identity();
        test_stream_kind_outside_whitelist_exact_message();
    } catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }

    std::error_code ec;
    std::filesystem::remove_all(scratchDir(), ec);

    std::cerr << "\n=== Results: " << g_pass << " passed, "
              << g_fail << " failed ===\n";
    return g_fail > 0 ? 1 : 0;
}
