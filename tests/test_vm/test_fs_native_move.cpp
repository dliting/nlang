// fs native failure-path tests. Real .n sources are compiled and run;
// the REAL FsMove entry (the code nlang_fs.dll ships) is registered
// in-process, so the move fallback's honesty contract is exercised
// against the same function the DLL exports — only the wiring differs
// (the DLL's init export, covered by the e2e stdlib_fs_ops script,
// registers this same function).
#include "test_support/test_scratch.h"

#include "nlang/compiler/ModuleBuilder.h"
#include "nlang/compiler/CastInfo.h"
#include "nlang/compiler/BuildEnvironment.h"
#include "nlang/compiler/Logger.h"
#include "nlang/runtime/Runtime.h"
#include "nlang/runtime/PrimitiveTypes.h"
#include "nlang/core/CompiledModule.h"
#include "VmExecutor.h"
#include "IHostFunctions.h"
#include "NcuLoader.h"
#include "NcuLinker.h"
#include "fs_native_internal.h"   //the real FsMove entry

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

//Diagnostic sink: the failing test dumps the caught message here so
//the assert failure names the real system error.
static std::string g_probe;

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifndef STDLIB_DIR
#define STDLIB_DIR ""
#endif

using namespace nlang;

static int g_pass = 0, g_fail = 0;
#define CHECK(cond, msg) \
    do { if (cond) ++g_pass; else { ++g_fail; std::fprintf(stderr, "FAIL: %s\n", msg); } } while (0)

namespace {

namespace fs = std::filesystem;

fs::path scratchDir() {
    static const auto dir = nlang::test::ScratchDir("nlang_test_native_fs");
    fs::create_directories(dir);
    return dir;
}

// Compile + run; `configure` registers natives. Mirrors the
// test_native_host harness (trimmed to what the fs tests need).
int runSource(const std::string& tag, const std::string& source,
              std::function<void(VmExecutor&)> configure) {
    const fs::path dir = scratchDir();
    {
        std::ofstream out(dir / (tag + ".n"), std::ios::binary);
        out << "import fs;\n" << source;
    }
    BuildParams params;
    params.m_SourceFiles.push_back((dir / (tag + ".n")).string());
    params.m_sOutputModule = tag;
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);
    bool built = false;
    try { built = builder.BuildArtifacts(); }
    catch (const std::exception& e) {
        std::fprintf(stderr, "internal error: %s\n", e.what());
        return -1;
    }
    if (!built) {
        for (auto it = logger.cbegin(); it != logger.cend(); ++it)
            std::fprintf(stderr, "diag: %s\n", (*it)->FullMessage().c_str());
        return -1;
    }
    try {
        NcuLoader::Options loaderOpts;
        loaderOpts.searchDirs = {dir.string(), STDLIB_DIR};
        NcuLoader::Result loaded = NcuLoader::LoadClosure(
            (dir / (tag + ".ncu")).string(), loaderOpts);
        CompiledModule mod = NcuLinker::Link(std::move(loaded.units),
                                             loaded.entryKey);
        VmExecutor exec;
        configure(exec);
        return exec.Execute(mod);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "load/link failed: %s\n", e.what());
        return -1;
    }
}

//--- the real fs native entries (fs_native.cpp) ----------------------------

static void ProbeMessage(NativeHost* host, uint8_t* ret, const uint8_t* args, int) {
    g_probe = native::ArgString(host, args, 0);
    native::ReturnInt(ret, 0);
}

void RegisterFs(VmExecutor& e, const std::string& pkg) {
    e.RegisterNative(pkg + ".probe", &ProbeMessage);
    e.RegisterNative("fs.move", &FsMove);
    e.RegisterNative("fs.writeBytes", &FsWriteBytes);
}

//R-2: a move whose copy and destination-rename succeed but whose
//source removal fails must raise AND say so honestly: the destination
//is updated, the source still exists, and the message names the
//copied state instead of claiming the move failed wholesale. The
//setup makes every step of the fallback fail only at the removal:
//the source cannot be renamed away nor deleted, while the
//destination directory stays writable.
#if defined(_WIN32)
//An open handle without FILE_SHARE_DELETE blocks MoveFileEx and
//DeleteFile on the source; read and write stay shared so the
//fallback's copy still succeeds.
struct SrcRemoveBlocker {
    HANDLE h;
    SrcRemoveBlocker(const fs::path& p) {
        h = CreateFileW(p.c_str(), GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        nullptr, OPEN_EXISTING, 0, nullptr);
    }
    ~SrcRemoveBlocker() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
#else
//A read-only source directory blocks rename (needs the write on the
//source's directory entry) and the final unlink, while the copy and
//the destination-side rename stay writable.
struct SrcRemoveBlocker {
    fs::path dir;
    SrcRemoveBlocker(const fs::path& src) {
        dir = src.parent_path();
        chmod(dir.c_str(), 0555);
    }
    ~SrcRemoveBlocker() { chmod(dir.c_str(), 0755); }
};
#endif

void TestMoveRemoveFailIsHonest() {
    const fs::path dir = scratchDir();
    const fs::path srcDir = dir / "mvrf_src";
    const fs::path dstDir = dir / "mvrf_dst";
    fs::remove_all(srcDir);
    fs::remove_all(dstDir);
    fs::create_directories(srcDir);
    fs::create_directories(dstDir);
    const fs::path src = srcDir / "a.bin";
    const fs::path dst = dstDir / "b.bin";
    { std::ofstream out(src, std::ios::binary); out << "SRC"; }
    { std::ofstream out(dst, std::ios::binary); out << "OLD-DST"; }

    //The script runs with the process cwd, not the scratch dir, so the
    //two paths go in absolute (generic form — forward slashes are
    //accepted by std::filesystem on every platform).
    const std::string srcRef = dir.generic_string() + "/mvrf_src/a.bin";
    const std::string dstRef = dir.generic_string() + "/mvrf_dst/b.bin";
    const std::string source =
        "native void probe(string s);\n"
        "int main() {\n"
        "  try {\n"
        "    fs.move(\"" + srcRef + "\", \"" + dstRef + "\");\n"
        "    return 1;\n"                       //no raise: wrong
        "  } catch (IOException e) {\n"
        "    probe(e.message);\n"
        "    if (e.message.contains(\"could not be removed\")) return 0;\n"
        "    return 2;\n"                       //raised, dishonest message
        "  }\n"
        "}\n";
    int rc;
    {
        SrcRemoveBlocker blocker(src);
        rc = runSource("fs_move_remove_fail", source,
                       [](VmExecutor& e) { RegisterFs(e, "fs_move_remove_fail"); });
    }
    CHECK(rc == 0,
        "remove-fail move must raise with the honest copied-state "
        "message (0); no-raise=1, dishonest=2, rc printed above");
    if (rc != 0) std::fprintf(stderr, "  rc=%d msg=%s\n", rc, g_probe.c_str());
    CHECK(fs::exists(src),
        "the source must survive when its removal failed");
    std::ifstream in(dst, std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(in)),
        std::istreambuf_iterator<char>());
    CHECK(content == "SRC",
        "the destination must carry the copied content after the "
        "failed removal (the move did happen)");
}

