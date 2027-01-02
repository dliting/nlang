/*---
test_library_index.cpp - BuildEnvironment library-index unit tests.

Verifies that a BuildEnvironment constructed with a stdlib directory loads
the declaration index (the future authority for function signatures) and
that an empty directory leaves the index empty instead of crashing.
Console-style suite (same shape as test_array_token).
---*/
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/Logger.h>
#include <nlang/langservice/SymbolIndex.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "test_support/test_scratch.h"

using namespace nlang;

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

#ifndef STDLIB_DIR
#define STDLIB_DIR "."
#endif

//Pin for the stdlib declaration surface: the free-function face plus the
//top-level type headers the scanner records since spec D-2 (per-package
//breakdown in TestLoadsStdLib); the printer turns any future drift into a
//per-package diff instead of a bare FAIL line.
constexpr std::size_t kStdlibSymbolPin = 647;

static void PrintIndexShape(const langservice::SymbolIndex &index)
{
    std::printf("  index pin drift: size=%zu expected=%zu\n",
        index.size(), kStdlibSymbolPin);
    for (const std::string &pkg : index.Packages())
        std::printf("    %s: %zu\n", pkg.c_str(),
            index.CompletePackage(pkg).size());
}

//Discards diagnostics; BuildEnvironment needs a logger but these tests do
//not compile anything, so no messages are expected.
class NullLogger : public CompileLogger
{
public:
    void WriteLog(CompileLogLevel, const ISourceLocation*,
        const char*) override {}
};

static void TestLoadsStdLib()
{
    BuildParams params;
    params.m_sStdLibDir = STDLIB_DIR;
    NullLogger logger;
    BuildEnvironment env(params, logger);

    // 647 records (443 from the dev line plus the device line's delta, plus the v0.17.1-v0.17.5 exception fields: Throwable.asyncBacktrace, Cancelled.reason and ExceptionGroup.exceptions): the free-function surface — io 22 (13 natives + 5
    // typed-reader wrappers + the 4 base64 codecs; the v11 clock/park
    // natives and the byte helpers moved from net), math 26 (the
    // v0.13.12 CSPRNG byte surface randomBytes), fs 26 (the binary
    // read pair readBytes/readFloats, the v0.13.12 writeBytes and
    // modifiedTimeMs, the v0.16.30 lexical path family: join (now
    // a .n body), basename, dirname, extension, normalize,
    // isAbsolute, and the v0.16.30 native face: the attribute trio
    // createdTimeMs/accessedTimeMs/isReadOnly, the operation trio
    // copy/move/removeTree, listDirs, and the cwd native with the
    // absolute composition),
    // thread 7 (the K3 materialized package plus
    // the P2-2 failure probes), tensor 200 (the v0.12.7 surface:
    // broadcasting elementwise with scalar arms, the view family
    // transpose(+axes)/flatten/slice/broadcastTo, axis sums, generic
    // reshape with -1 inference, elementwise exp/log/clamp, concat,
    // matmul, and the plain-NLang layer relu/softmax/crossEntropyLoss;
    // the v0.13.7 vector-ops layer: neg, the reversed scalar arms,
    // axis max/min, gather, argmax/argmin, eq, oneHot, uniform, and
    // the activation additions reluGrad/tanh),
    // net 20 (the script ping and pingWakeOverruns plus the internal
    // _nowMs/_lastErrorText/_lastErrorCode/_throwNet/_ping/
    // _pingWakeOverruns/resolveList, the 4 _tcpResolve* natives that
    // stay in the root, the internal _toBytes/_fromBytes, and the 5
    // _icmp* natives), net.tcp 16 (the _tcp* natives incl. the option setters),
    // net.udp 20 (the _udp* natives), system 2 (the wall and
    // monotonic clocks), url 4 (the percent and form codecs),
    // gzip 4 (the compress/decompress wrappers and the
    // two native codec declarations), http.client 7 (the buffered
    // convenience calls get/post/put/del/request, the lazy
    // defaultClient, and the response-head bridge readResponse — all
    // free functions in the http/client.n sub-module after the split),
    // regex.charset 14 (the character-class atoms and range builders the
    // v0.13.18 regex split freed from the engine classes), regex.error 1
    // (the quoteMeta escaping helper) and regex.nodes 6 (the UTF-8 decode
    // and error-position helpers),
    // json.parse 1 (the parse entry point, resident in json/parse.n),
    // web.session 1 (hexEncode, the byte-to-hex helper behind the
    // session id), web.pattern 9 (the segment matching helpers),
    // web.multipart_scan 4 (the delimiter matching and part-header walk
    // behind the multipart parser) and web.media_type 2 (the content-type
    // header readers behind both form arms)
    // — plus the 67 top-level type headers spec D-2 added: io 2
    // (ByteStream, FileStream), json 9 (the JsonKind enum and the Json*
    // value classes) and json.parse 1 (JsonParser), net 1 (IcmpSocket),
    // net.tcp 2 (TcpListener, TcpStream), net.udp 1 (UdpSocket), thread 3,
    // regex.nodes 2 (RENode, REBuilder), regex.compile 1 (RECompile),
    // regex.parser 1 (REParser) and regex.vm 1 (RESim) — the engine
    // classes the v0.13.18 regex split moved out of the root,
    // web 5 (the chain links, RequestContext and Route), web.router 1
    // (Router), web.session 4 (ValueBag, Session and the store classes),
    // web.app 1 (App), http 5 (the Http* root classes the v0.13.18 http
    // split left resident: HttpHeaders, HttpRequest, HttpResponse,
    // HttpDate and the HttpBodySource interface — the package's
    // public message plane), http.wire 1 (HttpParser), http.body 1
    // (HttpBodyReader), http.conn 2 (HttpConn and HttpConnPolicy),
    // http.conn_buffer 1 (HttpConnBuffer), http.server 1 (HttpServer)
    // and http.pool 1 (HttpPool) — the protocol classes the split moved
    // out of the root, http.client 1
    // (HttpClient), concurrent 6 (the handle classes), containers 3
    // (List, Dict, Set), lang 3, web.form 3 (the form data model),
    // web.form.body 1 (Form), web.form.multipart 1 (MultipartBody),
    // web.sse 1, web.static 1
    // (the last six are type-only packages that now appear on the
    // list). Methods inside a body are indexed on neither face, and the
    // scanner's type-header rule reads no `const class` head — so the
    // const Regex/Match classes of the regex root and the const
    // RegexException of regex.error stay off the index, as every
    // const-class stdlib type always has.
    // The index counts declaration lines; each symbol's package comes
    // from the file's path under the library root, dotted for
    // sub-directories (stdlib/http/client.n indexes as http.client),
    // not from any in-file head.
    //The v0.14.25 device-line merge adds the tensor surface's four
    //modules (root 26, tensor.kernel 253, tensor.index 84 and
    //tensor.device 20 = 383 records, +183 over the 200 above) and two
    //net natives (SocketException's named error-code readers
    //_errAddrInUse/_errHostNotFound), moving the pin 443 -> 628.
    if (env.LibraryIndex().size() != kStdlibSymbolPin)
        PrintIndexShape(env.LibraryIndex());
    CHECK(env.LibraryIndex().size() == kStdlibSymbolPin);

    //The "io" in this lookup now comes from the file's PATH (the stem of
    //io.n), not from any in-file head — same string, new source of truth.
    const langservice::SymbolInfo* print =
        env.LibraryIndex().Resolve("io", "printLine");
    CHECK(print != nullptr);
    if (print) {
        CHECK(print->native);
        CHECK(print->returnKind == langservice::TypeKind::Void);
        CHECK(print->params.size() == 1
              && print->params[0].kind == langservice::TypeKind::String);
    }

    const langservice::SymbolInfo* sqrt =
        env.LibraryIndex().Resolve("math", "sqrt");
    CHECK(sqrt != nullptr
          && sqrt->returnKind == langservice::TypeKind::Double);
}

