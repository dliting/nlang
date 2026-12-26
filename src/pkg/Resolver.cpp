/*---
Resolver.cpp - the greedy dependency resolver (design D5): constraint
sets grow monotonically, pins only narrow, expansion is FIFO and
idempotent per name@version. The whole run is one context struct plus
three small steps - choose, constrain, expand - drained by the public
entry point.
---*/
#include "nlang/pkg/Resolver.h"

#include "nlang/pkg/Registry.h"

#include <deque>
#include <map>

namespace nlang::pkg
{

namespace
{

//One requirer's demand on a name: the label appears verbatim in
//conflict text, so the root uses the project's name and transitive
//constraints use "<name>@<version>".
struct LabeledRange {
    std::string requirer;
    VersionRange range;
};

struct NameState {
    std::vector<LabeledRange> constraints;
    bool hasPin = false;
    Version pin;
    bool pinExpanded = false;
    //Origin of the last expansion - the slot the pin was read from.
    //Narrowing always clears pinExpanded and re-expands, so a state
    //that survived the drain was last expanded at its CURRENT pin.
    std::string registryDir;
    std::string filePath;
};

//The one resolver run: request (shared, read-only), per-name state
//(map, not unordered, so result assembly is deterministic) and the
//FIFO expansion queue. Queue entries may repeat (re-queuing on
//narrowing); the pinExpanded flag makes every duplicate after the
//first a no-op.
struct ResolverContext {
    const ResolveRequest& request;
    std::map<std::string, NameState> states;
    std::deque<std::string> queue;
};

//The highest registry version satisfying every constraint on name, or
//false with a named error: a name no registry offers lists the
//registries searched (a miss is about the environment); a name whose
//candidates all clash with some constraint names every requirer with
//its range (a conflict is about the demands).
bool ChooseVersion(const ResolverContext& ctx, const std::string& name,
                   Version& out, std::string* error)
{
    const NameState& state = ctx.states.at(name);
    const std::vector<Version> candidates =
        ListRegistryVersions(ctx.request.registries, name);
    if (candidates.empty())
    {
        std::string searched;
        for (const auto& registry : ctx.request.registries)
        {
            if (!searched.empty())
                searched += ", ";
            searched += registry;
        }
        if (error)
            *error = "no registry offers package '" + name
                + "' (searched: " + searched + ")";
        return false;
    }
    for (const auto& candidate : candidates)  //descending: first fit wins
    {
        bool fits = true;
        for (const auto& constraint : state.constraints)
            if (!constraint.range.Satisfies(candidate))
            {
                fits = false;
                break;
            }
        if (fits)
        {
            out = candidate;
            return true;
        }
    }
    if (error)
    {
        *error = "package '" + name
            + "': no version satisfies the constraints:";
        for (const auto& constraint : state.constraints)
            *error += " " + constraint.requirer + " wants "
                + constraint.range.ToString() + ";";
    }
    return false;
}

//The inlined AddConstraint event: grow the set, re-choose, then pin or
//narrow. Narrowing (the only nontrivial transition) clears the
//expansion flag and re-queues: the narrower version's own dependency
//block still has to enter the closure. A re-choose that lands on the
//current pin is a no-op - same feasible set, already queued or
//expanded.
bool AddConstraint(ResolverContext& ctx, const std::string& name,
                   const VersionRange& range, const std::string& requirer,
                   std::string* error)
{
    NameState& state = ctx.states[name];
    LabeledRange labeled;
    labeled.requirer = requirer;
    labeled.range = range;
    state.constraints.push_back(labeled);
    Version chosen;
    if (!ChooseVersion(ctx, name, chosen, error))
        return false;
    if (!state.hasPin)
    {
        state.hasPin = true;
        state.pin = chosen;
        ctx.queue.push_back(name);
    }
    else if (chosen < state.pin)
    {
        state.pin = chosen;  //never rises: sets only grow
        state.pinExpanded = false;
        ctx.queue.push_back(name);
    }
    return true;
}

//The expansion event: fetch the pinned package, identity-check it, and
//let its dependency block constrain the run. Skipped when the flag
//says this name@version already expanded (the cycle brake).
bool ExpandName(ResolverContext& ctx, const std::string& name,
                std::string* error)
{
    NameState& state = ctx.states[name];
    if (state.pinExpanded)
        return true;
    RegistryHit hit;
    if (!LocateRegistryPackage(ctx.request.registries, name, state.pin,
                               hit, error))
        return false;
    Manifest manifest;
    if (!ReadPackageManifest(hit.filePath, name, state.pin, manifest,
                             error))
        return false;
    state.registryDir = hit.registryDir;
    state.filePath = hit.filePath;
    state.pinExpanded = true;
    const std::string requirer = name + "@" + state.pin.ToString();
    for (const auto& dep : manifest.dependencies)
        if (!AddConstraint(ctx, dep.name, dep.range, requirer, error))
            return false;
    return true;
}

} //namespace

bool ResolveDependencies(const ResolveRequest& request,
                         ResolveResult& out, std::string* error)
{
    ResolverContext ctx{request, {}, {}};
    for (const auto& dep : request.rootDependencies)
        if (!AddConstraint(ctx, dep.name, dep.range, request.rootName,
                           error))
            return false;
    while (!ctx.queue.empty())
    {
        const std::string name = ctx.queue.front();
        ctx.queue.pop_front();
        if (!ExpandName(ctx, name, error))
            return false;
    }
    //std::map iteration = name-sorted assembly, pins and origins
    //settled by the drain above.
    for (const auto& entry : ctx.states)
    {
        if (!entry.second.hasPin)
            continue;  //unreachable: every constrained name gets pinned
        ResolvedPackage resolved;
        resolved.name = entry.first;
        resolved.version = entry.second.pin;
        resolved.registryDir = entry.second.registryDir;
        resolved.filePath = entry.second.filePath;
        out.packages.push_back(resolved);
    }
    return true;
}

} //namespace nlang::pkg
