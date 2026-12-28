/*---
    Install.h - the npkg install command entry: resolve the project's
    dependency block against the registries, place every resolved
    package into the project's store, and rewrite nlang.lock.
---*/
#pragma once

namespace nlang::pkg {

//argv is the arguments after the "install" word:
//  -p <project.nproj> [--registry <dir>]...
//0 on success, EXIT_TOOL_FAILURE with a printed message otherwise.
int RunInstall(int argc, char* argv[]);

} //namespace nlang::pkg
