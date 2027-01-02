/*--- test_symbol_index.cpp - SymbolIndex / FindStdLibDir unit tests -----*
 * Loads the real stdlib/*.n tree (no mocks) and pins the indexed shape.
 */
#include "test_support/test_scratch.h"
#include "nlang/langservice/SymbolIndex.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace nlang::langservice;

//Shared failure tally: test_symbol_type_members.cpp's CHECK_TM increments
//the same counter, so one process exit code judges both files.
int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

//Pin for the stdlib declaration surface: the free-function face plus the
//top-level type headers the scanner records since spec D-2 (per-package
//breakdown in TestLoadsRealStdLib). A surface change updates the constant
//AND the breakdown comment; the printer turns any future drift into a
//per-package diff instead of bare FAIL lines.
constexpr std::size_t kStdlibSymbolPin = 647;

static void PrintIndexShape(const SymbolIndex &index)
{
    std::printf("  index pin drift: size=%zu expected=%zu\n",
        index.size(), kStdlibSymbolPin);
    for (const std::string &pkg : index.Packages())
        std::printf("    %s: %zu\n", pkg.c_str(),
            index.CompletePackage(pkg).size());
}

#ifndef STDLIB_DIR
#define STDLIB_DIR "."
#endif

static void TestLoadsRealStdLib() {
    SymbolIndex index;
    index.LoadLibraryDir(STDLIB_DIR);
    // 647 records (443 from the dev line plus the device line's delta, plus the v0.17.1-v0.17.5 exception fields): the free-function surface — io 22 (13 natives + 5
    // typed-reader wrappers + 4 Base64 codecs; the v11 park native and the
    // byte helpers moved from net, the monotonic clock moved to system in
    // v0.13.4), math 26 (the v0.13.12 CSPRNG byte surface randomBytes),
    // fs 26 (the binary read pair readBytes/readFloats, the
    // v0.13.12 writeBytes and modifiedTimeMs, the v0.16.30 lexical
    // path family: join (now a .n body), basename, dirname, extension,
    // normalize, isAbsolute, and the v0.16.30 native face: the
    // attribute trio createdTimeMs/accessedTimeMs/isReadOnly, the
    // operation trio copy/move/removeTree, listDirs, and the cwd
    // native with the absolute composition),
    // thread 7 (the K3 materialized package plus the P2-2 failure
    // probes), tensor 200 (the v0.12.7 surface: broadcasting
    // elementwise with scalar arms, the view family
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
    // _icmp* natives), net.tcp 16 (the _tcp* natives incl. the
    // option setters), net.udp 20 (the _udp* natives), system 2 (the
    // wall and monotonic clocks), url 4 (the percent and form codecs),
    // gzip 4 (the compress/decompress wrappers and the
    // two native codec declarations), http.client 6 (the buffered
    // convenience calls get/post/put/del/request plus the lazy
    // defaultClient, all in the http/client.n sub-module),
    // regex.charset 14 (the character-class atoms and range builders the
    // v0.13.18 regex split freed from the engine classes), regex.error 1
    // (the quoteMeta escaping helper) and regex.nodes 6 (the UTF-8 decode
    // and error-position helpers),
    // json.parse 1 (the parse entry point, resident in json/parse.n since
    // the json split),
    // web.session 1 (hexEncode, the byte-to-hex helper behind the
    // session id), web.pattern 9 (the segment matching helpers),
    // web.multipart_scan 4 (the delimiter matching and part-header walk
    // behind the multipart parser) and web.media_type 2 (the content-type
    // header readers behind both form arms)
    // — plus the 64 top-level type headers spec D-2 added: io 2
    // (ByteStream, FileStream), json 9 (the JsonKind enum and the Json*
    // value classes) and json.parse 1 (JsonParser), net 1 (IcmpSocket),
    // net.tcp 2 (TcpListener, TcpStream), net.udp 1 (UdpSocket), thread 3,
    // regex.nodes 2 (RENode, REBuilder), regex.compile 1 (RECompile),
    // regex.parser 1 (REParser) and regex.vm 1 (RESim) — the engine
    // classes the v0.13.18 regex split moved out of the root,
    // web 5 (the chain links, RequestContext and Route), web.router 1
    // (Router), web.session 4 (ValueBag, Session and the store classes),
    // web.app 1 (App), http 9 (the Http* classes of http.n — a package that
    // declared only classes and gained its whole face), http.client 1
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
    // The v0.13.18 http eight-module split and the tensor kernel split
    // redistributed records: the http family grows 16 -> 20 (root 5,
    // http.body 1, http.client 8, http.conn 2, http.conn_buffer 1,
    // http.pool 1, http.server 1, http.wire 1 — four net new public
    // helpers), and the tensor 200 records move 175 of their count to
    // tensor.kernel (the kernel primitives' home module, the root keeps
    // 25) — a pure rename there, no record gained or lost. The pin moves
    // 439 -> 443 with only the four http helpers.
    //The v0.14.25 device-line merge adds the tensor surface's four
    //modules (root 26, tensor.kernel 253, tensor.index 84 and
    //tensor.device 20 = 383 records, +183 over the 200 above) and two
    //net natives (SocketException's named error-code readers
    //_errAddrInUse/_errHostNotFound), moving the pin 443 -> 628.
    if (index.size() != kStdlibSymbolPin)
        PrintIndexShape(index);
    CHECK(index.size() == kStdlibSymbolPin);
}

