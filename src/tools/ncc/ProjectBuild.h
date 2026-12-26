/*---
    ProjectBuild.h — the ncc project-mode glue (v0.16.25, design D2/D7):
    one seam assembling the BuildParams for a loaded .nproj and one
    enforcing the lock contract, so main.cpp stays a thin CLI shell
    under the size guard and every project-mode semantic (sources,
    natives, the embedded manifest member, the lock) reads in one
    place.
---*/
#pragma once
#include <string>
#include <vector>

#include "nlang/compiler/BuildEnvironment.h"
#include "nlang/pkg/ProjectFile.h"

namespace nccproject {

//Assemble the BuildParams project-mode half: module paths relative to
//the .nproj dir, the distribution-archive mode flag, the <Natives>
//members, and the embedded identity manifest (a declared version
//embeds it; no version = no member). False with a named error when the
//manifest member cannot be built.
bool ApplyProjectToParams(const nlang::pkg::ProjectFile& project,
                          nlang::BuildParams& params, std::string& error);

//D7: declared dependencies consume the lock — ncc never resolves and
//never touches a registry. The lock beside the .nproj must exist, its
//depsHash must match the project's declared dependency block, and
//every entry's store file must be present; packageDirs receives one
//store dir per entry (lock order) for the search-path builder. Every
//failure names the problem and points at npkg install. A project
//without <Dependencies> ignores any stale lock beside it.
bool ApplyProjectLock(const nlang::pkg::ProjectFile& project,
                      std::vector<std::string>& packageDirs,
                      std::string& error);

} //namespace nccproject
