/*---
    Publish.cpp - npkg publish (design D5): the .npkg's embedded
    manifest is the identity authority - the registry slot is derived
    from it, not from the file name the user typed. Versions are
    immutable: a slot already holding this name@version is refused, and
    replacing means deleting first (no --force, npm precedent). A
    package without a manifest member (an old or unversioned build)
    cannot be published at all - the registry's identity guarantee
    starts at the door.
---*/
#include "Publish.h"

#include <nlang/core/ExitCodes.h>
#include <nlang/core/NcuPackage.h>
#include <nlang/pkg/Manifest.h>
#include <nlang/pkg/Registry.h>

#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace nlang::pkg {

namespace {

bool ParsePublishArgs(int argc, char* argv[], std::string& filePath,
                      std::string& registry, std::string& error) {
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--registry" && i + 1 < argc) {
            registry = argv[++i];
        } else if (filePath.empty()) {
            filePath = arg;
        } else {
            error = "unexpected argument '" + arg + "'";
            return false;
        }
    }
    if (filePath.empty())
        error = "publish needs <file.npkg>";
    else if (registry.empty())
        error = "publish needs --registry <dir>";
    return error.empty();
}

//Read the publish identity: the embedded manifest of the file being
//published. False with a named error for an unopenable container, a
//missing manifest member (an old or unversioned build), or an
//unparseable manifest.
bool ReadPublishIdentity(const std::string& filePath, Manifest& manifest,
                         std::string& error) {
    NcuPackageReader reader;
    if (!reader.OpenTable(filePath, &error))
        return false;
    bool hasManifest = false;
    for (const auto& key : reader.MemberPaths())
        if (key == "package.manifest") {
            hasManifest = true;
            break;
        }
    if (!hasManifest) {
        error = "'" + filePath + "' has no package.manifest member -"
                " it was built without a declared version; declare"
                " version in the .nproj to publish";
        return false;
    }
    std::string bytes;
    if (!reader.ExtractMember("package.manifest", &bytes, &error))
        return false;
    std::string parseError;
    if (!ParseManifest(bytes, manifest, &parseError)) {
        error = "invalid manifest in '" + filePath + "': " + parseError;
        return false;
    }
    return true;
}

} //namespace

int RunPublish(int argc, char* argv[]) {
    std::string filePath;
    std::string registry;
    std::string error;
    if (!ParsePublishArgs(argc, argv, filePath, registry, error)) {
        std::cerr << "npkg publish: " << error << "\n";
        return EXIT_TOOL_FAILURE;
    }
    Manifest manifest;
    if (!ReadPublishIdentity(filePath, manifest, error)) {
        std::cerr << "npkg publish: " << error << "\n";
        return EXIT_TOOL_FAILURE;
    }
    const std::string target = RegistryPackageFile(
        registry, manifest.name, manifest.version.ToString());
    std::error_code ec;
    if (fs::exists(target, ec)) {
        std::cerr << "npkg publish: " << manifest.name << "@"
                  << manifest.version.ToString()
                  << " is already published at '" << target
                  << "' (versions are immutable); delete it first to"
                     " replace\n";
        return EXIT_TOOL_FAILURE;
    }
    fs::create_directories(fs::path(target).parent_path(), ec);
    fs::copy_file(filePath, target, ec);
    if (ec) {
        std::cerr << "npkg publish: cannot write registry file: "
                  << target << "\n";
        return EXIT_TOOL_FAILURE;
    }
    std::cout << "published " << manifest.name << " "
              << manifest.version.ToString() << " -> " << target << "\n";
    return 0;
}

} //namespace nlang::pkg
