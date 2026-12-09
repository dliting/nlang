/*--- SymbolIndex.cpp - parse library .n declaration files ---------------*/
#include "nlang/langservice/SymbolIndex.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace fs = std::filesystem;

namespace nlang {
namespace langservice {

namespace {

std::string Trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

// Split "string path, List<string> items" into ParamInfo.
std::vector<ParamInfo> ParseParams(const std::string& text) {
    std::vector<ParamInfo> params;
    std::string trimmed = Trim(text);
    if (trimmed.empty())
        return params;
    int depth = 0;
    std::string cur;
    std::vector<std::string> items;
    for (char ch : trimmed) {
        if (ch == '<') ++depth;
        else if (ch == '>') --depth;
        if (ch == ',' && depth == 0) {
            items.push_back(cur);
            cur.clear();
        } else {
            cur += ch;
        }
    }
    items.push_back(cur);

    for (const std::string& item : items) {
        std::string t = Trim(item);
        if (t.empty())
            continue;
        // Parameter name is the final whitespace-delimited token.
        size_t sp = t.find_last_of(" \t");
        if (sp == std::string::npos) {
            ParamInfo p{t, "", TypeKindFromName(t)};
            params.push_back(std::move(p));
        } else {
            std::string type = Trim(t.substr(0, sp));
            ParamInfo p{type, Trim(t.substr(sp + 1)), TypeKindFromName(type)};
            params.push_back(std::move(p));
        }
    }
    return params;
}

// Drop `szPrefix` from the front of rText when it is there. The prefix
// carries its own trailing space, so "privateer f()" is not read as
// "private f()".
bool StripPrefix(std::string& rText, const char* szPrefix) {
    const std::string marker(szPrefix);
    if (rText.compare(0, marker.size(), marker) != 0)
        return false;
    rText.erase(0, marker.size());
    return true;
}

// Peel the declaration's leading markers off the captured type text and
// report the access clause they spell. The grammar orders them access first
// and the `native` marker second (nlang.y: AccessType NodeFlags Type), but
// the regex caught only a `native` written first, so a
// "private native int f();" line reaches here with both markers in the type
// text. Neither is part of the type: returnType is shown as-is in completion
// details, where "private int" would read as a type name.
DeclAccess StripDeclarationMarkers(std::string& rTypeText, bool& rNative) {
    DeclAccess access = DeclAccess::Public;
    for (;;) {
        if (StripPrefix(rTypeText, "native "))
            rNative = true;
        else if (StripPrefix(rTypeText, "private "))
            access = DeclAccess::Private;
        else if (StripPrefix(rTypeText, "protected "))
            access = DeclAccess::Protected;
        else if (StripPrefix(rTypeText, "public "))
            access = DeclAccess::Public;
        else
            break;
    }
    return access;
}

// Build a SymbolInfo from a declaration regex match.
SymbolInfo BuildSymbol(const std::smatch& m,
                       const std::string& package,
                       const std::vector<std::string>& pendingDoc,
                       const std::string& path, int lineNo) {
    SymbolInfo sym;
    sym.pkg = package;
    sym.native = m[1].matched;
    sym.returnType = Trim(m[2].str());
    sym.access = StripDeclarationMarkers(sym.returnType, sym.native);
    sym.returnKind = TypeKindFromName(sym.returnType);
    sym.name = m[3].str();
    sym.params = ParseParams(m[4].str());
    sym.doc = pendingDoc;
    sym.filePath = path;
    sym.line = lineNo;
    return sym;
}

// Build a SymbolInfo from a type-header regex match (spec D-2): a type
// record carries kind, name, tier and the native flag — no return type
// and no parameters, because a type declaration spells neither. The
// spelled keyword rides returnType as the record's header word (a type
// has no return type, and the display faces that read returnType filter
// Function records out first); the tier reuses StripDeclarationMarkers,
// fed the marker group followed by the keyword, exactly as the function
// arm peels its type text.
SymbolInfo BuildTypeSymbol(const std::smatch& m,
                           const std::string& package,
                           const std::vector<std::string>& pendingDoc,
                           const std::string& path, int lineNo) {
    SymbolInfo sym;
    sym.pkg = package;
    sym.kind = SymbolKind::Type;
    sym.name = m[4].str();
    sym.native = m[1].matched;
    std::string markers = m[2].str() + m[3].str();
    bool nativeAgain = sym.native;
    sym.access = StripDeclarationMarkers(markers, nativeAgain);
    sym.returnType = m[3].str();
    sym.doc = pendingDoc;
    sym.filePath = path;
    sym.line = lineNo;
    return sym;
}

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

// Net '{' minus '}' on a line, ignoring braces inside string/char
// literals, after a '//' comment and inside /* ... */ block comments
// (the block state carries across lines through inBlockComment), so a
// '}' written in text or a comment does not change the body depth.
// The pair is a parameter so the I1 join guard below counts parentheses
// with the same literal/comment awareness.
int NetPairs(const std::string& line, bool& inBlockComment,
    char open, char close) {
    int net = 0;
    bool inLiteral = false;
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (inBlockComment) {
            if (ch == '*' && i + 1 < line.size() && line[i + 1] == '/') {
                inBlockComment = false;
                ++i;  // consume the closing '/'
            }
            continue;
        }
        if (inLiteral) {
            if (ch == '\\' && i + 1 < line.size()) { ++i; continue; }
            if (ch == quote) inLiteral = false;
            continue;
        }
        if (ch == '"' || ch == '\'') { inLiteral = true; quote = ch; continue; }
        if (ch == '/' && i + 1 < line.size()) {
            if (line[i + 1] == '/') break;
            if (line[i + 1] == '*') { inBlockComment = true; ++i; continue; }
        }
        if (ch == open) ++net;
        else if (ch == close) --net;
    }
    return net;
}

int NetBraces(const std::string& line, bool& inBlockComment) {
    return NetPairs(line, inBlockComment, '{', '}');
}

//What a text spells, if anything: a function header — ending at ';' or
//at the body's opening '{', or carrying a compact one-line body with no
//nested braces — or a type declaration header (spec D-2: optional
//'native', optional access markers, one of the four type keywords, and
//the name; a generic argument tail and everything after the name stay
//outside the match). Shared by ConsumeIndexLine's arms and the join
//guard in LoadFileWithPackage, so the join and the match can never
//disagree about what completes a declaration.
enum class DeclMatch { None, Function, Type };
DeclMatch MatchDeclaration(const std::string& text, std::smatch& rMatch) {
    static const std::regex kDecl(
        R"(^\s*(native\s+)?(.+?)\s+([A-Za-z_]\w*)\s*\((.*)\)\s*(?:\{[^{}]*\}|[;{])\s*$)");
    if (std::regex_match(text, rMatch, kDecl))
        return DeclMatch::Function;
    static const std::regex kTypeDecl(
        R"(^\s*(native\s+)?((?:(?:public|protected|private)\s+)*)(class|struct|enum|interface)\s+([A-Za-z_]\w*))");
    if (std::regex_search(text, rMatch, kTypeDecl))
        return DeclMatch::Type;
    return DeclMatch::None;
}

//True when the line already reads as the beginning of a function header
//(marker words, a type token, a name, and an opening parenthesis): the
//I1 join is only considered for such lines, so an ordinary top-level
//line — a module variable with an initializer, a stray expression —
//never enters it.
bool OpensDeclaration(const std::string& text) {
    static const std::regex kOpen(
        R"(^\s*(native\s+)?(?:(?:public|protected|private)\s+)*[A-Za-z_][\w<>\[\]]*\s+[A-Za-z_]\w*\s*\(.*$)");
    return std::regex_match(text, kOpen);
}

//Consume one source line during indexing: a body's braces, doc comments,
//or a declaration. Updates pendingDoc/bodyDepth and appends a recognized
//declaration to symbols. Every declaration belongs to `package` — the
//file's path-derived package; there is no in-file scope syntax anymore.
bool ConsumeIndexLine(const std::string& line, const std::string& trimmed,
    const std::string& package, std::vector<std::string>& pendingDoc,
    int& bodyDepth, bool& inBlockComment, const std::string& path,
    int lineNo, std::vector<SymbolInfo>& symbols) {
    if (bodyDepth > 0) {
        bodyDepth += NetBraces(line, inBlockComment);
        if (bodyDepth < 0) bodyDepth = 0;
        return false;
    }
    if (inBlockComment) {
        //The line starts inside a block comment: no declaration can
        //live before its closing '*/'. Code after a same-line close is
        //rare; only its braces are honored (a '*/ class C {' line
        //still enters the body-skip state below).
        bodyDepth = std::max(0, NetBraces(line, inBlockComment));
        return false;
    }
    if (trimmed.substr(0, 2) == "//") {
        pendingDoc.push_back(Trim(trimmed.substr(2)));
        return false;
    }
    std::smatch m;
    const DeclMatch kind = MatchDeclaration(line, m);
    if (kind == DeclMatch::Function) {
        symbols.push_back(
            BuildSymbol(m, package, pendingDoc, path, lineNo));
        pendingDoc.clear();
    } else if (kind == DeclMatch::Type) {
        symbols.push_back(
            BuildTypeSymbol(m, package, pendingDoc, path, lineNo));
        pendingDoc.clear();
    } else if (!trimmed.empty()) {
        pendingDoc.clear();
    }
    //Any other top-level line that opens braces (a class/struct/enum
    //head, a legacy wrapper block) starts a scope the index skips:
    //only file-level declarations are indexed — a method inside a
    //class body is not a package function.
    bodyDepth = std::max(0, NetBraces(line, inBlockComment));
    return false;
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

TypeKind TypeKindFromName(const std::string& name) {
    std::string n = Trim(name);
    if (n == "void") return TypeKind::Void;
    if (n == "int") return TypeKind::Int;
    if (n == "long") return TypeKind::Long;
    if (n == "float") return TypeKind::Float;
    if (n == "double") return TypeKind::Double;
    if (n == "string") return TypeKind::String;
    if (n == "List<string>") return TypeKind::ListString;
    return TypeKind::Unknown;
}

std::string NameOfTypeKind(TypeKind kind) {
    switch (kind) {
    case TypeKind::Void: return "void";
    case TypeKind::Int: return "int";
    case TypeKind::Long: return "long";
    case TypeKind::Float: return "float";
    case TypeKind::Double: return "double";
    case TypeKind::String: return "string";
    case TypeKind::ListString: return "List<string>";
    default: return "unknown";
    }
}

void SymbolIndex::Clear() {
    m_symbols.clear();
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

void SymbolIndex::LoadFileWithPackage(const std::string& path,
    const std::string& package) {
    std::ifstream in(path);
    if (!in)
        return;
    //File-based package truth: recorded on first load only (emplace
    //keeps the winner), so it cannot disagree with Resolve's
    //first-match rule when two layers declare one package.
    m_packageFiles.emplace(package, path);
    std::vector<std::string> pendingDoc;
    //The I1 shapes (a wrapped parameter list, a brace written on its own
    //line) put one declaration across several physical lines, so the
    //file is read whole and the loop may join continuations ahead of the
    //match instead of consuming one line at a time.
    std::vector<std::string> lines;
    {
        std::string line;
        while (std::getline(in, line))
            lines.push_back(line);
    }
    //Brace depth inside the function body currently being scanned, so a
    //body's '}' is not mistaken for a declaration boundary. 0 = top level,
    //where declarations are recognized. inBlockComment carries the
    //unterminated /* state across lines of one file.
    int bodyDepth = 0;
    bool inBlockComment = false;
    for (size_t idx = 0; idx < lines.size(); ++idx) {
        std::string logical = lines[idx];
        const std::string firstTrimmed = Trim(lines[idx]);
        //The record's line stays the header's first physical line even
        //when the join below consumes more of it.
        const size_t headerLine = idx;
        std::smatch probe;
        //Join guard: only a top-level line that opens a function header
        //and does not already complete one (no ';', no body brace, no
        //compact body) absorbs following lines. While parentheses are
        //open, every line is a parameter-list continuation; once they
        //balance, only a bare '{' line continues the header (the allman
        //shape) — anything else ends the attempt without consuming, so
        //an ordinary line can never swallow its neighbour.
        if (bodyDepth == 0 && !inBlockComment && !firstTrimmed.empty()
            && firstTrimmed.compare(0, 2, "//") != 0
            && OpensDeclaration(firstTrimmed)
            && MatchDeclaration(firstTrimmed, probe) == DeclMatch::None) {
            std::string joined = firstTrimmed;
            for (size_t k = idx + 1; k < lines.size(); ++k) {
                const std::string cont = Trim(lines[k]);
                if (cont.empty() || cont.compare(0, 2, "//") == 0)
                    break;
                //Throwaway comment state: the probe must not advance the
                //file's block-comment flag before ConsumeIndexLine reads
                //the same text.
                bool probeComment = inBlockComment;
                if (NetPairs(joined, probeComment, '(', ')') <= 0
                    && cont != "{")
                    break;
                const std::string cand = joined + " " + cont;
                std::smatch jm;
                if (MatchDeclaration(cand, jm) == DeclMatch::Function) {
                    logical = cand;
                    idx = k;
                    break;
                }
                joined = cand;
            }
        }
        ConsumeIndexLine(logical, Trim(logical), package, pendingDoc,
            bodyDepth, inBlockComment, path,
            static_cast<int>(headerLine) + 1, m_symbols);
    }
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
