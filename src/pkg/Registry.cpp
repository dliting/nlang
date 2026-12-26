/*---
Registry.cpp - the local registry scan (design D4/D5): the directory
tree is the catalog. Listing unions version directories across
registries (strays skipped), locate walks the registry list first-wins,
and every fetch's last gate is the embedded-manifest identity check.
---*/
#include "nlang/pkg/Registry.h"

#include "nlang/core/NcuPackage.h"

#include <algorithm>
#include <filesystem>
#include <set>

namespace fs = std::filesystem;

namespace nlang::pkg
{

namespace
{

//The one slot-layout rule (D5): <registry>/<name>/<version>/
//<name>-<version>.npkg. Both list and locate build paths through here
//so writer (publish, Task 8) and reader can never drift apart.
std::string PackageSlotFile(const std::string& registryDir,
                            const std::string& name,
                            const std::string& version)
{
    return (fs::path(registryDir) / name / version
        / (name + "-" + version + ".npkg")).string();
}

} //namespace

std::vector<Version> ListRegistryVersions(
    const std::vector<std::string>& registries, const std::string& name)
{
    std::set<Version> seen;
    std::error_code ec;
    for (const auto& registry : registries)
    {
        const fs::path nameDir = fs::path(registry) / name;
        if (!fs::is_directory(nameDir, ec))
            continue;
        for (fs::directory_iterator it(nameDir, ec), end; it != end;
             ++it)
        {
            if (!it->is_directory(ec))
                continue;
            Version version;
            if (!Version::Parse(it->path().filename().string(), version))
                continue;  //stray directory: not a version
            if (!fs::exists(
                    fs::path(it->path())
                        / (name + "-" + version.ToString() + ".npkg"),
                    ec))
                continue;  //version directory without the package file
            seen.insert(version);
        }
    }
    std::vector<Version> out(seen.begin(), seen.end());
    std::sort(out.begin(), out.end(), std::greater<Version>());
    return out;
}

bool LocateRegistryPackage(const std::vector<std::string>& registries,
    const std::string& name, const Version& version,
    RegistryHit& out, std::string* error)
{
    std::error_code ec;
    for (const auto& registry : registries)
    {
        const std::string file =
            PackageSlotFile(registry, name, version.ToString());
        if (fs::is_regular_file(file, ec))
        {
            out.registryDir = registry;
            out.filePath = file;
            return true;
        }
    }
    if (error)
        *error = "no registry holds package " + name + "@"
            + version.ToString();
    return false;
}

bool ReadPackageManifest(const std::string& npkgPath,
    const std::string& expectedName, const Version& expectedVersion,
    Manifest& out, std::string* error)
{
    NcuPackageReader reader;
    if (!reader.OpenTable(npkgPath, error))
        return false;  //error names the package file
    std::string bytes;
    if (!reader.ExtractMember("package.manifest", &bytes, error))
        return false;  //names the package and the missing member
    if (!ParseManifest(bytes, out, error))
    {
        if (error)
            *error = "invalid embedded manifest in '" + npkgPath
                + "': " + *error;
        return false;
    }
    if (out.name != expectedName || out.version != expectedVersion)
    {
        if (error)
            *error = "package identity mismatch in '" + npkgPath
                + "': expected " + expectedName + "@"
                + expectedVersion.ToString()
                + ", the embedded manifest names " + out.name + "@"
                + out.version.ToString();
        return false;
    }
    return true;
}

} //namespace nlang::pkg