static void TestResolvePrint() {
    SymbolIndex index;
    index.LoadLibraryDir(STDLIB_DIR);
    const SymbolInfo* s = index.Resolve("io", "printLine");
    CHECK(s != nullptr);
    if (!s) return;
    CHECK(s->returnType == "void");
    CHECK(s->native);
    CHECK(s->params.size() == 1);
    if (s->params.size() == 1) {
        CHECK(s->params[0].type == "string");
        CHECK(s->params[0].name == "s");
    }
    CHECK(!s->doc.empty());
    CHECK(!s->filePath.empty());
    CHECK(s->line > 0);
}

static void TestSemanticParamNames() {
    SymbolIndex index;
    index.LoadLibraryDir(STDLIB_DIR);

    const SymbolInfo* atan2 = index.Resolve("math", "atan2");
    CHECK(atan2 != nullptr && atan2->params.size() == 2);
    if (atan2 && atan2->params.size() == 2) {
        CHECK(atan2->params[0].name == "y");
        CHECK(atan2->params[1].name == "x");
    }

    const SymbolInfo* writeFile = index.Resolve("io", "writeFile");
    CHECK(writeFile != nullptr && writeFile->params.size() == 2);
    if (writeFile && writeFile->params.size() == 2) {
        CHECK(writeFile->params[0].name == "path");
        CHECK(writeFile->params[1].name == "content");
    }

    const SymbolInfo* readFile = index.Resolve("io", "readFile");
    CHECK(readFile != nullptr && readFile->params.size() == 1);
    if (readFile && readFile->params.size() == 1)
        CHECK(readFile->params[0].name == "path");
}

