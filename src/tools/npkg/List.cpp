/*---
    List.cpp - npkg list: the lock beside the .nproj, one row per
    package (name version checksum origin). Reads the lock only - no
    project load, so a lock can be inspected even when the project
    file around it would not validate; the lock is the record of the
    last install, not a promise about the sources.
---*/
#include "List.h"

#include <nlang/core/ExitCodes.h>
#include <nlang/pkg/LockFile.h>

#include <filesystem>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

namespace nlang::pkg {

int RunList(int argc, char* argv[]) {
    std::string projectPath;
    std::string error;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-p" && i + 1 < argc) {
            projectPath = argv[++i];
        } else {
            error = "unexpected argument '" + arg + "'";
            break;
        }
    }
    if (error.empty() && projectPath.empty())
        error = "list needs -p <project.nproj>";
    if (!error.empty()) {
        std::cerr << "npkg list: " << error << "\n";
        return EXIT_TOOL_FAILURE;
    }
    //The lock sits beside the .nproj; listing needs no project load.
    const std::string projectDir =
        fs::absolute(fs::path(projectPath)).parent_path().string();
    LockData data;
    //Every lock-read failure's remedy is the same - install re-derives
    //and rewrites the lock - and the manual's list section promises the
    //missing-lock error points at install, so the guidance rides here.
    if (!ReadLockFile(LockFilePath(projectDir), data, &error)) {
        std::cerr << "npkg list: " << error << "; run npkg install\n";
        return EXIT_TOOL_FAILURE;
    }
    for (const auto& entry : data.packages)
        std::cout << entry.name << " " << entry.version << " "
                  << entry.checksum << " " << entry.origin << "\n";
    return 0;
}

} //namespace nlang::pkg
