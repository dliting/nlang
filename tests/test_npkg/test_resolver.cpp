//tests/test_npkg/test_resolver.cpp - the greedy dependency resolver
//(design D5): constraint sets grow monotonically, pins only narrow,
//expansion is FIFO and idempotent per name@version (cycles converge),
//conflicts name every requirer with its range, and a missing package
//names the registries searched.
#include "nlang/pkg/Resolver.h"
#include "nlang/pkg/Manifest.h"
#include "nlang/pkg/VersionRange.h"
#include "nlang/core/NcuPackage.h"
#include "test_support/test_scratch.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace nlang;
using namespace nlang::pkg;

static int g_failures = 0;
#define CHECK(cond) DoCheck((cond), #cond, __LINE__)
static void DoCheck(bool ok, const char* text, int line) {
    if (!ok) { ++g_failures; std::printf("FAIL line %d: %s\n", line, text); }
}

static Version V(const char* text) {
    Version v;
    CHECK(Version::Parse(text, v));
    return v;
}

static ManifestDependency Dep(const char* name, const char* range) {
    ManifestDependency d;
    d.name = name;
    CHECK(VersionRange::Parse(range, d.range));
    return d;
}

//<registry>/<name>/<version>/<name>-<version>.npkg (design D5 layout).
static std::string PackageFileIn(const std::string& registryDir,
                                 const std::string& name,
                                 const Version& version) {
    const fs::path dir = fs::path(registryDir) / name / version.ToString();
    fs::create_directories(dir);
    return (dir / (name + "-" + version.ToString() + ".npkg")).string();
}

//Write a real .npkg into a registry slot (same shape as test_registry).
static void WriteRegistryPkg(const std::string& registryDir,
                             const std::string& name, const char* version,
                             const std::vector<ManifestDependency>& deps) {
    Manifest m;
    m.name = name;
    CHECK(Version::Parse(version, m.version));
    m.dependencies = deps;
    NcuPackageWriter w;
    NcuMember unit;
    unit.modulePath = name + ".main";
    unit.bytes = "unit-bytes";
    CHECK(w.AddMember(std::move(unit)));
    NcuMember mf;
    mf.modulePath = "package.manifest";
    mf.bytes = SerializeManifest(m);
    mf.kind = NcuMemberKind::Manifest;
    CHECK(w.AddMember(std::move(mf)));
    std::string err;
    CHECK(w.Write(PackageFileIn(registryDir, name, V(version)), name,
                   nullptr, &err));
}

static const ResolvedPackage* Find(const ResolveResult& result,
                                   const std::string& name) {
    for (const auto& p : result.packages)
        if (p.name == name)
            return &p;
    return nullptr;
}

static size_t Count(const ResolveResult& result, const std::string& name) {
    size_t n = 0;
    for (const auto& p : result.packages)
        if (p.name == name)
            ++n;
    return n;
}

//Scenario isolation: every scenario gets fresh registry directories -
//a shared registry would leak earlier scenarios' versions into later
//pins (scenario 1's "a 1.2.0" would shadow scenario 2's dep-carrying
//"a 1.0.0"), which tests the fixture, not the resolver.
static int g_scenario = 0;
static std::string FreshReg(const std::string& root, const char* label) {
    const fs::path dir = fs::path(root) / (std::string("reg_")
        + std::to_string(++g_scenario) + "_" + label);
    fs::create_directories(dir);
    return dir.string();
}

