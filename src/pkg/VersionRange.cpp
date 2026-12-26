#include "nlang/pkg/VersionRange.h"
#include <cctype>
#include <cstdio>
#include <string>
#include <string_view>

namespace nlang::pkg
{
namespace
{

//One decimal number: u32 domain, no leading zeros ("0" itself legal).
//pos stops at the first non-digit.
bool ParseSegment(std::string_view text, size_t& pos, uint32_t& out)
{
    if (pos >= text.size()
        || !std::isdigit(static_cast<unsigned char>(text[pos])))
        return false;
    const size_t digitsStart = pos;
    uint64_t value = 0;
    while (pos < text.size()
        && std::isdigit(static_cast<unsigned char>(text[pos])))
    {
        value = value * 10 + static_cast<uint64_t>(text[pos] - '0');
        if (value > 4294967295ull)
            return false;
        ++pos;
    }
    if (pos - digitsStart > 1 && text[digitsStart] == '0')
        return false;
    out = static_cast<uint32_t>(value);
    return true;
}

void Fail(std::string* error, const char* what, std::string_view text)
{
    if (error)
        *error = std::string(what) + " '" + std::string(text) + "'";
}

} //namespace

int Version::Compare(const Version& other) const
{
    if (major != other.major)
        return major < other.major ? -1 : 1;
    if (minor != other.minor)
        return minor < other.minor ? -1 : 1;
    if (patch != other.patch)
        return patch < other.patch ? -1 : 1;
    return 0;
}

std::string Version::ToString() const
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%u.%u.%u", major, minor, patch);
    return buffer;
}

bool Version::Parse(std::string_view text, Version& out, std::string* error)
{
    static const char* kShape =
        "not a three-segment version (expected MAJOR.MINOR.PATCH)";
    Version parsed;
    size_t pos = 0;
    const char* fail = nullptr;
    if (!ParseSegment(text, pos, parsed.major))
        fail = kShape;
    else if (pos >= text.size() || text[pos] != '.')
        fail = kShape;
    else if (!ParseSegment(text, ++pos, parsed.minor))
        fail = kShape;
    else if (pos >= text.size() || text[pos] != '.')
        fail = kShape;
    else if (!ParseSegment(text, ++pos, parsed.patch))
        fail = kShape;
    else if (pos != text.size())
        fail = "trailing characters after the third segment";
    if (fail)
    {
        Fail(error, fail, text);
        return false;
    }
    out = parsed;
    return true;
}

bool VersionRange::Parse(std::string_view text, VersionRange& out,
    std::string* error)
{
    if (text == "*")
    {
        out.kind = RangeKind::Any;
        out.bound = Version();
        return true;
    }
    std::string_view number = text;
    if (!number.empty() && number[0] == '^')
    {
        number.remove_prefix(1);
        Version bound;
        if (!Version::Parse(number, bound, error))
        {
            if (error)
                *error = "not a valid range (after '^'): " + *error;
            return false;
        }
        out.kind = RangeKind::Caret;
        out.bound = bound;
        return true;
    }
    Version exact;
    if (!Version::Parse(number, exact, error))
    {
        if (error)
            *error = "not a valid range (expected *, ^X.Y.Z or X.Y.Z): "
                + *error;
        return false;
    }
    out.kind = RangeKind::Exact;
    out.bound = exact;
    return true;
}

bool VersionRange::Satisfies(const Version& v) const
{
    switch (kind)
    {
    case RangeKind::Any:
        return true;
    case RangeKind::Exact:
        return v.Compare(bound) == 0;
    case RangeKind::Caret:
        if (v.Compare(bound) < 0)
            return false;
        //npm caret: every segment before the first non-zero one is
        //pinned (^0.2.3 allows 0.2.x only; ^0.0.3 allows exactly it).
        if (bound.major > 0)
            return v.major == bound.major;
        if (bound.minor > 0)
            return v.minor == bound.minor;
        return v.Compare(bound) == 0;
    }
    return false;
}

std::string VersionRange::ToString() const
{
    switch (kind)
    {
    case RangeKind::Any: return "*";
    case RangeKind::Caret: return "^" + bound.ToString();
    case RangeKind::Exact: return bound.ToString();
    }
    return "*";
}

} //namespace nlang::pkg
