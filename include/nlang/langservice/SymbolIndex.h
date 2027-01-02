/*--- SymbolIndex.h - index of library .n declaration files --------------*/
/*
 * nlang_langservice indexes library declaration files (stdlib/*.n and, in
 * later phases, third-party libraries) so an IDE or an LSP server can offer
 * signature help, completion and go-to-definition.
 *
 * The index is deliberately self-contained: it parses the small, regular
 * declaration surface (top-level native / nlang function decls, with their
 * access keyword and leading '//' doc comments; each file's package comes
 * from its path) and depends only on the C++ standard library. IDE-side it
 * is fed the stdlib, the configured library dirs and the open projects'/
 * editors' source dirs; full semantic analysis of user source is a later
 * phase.
 */
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nlang {
namespace langservice {

// Structured type of a parameter or return value. The string spelling is
// kept for display, but consumers (compiler / codegen) switch on TypeKind
// so they never parse type text.
enum class TypeKind : uint8_t {
    Unknown,
    Void,         // no return value
    Int,
    Long,
    Float,
    Double,
    String,
    ListString,
};

TypeKind TypeKindFromName(const std::string& name);
std::string NameOfTypeKind(TypeKind kind);

//Declared access of a top-level declaration. The index keeps its own copy of
//the three spellings a declaration can carry: it depends only on the C++
//standard library, so it may not name the compiler's FieldAccessType ladder
//(whose fourth, unset FA_Default state no source line produces anyway).
//Spelling no access clause means Public — the language's own default.
enum class DeclAccess : uint8_t {
    Public,     // `public`, or no access clause
    Protected,  // `protected`: this module, and — spec D-2 — the other
                // modules of the same package (dotted path's first segment)
    Private,    // `private`: the declaring module only
};

//Record shape of a symbol: a function header, or a type declaration header
//(`class`/`struct`/`enum`/`interface`, recorded with its tier but without
//return type or parameters). The candidate walk feeds on both kinds; the
//IDE completion and hover faces filter Function to keep their surfaces
//function-only.
//TypeMember is reserved for a future that unifies member records into the
//symbol stream; no SymbolInfo record carries it today — type members live
//in the separate TypeMemberInfo storage below, so every existing
//`kind == Function` filter is untouched by the member scan by
//construction (v0.13.25 spec D-B).
enum class SymbolKind : uint8_t {
    Function,
    Type,
    TypeMember,
};

struct ParamInfo {
    std::string type;      // display spelling, e.g. "List<string>"
    std::string name;
    TypeKind kind = TypeKind::Unknown;
};

struct SymbolInfo {
    std::string pkg;
    std::string name;
    //Record shape (Function by default — every pre-D-2 consumer spells
    //function records; the scanner's type-header arm sets Type).
    SymbolKind kind = SymbolKind::Function;
    std::string returnType;
    TypeKind returnKind = TypeKind::Unknown;
    std::vector<ParamInfo> params;
    std::vector<std::string> doc;
    std::string filePath;
    int line = 0;          // 1-based line of the declaration
    bool native = false;   // true: implemented outside nlang
    //Access keyword the declaration spelled: "private int f()" is Private.
    //The keyword never lands in returnType, which stays the bare type.
    DeclAccess access = DeclAccess::Public;
};

//Kind of a type-scoped member record (v0.13.25 spec D-B source arm). The
//set mirrors the artifact candidate surface exactly: class static fields;
//methods reachable through the owner type's qualified spelling (class
//static methods, interface static methods); enum constants; interface
//constants. Enum methods are outside the surface (the grammar's
//EnumMethod has no static arm — `Type.method` is rejected for them).
//Class instance fields/methods, constructors, struct fields and interface
//instance signatures have no qualified spelling and are never recorded.
enum class MemberKind : uint8_t {
    StaticField,
    Method,
    EnumConstant,
    InterfaceConstant,
};

//One recorded member of a recorded type. `access` is the member header's
//own tier (enum constants and interface members spell none, so they carry
//Public and ride the owner's tier — the two-layer gate reads ownerAccess
//first); `ownerAccess` is the declaring type header's tier, recorded per
//member so a consumer can enforce both layers from the record alone: a
//public member of a private type is still not a nameable candidate. The
//owner's name is the bare spelling — template classes record under the
//erased name, matching how the artifact wire keys template rows.
struct TypeMemberInfo {
    std::string pkg;
    std::string typeName;
    std::string name;
    MemberKind kind = MemberKind::Method;
    DeclAccess access = DeclAccess::Public;
    DeclAccess ownerAccess = DeclAccess::Public;
};

class SymbolIndex {
public:
    // Drop every indexed symbol and loaded-file/dir marker so the index
    // can be rebuilt from scratch (after the configured library dirs
    // change).
    void Clear();

    // Index every *.n file under dir, at any depth: a nested path is a
    // package path ("vendor/graphics.n" is package "vendor.graphics").
    void LoadLibraryDir(const std::string& dir);

    // Same, but parse each dir at most once per generation (Clear resets
    // the guard). Two spellings of one dir (separators, case on Windows,
    // "." / ".." segments) count as the same dir. For callers that feed
    // dirs from several sources (config, projects, open editors).
    void LoadLibraryDirOnce(const std::string& dir);

    // Index one .n file.
    void LoadFile(const std::string& path);

    // Index one .n file at most once (a repeat path is a no-op). Used when
    // discovering third-party library sources so the same file is not parsed
    // twice across imports.
    void LoadFileOnce(const std::string& path);

    // Same guard, with the package supplied by the caller (the matched
    // search root's derived package — vendor/graphics.n under root R is
    // "vendor.graphics", not the bare stem).
    void LoadFileOnce(const std::string& path, const std::string& package);

    // The package a file declares under a library root: the relative path
    // dotted with the extension dropped ("vendor/graphics.n" under root R
    // is "vendor.graphics"), falling back to the stem outside the root.
    // The index's own unit rule, shared with the compiler's lazy
    // single-file loads so both derive the same package from the same
    // (file, root) pair.
    static std::string PackageUnderRoot(const std::string& path,
                                        const std::string& root);

    // Resolve a qualified name, e.g. Resolve("io", "print").
    // Returns nullptr when unknown.
    const SymbolInfo* Resolve(const std::string& ns,
                              const std::string& name) const;

    // The first-indexed file that declares a package ("" when unknown).
    // File-based truth, independent of the symbol scan: a classes-only
    // file answers too. Feeds import go-to-definition.
    std::string PackageFilePath(const std::string& ns) const;

    // All symbols declared in a namespace (completion after "io.").
    std::vector<const SymbolInfo*> CompletePackage(
        const std::string& ns) const;

    // All indexed namespace names, sorted and unique.
    std::vector<std::string> Packages() const;

    // Whether any symbol is declared under the given namespace. Used by the
    // compiler/codegen to recognize a library namespace from the index
    // instead of a hard-coded name list (so third-party namespaces work too).
    bool HasPackage(const std::string& ns) const;

    // Resolve one recorded type member by owner: "Widget", "make" inside
    // package "shapes" (nullptr when the type or the member is unknown or
    // unrecorded — the miss is indistinguishable from "declared but not a
    // candidate", which is the caller's two-layer gate's job). Lives in
    // its own storage region: the four faces above and size() never see a
    // member record, so loading type members cannot pollute the
    // module-level miss notes or the package routing (v0.13.25 spec D-B
    // storage contract, pinned by TestFourFacesExcluded).
    const TypeMemberInfo* ResolveTypeMember(const std::string& pkg,
                                            const std::string& typeName,
                                            const std::string& name) const;

    std::size_t size() const { return m_symbols.size(); }

private:
    // Index one .n file whose package is already known (the path-derived
    // package; LoadLibraryDir supplies the library root, LoadFile falls
    // back to the file stem).
    void LoadFileWithPackage(const std::string& path,
                             const std::string& package);

    std::vector<SymbolInfo> m_symbols;
    //Type-member records, filled by the same scan pass that records the
    //type headers (one read per file; the record-consistency contract is
    //that a loaded file's members are exactly its scanned ones). Kept in
    //its own vector so the four query faces and size() provably ignore
    //it; ResolveTypeMember walks it linearly, first match wins, the same
    //rule and cost class as Resolve over m_symbols.
    std::vector<TypeMemberInfo> m_typeMembers;
    //Package -> declaring file, first load wins (Resolve's rule).
    std::unordered_map<std::string, std::string> m_packageFiles;
    std::unordered_set<std::string> m_loadedFiles;
    std::unordered_set<std::string> m_loadedDirs;
};

// Find the stdlib directory starting from the directory that holds the
// running executable: walk upward looking for a "stdlib" folder; fall back
// to "<exeDir>/stdlib". Returns "" when nothing exists.
std::string FindStdLibDir(const std::string& exeDir);

} // namespace langservice
} // namespace nlang
