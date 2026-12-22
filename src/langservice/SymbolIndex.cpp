/*--- SymbolIndex.cpp - library symbol index: file loading, package
identity and the query faces. The line-level declaration scan lives in
SymbolIndexParse.cpp. ---------------------------------------------------*/
#include "nlang/langservice/SymbolIndex.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace fs = std::filesystem;

namespace nlang {
namespace langservice {

namespace {

// The symbol's package = the file's path made relative to the library root
// and dotted ("net/http.n" -> "net.http"), falling back to the file stem
// outside any root — the same rule as the compiler's DeriveModulePath, so
// the index cannot disagree with the compiler about a file's package
// (phase 5 removed the `namespace` shell syntax; the path is the only
// package source).
std::string PackageFromFilePath(const fs::path& file, const fs::path& root) {
    if (!root.empty()) {
        std::error_code fsError;
        const fs::path rel = fs::relative(file, root, fsError);
        //A path escaping the root ("../lib.n") is not inside it: it
        //degenerates to the stem, as in the compiler's DeriveModulePath.
        if (!fsError && !rel.empty() && *rel.begin() != "..") {
            //Dotify exactly like the compiler: drop the ".n" suffix and
            //turn every separator into a dot — the components must stay
            //in path order ("vendor/deep/shapes.n" -> "vendor.deep.shapes").
            fs::path relStem = rel;
            relStem.replace_extension();
            std::string dotted = relStem.generic_string();
            std::replace(dotted.begin(), dotted.end(), '\\', '.');
            std::replace(dotted.begin(), dotted.end(), '/', '.');
            return dotted;
        }
    }
    return file.stem().string();
}

//Key of a library dir for the parsed-once guard: folded "." / ".."
//segments, one separator form, ASCII case folded on Windows (drive
//letters and Latin segments — the common spelling variants). The
//IDE's dedupKey (QString::toLower) folds non-ASCII letters as well;
//a spelling pair differing only there slips past this guard, at
//worst re-parsing one directory. langservice stays Qt-free, so no
//Unicode case tables here.
std::string DirKey(const std::string& dir) {
    std::string key = fs::path(dir).lexically_normal().generic_string();
#ifdef _WIN32
    std::transform(key.begin(), key.end(), key.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
    return key;
}

} // namespace

void SymbolIndex::Clear() {
    m_symbols.clear();
    m_typeMembers.clear();
    m_packageFiles.clear();
    m_loadedFiles.clear();
    m_loadedDirs.clear();
}

void SymbolIndex::LoadFile(const std::string& path) {
    //No library root in context: the package degenerates to the file stem
    //(same degenerate branch as the compiler's DeriveModulePath).
    LoadFileWithPackage(path, PackageFromFilePath(fs::path(path), {}));
}

void SymbolIndex::LoadFileOnce(const std::string& path) {
    // m_loadedFiles guards against parsing the same file twice; the insert
    // succeeds only on the first encounter.
    if (!m_loadedFiles.insert(path).second)
        return;
    LoadFile(path);
}

void SymbolIndex::LoadFileOnce(const std::string& path,
    const std::string& package) {
    if (!m_loadedFiles.insert(path).second)
        return;
    LoadFileWithPackage(path, package);
}

std::string SymbolIndex::PackageUnderRoot(const std::string& path,
    const std::string& root) {
    return PackageFromFilePath(fs::path(path), fs::path(root));
}

void SymbolIndex::LoadLibraryDir(const std::string& dir) {
    fs::path root(dir);
    if (!fs::is_directory(root))
        return;
    std::vector<fs::path> files;
    //Nested directories are package segments ("vendor/graphics.n" is
    //package "vendor.graphics"), so the walk descends. Dot directories
    //are pruned: a package segment is an identifier, so nothing under
    //them can ever be imported. Permission-denied subtrees are skipped
    //rather than aborting the whole load.
    const auto walkOptions = fs::directory_options::skip_permission_denied;
    for (fs::recursive_directory_iterator it(root, walkOptions), end;
         it != end; ++it) {
        const fs::directory_entry& entry = *it;
        if (entry.is_directory()) {
            if (entry.path().filename().string().rfind(".", 0) == 0)
                it.disable_recursion_pending();
            continue;
        }
        if (!entry.is_regular_file() || entry.path().extension() != ".n")
            continue;
        //Mirror the compiler's source rule: a stem with a dot stands for
        //a directory and is rejected as a unit, so indexing it would
        //offer symbols no build can ever resolve (and it excludes
        //dot-files such as ".foo.n" all the same).
        if (entry.path().stem().string().find('.') != std::string::npos)
            continue;
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& f : files)
        LoadFileWithPackage(f.string(),
            PackageFromFilePath(f, root));
}

void SymbolIndex::LoadLibraryDirOnce(const std::string& dir) {
    if (!m_loadedDirs.insert(DirKey(dir)).second)
        return;
    LoadLibraryDir(dir);
}

const SymbolInfo* SymbolIndex::Resolve(const std::string& ns,
                                       const std::string& name) const {
    for (const SymbolInfo& s : m_symbols) {
        if (s.pkg == ns && s.name == name)
            return &s;
    }
    return nullptr;
}

std::string SymbolIndex::PackageFilePath(const std::string& ns) const {
    const auto found = m_packageFiles.find(ns);
    return found != m_packageFiles.end() ? found->second : std::string();
}

std::vector<const SymbolInfo*> SymbolIndex::CompletePackage(
    const std::string& ns) const {
    std::vector<const SymbolInfo*> out;
    for (const SymbolInfo& s : m_symbols) {
        if (s.pkg == ns)
            out.push_back(&s);
    }
    return out;
}

std::vector<std::string> SymbolIndex::Packages() const {
    std::vector<std::string> out;
    for (const SymbolInfo& s : m_symbols) {
        if (std::find(out.begin(), out.end(), s.pkg) == out.end())
            out.push_back(s.pkg);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool SymbolIndex::HasPackage(const std::string& ns) const {
    //File-based truth first: a loaded package file owns its root name
    //even when the scan extracted no function-shaped symbols from it
    //(a class-only package such as stdlib/concurrent.n). The symbol
    //walk stays for symbol sources that never registered a file.
    if (m_packageFiles.count(ns))
        return true;
    for (const SymbolInfo& s : m_symbols)
        if (s.pkg == ns)
            return true;
    return false;
}

const TypeMemberInfo* SymbolIndex::ResolveTypeMember(const std::string& pkg,
    const std::string& typeName, const std::string& name) const {
    //Linear walk, first match wins — the same rule and cost class as
    //Resolve over m_symbols (the member set is bounded by what loaded
    //files declare; no bucketing earns its bookkeeping at this size).
    for (const TypeMemberInfo& m : m_typeMembers) {
        if (m.pkg == pkg && m.typeName == typeName && m.name == name)
            return &m;
    }
    return nullptr;
}

std::string FindStdLibDir(const std::string& exeDir) {
    fs::path cur = fs::absolute(exeDir);
    for (int up = 0; up < 8; ++up) {
        fs::path candidate = cur / "stdlib";
        if (fs::is_directory(candidate))
            return candidate.string();
        if (!cur.has_parent_path() || cur.parent_path() == cur)
            break;
        cur = cur.parent_path();
    }
    fs::path beside = fs::path(exeDir) / "stdlib";
    if (fs::is_directory(beside))
        return beside.string();
    return "";
}

} // namespace langservice
} // namespace nlang
