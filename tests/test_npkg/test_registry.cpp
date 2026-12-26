//tests/test_npkg/test_registry.cpp - the local registry scan (design
//D4): version listing across registries (union, descending, strays
//skipped), first-wins locate, and the identity check - the .npkg's
//embedded manifest is the authority for name/version (Review Focus 4:
//a package file sitting in the wrong version slot must be caught by
//naming BOTH identities).
#include "nlang/pkg/Registry.h"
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

//<registry>/<name>/<version>/<name>-<version>.npkg (design D5 layout).
static std::string PackageFileIn(const std::string& registryDir,
                                 const std::string& name,
                                 const Version& version) {
    const fs::path dir = fs::path(registryDir) / name / version.ToString();
    fs::create_directories(dir);
    return (dir / (name + "-" + version.ToString() + ".npkg")).string();
}

//Write a real .npkg into a registry slot: one unit member plus the
//embedded identity manifest (what ncc 1.2 produces for a versioned
//project).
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

static std::string JoinVersions(const std::vector<Version>& versions) {
    std::string text;
    for (const auto& v : versions) {
        if (!text.empty()) text += ",";
        text += v.ToString();
    }
    return text;
}

int main() {
    std::printf("=== pkg Registry Unit Tests ===\n\n");
    const std::string root =
        nlang::test::ScratchDir("pkg_registry_test").string();
    fs::create_directories(root);
    const std::string regA = root + "/regA";
    const std::string regB = root + "/regB";
    fs::create_directories(regA);
    fs::create_directories(regB);

    // 1. List versions: union across registries, descending. Registry A
    //    holds x 1.0.0 and 1.2.0; registry B holds x 1.1.0.
    {
        WriteRegistryPkg(regA, "x", "1.0.0", {});
        WriteRegistryPkg(regA, "x", "1.2.0", {});
        WriteRegistryPkg(regB, "x", "1.1.0", {});
        const auto versions = ListRegistryVersions({regA, regB}, "x");
        CHECK(JoinVersions(versions) == "1.2.0,1.1.0,1.0.0");
    }

    // 2. Strays skipped without blocking: a directory whose name is not
    //    a version, and a version directory missing its package file.
    {
        fs::create_directories(fs::path(regA) / "x" / "notaversion");
        fs::create_directories(fs::path(regA) / "x" / "9.9.9");
        const auto versions = ListRegistryVersions({regA}, "x");
        CHECK(JoinVersions(versions) == "1.2.0,1.0.0");
    }

    // 3. Absent name = empty list (a query, not an error).
    {
        CHECK(ListRegistryVersions({regA, regB}, "nothere").empty());
    }

    // 4. Locate first-wins: both registries hold x 1.1.0; the earlier
    //    registry in input order wins (mirror semantics).
    {
        WriteRegistryPkg(regA, "x", "1.1.0", {});
        RegistryHit hit;
        std::string err;
        CHECK(LocateRegistryPackage({regA, regB}, "x", V("1.1.0"), hit,
                                    &err));
        CHECK(hit.registryDir == regA);
        CHECK(hit.filePath ==
            PackageFileIn(regA, "x", V("1.1.0")));
    }

    // 5. Locate miss: nobody holds the version - false with the
    //    name@version spelled in the error.
    {
        RegistryHit hit;
        std::string err;
        CHECK(!LocateRegistryPackage({regA, regB}, "x", V("3.0.0"), hit,
                                     &err));
        CHECK(err.find("x@3.0.0") != std::string::npos);
    }

    // 6. Identity match: ReadPackageManifest fills the embedded
    //    manifest for the expected name+version.
    {
        std::vector<ManifestDependency> deps;
        ManifestDependency d;
        d.name = "alpha";
        CHECK(VersionRange::Parse("^1.0.0", d.range));
        deps.push_back(d);
        WriteRegistryPkg(regB, "json", "2.4.0", deps);
        Manifest out;
        std::string err;
        CHECK(ReadPackageManifest(
            PackageFileIn(regB, "json", V("2.4.0")), "json", V("2.4.0"),
            out, &err));
        CHECK(out.name == "json");
        CHECK(out.version == V("2.4.0"));
        CHECK(out.dependencies.size() == 1);
        CHECK(out.dependencies[0].name == "alpha");
    }

    // 7. Review Focus 4: the x 1.0.0 package file hand-placed into the
    //    2.0.0 slot - the identity check must refuse it naming BOTH
    //    the path-side identity and the embedded one.
    {
        const std::string slot = PackageFileIn(regB, "x", V("2.0.0"));
        const std::string realFile =
            PackageFileIn(regA, "x", V("1.0.0"));
        fs::copy_file(realFile, slot,
                      fs::copy_options::overwrite_existing);
        Manifest out;
        std::string err;
        CHECK(!ReadPackageManifest(slot, "x", V("2.0.0"), out, &err));
        CHECK(err.find("2.0.0") != std::string::npos);  //path side
        CHECK(err.find("1.0.0") != std::string::npos);  //embedded side
        //The stray package must not surface as an installable version.
        const auto versions = ListRegistryVersions({regB}, "x");
        CHECK(JoinVersions(versions) == "2.0.0,1.1.0");
    }

    // 8. A package without a manifest member (an old or unversioned
    //    build) is a named refusal, not a silent empty manifest.
    {
        NcuPackageWriter w;
        NcuMember unit;
        unit.modulePath = "old.main";
        unit.bytes = "unit-bytes";
        CHECK(w.AddMember(std::move(unit)));
        const fs::path dir = fs::path(root) / "plain";
        fs::create_directories(dir);
        const std::string path = (dir / "old.npkg").string();
        std::string writeErr;
        CHECK(w.Write(path, "old", nullptr, &writeErr));
        Manifest out;
        std::string err;
        CHECK(!ReadPackageManifest(path, "old", V("1.0.0"), out, &err));
        CHECK(err.find("package.manifest") != std::string::npos);
    }

    // 9. Name mismatch: expected name differs from the embedded one -
    //    both names must appear (same both-sides rule as the version;
    //    "gson" chosen so neither name is a substring of the other).
    {
        Manifest out;
        std::string err;
        CHECK(!ReadPackageManifest(
            PackageFileIn(regB, "json", V("2.4.0")), "gson", V("2.4.0"),
            out, &err));
        CHECK(err.find("gson") != std::string::npos);
        CHECK(err.find("json") != std::string::npos);
    }

    std::printf("\n=== Results: %s (%d failure%s) ===\n",
        g_failures == 0 ? "all passed" : "FAILURES",
        g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