#if !defined(_WIN32)
//R-3: fs.writeBytes must close the stream and check the flush.
//"/dev/full" accepts the open (a character device), so a failed write
//only surfaces when the stdio buffer drains at close — the old code
//ended at the post-write good() check, and the destructor swallowed
//the ENOSPC: a write that never landed reported success.
void TestWriteBytesFlushFailureRaises() {
    const fs::path dir = scratchDir();
    const fs::path in = dir / "wbf_in.bin";
    { std::ofstream out(in, std::ios::binary); out << "PROBE"; }
    //The script runs with the process cwd, so the input path goes in
    //absolute generic form; "/dev/full" is already absolute.
    const std::string inRef = dir.generic_string() + "/wbf_in.bin";
    const std::string source =
        "int main() {\n"
        "  byte[] data = fs.readBytes(\"" + inRef + "\");\n"
        "  try {\n"
        "    fs.writeBytes(\"/dev/full\", data);\n"
        "    return 1;\n"                      //no raise: the write lied
        "  } catch (IOException e) {\n"
        "    return 0;\n"
        "  }\n"
        "}\n";
    const int rc = runSource("fs_write_flush_fail", source,
        [](VmExecutor& e) { RegisterFs(e, "fs_write_flush_fail"); });
    CHECK(rc == 0,
        "fs.writeBytes to /dev/full must raise IOException (the flush "
        "fails at close); no-raise=1");
    if (rc != 0) std::fprintf(stderr, "  rc=%d\n", rc);
}
#endif

//R-5: an empty-string path is a usable string naming no file — every
//raising fs native must answer IOException ("path is empty"), not
//whatever the OS layer happens to do with "". The null branch keeps
//its NullPointerException (CheckNotNullPath's contract); the helpers
//unify both checks (CheckUsablePath). removeTree's "path is empty"
//raise is the precedent the others now match.
//Each script returns 0 iff the call raised IOException naming the
//empty path; 1 = no raise, 2 = IOException with the wrong message,
//3 = a different exception.
int RunEmptyPathCase(const std::string& tag, const std::string& call) {
    const std::string source =
        "int main() {\n"
        "  try {\n"
        + call + "\n"
        "    return 1;\n"
        "  } catch (IOException e) {\n"
        "    if (e.message.contains(\"path is empty\")) return 0;\n"
        "    return 2;\n"
        "  } catch (Exception e) {\n"
        "    return 3;\n"
        "  }\n"
        "}\n";
    const int rc = runSource(tag, source,
        [tag](VmExecutor& e) { RegisterFs(e, tag); });
    if (rc != 0) std::fprintf(stderr, "  %s rc=%d\n", tag.c_str(), rc);
    return rc;
}

void TestEmptyPathRaisesIoException() {
    int bad = 0;
    //Query native with no argument check at all today.
    bad += RunEmptyPathCase("fs_empty_created",
        "    fs.createdTimeMs(\"\");");
    //Bytes-family native carrying the old null-only check.
    bad += RunEmptyPathCase("fs_empty_read_bytes",
        "    fs.readBytes(\"\");");
    //Destination slot (slot 1) of a two-path native.
    bad += RunEmptyPathCase("fs_empty_copy_dst",
        "    string scratch = fs.cwd() + \"/fs_empty_probe.bin\";\n"
        "    fs.copy(scratch, \"\");");
    CHECK(bad == 0,
        "empty-string paths must raise IOException with \"path is "
        "empty\" in every raising fs native (3 cases)");
}

} //namespace

int main() {
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();
    TestMoveRemoveFailIsHonest();
#if !defined(_WIN32)
    TestWriteBytesFlushFailureRaises();
#endif
    TestEmptyPathRaisesIoException();
    std::printf(g_fail ? "FAILED %d\n" : "ok\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
