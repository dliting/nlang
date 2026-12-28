/*---
    List.h - the npkg list command entry: print the lock's rows.
---*/
#pragma once

namespace nlang::pkg {

//argv is the arguments after the "list" word: -p <project.nproj>.
//0 on success, EXIT_TOOL_FAILURE with a printed message otherwise.
int RunList(int argc, char* argv[]);

} //namespace nlang::pkg
