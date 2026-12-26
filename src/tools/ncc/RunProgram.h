/*---
    RunProgram.h — the run half of `ncc run`, end to end: the subcommand
    argument parse (RunSubcommand) plus the layered search assembly,
    closure load with the native-member cache wiring (D5.2), link and
    execute, and the run-time diagnostics (the same call sequence as
    nvm — see the note there). v0.16.25 D7: a --lock file contributes one
    store dir per entry at the project-packages search layer.
---*/
#pragma once
#include <string>
#include <vector>

namespace nlang
{

//The whole `ncc run` subcommand: argv[2] is the module file, the rest
//are -I dirs, --lock <nlang.lock> (v0.16.25 D7) and --verbose/-v.
//Returns the process exit code (the program's own on success).
int RunSubcommand(int argc, char* argv[]);

//Runs one compiled artifact (.ncu or .npkg). lockPath (optional; the
//nlang.lock of the project the artifact was built from) validates and
//feeds the project-packages search layer; empty = none in play. Returns
//the program's exit code, or 1 on a load/link/run failure with the
//diagnostics printed.
int RunProgramArtifact(const std::string& artifact,
    const std::vector<std::string>& explicitDirs,
    const std::string& lockPath, bool verbose);

} //namespace nlang
