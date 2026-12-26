/*---
VersionRange.h - three-segment versions and the three range forms.

A version is MAJOR.MINOR.PATCH, three non-negative integers in the u32
domain with no leading zeros ("0" itself legal). A range is one of
exactly three forms (design D1): an exact version "1.2.3", a caret
(compatible) range "^1.2.3", or the any form "*". Anything else is a
parse error, reported early at both entry points that read them: the
.nproj loader and the npkg constraint surfaces.

Caret semantics follow npm including the 0.x special cases: ^1.2.3 is
>=1.2.3 <2.0.0; ^0.2.3 is >=0.2.3 <0.3.0; ^0.0.3 is =0.0.3 (every
segment before the first non-zero one is pinned).
---*/
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace nlang::pkg
{

struct Version {
    uint32_t major = 0, minor = 0, patch = 0;
    static bool Parse(std::string_view text, Version& out,
                      std::string* error = nullptr);
    std::string ToString() const;
    int Compare(const Version& other) const;
    bool operator==(const Version& o) const { return Compare(o) == 0; }
    bool operator!=(const Version& o) const { return Compare(o) != 0; }
    bool operator<(const Version& o) const { return Compare(o) < 0; }
    bool operator>(const Version& o) const { return Compare(o) > 0; }
};

enum class RangeKind : uint8_t { Exact, Caret, Any };

struct VersionRange {
    RangeKind kind = RangeKind::Any;
    Version bound;  //Exact: the target version; Caret: the lower bound
    static bool Parse(std::string_view text, VersionRange& out,
                      std::string* error = nullptr);
    bool Satisfies(const Version& v) const;
    std::string ToString() const;
};

} //namespace nlang::pkg
