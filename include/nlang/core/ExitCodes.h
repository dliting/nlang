/*---
    ExitCodes.h — the process exit code contract shared by the three
    run-capable CLI tools (ncc/nvm/nlang), v0.13.23 D-9.

    An uncaught nlang exception or a host-level runtime error terminates
    the process with EXIT_UNCAUGHT_RUNTIME; tool-layer failures keep
    EXIT_TOOL_FAILURE. The "Runtime error: ..." report shape is
    identical across the two classes — the exit code carries the
    distinction the report alone cannot make.
---*/
#pragma once

#include <string>

namespace nlang {

//Rust's panic exit (101) is the precedent for a dedicated "runtime
//abnormal termination" slot: inside the 0-125 small-code convention,
//clear of the sysexits band (74-78) and the shell's 128+N signal band,
//and within the project's e2e exit-code cap (<=255).
inline constexpr int EXIT_UNCAUGHT_RUNTIME = 101;
inline constexpr int EXIT_TOOL_FAILURE = 1;

//The load/entry-missing class, pinned by throw site — every message
//below is thrown before the user program's first instruction runs:
//  - "nloader failed:" — the closure loader (artifact unopenable,
//    missing package, version-floor rejection);
//  - "nlink" ("nlink:"/"nlink failed:") — the load-time linker
//    resolving the import slots;
//  - "NLang VM: module has no entry point" — the Execute-time entry
//    inspection (VmExecutor).
//An uncaught nlang exception report opens with the thrown class's leaf
//name plus ": " and a host-level error with the "NLang VM: " prefix, so
//a runtime death only reaches these prefixes through a user exception
//class literally named nloader/nlink with a message starting " failed:"
//— an accepted collision (D-9 rules by throw site, not by message).
//The entry-check match is exact (a chain top line always carries a
//"TypeName: " prefix and type names contain no spaces), so it cannot
//misclassify.
inline bool IsLoadOrEntryFailure(const std::string& what) {
    return what.compare(0, 15, "nloader failed:") == 0
        || what.compare(0, 6, "nlink:") == 0
        || what.compare(0, 13, "nlink failed:") == 0
        || what == "NLang VM: module has no entry point";
}

} // namespace nlang
