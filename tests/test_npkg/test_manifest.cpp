//tests/test_npkg/test_manifest.cpp - embedded-manifest unit tests
//(design D2/D6): the package-name charset, the deterministic golden
//serialization, name-sorted dependencies, strict parse rejections,
//and the depsHash sensitivity matrix.
#include "nlang/pkg/Manifest.h"
#include "nlang/core/NcuPackage.h"
#include <cstdio>
#include <string>

using namespace nlang;
using namespace nlang::pkg;

static int g_failures = 0;
#define CHECK(cond) DoCheck((cond), #cond, __LINE__)
static void DoCheck(bool ok, const char* text, int line) {
    if (!ok) { ++g_failures; std::printf("FAIL line %d: %s\n", line, text); }
}

int main() {
    // IsValidPackageName matrix
    CHECK(IsValidPackageName("a"));
    CHECK(IsValidPackageName("A_b.c-d9"));
    CHECK(IsValidPackageName("1st"));
    CHECK(!IsValidPackageName(""));
    CHECK(!IsValidPackageName("-x"));   //first char may not be '-'
    CHECK(!IsValidPackageName(".x"));
    CHECK(!IsValidPackageName("a b"));  //whitespace
    CHECK(!IsValidPackageName("a/b"));  //path separator
    CHECK(!IsValidPackageName("a\\b"));
    CHECK(!IsValidPackageName("\xE5\x8C\x85"));  //non-ASCII bytes stay outside
    CHECK(IsValidPackageName("lib"));

    // Serialization golden and determinism
    Manifest m;
    m.name = "mylib";
    CHECK(Version::Parse("1.2.0", m.version));
    ManifestDependency d; d.name = "json";
    CHECK(VersionRange::Parse("^1.0.0", d.range));
    m.dependencies.push_back(d);
    const std::string expected =
        "<Manifest name=\"mylib\" version=\"1.2.0\">\n"
        "    <Dependencies>\n"
        "        <Dep name=\"json\" range=\"^1.0.0\"/>\n"
        "    </Dependencies>\n"
        "</Manifest>\n";
    const std::string once = SerializeManifest(m);
    CHECK(once == expected);
    CHECK(SerializeManifest(m) == once);  //two writes, same bytes

    // Dependencies sort by name: reversed input -> sorted output
    Manifest m2;
    m2.name = "app"; Version::Parse("0.1.0", m2.version);
    ManifestDependency a, b; a.name = "zeta"; b.name = "alpha";
    VersionRange::Parse("^1.0.0", a.range); VersionRange::Parse("*", b.range);
    m2.dependencies = {a, b};
    const std::string sorted = SerializeManifest(m2);
    CHECK(sorted.find("alpha") < sorted.find("zeta"));
    Manifest round; std::string err;
    CHECK(ParseManifest(sorted, round, &err));
    CHECK(round.dependencies.size() == 2);
    CHECK(round.dependencies[0].name == "alpha");

    // Round trip: serialize -> parse -> serialize = identical bytes
    Manifest rt; std::string e2;
    CHECK(ParseManifest(SerializeManifest(m), rt, &e2));
    CHECK(SerializeManifest(rt) == expected);

    // Strict parse rejections
    Manifest bad; std::string why;
    CHECK(!ParseManifest("<M name=\"x\" version=\"1.0.0\"/>", bad, &why));
    CHECK(!ParseManifest("<Manifest version=\"1.0.0\"/>", bad, &why));
    CHECK(!ParseManifest("<Manifest name=\"x\" version=\"1.0\"/>", bad, &why));
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\"><Dep name=\"a\" "
        "range=\"^1.0.0\"/></Manifest>", bad, &why));  //Dep outside Dependencies
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\"><Dependencies>"
        "<Dep name=\"a\" range=\"nope\"/></Dependencies></Manifest>",
        bad, &why));
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\"><Dependencies>"
        "<Dep name=\"a b\" range=\"*\"/></Dependencies></Manifest>",
        bad, &why));
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\"><Dependencies>"
        "<Dep name=\"a\" range=\"*\"/><Dep name=\"a\" range=\"^1\"/>"
        "</Dependencies></Manifest>", bad, &why));  //duplicate dep
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\" extra=\"1\"/>",
        bad, &why));  //exactly the name/version attributes
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\"><Dependencies>"
        "<Dep name=\"a\" range=\"^1.0.0\"/></Dependencies>"
        "<Dependencies><Dep name=\"b\" range=\"^1.0.0\"/></Dependencies>"
        "</Manifest>", bad, &why));  //one <Dependencies> block, not two
    CHECK(!ParseManifest(SerializeManifest(m) + "junk", bad, &why));
    CHECK(!ParseManifest("", bad, &why));

    // depsHash: order-insensitive, range-sensitive, name-sensitive,
    // empty set = hash of the empty string
    ManifestDependency x, y; x.name = "a"; y.name = "b";
    VersionRange::Parse("^1.0.0", x.range); VersionRange::Parse("*", y.range);
    const uint64_t h1 = ComputeDepsHash({x, y});
    const uint64_t h2 = ComputeDepsHash({y, x});
    CHECK(h1 == h2);
    ManifestDependency x2; x2.name = "a";
    VersionRange::Parse("^2.0.0", x2.range);
    CHECK(ComputeDepsHash({x2, y}) != h1);   //a range change rehashes
    ManifestDependency x3; x3.name = "c";
    x3.range = x.range;
    CHECK(ComputeDepsHash({x3, y}) != h1);   //a name change rehashes
    CHECK(ComputeDepsHash({}) == NcuChecksum("", 0));

    if (g_failures) { std::printf("%d failure(s)\n", g_failures); return 1; }
    std::printf("all tests passed\n");
    return 0;
}
