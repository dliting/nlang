/*---
Manifest.h - the package identity manifest (design D2/D6).

The manifest has two faces. The project face is the .nproj's version
attribute plus its <Dependencies> block. The container face is the
embedded member (format 1.2, XML bytes) that publish/install treat as
the identity authority: the registry path names a location, the
embedded manifest names the package. Serialization is deterministic
(fixed template, dependencies name-sorted, LF) so that "same input,
same bytes" is a template-level fact; parsing is strict tinyxml2 with
a named error for every deviation.
---*/
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "nlang/pkg/VersionRange.h"

namespace nlang::pkg
{

struct ManifestDependency {
    std::string name;   //package name (IsValidPackageName domain)
    VersionRange range;
};

struct Manifest {
    std::string name;
    Version version;
    std::vector<ManifestDependency> dependencies;  //name-sorted on load
};

//Deterministic serialization (D2): fixed template, dependencies
//name-sorted, LF line endings, no XML declaration line.
std::string SerializeManifest(const Manifest& manifest);

//Strict parse of the embedded form: the root must be <Manifest> with
//exactly the name/version attributes, and the only legal child shape
//is <Dependencies> holding <Dep name range/> rows. Any deviation is
//false with *error set.
bool ParseManifest(std::string_view bytes, Manifest& out,
                   std::string* error);

//The FNV-1a 64 of the dependency block's canonical form: name-sorted
//lines of `name@range` each terminated by LF; the empty set hashes the
//empty string. The project name and version stay out of the hash
//(they do not affect resolution - D6).
uint64_t ComputeDepsHash(const std::vector<ManifestDependency>& deps);

//Package-name charset [A-Za-z0-9_][A-Za-z0-9._-]*: excludes path
//separators and whitespace, so a name can never escape its directory.
bool IsValidPackageName(std::string_view name);

} //namespace nlang::pkg
