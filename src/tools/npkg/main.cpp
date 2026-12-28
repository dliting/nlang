/*---
    npkg main - the package-manager CLI entry (v0.16.25, design D8):
    command dispatch and usage only; every command lives in its own TU
    (Install/Publish/List) so each one's failure surface reads in one
    place and the size guard stays clean. Failure contract: every
    error path prints "npkg: ..." and exits EXIT_TOOL_FAILURE - npkg
    has no success-with-warnings shape.
---*/
#include "Install.h"
#include "List.h"
#include "Publish.h"

#include <nlang/core/ExitCodes.h>
#include <nlang_version.h>  // generated from the repo VERSION file

#include <iostream>
#include <string>

namespace {

int PrintUsage() {
    std::cout << "npkg (NLang package manager)\n"
                 "\n"
                 "usage:\n"
                 "  npkg --version\n"
                 "  npkg install -p <project.nproj> [--registry <dir>]...\n"
                 "  npkg publish <file.npkg> --registry <dir>\n"
                 "  npkg list -p <project.nproj>\n"
                 "\n"
                 "registries: --registry flags first, then NLANG_REGISTRY\n";
    return nlang::EXIT_TOOL_FAILURE;
}

} //namespace

int main(int argc, char* argv[]) {
    if (argc < 2)
        return PrintUsage();
    const std::string command = argv[1];
    if (command == "--version") {
        std::cout << "npkg (NLang) " << NLANG_VERSION << "\n";
        return 0;
    }
    //Each command receives the arguments after the command word.
    if (command == "install")
        return nlang::pkg::RunInstall(argc - 2, argv + 2);
    if (command == "publish")
        return nlang::pkg::RunPublish(argc - 2, argv + 2);
    if (command == "list")
        return nlang::pkg::RunList(argc - 2, argv + 2);
    std::cerr << "npkg: unknown command '" << command << "'\n";
    return PrintUsage();
}
