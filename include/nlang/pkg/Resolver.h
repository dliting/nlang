/*---
Resolver.h - the greedy dependency resolver (design D5).

Given the root project's dependency block and the registry list, pick
one version per package name so that every requirer's range is
satisfied. The algorithm is deliberately simple and deterministic:

- every name owns a constraint set that only ever GROWS (each entry
  carries its requirer's label, so a conflict can name every side);
- the pin is the highest registry version satisfying all constraints
  seen so far, and it only ever NARROWS (a new constraint can shrink
  the feasible set, never widen it), each narrowing clears the
  expansion flag so the pinned version's own dependencies re-enter;
- names expand from a FIFO queue exactly once per pinned version, so
  dependency cycles converge (the second visit of a name@version adds
  nothing new).

That monotone rule means the resolver never backtracks: a solution
requiring an earlier pin to RISE again is reported as a conflict rather
than found. Registry layout, version grammar and range semantics are
elsewhere (Registry.h, VersionRange.h); this header is only the
selection strategy.
---*/
#pragma once
#include <string>
#include <vector>

#include "nlang/pkg/Manifest.h"
#include "nlang/pkg/VersionRange.h"

namespace nlang::pkg
{

struct ResolveRequest {
    std::string rootName;  //requirer label for root constraints (conflict text)
    std::vector<ManifestDependency> rootDependencies;
    std::vector<std::string> registries;  //flag order, first-wins
};

struct ResolvedPackage {
    std::string name;
    Version version;
    std::string registryDir;  //origin: the first registry holding it
    std::string filePath;  //the .npkg fetch path
};

struct ResolveResult {
    std::vector<ResolvedPackage> packages;  //name-sorted, transitively complete
};

//Resolve the request into a full transitive closure, one version per
//name. False with a named *error when a package is offered by no
//registry (the registries searched are listed), no version satisfies
//a name's accumulated constraints (every requirer with its range is
//named), or a fetched package fails its identity check. Pure: reads
//the filesystem, never writes, never throws.
bool ResolveDependencies(const ResolveRequest& request,
                          ResolveResult& out, std::string* error);

} //namespace nlang::pkg