static void TestCompletion() {
    SymbolIndex index;
    index.LoadLibraryDir(STDLIB_DIR);

    const auto fsSyms = index.CompletePackage("fs");
    CHECK(fsSyms.size() == 26);

    //Packages() lists every package with at least one record. Since
    //spec D-2 the scanner also records top-level type headers, so the
    //type-only packages — concurrent, containers, plain http, lang, and
    //web's form/sse/static sub-modules — join the free-function packages
    //on the sorted list. The json split adds json.parse (the parse free
    //function plus the JsonParser type header); the net split adds
    //net.tcp (TcpListener and TcpStream) and net.udp (UdpSocket); the
    //web split adds web.app, web.pattern, web.router and web.session
    //(the facade, the matching helpers, the route table and the session
    //layer); the form split adds web.form.body, web.form.multipart,
    //web.media_type and web.multipart_scan (the request-body parser, the
    //multipart builder, the content-type readers and the delimiter walk);
    //the regex split replaces the bare regex entry with regex.charset,
    //regex.compile, regex.error, regex.nodes, regex.parser and regex.vm
    //(the root keeps only the const Regex/Match classes, which the
    //scanner's type-header rule skips, so no record stays under the bare
    //name); the http split adds http.body, http.conn, http.conn_buffer,
    //http.pool, http.server and http.wire (the transport internals each
    //got their own module), and the tensor split adds tensor.kernel (the
    //kernel primitives' home module).
    const auto namespaces = index.Packages();
    CHECK(namespaces.size() == 45);
    CHECK(namespaces[0] == "concurrent");
    CHECK(namespaces[1] == "containers");
    CHECK(namespaces[2] == "fs");
    CHECK(namespaces[3] == "gzip");
    CHECK(namespaces[4] == "http");
    CHECK(namespaces[5] == "http.body");
    CHECK(namespaces[6] == "http.client");
    CHECK(namespaces[7] == "http.conn");
    CHECK(namespaces[8] == "http.conn_buffer");
    CHECK(namespaces[9] == "http.pool");
    CHECK(namespaces[10] == "http.server");
    CHECK(namespaces[11] == "http.wire");
    CHECK(namespaces[12] == "io");
    CHECK(namespaces[13] == "json");
    CHECK(namespaces[14] == "json.parse");
    CHECK(namespaces[15] == "lang");
    CHECK(namespaces[16] == "math");
    CHECK(namespaces[17] == "net");
    CHECK(namespaces[18] == "net.tcp");
    CHECK(namespaces[19] == "net.udp");
    CHECK(namespaces[20] == "regex.charset");
    CHECK(namespaces[21] == "regex.compile");
    CHECK(namespaces[22] == "regex.error");
    CHECK(namespaces[23] == "regex.nodes");
    CHECK(namespaces[24] == "regex.parser");
    CHECK(namespaces[25] == "regex.vm");
    CHECK(namespaces[26] == "system");
    CHECK(namespaces[27] == "tensor");
    CHECK(namespaces[28] == "tensor.device");
    CHECK(namespaces[29] == "tensor.index");
    CHECK(namespaces[30] == "tensor.kernel");
    CHECK(namespaces[31] == "thread");
    CHECK(namespaces[32] == "url");
    CHECK(namespaces[33] == "web");
    CHECK(namespaces[34] == "web.app");
    CHECK(namespaces[35] == "web.form");
    CHECK(namespaces[36] == "web.form.body");
    CHECK(namespaces[37] == "web.form.multipart");
    CHECK(namespaces[38] == "web.media_type");
    CHECK(namespaces[39] == "web.multipart_scan");
    CHECK(namespaces[40] == "web.pattern");
    CHECK(namespaces[41] == "web.router");
    CHECK(namespaces[42] == "web.session");
    CHECK(namespaces[43] == "web.sse");
    CHECK(namespaces[44] == "web.static");

    //The materialized thread package indexes like any stdlib package.
    const SymbolInfo* spawn = index.Resolve("thread", "spawn");
    CHECK(spawn != nullptr);
    if (spawn) {
        CHECK(spawn->native);
        CHECK(spawn->returnType == "Thread");
        CHECK(spawn->params.size() == 1);
        if (spawn->params.size() == 1)
            CHECK(spawn->params[0].type == "func<void>");
    }

    CHECK(index.Resolve("io", "noSuchFn") == nullptr);
    CHECK(index.Resolve("nope", "print") == nullptr);
}

static void TestNlangFunctionIsNotNative() {
    // A function declared without 'native' must index as native=false.
    // The file is bare source now (no wrapper): the package comes from
    // the file stem "mylib".
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_nonnative");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    std::ofstream(tmp / "mylib.n")
        << "// Add two ints.\n"
        << "int add(int a, int b) {\n"
        << "    return a + b;\n"
        << "}\n";

    SymbolIndex index;
    index.LoadFile((tmp / "mylib.n").string());
    const SymbolInfo* add = index.Resolve("mylib", "add");
    CHECK(add != nullptr);
    if (add) {
        CHECK(!add->native);
        CHECK(add->returnType == "int");
        CHECK(add->params.size() == 2);
    }
    fs::remove_all(tmp);
}

static void TestDeclaredAccessCaptured() {
    // The compiler's qualified-member-miss note may only advise a member the
    // consumer could actually reach, and it reads this index for the source
    // face — so the declared access has to be indexed, not just the name.
    // The access keyword is not part of the return type either: completion
    // details show returnType, where "private int" would read as a type name.
    // 'native' after an access keyword is still native (the declaration
    // prefix is one grammar, parsed in one place).
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_access");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    std::ofstream(tmp / "acc.n")
        << "int plain() {\n    return 1;\n}\n"
        << "public int open() {\n    return 2;\n}\n"
        << "private int hidden() {\n    return 3;\n}\n"
        << "protected int family() {\n    return 4;\n}\n"
        << "private native int rawHidden(int a);\n";

    SymbolIndex index;
    index.LoadLibraryDir(tmp.string());
    CHECK(index.size() == 5);

    const SymbolInfo* plain = index.Resolve("acc", "plain");
    CHECK(plain != nullptr && plain->access == DeclAccess::Public);
    if (plain)
        CHECK(plain->returnType == "int");

    const SymbolInfo* open = index.Resolve("acc", "open");
    CHECK(open != nullptr && open->access == DeclAccess::Public);
    if (open)
        CHECK(open->returnType == "int");

    const SymbolInfo* hidden = index.Resolve("acc", "hidden");
    CHECK(hidden != nullptr && hidden->access == DeclAccess::Private);
    if (hidden)
        CHECK(hidden->returnType == "int");

    const SymbolInfo* family = index.Resolve("acc", "family");
    CHECK(family != nullptr && family->access == DeclAccess::Protected);
    if (family)
        CHECK(family->returnType == "int");

    const SymbolInfo* raw = index.Resolve("acc", "rawHidden");
    CHECK(raw != nullptr && raw->access == DeclAccess::Private);
    if (raw) {
        CHECK(raw->returnType == "int");
        CHECK(raw->native);
        CHECK(raw->returnKind == TypeKind::Int);
    }
    fs::remove_all(tmp);
}

