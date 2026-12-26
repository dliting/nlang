#include "nlang/pkg/LockFile.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#include "nlang/core/NcuPackage.h"
#include "tinyxml2.h"

namespace nlang::pkg
{
namespace
{

namespace fs = std::filesystem;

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
        default: out += c; break;
        }
    }
    return out;
}

void Fail(std::string* error, const std::string& what)
{
    if (error)
        *error = what;
}

bool IsLowerHex(const std::string& text)
{
    if (text.size() != 16)
        return false;
    for (char c : text)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    return true;
}

//Validate one parsed <Pkg> row's value shapes (charset, version, hex).
bool EntryValuesValid(const LockEntry& e)
{
    return IsValidPackageName(e.name)
        && e.version.find('.') != std::string::npos
        && IsLowerHex(e.checksum);
}

} //namespace

std::string FormatChecksumHex(uint64_t hash)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%016llx",
                  static_cast<unsigned long long>(hash));
    return buffer;
}

uint64_t FileChecksumFnv(const std::string& path, std::string* error)
{
    std::ifstream stream(path, std::ios::in | std::ios::binary);
    if (!stream)
    {
        Fail(error, "cannot read package file: " + path);
        return 0;
    }
    std::string bytes((std::istreambuf_iterator<char>(stream)),
                      std::istreambuf_iterator<char>());
    return NcuChecksum(bytes.data(), bytes.size());
}

std::string LockFilePath(const std::string& projectDir)
{
    return (fs::path(projectDir) / "nlang.lock").string();
}

std::string StorePackageDir(const std::string& projectDir,
                            const std::string& name,
                            const std::string& version)
{
    return (fs::path(projectDir) / "packages" / name / version).string();
}

std::string StorePackageFile(const std::string& projectDir,
                             const std::string& name,
                             const std::string& version)
{
    const std::string stem = name + "-" + version;
    return (fs::path(StorePackageDir(projectDir, name, version))
            / (stem + ".npkg")).string();
}

bool WriteLockFile(const std::string& path, const LockData& data,
                   std::string* error)
{
    std::vector<LockEntry> sorted = data.packages;
    std::sort(sorted.begin(), sorted.end(),
              [](const LockEntry& l, const LockEntry& r) {
                  return l.name < r.name;
              });
    std::string text = "<Lock depsHash=\"" + EscapeAttr(data.depsHash)
        + "\">\n";
    for (const auto& e : sorted)
        text += "    <Pkg name=\"" + EscapeAttr(e.name) + "\" version=\""
            + EscapeAttr(e.version) + "\" checksum=\""
            + EscapeAttr(e.checksum) + "\" origin=\""
            + EscapeAttr(e.origin) + "\"/>\n";
    text += "</Lock>\n";
    fs::path target(path);
    if (!target.parent_path().empty())
    {
        std::error_code ec;
        fs::create_directories(target.parent_path(), ec);
        if (ec)
        {
            Fail(error, "cannot create lock directory: "
                + target.parent_path().string());
            return false;
        }
    }
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream)
    {
        Fail(error, "cannot write lock file: " + path);
        return false;
    }
    stream.write(text.data(), text.size());
    return stream.good();
}

//One <Pkg> row: presence-checked attributes, value-shape validation.
bool ParsePkgRow(const tinyxml2::XMLElement* pkg, LockData& parsed,
                 const std::string& path, std::string* error)
{
    const char* name = pkg->Attribute("name");
    const char* version = pkg->Attribute("version");
    const char* checksum = pkg->Attribute("checksum");
    const char* origin = pkg->Attribute("origin");
    if (!name || !version || !checksum || !origin)
    {
        Fail(error, "lock <Pkg> needs name/version/checksum/origin: "
            + path);
        return false;
    }
    LockEntry e;
    e.name = name; e.version = version;
    e.checksum = checksum; e.origin = origin;
    Version parsedVersion;
    if (!EntryValuesValid(e)
        || !Version::Parse(e.version, parsedVersion))
    {
        Fail(error, "lock <Pkg> row has invalid values (name '"
            + e.name + "', version '" + e.version + "'): " + path);
        return false;
    }
    parsed.packages.push_back(std::move(e));
    return true;
}

bool ReadLockFile(const std::string& path, LockData& out, std::string* error)
{
    std::ifstream stream(path, std::ios::in | std::ios::binary);
    if (!stream)
    {
        Fail(error, "lock file not found: " + path);
        return false;
    }
    std::string bytes((std::istreambuf_iterator<char>(stream)),
                      std::istreambuf_iterator<char>());
    tinyxml2::XMLDocument doc;
    if (doc.Parse(bytes.data(), bytes.size()) != tinyxml2::XML_SUCCESS)
    {
        Fail(error, "lock file XML error in " + path + ": "
            + doc.ErrorStr());
        return false;
    }
    const tinyxml2::XMLElement* root = doc.RootElement();
    if (!root || std::string(root->Name()) != "Lock")
    {
        Fail(error, "lock file root element must be <Lock>: " + path);
        return false;
    }
    const char* depsHash = root->Attribute("depsHash");
    if (!depsHash || !IsLowerHex(depsHash))
    {
        Fail(error, "lock file needs a valid 16-digit hex depsHash: "
            + path);
        return false;
    }
    LockData parsed;
    parsed.depsHash = depsHash;
    for (const tinyxml2::XMLElement* pkg = root->FirstChildElement("Pkg");
         pkg; pkg = pkg->NextSiblingElement("Pkg"))
    {
        if (!ParsePkgRow(pkg, parsed, path, error))
            return false;
    }
    out = std::move(parsed);
    return true;
}

bool ValidateProjectLock(const std::string& projectDir,
                         const std::vector<ManifestDependency>& deps,
                         LockData& lock,
                         std::vector<std::string>& storeDirs,
                         std::string* error)
{
    const std::string lockPath = LockFilePath(projectDir);
    if (!ReadLockFile(lockPath, lock, error))
    {
        Fail(error, *error + "; run npkg install");
        return false;
    }
    const std::string want =
        FormatChecksumHex(ComputeDepsHash(deps));
    if (lock.depsHash != want)
    {
        Fail(error, "nlang.lock is stale: the project's dependencies "
            "changed since the last install; run npkg install");
        return false;
    }
    for (const auto& e : lock.packages)
    {
        const std::string file =
            StorePackageFile(projectDir, e.name, e.version);
        if (!fs::exists(fs::path(file)))
        {
            Fail(error, "locked package file is missing: " + file
                + "; run npkg install");
            return false;
        }
        storeDirs.push_back(StorePackageDir(projectDir, e.name, e.version));
    }
    return true;
}

bool LoadLockForRun(const std::string& lockPath,
                    std::vector<std::string>& storeDirs, std::string* error)
{
    LockData lock;
    if (!ReadLockFile(lockPath, lock, error))
        return false;
    const std::string root =
        fs::path(lockPath).parent_path().string();
    for (const auto& e : lock.packages)
    {
        const std::string file =
            StorePackageFile(root, e.name, e.version);
        if (!fs::exists(fs::path(file)))
        {
            Fail(error, "locked package file is missing: " + file);
            return false;
        }
        storeDirs.push_back(StorePackageDir(root, e.name, e.version));
    }
    return true;
}

} //namespace nlang::pkg
