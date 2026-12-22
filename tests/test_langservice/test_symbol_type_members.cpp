/*--- test_symbol_type_members.cpp - the type-member records of the symbol
index (v0.13.25 spec D-B, source arm). Pins what the member scan records
(class static fields and static methods, enum constants, interface static
methods and constants) and what it must never record (enum methods — the
grammar's EnumMethod has no static arm, so `Type.method` is rejected for
them; class instance fields, class instance methods, constructors, struct
fields, interface instance signatures), the two access tiers it carries
(member tier + owner-tier ownerAccess), and the exclusion contract: the
four existing query faces (Resolve / CompletePackage / Packages / HasPackage)
and size() see only the module-level surface, never a member name.
Called from test_symbol_index.cpp's main (one exe, one harness). --------*/
#include "test_support/test_scratch.h"
#include "nlang/langservice/SymbolIndex.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace nlang::langservice;

extern int g_failures;   //defined in test_symbol_index.cpp (shared CHECK tally)

#define CHECK_TM(cond) do { \
    if (!(cond)) { \
        std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

#ifndef STDLIB_DIR
#define STDLIB_DIR "."
#endif

//The fixture carries every record/no-record arm the scanner distinguishes.
//Spelling notes (each shape pinned against the language face):
// - `public static const int MAX = 9;` and `public static int count = 3;`
//   are the const and non-const class static field shapes (stdlib/json.n
//   JsonText.MAX_DEPTH and the corpora's `public static int K = 7`).
// - a constructor is a header whose name equals the owner type's.
// - enum bodies come in the one-line shape (`enum Status { Ok, Err }`,
//   stdlib/json.n JsonKind) and the methods-after-`;` shape (manual 4.6.2).
// - an interface carries `static` methods with bodies, `static const`
//   constants, and bare instance signatures (manual 4.9.2/4.9.3 IMath).
static const char* kFixtureSource =
    "int helper() { return 1; }\n"
    "class Widget {\n"
    "    public static const int MAX = 9;\n"
    "    private static const string TAG = \"w\";\n"
    "    public static int count = 3;\n"
    "    public static Widget make() { return Widget(); }\n"
    "    private static int secret() { return 2; }\n"
    "    public int id() { return 1; }\n"
    "    private int x = 0;\n"
    "    Widget() { }\n"
    "    /*\n"
    "    public static int bogus = 1;\n"
    "    static int bogusM() { return 1; }\n"
    "    */\n"
    "    public static pkg.Shape shape;\n"
    "    public static int noted = 8;       // trailing note\n"
    "    public static int helper() { return 3; }\n"
    "}\n"
    "enum Color {\n"
    "    Red,\n"
    "    Green;\n"
    "    int toInt() { return this; }\n"
    "}\n"
    "enum Status { Ok, Err }\n"
    "protected class Keeper {\n"
    "    public static const int K = 5;\n"
    "}\n"
    "interface IMath {\n"
    "    static int twice(int x) { return x * 2; }\n"
    "    static const int base = 8;\n"
    "    int sign(int x);\n"
    "}\n"
    "struct Point {\n"
    "    int x;\n"
    "    Point() { }\n"
    "}\n"
    "class Box<T> {\n"
    "    public static int instances = 0;\n"
    "    public T value;\n"
    "}\n";

static SymbolIndex LoadFixture() {
    fs::path tmp = nlang::test::ScratchDir("nlang_ls_typemembers");
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    {
        std::ofstream out(tmp / "shapes.n");
        out << kFixtureSource;
    }
    SymbolIndex index;
    index.LoadLibraryDir(tmp.string());
    fs::remove_all(tmp);
    return index;
}

static void TestClassStaticsRecorded(const SymbolIndex &index) {
    const TypeMemberInfo *pMax =
        index.ResolveTypeMember("shapes", "Widget", "MAX");
    CHECK_TM(pMax != nullptr);
    if (pMax != nullptr) {
        CHECK_TM(pMax->kind == MemberKind::StaticField);
        CHECK_TM(pMax->access == DeclAccess::Public);
        CHECK_TM(pMax->ownerAccess == DeclAccess::Public);
        CHECK_TM(pMax->pkg == "shapes");
        CHECK_TM(pMax->typeName == "Widget");
    }
    const TypeMemberInfo *pTag =
        index.ResolveTypeMember("shapes", "Widget", "TAG");
    CHECK_TM(pTag != nullptr);
    if (pTag != nullptr)
        CHECK_TM(pTag->access == DeclAccess::Private);
    const TypeMemberInfo *pCount =
        index.ResolveTypeMember("shapes", "Widget", "count");
    CHECK_TM(pCount != nullptr);
    if (pCount != nullptr)
        CHECK_TM(pCount->kind == MemberKind::StaticField);
    const TypeMemberInfo *pMake =
        index.ResolveTypeMember("shapes", "Widget", "make");
    CHECK_TM(pMake != nullptr);
    if (pMake != nullptr)
        CHECK_TM(pMake->kind == MemberKind::Method);
    const TypeMemberInfo *pSecret =
        index.ResolveTypeMember("shapes", "Widget", "secret");
    CHECK_TM(pSecret != nullptr);
    if (pSecret != nullptr) {
        CHECK_TM(pSecret->kind == MemberKind::Method);
        CHECK_TM(pSecret->access == DeclAccess::Private);
    }
}

static void TestInstanceAndCtorNeverRecorded(const SymbolIndex &index) {
    //Instance field, instance method, constructor: none is reachable
    //through the `Type.member` qualified spelling, so none is a record.
    CHECK_TM(index.ResolveTypeMember("shapes", "Widget", "id") == nullptr);
    CHECK_TM(index.ResolveTypeMember("shapes", "Widget", "x") == nullptr);
    CHECK_TM(
        index.ResolveTypeMember("shapes", "Widget", "Widget") == nullptr);
    //struct members: NLang structs have no static member kind at all.
    CHECK_TM(index.ResolveTypeMember("shapes", "Point", "x") == nullptr);
    CHECK_TM(index.ResolveTypeMember("shapes", "Point", "Point") == nullptr);
    //interface instance signature: not reachable through `IFace.member`.
    CHECK_TM(index.ResolveTypeMember("shapes", "IMath", "sign") == nullptr);
    //unknown names on known types stay null (no near-miss invention).
    CHECK_TM(
        index.ResolveTypeMember("shapes", "Widget", "nope") == nullptr);
    CHECK_TM(
        index.ResolveTypeMember("shapes", "Nope", "MAX") == nullptr);
}

static void TestEnumArmsRecorded(const SymbolIndex &index) {
    const TypeMemberInfo *pRed =
        index.ResolveTypeMember("shapes", "Color", "Red");
    CHECK_TM(pRed != nullptr);
    if (pRed != nullptr)
        CHECK_TM(pRed->kind == MemberKind::EnumConstant);
    CHECK_TM(index.ResolveTypeMember("shapes", "Color", "Green") != nullptr);
    //Enum methods record NOTHING (v0.13.25 B3 review Medium): the
    //grammar's EnumMethod has no static arm, so `Type.method` is
    //rejected for them — a record would let the note advise a spelling
    //the compiler itself refuses.
    CHECK_TM(index.ResolveTypeMember("shapes", "Color", "toInt") == nullptr);
    //The one-line enum body (the JsonKind shape) records its constants too.
    CHECK_TM(index.ResolveTypeMember("shapes", "Status", "Ok") != nullptr);
    CHECK_TM(index.ResolveTypeMember("shapes", "Status", "Err") != nullptr);
}

static void TestInterfaceArmsRecorded(const SymbolIndex &index) {
    const TypeMemberInfo *pTwice =
        index.ResolveTypeMember("shapes", "IMath", "twice");
    CHECK_TM(pTwice != nullptr);
    if (pTwice != nullptr)
        CHECK_TM(pTwice->kind == MemberKind::Method);
    const TypeMemberInfo *pBase =
        index.ResolveTypeMember("shapes", "IMath", "base");
    CHECK_TM(pBase != nullptr);
    if (pBase != nullptr)
        CHECK_TM(pBase->kind == MemberKind::InterfaceConstant);
}

static void TestCommentAndNoteLegs(const SymbolIndex &index) {
    //Text inside a multi-line /* */ comment in a type body is comment,
    //not a member — the scan must skip it exactly like the top-level
    //arm does (review High-1: the stdlib and third-party sources spell
    //commented-out member code inside block comments).
    CHECK_TM(index.ResolveTypeMember("shapes", "Widget", "bogus")
                 == nullptr);
    CHECK_TM(index.ResolveTypeMember("shapes", "Widget", "bogusM")
                 == nullptr);
    //Members after the comment still record, and the trailing `// note`
    //shape (http/client.n's real `shared` field) records too: the
    //recognizers see the code part of the line.
    const TypeMemberInfo *pShape =
        index.ResolveTypeMember("shapes", "Widget", "shape");
    CHECK_TM(pShape != nullptr);
    if (pShape != nullptr)
        CHECK_TM(pShape->kind == MemberKind::StaticField);
    CHECK_TM(index.ResolveTypeMember("shapes", "Widget", "noted")
                 != nullptr);
    //A member named like a module-level function keeps both answers:
    //the module pool still resolves the function, the type dimension
    //resolves the member (the storages are independent).
    CHECK_TM(index.Resolve("shapes", "helper") != nullptr);
    CHECK_TM(index.Resolve("shapes", "helper")->kind
                 == SymbolKind::Function);
    const TypeMemberInfo *pHelper =
        index.ResolveTypeMember("shapes", "Widget", "helper");
    CHECK_TM(pHelper != nullptr);
    if (pHelper != nullptr)
        CHECK_TM(pHelper->kind == MemberKind::Method);
}

static void TestOwnerAccessTiers(const SymbolIndex &index) {
    //The two-layer gate's owner tier is load-bearing exactly when the
    //owner is NOT public: a public member of a protected owner records
    //ownerAccess Protected (review Medium-1: this pin is what a
    //flattening-to-Public regression cannot pass).
    const TypeMemberInfo *pK = index.ResolveTypeMember("shapes", "Keeper",
                                                       "K");
    CHECK_TM(pK != nullptr);
    if (pK != nullptr) {
        CHECK_TM(pK->access == DeclAccess::Public);
        CHECK_TM(pK->ownerAccess == DeclAccess::Protected);
    }
}

static void TestGenericOwnerRecorded(const SymbolIndex &index) {
    //Template classes record under the bare type name (the artifact arm
    //keys template rows by the erased spelling): the `value` field is an
    //instance field (not recorded), the static is recorded.
    const TypeMemberInfo *pInst =
        index.ResolveTypeMember("shapes", "Box", "instances");
    CHECK_TM(pInst != nullptr);
    if (pInst != nullptr)
        CHECK_TM(pInst->kind == MemberKind::StaticField);
    CHECK_TM(index.ResolveTypeMember("shapes", "Box", "value") == nullptr);
}

static void TestFourFacesExcluded(const SymbolIndex &index) {
    //Module-level surface stays intact: the free function and every type
    //header are indexed records.
    CHECK_TM(index.Resolve("shapes", "helper") != nullptr);
    CHECK_TM(index.Resolve("shapes", "Widget") != nullptr);
    CHECK_TM(index.Resolve("shapes", "helper")->kind == SymbolKind::Function);
    //A member name never lands in the module pool: Resolve is unchanged.
    CHECK_TM(index.Resolve("shapes", "MAX") == nullptr);
    CHECK_TM(index.Resolve("shapes", "make") == nullptr);
    CHECK_TM(index.Resolve("shapes", "Red") == nullptr);
    CHECK_TM(index.Resolve("shapes", "twice") == nullptr);
    //CompletePackage answers exactly the module-level names.
    std::vector<std::string> got;
    for (const SymbolInfo *p : index.CompletePackage("shapes"))
        got.push_back(p->name);
    std::sort(got.begin(), got.end());
    const std::vector<std::string> want = {
        "Box", "Color", "IMath", "Keeper", "Point", "Status", "Widget",
        "helper"
    };
    CHECK_TM(got == want);
    if (got != want) {
        for (const std::string &n : got)
            std::printf("    CompletePackage got: %s\n", n.c_str());
    }
    //Packages/HasPackage/size see no type-scoped or member-shaped entry:
    //a member's owner is a type, not a package, and members are not
    //symbols.
    CHECK_TM(index.Packages() == std::vector<std::string>{ "shapes" });
    CHECK_TM(index.HasPackage("shapes"));
    CHECK_TM(!index.HasPackage("shapes.Widget"));
    CHECK_TM(index.size() == 8);
}

static void TestRealStdLibTypeMembers() {
    //The scanner against the real grammar corpus: json.n JsonText carries
    //the const static field, the private const static field and the public
    //static method shapes; the one-line JsonKind enum body records its
    //constants.
    SymbolIndex index;
    index.LoadLibraryDir(STDLIB_DIR);
    const TypeMemberInfo *pDepth =
        index.ResolveTypeMember("json", "JsonText", "MAX_DEPTH");
    CHECK_TM(pDepth != nullptr);
    if (pDepth != nullptr) {
        CHECK_TM(pDepth->kind == MemberKind::StaticField);
        CHECK_TM(pDepth->access == DeclAccess::Public);
        CHECK_TM(pDepth->ownerAccess == DeclAccess::Public);
    }
    const TypeMemberInfo *pHex =
        index.ResolveTypeMember("json", "JsonText", "HEX_DIGITS");
    CHECK_TM(pHex != nullptr);
    if (pHex != nullptr)
        CHECK_TM(pHex->access == DeclAccess::Private);
    const TypeMemberInfo *pKind =
        index.ResolveTypeMember("json", "JsonText", "kindName");
    CHECK_TM(pKind != nullptr);
    if (pKind != nullptr)
        CHECK_TM(pKind->kind == MemberKind::Method);
    CHECK_TM(index.ResolveTypeMember("json", "JsonKind", "Null") != nullptr);
    //A real class's instance methods (virtual and native alike) stay
    //unrecorded: they are reachable only through a value receiver.
    CHECK_TM(index.ResolveTypeMember("json", "JsonValue", "getString")
                 == nullptr);
    CHECK_TM(index.ResolveTypeMember("io", "ByteStream", "readInt")
                 == nullptr);
    CHECK_TM(index.ResolveTypeMember("io", "ByteStream", "ByteStream")
                 == nullptr);
    //The protected-owner tier against the real tree: regex.nodes' RENode
    //is a protected class with public static constants.
    const TypeMemberInfo *pKChar =
        index.ResolveTypeMember("regex.nodes", "RENode", "kChar");
    CHECK_TM(pKChar != nullptr);
    if (pKChar != nullptr)
        CHECK_TM(pKChar->ownerAccess == DeclAccess::Protected);
    //The trailing-// stdlib shape: http.client's shared default client.
    CHECK_TM(index.ResolveTypeMember("http.client", "HttpClient", "shared")
                 != nullptr);
}

void TestTypeMemberRecords() {
    const SymbolIndex fixture = LoadFixture();
    TestClassStaticsRecorded(fixture);
    TestInstanceAndCtorNeverRecorded(fixture);
    TestEnumArmsRecorded(fixture);
    TestInterfaceArmsRecorded(fixture);
    TestCommentAndNoteLegs(fixture);
    TestOwnerAccessTiers(fixture);
    TestGenericOwnerRecorded(fixture);
    TestFourFacesExcluded(fixture);
    TestRealStdLibTypeMembers();
}