static void TestEmptyDirLeavesIndexEmpty()
{
    BuildParams params;  // m_sStdLibDir left empty
    NullLogger logger;
    BuildEnvironment env(params, logger);
    CHECK(env.LibraryIndex().size() == 0);
    CHECK(env.LibraryIndex().Resolve("io", "printLine") == nullptr);
}

//Low 2 defect A: the lazy single-file index load must derive the package
//from the matched root (vendor/graphics.n under root R is
//"vendor.graphics"), the same rule LoadLibraryDir applies — forwarding
//the raw root indexed the file under a directory path no package name
//can equal, leaving the package invisible to every IsLibraryPackage
//consumer.
static void TestLoadLibrarySourceDerivesPackage()
{
    namespace fs = std::filesystem;
    const fs::path root =
        nlang::test::ScratchDir("nlang_library_index_tests");
    const fs::path vendor = root / "vendor";
    std::error_code fsError;
    fs::create_directories(vendor, fsError);
    {
        std::ofstream out(vendor / "graphics.n", std::ios::binary);
        //The index's declaration regex reads lines that end with ';' or
        //'{' (brace on the declaration line, stdlib formatting) — a
        //brace on its own line or a one-liner body is skipped.
        out << "int shade() {\n    return 1;\n}\n";
    }
    BuildParams params;  // stdlib left empty: a pure third-party load
    NullLogger logger;
    BuildEnvironment env(params, logger);
    env.LoadLibrarySource((vendor / "graphics.n").string(), root.string());
    CHECK(env.IsLibraryPackage("vendor.graphics"));
    CHECK(!env.IsLibraryPackage("graphics"));
    const langservice::SymbolInfo* shade =
        env.LibraryIndex().Resolve("vendor.graphics", "shade");
    CHECK(shade != nullptr);
}

int main()
{
    TestLoadsStdLib();
    TestEmptyDirLeavesIndexEmpty();
    TestLoadLibrarySourceDerivesPackage();
    if (g_failures > 0) {
        std::printf("%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
