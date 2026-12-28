/*---
    ProjectBuild.cpp — implementation of the ncc project-mode glue
    (ProjectBuild.h contract).
---*/
#include "ProjectBuild.h"

#include <nlang/pkg/LockFile.h>

namespace nccproject {

bool ApplyProjectToParams(const nlang::pkg::ProjectFile& project,
                          nlang::BuildParams& params, std::string& error) {
    for (const auto& s : project.sources)
        params.m_SourceFiles.push_back(s);
    //Project mode: module paths are computed relative to the .nproj
    //directory (utils/helper.n -> "utils.helper"), and the build also
    //packs the .npkg distribution archive. The <Natives> files ride
    //the archive unchanged (key = file name).
    params.m_sProjectDir = project.projectDir;
    params.m_bProjectMode = true;
    for (const auto& n : project.nativeMembers)
        params.m_nativeMembers.push_back(n);
    //v0.16.25 design D2: the identity manifest member (no version =
    //no member; the compiler carries bytes only, nlang_pkg builds
    //them). The manifest parse was validated at Load already; this
    //seam still owns the failure path for its own callers.
    return nlang::pkg::BuildProjectManifestMember(
        project, params.m_manifestMember, error);
}

bool ApplyProjectLock(const nlang::pkg::ProjectFile& project,
                      std::vector<std::string>& packageDirs,
                      std::string& error) {
    if (project.dependencies.empty())
        return true;  //no declared deps: a stale lock is not our lock
    nlang::pkg::LockData lock;
    return nlang::pkg::ValidateProjectLock(
        project.projectDir, project.dependencies, lock, packageDirs,
        &error);
}

} //namespace nccproject