static void TestPackageComesFromFilePath() {
    // The scanner reads no in-file head anymore (phase 5 removed the
    // shell syntax): the package is the file's path stem. A legacy file
    // that still wraps declarations in a `namespace fake` block indexes
    // nothing from inside the braces (a braced top-level block is a
    // scope the scanner skips) and the head name must not create a second
    // package; top-level declarations index under the stem.
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_pkgstem");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    std::ofstream(tmp / "mylib.n")
        << "namespace fake\n"
        << "{\n"
        << "native int add(int a, int b);\n"
        << "}\n"
        << "native string greet(string who);\n";

    SymbolIndex index;
    index.LoadFile((tmp / "mylib.n").string());
    CHECK(index.HasPackage("mylib"));
    CHECK(!index.HasPackage("fake"));
    CHECK(index.Resolve("mylib", "add") == nullptr);
    const SymbolInfo* greet = index.Resolve("mylib", "greet");
    CHECK(greet != nullptr && greet->returnKind == TypeKind::String);
    fs::remove_all(tmp);
}

static void TestClassOnlyPackageHasPackage() {
    // HasPackage feeds the type-alias clash check's "indexed library
    // package" arm (and the module-path qualification routing). A
    // package file that declares only classes extracts no
    // function-shaped symbols, but its root name is still a reserved
    // package name — stdlib/concurrent.n is exactly this shape.
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_classonly");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    std::ofstream(tmp / "concurrent.n")
        << "class Mutex {\n"
        << "    public native void lock();\n"
        << "}\n";

    SymbolIndex index;
    index.LoadFile((tmp / "concurrent.n").string());
    CHECK(index.Resolve("concurrent", "lock") == nullptr);
    CHECK(index.HasPackage("concurrent"));
    fs::remove_all(tmp);
}

static void TestClassBodyMethodsSkipped() {
    // A class body at file top level is a scope the scanner must skip:
    // a method is not a package function. Project sources flow through
    // this scanner for go-to-definition, and user files carry classes.
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_classbody");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    std::ofstream(tmp / "shapes.n")
        << "class Point {\n"
        << "    int x;\n"
        << "    int getX() {\n"
        << "        return x;\n"
        << "    }\n"
        << "}\n"
        << "int area(Point p) {\n"
        << "    return 0;\n"
        << "}\n";

    SymbolIndex index;
    index.LoadLibraryDir(tmp.string());
    CHECK(index.Resolve("shapes", "area") != nullptr);
    CHECK(index.Resolve("shapes", "getX") == nullptr);
    fs::remove_all(tmp);
}

static void TestFindStdLibDir() {
    // Build <tmp>/a/b with <tmp>/a/stdlib; starting from b, the walk up must
    // find it.
    fs::path root = nlang::test::ScratchDir("nlang_ls_locate");
    fs::remove_all(root);
    fs::path start = root / "a" / "b";
    fs::create_directories(start / ".." / "stdlib");
    std::string found = FindStdLibDir(start.string());
    CHECK(!found.empty());
    CHECK(fs::exists(fs::path(found)));
    fs::remove_all(root);

    // No stdlib anywhere -> empty.
    fs::path none = nlang::test::ScratchDir("nlang_ls_none");
    fs::remove_all(none);
    fs::create_directories(none);
    CHECK(FindStdLibDir(none.string()).empty());
    fs::remove_all(none);
}

