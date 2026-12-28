/*---
    Install.cpp - npkg install: resolve -> place -> lock (design D6).

    Every run re-resolves against the registries (local directories are
    cheap) and rewrites the lock, so repeat installs are idempotent:
    the resolver is deterministic and the store copy is skipped when
    the checksums already agree. The lock's depsHash pins the
    project's declared dependency block - the block ncc re-checks at
    build time, which is what makes a hand-edited lock refuse to load.
---*/
#include "Install.h"

#include <nlang/common/LibrarySearchPath.h>
#include <nlang/core/ExitCodes.h>
#include <nlang/pkg/LockFile.h>
#include <nlang/pkg/Manifest.h>
#include <nlang/pkg/ProjectFile.h>
#include <nlang/pkg/Resolver.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace nlang::pkg {

namespace {

struct InstallArgs {
    std::string projectPath;
    std::vector<std::string> registryFlags;
};

bool ParseInstallArgs(int argc, char* argv[], InstallArgs& args,
                      std::string& error) {
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-p" && i + 1 < argc) {
            args.projectPath = argv[++i];
        } else if (arg == "--registry" && i + 1 < argc) {
            args.registryFlags.push_back(argv[++i]);
        } else {
            error = "unexpected argument '" + arg + "'";
            return false;
        }
    }
    if (args.projectPath.empty())
        error = "install needs -p <project.nproj>";
    return !args.projectPath.empty();
}

//Registries: --registry flags first, NLANG_REGISTRY after (D5) - flag
//order is user intent, the environment is the ambient default.
std::vector<std::string> ComposeRegistries(
    const std::vector<std::string>& flags) {
    std::vector<std::string> registries = flags;
    if (const char* env = std::getenv("NLANG_REGISTRY"))
        for (auto& dir : SplitSearchPathEnv(env))
            registries.push_back(dir);
    return registries;
}

//Place one resolved package into the store. Same checksum = already
//there, skip the copy; different bytes = overwrite (re-resolve chose a
//different origin for the same name@version); missing = fresh copy.
bool PlacePackage(const ProjectFile& project, const ResolvedPackage& p,
                  LockEntry& entry, std::string& error) {
    std::string sumError;
    const uint64_t sourceSum = FileChecksumFnv(p.filePath, &sumError);
    if (!sumError.empty()) {
        error = sumError;
        return false;
    }
    const std::string target = StorePackageFile(
        project.projectDir, p.name, p.version.ToString());
    std::error_code ec;
    fs::create_directories(fs::path(target).parent_path(), ec);
    std::string existingError;
    const uint64_t existingSum = FileChecksumFnv(target, &existingError);
    if (existingError.empty() && existingSum == sourceSum) {
        //already placed from a previous install
    } else {
        fs::copy_file(p.filePath, target,
                      fs::copy_options::overwrite_existing, ec);
        if (ec) {
            error = "cannot place package file: " + target;
            return false;
        }
    }
    entry.name = p.name;
    entry.version = p.version.ToString();
    entry.checksum = FormatChecksumHex(sourceSum);
    entry.origin = p.registryDir;
    return true;
}

//"direct" = the root project declared it; "transitive" = some package
//pulled it in. The resolver already collapsed the transitive fan-in
//to one row per name.
bool IsDirect(const ProjectFile& project, const std::string& name) {
    for (const auto& dep : project.dependencies)
        if (dep.name == name)
            return true;
    return false;
}

} //namespace

int RunInstall(int argc, char* argv[]) {
    InstallArgs args;
    std::string error;
    if (!ParseInstallArgs(argc, argv, args, error)) {
        std::cerr << "npkg install: " << error << "\n";
        return EXIT_TOOL_FAILURE;
    }
    ProjectFile project;
    if (!ProjectFile::Load(args.projectPath, project, error)) {
        std::cerr << "npkg install: " << error << "\n";
        return EXIT_TOOL_FAILURE;
    }
    const std::vector<std::string> registries =
        ComposeRegistries(args.registryFlags);
    if (!project.dependencies.empty() && registries.empty()) {
        std::cerr << "npkg install: no registries configured"
                     " (--registry <dir> or NLANG_REGISTRY)\n";
        return EXIT_TOOL_FAILURE;
    }
    ResolveRequest request;
    request.rootName = project.name;
    request.rootDependencies = project.dependencies;
    request.registries = registries;
    ResolveResult resolved;
    if (!ResolveDependencies(request, resolved, &error)) {
        std::cerr << "npkg install: " << error << "\n";
        return EXIT_TOOL_FAILURE;
    }
    LockData lock;
    lock.depsHash =
        FormatChecksumHex(ComputeDepsHash(project.dependencies));
    for (const auto& p : resolved.packages) {
        LockEntry entry;
        if (!PlacePackage(project, p, entry, error)) {
            std::cerr << "npkg install: " << error << "\n";
            return EXIT_TOOL_FAILURE;
        }
        lock.packages.push_back(entry);
    }
    if (!WriteLockFile(LockFilePath(project.projectDir), lock, &error)) {
        std::cerr << "npkg install: " << error << "\n";
        return EXIT_TOOL_FAILURE;
    }
    for (const auto& p : resolved.packages)
        std::cout << p.name << " " << p.version.ToString() << " ("
                  << p.registryDir << ") "
                  << (IsDirect(project, p.name) ? "direct" : "transitive")
                  << "\n";
    return 0;
}

} //namespace nlang::pkg
