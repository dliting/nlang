/*---
Registry.h - the local registry scan (design D4/D5).

A registry is a plain directory tree: <registry>/<name>/<version>/
<name>-<version>.npkg. No index file, no server: the directory listing
IS the catalog, so a copied or hand-edited registry needs no rebuild
step. Two operations cover the manager's needs - "which versions exist"
(the union across every configured registry, descending) and "give me
this exact one" (first-wins over the input registry order, the same
mirror semantics a list of filesystem search paths uses). Fetching a
package always funnels through ReadPackageManifest: the registry path
names a location, the .npkg's embedded manifest names the package, and
the two must agree (the path is untrusted placement; the manifest is
the identity authority).
---*/
#pragma once
#include <string>
#include <vector>

#include "nlang/pkg/Manifest.h"
#include "nlang/pkg/VersionRange.h"

namespace nlang::pkg
{

struct RegistryHit {
    std::string registryDir;  //the first registry holding it (input order)
    std::string filePath;  //<registry>/<name>/<version>/<name>-<version>.npkg
};

//The one slot-layout rule (D5): <registry>/<name>/<version>/
//<name>-<version>.npkg. Every registry-side path - the list's existence
//probe, locate's answer, publish's target - builds through here, so
//the layout rule cannot drift between the readers and the writer.
std::string RegistryPackageFile(const std::string& registryDir,
                                const std::string& name,
                                const std::string& version);

//D4 operation one: every version of name offered by any registry - the
//union across registries, deduplicated, descending. Strays are skipped
//without blocking the scan (a directory that is not a version, a
//version directory missing its package file): a broken neighbor is not
//a reason to hide the working versions. A name no registry holds is an
//empty list, not an error - "absent" is an answer, not a failure.
//Pure: touches the filesystem, never throws.
std::vector<Version> ListRegistryVersions(
    const std::vector<std::string>& registries, const std::string& name);

//D4 operation two: locate name@version. The first registry in input
//order holding the slot wins (mirror semantics: registries earlier in
//the list shadow later ones, like the runtime search path). False with
//*error naming name@version when no registry holds it.
bool LocateRegistryPackage(const std::vector<std::string>& registries,
    const std::string& name, const Version& version,
    RegistryHit& out, std::string* error);

//The identity authority (D4): open the .npkg, read its embedded
//manifest member and check it against the expected identity. False
//with a named *error for a missing manifest member (an old or
//unversioned build), a manifest that fails to parse, or an identity
//mismatch - the mismatch names BOTH sides, the expected (path-side)
//identity and the embedded one, because a package file sitting in the
//wrong slot is exactly the case where the reader must see which of the
//two disagrees.
bool ReadPackageManifest(const std::string& npkgPath,
    const std::string& expectedName, const Version& expectedVersion,
    Manifest& out, std::string* error);

} //namespace nlang::pkg