static void TestTypeKinds() {
    CHECK(TypeKindFromName("int") == TypeKind::Int);
    CHECK(TypeKindFromName("long") == TypeKind::Long);
    CHECK(TypeKindFromName("float") == TypeKind::Float);
    CHECK(TypeKindFromName("double") == TypeKind::Double);
    CHECK(TypeKindFromName("string") == TypeKind::String);
    CHECK(TypeKindFromName("List<string>") == TypeKind::ListString);
    //"any" is no longer a type kind: print takes a string, so an unknown
    //spelling falls through to Unknown like any other unrecognized name.
    CHECK(TypeKindFromName("any") == TypeKind::Unknown);
    CHECK(TypeKindFromName("void") == TypeKind::Void);
    CHECK(TypeKindFromName("widget") == TypeKind::Unknown);
    CHECK(NameOfTypeKind(TypeKind::Int) == "int");
    CHECK(NameOfTypeKind(TypeKind::Long) == "long");
    CHECK(NameOfTypeKind(TypeKind::Double) == "double");
    CHECK(NameOfTypeKind(TypeKind::ListString) == "List<string>");
    CHECK(NameOfTypeKind(TypeKind::Void) == "void");

    SymbolIndex index;
    index.LoadLibraryDir(STDLIB_DIR);

    const SymbolInfo* print = index.Resolve("io", "printLine");
    CHECK(print != nullptr);
    if (print) {
        CHECK(print->returnKind == TypeKind::Void);
        CHECK(print->params.size() == 1
              && print->params[0].kind == TypeKind::String);
    }

    const SymbolInfo* sqrt = index.Resolve("math", "sqrt");
    CHECK(sqrt != nullptr);
    if (sqrt) {
        CHECK(sqrt->returnKind == TypeKind::Double);
        CHECK(sqrt->params.size() == 1
              && sqrt->params[0].kind == TypeKind::Double);
    }

    const SymbolInfo* absi = index.Resolve("math", "absi");
    CHECK(absi != nullptr && absi->params[0].kind == TypeKind::Int);

    const SymbolInfo* listFiles = index.Resolve("fs", "listFiles");
    CHECK(listFiles != nullptr
          && listFiles->returnKind == TypeKind::ListString);

    const SymbolInfo* writeFile = index.Resolve("io", "writeFile");
    CHECK(writeFile != nullptr && writeFile->returnKind == TypeKind::Void);
}

static void TestClear() {
    SymbolIndex index;
    index.LoadLibraryDir(STDLIB_DIR);
    //The v0.14.25 device-line merge adds the tensor surface's four
    //modules (root 26, tensor.kernel 253, tensor.index 84 and
    //tensor.device 20 = 383 records, +183 over the 200 above) and two
    //net natives (SocketException's named error-code readers
    //_errAddrInUse/_errHostNotFound), moving the pin 443 -> 628.
    if (index.size() != kStdlibSymbolPin)
        PrintIndexShape(index);
    CHECK(index.size() == kStdlibSymbolPin);
    index.Clear();
    CHECK(index.size() == 0);
    CHECK(index.Resolve("io", "printLine") == nullptr);
    CHECK(index.Packages().empty());
    //Loaded-file markers were dropped too: the same dir re-indexes fully.
    index.LoadLibraryDir(STDLIB_DIR);
    //The v0.14.25 device-line merge adds the tensor surface's four
    //modules (root 26, tensor.kernel 253, tensor.index 84 and
    //tensor.device 20 = 383 records, +183 over the 200 above) and two
    //net natives (SocketException's named error-code readers
    //_errAddrInUse/_errHostNotFound), moving the pin 443 -> 628.
    if (index.size() != kStdlibSymbolPin)
        PrintIndexShape(index);
    CHECK(index.size() == kStdlibSymbolPin);
}

static void TestBlockCommentBraces() {
    // Braces inside /* */ comments must not move the body depth, and
    // the block-comment state carries across lines (a spanning comment
    // governs every line until its closing '*/'). Both directions
    // matter at the top level: a '{' in comment text must not swallow
    // the next declaration, and a spanning comment's braces must not
    // leak onto the lines after it.
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_blockcmt");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    std::ofstream(tmp / "place.n")
        << "/* TODO: rework the { */\n"
        << "int place(int x) {\n"
        << "    /* a comment spanning\n"
        << "       lines with a } inside */\n"
        << "    return x;\n"
        << "}\n"
        << "/* another spanning one\n"
        << "   holding a { before the close */\n"
        << "int late() {\n"
        << "    return 2;\n"
        << "}\n";

    SymbolIndex index;
    index.LoadLibraryDir(tmp.string());
    CHECK(index.size() == 2);
    CHECK(index.Resolve("place", "place") != nullptr);
    CHECK(index.Resolve("place", "late") != nullptr);
    fs::remove_all(tmp);
}

