//tests/test_npkg/test_version_range.cpp - version/range parse matrix
//(design D1, acceptance section 5: three legal forms, leading zeros,
//four segments, unknown symbols, the ^0.0.x and ^0.x.y special cases,
//satisfies boundaries).
#include "nlang/pkg/VersionRange.h"
#include <cstdio>
#include <string>

using nlang::pkg::Version;
using nlang::pkg::VersionRange;
using nlang::pkg::RangeKind;

static int g_failures = 0;
#define CHECK(cond) DoCheck((cond), #cond, __LINE__)
static void DoCheck(bool ok, const char* text, int line) {
    if (!ok) { ++g_failures; std::printf("FAIL line %d: %s\n", line, text); }
}

static Version V(const char* s) {
    Version v; std::string err;
    CHECK(Version::Parse(s, v, &err));
    return v;
}

static void GoodVersion(const char* s) {
    Version v; std::string err;
    CHECK(Version::Parse(s, v, &err));
    CHECK(v.ToString() == s);
}
static void BadVersion(const char* s) {
    Version v; std::string err;
    CHECK(!Version::Parse(s, v, &err));
    CHECK(!err.empty());
}
static void BadRange(const char* s) {
    VersionRange r; std::string err;
    CHECK(!VersionRange::Parse(s, r, &err));
    CHECK(!err.empty());
}
static void Satisfies(const char* range, const char* version, bool yes) {
    VersionRange r; std::string err;
    CHECK(VersionRange::Parse(range, r, &err));
    CHECK(r.Satisfies(V(version)) == yes);
}

int main() {
    GoodVersion("1.2.3"); GoodVersion("0.0.0"); GoodVersion("0.2.0");
    GoodVersion("4294967295.0.0");  //u32 domain upper bound
    BadVersion("01.2.3");   //leading zeros
    BadVersion("1.02.3");
    BadVersion("1.2.3.4");  //four segments
    BadVersion("1.2");      //two segments
    BadVersion("1..3");     //empty segment
    BadVersion("1.2.");
    BadVersion("1.2.x");    //non-digit
    BadVersion("1.2.-3");   //minus sign
    BadVersion("4294967296.0.0");  //u32 overflow
    BadVersion(" 1.2.3");   //whitespace
    BadVersion("1.2.3 ");
    BadVersion("");
    CHECK(V("1.2.3") < V("1.2.4"));
    CHECK(V("1.2.9") < V("1.3.0"));
    CHECK(V("1.9.9") < V("2.0.0"));
    CHECK(V("1.2.3") == V("1.2.3"));
    CHECK(V("2.0.0") > V("1.9.9"));

    VersionRange r; std::string err;
    CHECK(VersionRange::Parse("*", r, &err));  CHECK(r.kind == RangeKind::Any);
    CHECK(VersionRange::Parse("1.2.3", r, &err));
    CHECK(r.kind == RangeKind::Exact);  CHECK(r.bound == V("1.2.3"));
    CHECK(VersionRange::Parse("^1.2.3", r, &err));
    CHECK(r.kind == RangeKind::Caret);  CHECK(r.bound == V("1.2.3"));
    BadRange("^1.2");   BadRange("^");   BadRange("^*");
    BadRange("~1.2.3"); BadRange(">=1.0.0");  BadRange("1.*");
    BadRange("v1.2.3"); BadRange("");    BadRange(" 1.2.3");
    CHECK(VersionRange::Parse("^1.2.3", r, &err) && r.ToString() == "^1.2.3");
    CHECK(VersionRange::Parse("*", r, &err) && r.ToString() == "*");
    CHECK(VersionRange::Parse("1.2.3", r, &err) && r.ToString() == "1.2.3");

    Satisfies("*", "999.999.999", true);
    Satisfies("1.2.3", "1.2.3", true);
    Satisfies("1.2.3", "1.2.4", false);
    Satisfies("^1.2.3", "1.2.3", true);
    Satisfies("^1.2.3", "1.9.9", true);
    Satisfies("^1.2.3", "2.0.0", false);
    Satisfies("^1.2.3", "1.2.2", false);
    Satisfies("^0.2.3", "0.2.3", true);
    Satisfies("^0.2.3", "0.2.9", true);
    Satisfies("^0.2.3", "0.3.0", false);
    Satisfies("^0.0.3", "0.0.3", true);
    Satisfies("^0.0.3", "0.0.4", false);

    if (g_failures) { std::printf("%d failure(s)\n", g_failures); return 1; }
    std::printf("all tests passed\n");
    return 0;
}
