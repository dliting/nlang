/*---
LockFile.h - the lock file and the store layout (design D6/D7).

The lock (<projectDir>/nlang.lock) is the deterministic record of one
resolution: every package the project needs, at the exact version
chosen, with the whole-file checksum and the registry it came from.
ncc and nvm CONSUME the lock - they never resolve and never touch a
registry (compile purity, build determinism). npkg install re-resolves
on every run (local registries are cheap; determinism makes repeat
installs idempotent) and rewrites the lock.

The store is <projectDir>/packages/<name>/<version>/ holding exactly
one .npkg per version directory, so multiple versions coexist while
the search path only exposes the locked one.
---*/
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "nlang/pkg/Manifest.h"

namespace nlang::pkg
{

struct LockEntry {
    std::string name;
    std::string version;   //canonical three-segment form
    std::string checksum;  //FNV-1a 64 of the whole .npkg, 16 hex digits
    std::string origin;    //registry directory it was fetched from
};

struct LockData {
    std::string depsHash;  //hash of the project's dependency block
    std::vector<LockEntry> packages;
};

//Write the lock: entries name-sorted, fixed template, LF. Deterministic
//- the same LockData always writes the same bytes.
bool WriteLockFile(const std::string& path, const LockData& data,
                   std::string* error);
//Strict parse: root must be <Lock> with depsHash; children only <Pkg>
//rows with all four attributes, each value validated. False + *error.
bool ReadLockFile(const std::string& path, LockData& out, std::string* error);

//16 lowercase hex digits, zero padded.
std::string FormatChecksumHex(uint64_t hash);
//FNV-1a 64 (NcuChecksum) over one file's whole content; false on a
//read failure with *error naming the file.
uint64_t FileChecksumFnv(const std::string& path, std::string* error);

//Store layout algebra (D6): the store sits beside the .nproj.
std::string LockFilePath(const std::string& projectDir);
std::string StorePackageDir(const std::string& projectDir,
                            const std::string& name,
                            const std::string& version);
std::string StorePackageFile(const std::string& projectDir,
                             const std::string& name,
                             const std::string& version);

//ncc project mode (D7): the lock beside the .nproj must exist, match
//the project's current dependency hash, and every entry's store file
//must be present. On success fills lock and storeDirs (one directory
//per entry, lock order). Every failure names the problem and points
//at npkg install - ncc never silently re-resolves.
bool ValidateProjectLock(const std::string& projectDir,
                         const std::vector<ManifestDependency>& deps,
                         LockData& lock,
                         std::vector<std::string>& storeDirs,
                         std::string* error);

//nvm / ncc run face: no .nproj here, so the store root is the lock's
//parent directory. Checks the lock parses and each store file exists;
//fills storeDirs. Failure text names the missing file.
bool LoadLockForRun(const std::string& lockPath,
                    std::vector<std::string>& storeDirs, std::string* error);

} //namespace nlang::pkg