static void TestLoadLibraryDirOnce() {
    //LoadLibraryDirOnce parses each dir once per generation (Clear
    //resets the guard), keyed by DirKey: folded . / .. segments, one
    //separator form, ASCII lower case on Windows — two spellings of
    //the same dir must not double the symbols.
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_dironce");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    std::ofstream(tmp / "once.n") << "int one() {\n    return 1;\n}\n";

    SymbolIndex index;
    index.LoadLibraryDirOnce(tmp.string());
    std::string alt = tmp.string();
    std::replace(alt.begin(), alt.end(), '\\', '/');
#ifdef _WIN32
    std::transform(alt.begin(), alt.end(), alt.begin(),
        [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
#endif
    index.LoadLibraryDirOnce(alt);
    CHECK(index.size() == 1);
    CHECK(index.Resolve("once", "one") != nullptr);

    //A fresh generation (Clear) re-parses: edited content shows up.
    index.Clear();
    std::ofstream(tmp / "once.n") << "int one() {\n    return 1;\n}\n"
                                  << "int two() {\n    return 2;\n}\n";
    index.LoadLibraryDirOnce(tmp.string());
    CHECK(index.size() == 2);
    fs::remove_all(tmp);
}

static void TestResolveFirstInsertWins() {
    // Resolve returns the FIRST indexed match — a scan, not a lookup
    // that dedups. The IDE feeds library dirs in the compiler's search
    // order (import paths before the project's own dir), so a package
    // declared in both layers must resolve to the copy the compiler
    // builds: the earlier-indexed one.
    fs::path dirA = nlang::test::ScratchDir("nlang_ls_first_a");
    fs::path dirB = nlang::test::ScratchDir("nlang_ls_first_b");
    fs::remove_all(dirA);
    fs::remove_all(dirB);
    fs::create_directories(dirA);
    fs::create_directories(dirB);
    std::ofstream(dirA / "dup.n") << "int f(int a) {\n    return a;\n}\n";
    std::ofstream(dirB / "dup.n")
        << "string f(string s) {\n    return s;\n}\n";

    SymbolIndex index;
    index.LoadLibraryDir(dirA.string());
    index.LoadLibraryDir(dirB.string());
    //Both copies stay indexed (completion lists each); Resolve picks
    //the first.
    CHECK(index.size() == 2);
    const SymbolInfo* f = index.Resolve("dup", "f");
    CHECK(f != nullptr);
    if (f)
        CHECK(f->returnType == "int");
    fs::remove_all(dirA);
    fs::remove_all(dirB);
}

static void TestResolveDottedPackage() {
    // Go-to-definition splits a qualified name at the LAST dot: the
    // whole dotted prefix is the package ("gfx.color.draw" resolves as
    // package "gfx.color", name "draw"). This pins the documented
    // LoadFileOnce(path, package) contract: the CALLER supplies the
    // dotted package, and under a matched root the bare file stem is
    // not the package. (No in-tree caller feeds a dotted package yet;
    // the compiler's LoadLibrarySource forwards the raw matched root
    // today.)
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_dotted");
    fs::remove_all(tmp);
    fs::create_directories(tmp / "gfx");
    std::ofstream(tmp / "gfx" / "color.n")
        << "int draw() {\n    return 1;\n}\n";

    SymbolIndex index;
    index.LoadFileOnce((tmp / "gfx" / "color.n").string(), "gfx.color");
    CHECK(index.Resolve("gfx.color", "draw") != nullptr);
    CHECK(index.Resolve("color", "draw") == nullptr);
    CHECK(index.HasPackage("gfx.color"));
    fs::remove_all(tmp);
}

static void TestNestedPackagesFromLibraryDir() {
    // A library tree holds nested package paths: "vendor/graphics.n" is
    // package "vendor.graphics" (the compiler's path-to-package rule).
    // The walk must descend — a flat walk never sees the file at all.
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_nested");
    fs::remove_all(tmp);
    fs::create_directories(tmp / "vendor" / "deep");
    fs::create_directories(tmp / ".hidden");
    std::ofstream(tmp / "vendor" / "graphics.n")
        << "native int draw(int shape);\n";
    std::ofstream(tmp / "vendor" / "deep" / "shapes.n")
        << "native int area(int radius);\n";
    std::ofstream(tmp / ".hidden" / "secret.n")
        << "native int hide();\n";
    std::ofstream(tmp / "bad.stem.n")
        << "native int dotted();\n";

    SymbolIndex index;
    index.LoadLibraryDir(tmp.string());
    CHECK(index.Resolve("vendor.graphics", "draw") != nullptr);
    CHECK(index.Resolve("vendor.deep.shapes", "area") != nullptr);
    CHECK(index.PackageFilePath("vendor.graphics")
        == (tmp / "vendor" / "graphics.n").string());
    // Nothing under a dot directory can be imported (a package segment
    // is an identifier), and a dotted stem is a source shape the
    // compiler rejects — neither may surface in completion.
    CHECK(!index.HasPackage(".hidden.secret"));
    CHECK(!index.HasPackage("bad.stem"));
    fs::remove_all(tmp);
}

static void TestPackageFilePath() {
    // PackageFilePath answers "which file declares this package" for
    // import go-to-definition. It is FILE-based truth, not symbol-based:
    // a classes-only file indexes no symbols yet still answers — and the
    // first indexed file wins, mirroring Resolve's first-match rule.
    SymbolIndex index;
    index.LoadLibraryDir(STDLIB_DIR);
    const std::string ioPath = index.PackageFilePath("io");
    CHECK(ioPath.find("io.n") != std::string::npos);
    CHECK(index.PackageFilePath("no.such.pkg").empty());
    //Clear drops the map together with the symbols.
    index.Clear();
    CHECK(index.PackageFilePath("io").empty());

    fs::path dirA = nlang::test::ScratchDir("nlang_ls_pkgfile_a");
    fs::path dirB = nlang::test::ScratchDir("nlang_ls_pkgfile_b");
    fs::remove_all(dirA);
    fs::remove_all(dirB);
    fs::create_directories(dirA);
    fs::create_directories(dirB);
    std::ofstream(dirA / "classes_only.n")
        << "// no package-level functions at all\n"
        << "class Point {\n"
        << "    int x;\n"
        << "}\n";
    std::ofstream(dirA / "dup.n") << "int f(int a) {\n    return a;\n}\n";
    std::ofstream(dirB / "dup.n") << "int f(int a) {\n    return a;\n}\n";

    SymbolIndex two;
    two.LoadLibraryDir(dirA.string());
    two.LoadLibraryDir(dirB.string());
    CHECK(two.PackageFilePath("classes_only")
        == (dirA / "classes_only.n").string());
    CHECK(two.PackageFilePath("dup") == (dirA / "dup.n").string());
    fs::remove_all(dirA);
    fs::remove_all(dirB);
}

static void TestTypeHeadersIndexed() {
    //The reverse lookup's source arm has to be able to list TYPE
    //candidates: the symbol face used to hold functions only, so a
    //package that exists only as loose sources got no hint for a type
    //member the packaged form would hint (the note over
    //BuildEnvironment's ProbeLibrarySubtree). A type header is a type
    //record — no return type, no parameters — carrying the declaration's
    //tier, and class/interface bodies stay skipped (a member is not a
    //package symbol).
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_typehdr");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    std::ofstream(tmp / "types.n")
        << "protected class PGuard {\n    int f;\n}\n"
        << "public class Visible {\n    int f;\n}\n"
        << "private class Hidden {\n    int f;\n}\n"
        << "struct Shape {\n    int s;\n}\n"
        << "enum Mode {\n    Left, Right\n}\n"
        << "interface Speakable {\n    public string say();\n}\n"
        << "native class RawBox {\n    int f;\n}\n"
        << "int plain() {\n    return 1;\n}\n";

    SymbolIndex index;
    index.LoadFile((tmp / "types.n").string());

    const SymbolInfo* guard = index.Resolve("types", "PGuard");
    CHECK(guard != nullptr && guard->kind == SymbolKind::Type);
    if (guard)
        CHECK(guard->access == DeclAccess::Protected);

    const SymbolInfo* visible = index.Resolve("types", "Visible");
    CHECK(visible != nullptr && visible->kind == SymbolKind::Type);
    if (visible)
        CHECK(visible->access == DeclAccess::Public);

    const SymbolInfo* hidden = index.Resolve("types", "Hidden");
    CHECK(hidden != nullptr && hidden->kind == SymbolKind::Type);
    if (hidden)
        CHECK(hidden->access == DeclAccess::Private);

    const SymbolInfo* shape = index.Resolve("types", "Shape");
    CHECK(shape != nullptr && shape->kind == SymbolKind::Type);
    const SymbolInfo* mode = index.Resolve("types", "Mode");
    CHECK(mode != nullptr && mode->kind == SymbolKind::Type);
    const SymbolInfo* iface = index.Resolve("types", "Speakable");
    CHECK(iface != nullptr && iface->kind == SymbolKind::Type);

    //'native' rides the type header the way it rides a function header
    //(the stdlib declares its native classes exactly this shape).
    const SymbolInfo* raw = index.Resolve("types", "RawBox");
    CHECK(raw != nullptr && raw->kind == SymbolKind::Type);
    if (raw)
        CHECK(raw->native);

    //Function records keep their kind — the candidate walk feeds on both
    //record kinds; the IDE filter (kind == Function) is what keeps the
    //completion surface function-only, not the store.
    const SymbolInfo* plain = index.Resolve("types", "plain");
    CHECK(plain != nullptr && plain->kind == SymbolKind::Function);
    CHECK(index.CompletePackage("types").size() == 8);
    //Bodies never join: say() inside the interface and f inside the
    //classes stay member-owned (the rule TestClassBodyMethodsSkipped
    //pins for class methods).
    CHECK(index.Resolve("types", "say") == nullptr);
    CHECK(index.Resolve("types", "f") == nullptr);
    fs::remove_all(tmp);
}

static void TestDeclarationShapesIndexed() {
    //I1: the stdlib is written in one standard shape
    //(the header line ending at ';' or '{'), but third-party and user
    //library sources are not. The compact one-line body, the brace on its
    //own line, and the wrapped parameter list must reach the candidate
    //set too, so the scanner joins a declaration's continuation lines
    //before matching. The protected pair proves the tier still lands when
    //the shape is non-standard (the access clause rides the joined line).
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_declshape");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    std::ofstream(tmp / "shapes.n")
        << "int compactOne(int a) { return a; }\n"
        << "protected int compactHidden(int a) { return a; }\n"
        << "int allmanBrace(int a)\n"
        << "{\n"
        << "    return a;\n"
        << "}\n"
        << "int wrappedParams(int a,\n"
        << "    int b)\n"
        << "{\n"
        << "    return a + b;\n"
        << "}\n";

    SymbolIndex index;
    index.LoadLibraryDir(tmp.string());

    const SymbolInfo* compact = index.Resolve("shapes", "compactOne");
    CHECK(compact != nullptr);
    if (compact) {
        CHECK(compact->returnType == "int");
        CHECK(compact->params.size() == 1);
        if (!compact->params.empty())
            CHECK(compact->params[0].name == "a");
    }
    const SymbolInfo* hidden = index.Resolve("shapes", "compactHidden");
    CHECK(hidden != nullptr);
    if (hidden)
        CHECK(hidden->access == DeclAccess::Protected);
    const SymbolInfo* allman = index.Resolve("shapes", "allmanBrace");
    CHECK(allman != nullptr && allman->returnType == "int");
    const SymbolInfo* wrapped = index.Resolve("shapes", "wrappedParams");
    CHECK(wrapped != nullptr && wrapped->returnType == "int");
    if (wrapped) {
        CHECK(wrapped->params.size() == 2);
        if (wrapped->params.size() == 2) {
            CHECK(wrapped->params[0].name == "a");
            CHECK(wrapped->params[1].name == "b");
        }
    }
    //Four declarations, four records — the join must not swallow one
    //declaration into its neighbour (a body line ends at ';' and the
    //header ends where its brace opens).
    CHECK(index.size() == 4);
    fs::remove_all(tmp);
}

//Defined in test_symbol_type_members.cpp (v0.13.25 D-B source arm).
void TestTypeMemberRecords();

int main() {
    TestLoadsRealStdLib();
    TestResolvePrint();
    TestSemanticParamNames();
    TestCompletion();
    TestNlangFunctionIsNotNative();
    TestDeclaredAccessCaptured();
    TestTypeHeadersIndexed();
    TestDeclarationShapesIndexed();
    TestPackageComesFromFilePath();
    TestClassOnlyPackageHasPackage();
    TestClassBodyMethodsSkipped();
    TestBlockCommentBraces();
    TestFindStdLibDir();
    TestTypeKinds();
    TestClear();
    TestLoadLibraryDirOnce();
    TestResolveFirstInsertWins();
    TestResolveDottedPackage();
    TestNestedPackagesFromLibraryDir();
    TestPackageFilePath();
    TestTypeMemberRecords();
    if (g_failures > 0) {
        std::printf("%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
