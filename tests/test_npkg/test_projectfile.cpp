// --- ProjectFile (.nproj loader) unit tests ---
// Phase 10 Step 0: ncc -p <project.nproj> support. The loader parses the
// project XML (tinyxml2) and resolves <File path="..."> entries against the
// project file's directory. Fixtures are written to a temp dir so the test
// is self-contained.
#include "test_support/test_scratch.h"
#include "nlang/pkg/ProjectFile.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

static fs::path WriteFixture(const fs::path& dir, const char* name,
                             const std::string& content) {
    fs::path p = dir / name;
    std::ofstream(p, std::ios::binary) << content;
    return p;
}

int main() {
    std::printf("=== ncc ProjectFile Unit Tests ===\n\n");
    fs::path tmp = nlang::test::ScratchDir("nlang_projfile_test");
    fs::create_directories(tmp);

    // 1. Valid project: name + two sources, paths resolved against the
    //    project dir, project-file order preserved.
    {
        auto proj = WriteFixture(tmp, "valid.nproj",
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<Project name=\"Hello\" outputDir=\"bin\">\n"
            "  <Sources>\n"
            "    <File path=\"main.n\"/>\n"
            "    <File path=\"sub/utils.n\"/>\n"
            "  </Sources>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(pf.name == "Hello");
        CHECK(pf.projectDir == tmp.string());
        CHECK(pf.sources.size() == 2);
        CHECK(pf.sources[0] == (tmp / "main.n").string());
        CHECK(pf.sources[1] == (tmp / "sub" / "utils.n").string());
    }

    // 2. Missing project file → error mentions the path.
    {
        nlang::pkg::ProjectFile pf;
        std::string err;
        auto missing = (tmp / "no_such.nproj").string();
        CHECK(!nlang::pkg::ProjectFile::Load(missing, pf, err));
        CHECK(!err.empty());
    }

    // 3. Malformed XML → parse error, not a crash.
    {
        auto proj = WriteFixture(tmp, "broken.nproj",
            "<Project name='x'><Sources>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 4. Wrong root element → error.
    {
        auto proj = WriteFixture(tmp, "wrongroot.nproj",
            "<?xml version=\"1.0\"?>\n<Solution name=\"s\"/>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 5. Empty <Sources/> → error (nothing to compile is a user mistake,
    //    not a valid empty build).
    {
        auto proj = WriteFixture(tmp, "empty.nproj",
            "<?xml version=\"1.0\"?>\n"
            "<Project name=\"Empty\">\n  <Sources/>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 6. <File/> without path attribute → error naming the entry.
    {
        auto proj = WriteFixture(tmp, "noattr.nproj",
            "<?xml version=\"1.0\"?>\n"
            "<Project name=\"X\">\n  <Sources>\n    <File/>\n  </Sources>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 7. outputDir parsed for the caller (ncc composes the output path).
    {
        auto proj = WriteFixture(tmp, "outdir.nproj",
            "<?xml version=\"1.0\"?>\n"
            "<Project name=\"Out\" outputDir=\"bin\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(pf.outputDir == "bin");
    }

    // 8. Name defaults to the file stem when the attribute is absent.
    {
        auto proj = WriteFixture(tmp, "noname.nproj",
            "<?xml version=\"1.0\"?>\n"
            "<Project>\n  <Sources><File path=\"main.n\"/></Sources>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(pf.name == "noname");
    }

    // 9. Duplicate detection is path-normalized: "sub/../main.n" and
    //    "main.n" name the same file and must be rejected.
    {
        auto proj = WriteFixture(tmp, "dupnorm.nproj",
            "<?xml version=\"1.0\"?>\n"
            "<Project name=\"D\">\n  <Sources>\n"
            "    <File path=\"main.n\"/>\n"
            "    <File path=\"sub/../main.n\"/>\n"
            "  </Sources>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 10. Absolute <File path="..."> replaces the project dir wholesale.
    {
        fs::path abs = tmp / "abs_main.n";
        WriteFixture(tmp, "abs_main.n", "");
        std::string xml = "<?xml version=\"1.0\"?>\n<Project name=\"A\">\n"
            "  <Sources><File path=\"" + abs.string() + "\"/></Sources>\n"
            "</Project>\n";
        auto proj = WriteFixture(tmp, "absfile.nproj", xml);
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(pf.sources.size() == 1);
        CHECK(pf.sources[0] == abs.string());
    }

#ifdef _WIN32
    // 11. Windows: duplicate detection is case-insensitive (NTFS semantics)
    //     — "Main.n" and "main.n" name the same physical file.
    {
        WriteFixture(tmp, "main.n", "");
        auto proj = WriteFixture(tmp, "dupcase.nproj",
            "<?xml version=\"1.0\"?>\n"
            "<Project name=\"C\">\n  <Sources>\n"
            "    <File path=\"Main.n\"/>\n"
            "    <File path=\"main.n\"/>\n"
            "  </Sources>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }
#endif

    // 12. A second <Sources> block is a schema violation, not silently
    //     ignored (files listed there would be dropped without a trace).
    {
        auto proj = WriteFixture(tmp, "twosources.nproj",
            "<?xml version=\"1.0\"?>\n"
            "<Project name=\"T\">\n  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Sources><File path=\"extra.n\"/></Sources>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 13. <ImportPaths> entries resolve against the project dir, in order.
    {
        WriteFixture(tmp, "main.n", "");
        auto proj = WriteFixture(tmp, "imports.nproj",
            "<?xml version=\"1.0\"?>\n"
            "<Project name=\"Imp\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <ImportPaths>\n"
            "    <Dir path=\"libs/acme\"/>\n"
            "    <Dir path=\"vendor/x\"/>\n"
            "  </ImportPaths>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(pf.importPaths.size() == 2);
        CHECK(pf.importPaths[0] ==
            (tmp / "libs/acme").lexically_normal().string());
        CHECK(pf.importPaths[1] ==
            (tmp / "vendor/x").lexically_normal().string());
    }

    // 14. <Dir/> without a path attribute -> error naming the entry.
    {
        auto proj = WriteFixture(tmp, "imp_nopath.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"X\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <ImportPaths><Dir/></ImportPaths>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 15. A second <ImportPaths> block is a schema violation (its dirs would
    //     be silently dropped), like the second <Sources> rule.
    {
        auto proj = WriteFixture(tmp, "imp_two.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"X\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <ImportPaths><Dir path=\"a\"/></ImportPaths>\n"
            "  <ImportPaths><Dir path=\"b\"/></ImportPaths>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 16. <Natives> entries resolve against the project dir, in order:
    //     native library files packed into the distribution archive.
    {
        WriteFixture(tmp, "main.n", "");
        auto proj = WriteFixture(tmp, "natives.nproj",
            "<?xml version=\"1.0\"?>\n"
            "<Project name=\"Nat\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Natives>\n"
            "    <Native path=\"libs/nlang_net.dll\"/>\n"
            "    <Native path=\"vendor/zlib.dll\"/>\n"
            "  </Natives>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(pf.nativeMembers.size() == 2);
        CHECK(pf.nativeMembers[0] ==
            (tmp / "libs/nlang_net.dll").lexically_normal().string());
        CHECK(pf.nativeMembers[1] ==
            (tmp / "vendor/zlib.dll").lexically_normal().string());
    }

    // 17. <Native/> without a path attribute -> error naming the entry.
    {
        auto proj = WriteFixture(tmp, "nat_nopath.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"X\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Natives><Native/></Natives>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 18. A second <Natives> block is a schema violation (its members
    //     would be silently dropped), like the other list blocks.
    {
        auto proj = WriteFixture(tmp, "nat_two.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"X\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Natives><Native path=\"a.dll\"/></Natives>\n"
            "  <Natives><Native path=\"b.dll\"/></Natives>\n</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // --- v0.16.25: version attribute + <Dependencies> block (design D2) ---

    // 19. Dependencies load: file order, range parsed.
    {
        auto proj = WriteFixture(tmp, "deps_ok.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"app\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Dependencies><Dep name=\"json\" range=\"^1.0.0\"/></Dependencies>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(pf.version.empty());
        CHECK(pf.dependencies.size() == 1);
        CHECK(pf.dependencies[0].name == "json");
        CHECK(pf.dependencies[0].range.ToString() == "^1.0.0");
    }

    // 20. version attribute loads (declared version enables manifest+publish).
    {
        auto proj = WriteFixture(tmp, "version_ok.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"mylib\" version=\"1.2.0\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(pf.version == "1.2.0");
        CHECK(pf.dependencies.empty());
    }

    // 21. A bad version is a named diagnostic.
    {
        auto proj = WriteFixture(tmp, "version_bad.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"mylib\" version=\"1.2\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(err.find("version") != std::string::npos);
    }

    // 22. A bad range is a named diagnostic.
    {
        auto proj = WriteFixture(tmp, "range_bad.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"app\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Dependencies><Dep name=\"json\" range=\"^1\"/></Dependencies>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(err.find("range") != std::string::npos);
    }

    // 23. A dependency name outside the package charset (path escape
    //     attempt) is a named diagnostic.
    {
        auto proj = WriteFixture(tmp, "name_bad.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"app\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Dependencies><Dep name=\"../evil\" range=\"*\"/></Dependencies>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(err.find("name") != std::string::npos);
    }

    // 24. Duplicate <Dep> names are rejected (same rule as duplicate <File>).
    {
        auto proj = WriteFixture(tmp, "dup_dep.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"app\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Dependencies><Dep name=\"json\" range=\"*\"/>"
            "<Dep name=\"json\" range=\"^1.0.0\"/></Dependencies>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(!nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        CHECK(!err.empty());
    }

    // 25. BuildProjectManifestMember: a declared version yields the
    //     golden manifest bytes, dependencies sorted by name regardless
    //     of project order (the serializer owns the sort).
    {
        WriteFixture(tmp, "main.n", "");
        auto proj = WriteFixture(tmp, "memb_ok.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"mylib\" version=\"1.2.3\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Dependencies><Dep name=\"zulu\" range=\"^2.0.0\"/>"
            "<Dep name=\"alpha\" range=\"^1.0.0\"/></Dependencies>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        std::string bytes;
        CHECK(nlang::pkg::BuildProjectManifestMember(pf, bytes, err));
        CHECK(bytes ==
            "<Manifest name=\"mylib\" version=\"1.2.3\">\n"
            "    <Dependencies>\n"
            "        <Dep name=\"alpha\" range=\"^1.0.0\"/>\n"
            "        <Dep name=\"zulu\" range=\"^2.0.0\"/>\n"
            "    </Dependencies>\n"
            "</Manifest>\n");
    }

    // 26. No declared version = no member: true with empty bytes (the
    //     "embedded iff version declared" rule, D2).
    {
        WriteFixture(tmp, "main.n", "");
        auto proj = WriteFixture(tmp, "memb_noversion.nproj",
            "<?xml version=\"1.0\"?>\n<Project name=\"mylib\">\n"
            "  <Sources><File path=\"main.n\"/></Sources>\n"
            "  <Dependencies><Dep name=\"json\" range=\"^1.0.0\"/></Dependencies>\n"
            "</Project>\n");
        nlang::pkg::ProjectFile pf;
        std::string err;
        CHECK(nlang::pkg::ProjectFile::Load(proj.string(), pf, err));
        std::string bytes;
        CHECK(nlang::pkg::BuildProjectManifestMember(pf, bytes, err));
        CHECK(bytes.empty());
    }

    // 27. A hand-built ProjectFile with an unparsable version is a
    //     named error - the seam defends itself even though Load
    //     validates the attribute (npkg calls it on its own paths).
    {
        nlang::pkg::ProjectFile pf;
        pf.name = "mylib";
        pf.version = "1.2";
        std::string bytes = "sentinel";
        std::string err;
        CHECK(!nlang::pkg::BuildProjectManifestMember(pf, bytes, err));
        CHECK(bytes.empty());
        CHECK(err.find("version") != std::string::npos);
    }

    std::printf("\n=== Results: %s (%d failure%s) ===\n",
        g_failures == 0 ? "all passed" : "FAILURES",
        g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
