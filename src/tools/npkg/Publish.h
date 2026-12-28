/*---
    Publish.h - the npkg publish command entry: read a built .npkg's
    embedded identity and lay the file into a registry slot.
---*/
#pragma once

namespace nlang::pkg {

//argv is the arguments after the "publish" word:
//  <file.npkg> --registry <dir>
//0 on success, EXIT_TOOL_FAILURE with a printed message otherwise.
int RunPublish(int argc, char* argv[]);

} //namespace nlang::pkg
