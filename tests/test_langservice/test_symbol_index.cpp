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

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

//Pin for the stdlib free-function surface (per-package breakdown in
//TestLoadsRealStdLib). A surface change updates the constant AND the
//breakdown comment; the printer turns any future drift into a
//per-package diff instead of bare FAIL lines.
constexpr std::size_t kStdlibSymbolPin = 340;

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
    // 340 functions: io 22 (13 natives + 5 typed-reader wrappers + 4
    // Base64 codecs; the v11 park native and the byte helpers moved
    // from net, the monotonic clock moved to system in v0.13.4),
    // math 26 (the v0.13.12 CSPRNG byte surface randomBytes),
    // fs 12 (the binary read pair readBytes/readFloats, plus the
    // v0.13.12 writeBytes and modifiedTimeMs),
    // thread 7 (the K3 materialized package plus the P2-2 failure
    // probes), tensor 200 (the v0.12.7 surface: broadcasting
    // elementwise with scalar arms, the view family
    // transpose(+axes)/flatten/slice/broadcastTo, axis sums, generic
    // reshape with -1 inference, elementwise exp/log/clamp, concat,
    // matmul, and the plain-NLang layer relu/softmax/crossEntropyLoss;
    // the v0.13.7 vector-ops layer: neg, the reversed scalar arms,
    // axis max/min, gather, argmax/argmin, eq, oneHot, uniform, and
    // the activation additions reluGrad/tanh),
    // net 54 (the script ping plus the internal _nowMs/_lastErrorText/
    // _lastErrorCode/_throwNet/_ping/resolveList, the _tcp* natives
    // incl. the option setters and the internal _toBytes/_fromBytes,
    // the 20 _udp* natives and the 5 _icmp* natives; class methods
    // are not free functions), system 2 (the wall and monotonic clocks),
    // url 4 (the percent and form codecs; the Url class members are not
    // free functions), gzip 4 (the compress/decompress wrappers and the
    // two native codec declarations), http.client 6 (the buffered
    // convenience calls get/post/put/del/request plus the lazy
    // defaultClient, all in the http/client.n sub-module; the Http*
    // class members, which stay in http.n, are not free functions),
    // regex 1 (the
    // quoteMeta escaping helper; the Regex/Match classes and the engine
    // classes are not free functions), json 1 (the parse entry point;
    // the JsonValue class family and the parser classes are not free
    // functions), web 1 (hexEncode, the byte-to-hex helper behind the
    // session id, with web/form.n's multipart boundary to come; the App,
    // Router, Session and MemorySessionStore class members are not free
    // functions).
    if (index.size() != kStdlibSymbolPin)
        PrintIndexShape(index);
    CHECK(index.size() == kStdlibSymbolPin);
}

static void TestResolvePrint() {
    SymbolIndex index;
    index.LoadLibraryDir(STDLIB_DIR);
    const SymbolInfo* s = index.Resolve("io", "print");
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
    CHECK(fsSyms.size() == 12);

    //Packages() lists free-function surfaces: the net module's free
    //functions (ping, the internal natives) put net back in the list,
    //and web.n's hexEncode puts web in it. A module whose surface is
    //only classes is absent: after the http split the six free
    //functions live in http/client.n, so the third slot spells
    //http.client and plain http drops out of the list.
    const auto namespaces = index.Packages();
    CHECK(namespaces.size() == 13);
    CHECK(namespaces[0] == "fs");
    CHECK(namespaces[1] == "gzip");
    CHECK(namespaces[2] == "http.client");
    CHECK(namespaces[3] == "io");
    CHECK(namespaces[4] == "json");
    CHECK(namespaces[5] == "math");
    CHECK(namespaces[6] == "net");
    CHECK(namespaces[7] == "regex");
    CHECK(namespaces[8] == "system");
    CHECK(namespaces[9] == "tensor");
    CHECK(namespaces[10] == "thread");
    CHECK(namespaces[11] == "url");
    CHECK(namespaces[12] == "web");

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

    const SymbolInfo* print = index.Resolve("io", "print");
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
    if (index.size() != kStdlibSymbolPin)
        PrintIndexShape(index);
    CHECK(index.size() == kStdlibSymbolPin);
    index.Clear();
    CHECK(index.size() == 0);
    CHECK(index.Resolve("io", "print") == nullptr);
    CHECK(index.Packages().empty());
    //Loaded-file markers were dropped too: the same dir re-indexes fully.
    index.LoadLibraryDir(STDLIB_DIR);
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
    // not the package. (The compiler's LoadLibrarySource derives that
    // package through SymbolIndex::PackageUnderRoot.)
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

int main() {
    TestLoadsRealStdLib();
    TestResolvePrint();
    TestSemanticParamNames();
    TestCompletion();
    TestNlangFunctionIsNotNative();
    TestDeclaredAccessCaptured();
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
    if (g_failures > 0) {
        std::printf("%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