int main() {
    std::printf("=== pkg Resolver Unit Tests ===\n\n");
    const std::string root =
        nlang::test::ScratchDir("pkg_resolver_test").string();
    fs::create_directories(root);

    // 1. Single dependency: highest version in range wins.
    {
        const std::string regA = FreshReg(root, "A");
        const std::string regB = FreshReg(root, "B");
        const std::vector<std::string> both{regA, regB};
        WriteRegistryPkg(regA, "a", "1.0.0", {});
        WriteRegistryPkg(regA, "a", "1.2.0", {});
        ResolveRequest req;
        req.rootName = "root";
        req.registries = both;
        req.rootDependencies.push_back(Dep("a", "^1.0.0"));
        ResolveResult out;
        std::string err;
        CHECK(ResolveDependencies(req, out, &err));
        CHECK(out.packages.size() == 1);
        CHECK(out.packages[0].name == "a");
        CHECK(out.packages[0].version == V("1.2.0"));
    }

    // 2. Transitive chain: a's dependency joins the closure.
    {
        const std::string regA = FreshReg(root, "A");
        const std::string regB = FreshReg(root, "B");
        const std::vector<std::string> both{regA, regB};
        WriteRegistryPkg(regA, "a", "1.0.0", {Dep("b", "^1.0.0")});
        WriteRegistryPkg(regA, "b", "1.0.0", {});
        ResolveRequest req;
        req.rootName = "root";
        req.registries = both;
        req.rootDependencies.push_back(Dep("a", "^1.0.0"));
        ResolveResult out;
        std::string err;
        CHECK(ResolveDependencies(req, out, &err));
        CHECK(out.packages.size() == 2);
        CHECK(Find(out, "a") != nullptr);
        CHECK(Find(out, "b") != nullptr);
    }

    // 3. Diamond, same range: d appears exactly once.
    {
        const std::string regA = FreshReg(root, "A");
        const std::string regB = FreshReg(root, "B");
        const std::vector<std::string> both{regA, regB};
        WriteRegistryPkg(regA, "a", "1.0.0", {Dep("d", "^1.0.0")});
        WriteRegistryPkg(regA, "b", "1.0.0", {Dep("d", "^1.0.0")});
        WriteRegistryPkg(regA, "d", "1.4.0", {});
        ResolveRequest req;
        req.rootName = "root";
        req.registries = both;
        req.rootDependencies.push_back(Dep("a", "^1.0.0"));
        req.rootDependencies.push_back(Dep("b", "^1.0.0"));
        ResolveResult out;
        std::string err;
        CHECK(ResolveDependencies(req, out, &err));
        CHECK(Count(out, "d") == 1);
        CHECK(Find(out, "d")->version == V("1.4.0"));
    }

    // 4. Narrowing re-expansion: d pinned 1.9.0 by a, then narrowed to
    //    1.3.0 by b's exact pin - one entry, the narrowed version.
    {
        const std::string regA = FreshReg(root, "A");
        const std::string regB = FreshReg(root, "B");
        const std::vector<std::string> both{regA, regB};
        WriteRegistryPkg(regA, "d", "1.3.0", {});
        WriteRegistryPkg(regA, "d", "1.9.0", {});
        WriteRegistryPkg(regA, "a", "1.0.0", {Dep("d", "^1.2.0")});
        WriteRegistryPkg(regA, "b", "1.0.0", {Dep("d", "1.3.0")});
        ResolveRequest req;
        req.rootName = "root";
        req.registries = both;
        req.rootDependencies.push_back(Dep("a", "^1.0.0"));
        req.rootDependencies.push_back(Dep("b", "^1.0.0"));
        ResolveResult out;
        std::string err;
        CHECK(ResolveDependencies(req, out, &err));
        CHECK(Count(out, "d") == 1);
        CHECK(Find(out, "d")->version == V("1.3.0"));
    }

    // 5. Named conflict: every requirer with its range appears.
    {
        const std::string regA = FreshReg(root, "A");
        const std::string regB = FreshReg(root, "B");
        const std::vector<std::string> both{regA, regB};
        WriteRegistryPkg(regA, "x", "1.9.0", {});
        WriteRegistryPkg(regA, "x", "2.3.0", {});
        WriteRegistryPkg(regA, "a", "1.0.0", {Dep("x", "^1.0.0")});
        WriteRegistryPkg(regA, "b", "1.0.0", {Dep("x", "^2.0.0")});
        ResolveRequest req;
        req.rootName = "root";
        req.registries = both;
        req.rootDependencies.push_back(Dep("a", "^1.0.0"));
        req.rootDependencies.push_back(Dep("b", "^1.0.0"));
        ResolveResult out;
        std::string err;
        CHECK(!ResolveDependencies(req, out, &err));
        CHECK(err.find("a") != std::string::npos);
        CHECK(err.find("b") != std::string::npos);
        CHECK(err.find("^1.0.0") != std::string::npos);
        CHECK(err.find("^2.0.0") != std::string::npos);
    }

    // 6. Cycles are legal: a <-> b converges with both pinned.
    {
        const std::string regA = FreshReg(root, "A");
        const std::string regB = FreshReg(root, "B");
        const std::vector<std::string> both{regA, regB};
        WriteRegistryPkg(regA, "a", "1.0.0", {Dep("b", "^1.0.0")});
        WriteRegistryPkg(regA, "b", "1.0.0", {Dep("a", "^1.0.0")});
        ResolveRequest req;
        req.rootName = "root";
        req.registries = both;
        req.rootDependencies.push_back(Dep("a", "^1.0.0"));
        ResolveResult out;
        std::string err;
        CHECK(ResolveDependencies(req, out, &err));
        CHECK(out.packages.size() == 2);
        CHECK(Count(out, "a") == 1);
        CHECK(Count(out, "b") == 1);
    }

    // 7. Missing package: the error names the registries searched.
    {
        const std::string regA = FreshReg(root, "A");
        const std::string regB = FreshReg(root, "B");
        const std::vector<std::string> both{regA, regB};
        ResolveRequest req;
        req.rootName = "root";
        req.registries = both;
        req.rootDependencies.push_back(Dep("ghost", "^1.0.0"));
        ResolveResult out;
        std::string err;
        CHECK(!ResolveDependencies(req, out, &err));
        CHECK(err.find(regA) != std::string::npos);
        CHECK(err.find(regB) != std::string::npos);
    }

    // 8. Multi-registry: the candidate set is the union (2.0.0 wins
    //    over 1.0.0), the origin is the first registry HOLDING it (B).
    {
        const std::string regA = FreshReg(root, "A");
        const std::string regB = FreshReg(root, "B");
        const std::vector<std::string> both{regA, regB};
        WriteRegistryPkg(regA, "y", "1.0.0", {});
        WriteRegistryPkg(regB, "y", "1.0.0", {});
        WriteRegistryPkg(regB, "y", "2.0.0", {});
        ResolveRequest req;
        req.rootName = "root";
        req.registries = both;
        req.rootDependencies.push_back(Dep("y", "*"));
        ResolveResult out;
        std::string err;
        CHECK(ResolveDependencies(req, out, &err));
        CHECK(out.packages.size() == 1);
        CHECK(out.packages[0].version == V("2.0.0"));
        CHECK(out.packages[0].registryDir == regB);
    }

    // 9. Stray directories in a registry do not disturb resolution.
    {
        const std::string regA = FreshReg(root, "A");
        const std::string regB = FreshReg(root, "B");
        const std::vector<std::string> both{regA, regB};
        fs::create_directories(fs::path(regA) / "solo" / "notaversion");
        WriteRegistryPkg(regA, "solo", "1.0.0", {});
        ResolveRequest req;
        req.rootName = "root";
        req.registries = both;
        req.rootDependencies.push_back(Dep("solo", "^1.0.0"));
        ResolveResult out;
        std::string err;
        CHECK(ResolveDependencies(req, out, &err));
        CHECK(out.packages.size() == 1);
        CHECK(out.packages[0].version == V("1.0.0"));
    }

    std::printf("\n=== Results: %s (%d failure%s) ===\n",
        g_failures == 0 ? "all passed" : "FAILURES",
        g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
