#include "nlang/pkg/Manifest.h"

#include <algorithm>
#include <map>
#include <set>

#include "nlang/core/NcuPackage.h"
#include "tinyxml2.h"

namespace nlang::pkg
{
namespace
{

//The manifest attribute values can never carry XML specials (name and
//version charsets exclude them), but the escape is defense in depth.
std::string EscapeAttr(const std::string& value)
{
    std::string out;
    for (char c : value)
    {
        switch (c)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::vector<ManifestDependency> SortedCopy(
    const std::vector<ManifestDependency>& deps)
{
    std::vector<ManifestDependency> sorted = deps;
    std::sort(sorted.begin(), sorted.end(),
              [](const ManifestDependency& l, const ManifestDependency& r) {
                  return l.name < r.name;
              });
    return sorted;
}

void Fail(std::string* error, const std::string& what)
{
    if (error)
        *error = what;
}

//Attribute lookup that demands presence (no defaulting).
const char* RequiredAttr(const tinyxml2::XMLElement* element,
                         const char* name, std::string* error,
                         const char* rowWhat)
{
    const char* value = element->Attribute(name);
    if (!value)
    {
        Fail(error, std::string(rowWhat) + " is missing the '" + name
            + "' attribute");
    }
    return value;
}

} //namespace

bool IsValidPackageName(std::string_view name)
{
    if (name.empty())
        return false;
    const auto head = static_cast<unsigned char>(name[0]);
    const bool headOk = (head >= 'A' && head <= 'Z')
        || (head >= 'a' && head <= 'z') || (head >= '0' && head <= '9')
        || head == '_';
    if (!headOk)
        return false;
    for (char c : name)
    {
        const auto b = static_cast<unsigned char>(c);
        const bool ok = (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z')
            || (b >= '0' && b <= '9') || b == '_' || b == '.' || b == '-';
        if (!ok)
            return false;
    }
    return true;
}

std::string SerializeManifest(const Manifest& manifest)
{
    std::string out;
    out += "<Manifest name=\"" + EscapeAttr(manifest.name)
        + "\" version=\"" + EscapeAttr(manifest.version.ToString())
        + "\">\n";
    const std::vector<ManifestDependency> sorted =
        SortedCopy(manifest.dependencies);
    if (sorted.empty())
        return out + "</Manifest>\n";
    out += "    <Dependencies>\n";
    for (const auto& dep : sorted)
        out += "        <Dep name=\"" + EscapeAttr(dep.name)
            + "\" range=\"" + EscapeAttr(dep.range.ToString()) + "\"/>\n";
    out += "    </Dependencies>\n";
    return out + "</Manifest>\n";
}

//One <Dep> row: presence-checked attributes, charset and range
//validation, duplicate detection. Appends to parsed.dependencies.
bool ParseDepRow(const tinyxml2::XMLElement* dep,
                 std::vector<ManifestDependency>& rows,
                 std::set<std::string>& seen, std::string* error)
{
    if (std::string(dep->Name()) != "Dep")
    {
        Fail(error, std::string("<Dependencies> may hold only <Dep> "
            "rows, found <") + dep->Name() + ">");
        return false;
    }
    const char* depName = RequiredAttr(dep, "name", error, "<Dep>");
    if (!depName)
        return false;
    const char* depRange = RequiredAttr(dep, "range", error, "<Dep>");
    if (!depRange)
        return false;
    ManifestDependency row;
    if (!IsValidPackageName(depName))
    {
        Fail(error, std::string("invalid dependency name '")
            + depName + "'");
        return false;
    }
    if (!VersionRange::Parse(depRange, row.range, error))
    {
        if (error)
            *error = "dependency '" + std::string(depName)
                + "': " + *error;
        return false;
    }
    if (!seen.insert(depName).second)
    {
        Fail(error, std::string("duplicate dependency '") + depName
            + "'");
        return false;
    }
    row.name = depName;
    rows.push_back(std::move(row));
    return true;
}

//Header half of ParseManifest: XML well-formedness, the root element
//and its name/version attributes. Fills parsed.name/version.
bool ParseManifestHeader(const tinyxml2::XMLElement* root, Manifest& parsed,
                         std::string* error)
{
    //The header contract is "exactly the name/version attributes"
    //(Manifest.h), so the attribute walk names anything else instead
    //of letting it ride along unparsed.
    for (const tinyxml2::XMLAttribute* attr = root->FirstAttribute();
         attr != nullptr; attr = attr->Next())
    {
        const std::string attrName(attr->Name());
        if (attrName != "name" && attrName != "version")
        {
            Fail(error, "unexpected attribute '" + attrName
                + "' on <Manifest> (only name/version are legal)");
            return false;
        }
    }
    const char* name = root->Attribute("name");
    if (!name)
    {
        Fail(error, "manifest is missing the 'name' attribute");
        return false;
    }
    const char* version = root->Attribute("version");
    if (!version)
    {
        Fail(error, "manifest is missing the 'version' attribute");
        return false;
    }
    if (!IsValidPackageName(name))
    {
        Fail(error, std::string("invalid package name '") + name + "'");
        return false;
    }
    if (!Version::Parse(version, parsed.version, error))
    {
        if (error)
            *error = "manifest version: " + *error;
        return false;
    }
    parsed.name = name;
    return true;
}

bool ParseManifest(std::string_view bytes, Manifest& out, std::string* error)
{
    Fail(error, "");  //reset so every rejection below overwrites cleanly
    tinyxml2::XMLDocument doc;
    const tinyxml2::XMLError load = doc.Parse(bytes.data(), bytes.size());
    if (load != tinyxml2::XML_SUCCESS)
    {
        Fail(error, std::string("manifest XML error: ")
            + doc.ErrorStr());
        return false;
    }
    const tinyxml2::XMLElement* root = doc.RootElement();
    if (!root || std::string(root->Name()) != "Manifest")
    {
        Fail(error, "manifest root element must be <Manifest>");
        return false;
    }
    Manifest parsed;
    if (!ParseManifestHeader(root, parsed, error))
        return false;
    std::set<std::string> seen;
    bool sawDependencies = false;
    for (const tinyxml2::XMLElement* child = root->FirstChildElement();
         child != nullptr; child = child->NextSiblingElement())
    {
        const std::string tag(child->Name());
        if (tag != "Dependencies")
        {
            Fail(error, "unexpected element <" + tag
                + "> in the manifest (only <Dependencies> is legal)");
            return false;
        }
        if (sawDependencies)
        {
            Fail(error, "a second <Dependencies> block (one at most)");
            return false;
        }
        sawDependencies = true;
        for (const tinyxml2::XMLElement* dep = child->FirstChildElement();
             dep != nullptr; dep = dep->NextSiblingElement())
        {
            if (!ParseDepRow(dep, parsed.dependencies, seen, error))
                return false;
        }
    }
    parsed.dependencies = SortedCopy(parsed.dependencies);
    out = std::move(parsed);
    return true;
}

uint64_t ComputeDepsHash(const std::vector<ManifestDependency>& deps)
{
    std::string canonical;
    for (const auto& dep : SortedCopy(deps))
    {
        canonical += dep.name;
        canonical += '@';
        canonical += dep.range.ToString();
        canonical += '\n';
    }
    return NcuChecksum(canonical.data(), canonical.size());
}

} //namespace nlang::pkg
