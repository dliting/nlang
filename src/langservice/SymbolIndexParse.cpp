/*--- SymbolIndexParse.cpp - line-level scanning of library .n declaration
files for the symbol index: what reads as a declaration, how its record is
built, and the load member that feeds the lines through it. Extracted from
SymbolIndex.cpp (maintainability refactor, zero behavior change). The
type-member harvest of open type bodies lives in SymbolIndexTypeMembers.cpp;
the shared recognizers and the seam contract are declared in
SymbolIndexScan.h.
---*/
#include "nlang/langservice/SymbolIndex.h"

#include "SymbolIndexScan.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

namespace nlang {
namespace langservice {

namespace {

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

//The I1 join guard: only a top-level line that opens a function header
//and does not already complete one (no ';', no body brace, no compact
//body) absorbs following lines. While parentheses are open, every line
//is a parameter-list continuation; once they balance, only a bare '{'
//line continues the header (the allman shape) — anything else ends the
//attempt without consuming, so an ordinary line can never swallow its
//neighbour. Returns the joined text and advances rIdx past the consumed
//lines when a continuation completes the declaration; returns "" and
//leaves rIdx untouched otherwise, and the caller keeps the original
//line.
std::string JoinCompletedHeader(const std::vector<std::string>& lines,
    size_t& rIdx, bool inBlockComment) {
    std::string joined = Trim(lines[rIdx]);
    for (size_t k = rIdx + 1; k < lines.size(); ++k) {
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
            rIdx = k;
            return cand;
        }
        joined = cand;
    }
    return std::string();
}

//Read the whole file as physical lines: the I1 shapes put one
//declaration across several lines, so the scan reads whole lines and
//may join continuations ahead of the match.
std::vector<std::string> ReadAllLines(std::ifstream& in) {
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line))
        lines.push_back(line);
    return lines;
}

//Consume one source line during indexing: a body's braces, doc comments,
//or a declaration. Updates pendingDoc/bodyDepth and appends a recognized
//declaration to symbols; inside an open type body the member scan
//(v0.13.25 spec D-B) reads the body's direct level into typeMembers.
//Every declaration belongs to `package` — the file's path-derived
//package; there is no in-file scope syntax anymore.
bool ConsumeIndexLine(const std::string& line, const std::string& trimmed,
    const std::string& package, std::vector<std::string>& pendingDoc,
    int& bodyDepth, bool& inBlockComment, const std::string& path,
    int lineNo, std::vector<SymbolInfo>& symbols,
    std::vector<TypeMemberInfo>& typeMembers,
    std::vector<TypeScope>& scopeStack) {
    if (bodyDepth > 0) {
        ConsumeBodyLine(line, trimmed, package, bodyDepth, inBlockComment,
            typeMembers, scopeStack);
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
        bodyDepth = std::max(0, bodyDepth + TrackTypeBody(line, m,
            package, symbols.back().access, bodyDepth, inBlockComment,
            typeMembers, scopeStack));
        return false;
    } else if (!trimmed.empty()) {
        pendingDoc.clear();
    }
    //Any other top-level line that opens braces (a function body, a
    //legacy wrapper block) starts a scope the index skips: only
    //file-level declarations are indexed — a method inside a class
    //body is not a package function. Type bodies keep their own scope
    //bookkeeping in the arm above.
    bodyDepth = std::max(0, NetBraces(line, inBlockComment));
    return false;
}

} // namespace

std::string Trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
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

int NetBraces(const std::string& line, bool& inBlockComment) {
    return NetPairs(line, inBlockComment, '{', '}');
}

//What a text spells, if anything: a function header — ending at ';' or
//at the body's opening '{', or carrying a compact one-line body with no
//nested braces — or a type declaration header (spec D-2: optional
//'native', optional access markers, one of the four type keywords, and
//the name; a generic argument tail and everything after the name stay
//outside the match). Shared by ConsumeIndexLine's arms and the join
//guard in JoinCompletedHeader, so the join and the match can never
//disagree about what completes a declaration.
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
    //loop may join continuations ahead of the match instead of
    //consuming one line at a time.
    const std::vector<std::string> lines = ReadAllLines(in);
    //Brace depth inside the function body currently being scanned, so a
    //body's '}' is not mistaken for a declaration boundary. 0 = top level,
    //where declarations are recognized. inBlockComment carries the
    //unterminated /* state across lines of one file.
    int bodyDepth = 0;
    bool inBlockComment = false;
    //Open type bodies (the member scan's scopes), innermost last.
    std::vector<TypeScope> scopeStack;
    for (size_t idx = 0; idx < lines.size(); ++idx) {
        std::string logical = lines[idx];
        const std::string firstTrimmed = Trim(lines[idx]);
        //The record's line stays the header's first physical line even
        //when the join below consumes more of it.
        const size_t headerLine = idx;
        std::smatch probe;
        //Join guard: see JoinCompletedHeader for the full rule.
        if (bodyDepth == 0 && !inBlockComment && !firstTrimmed.empty()
            && firstTrimmed.compare(0, 2, "//") != 0
            && OpensDeclaration(firstTrimmed)
            && MatchDeclaration(firstTrimmed, probe) == DeclMatch::None) {
            if (const std::string joined =
                    JoinCompletedHeader(lines, idx, inBlockComment);
                !joined.empty())
                logical = joined;
        }
        ConsumeIndexLine(logical, Trim(logical), package, pendingDoc,
            bodyDepth, inBlockComment, path,
            static_cast<int>(headerLine) + 1, m_symbols,
            m_typeMembers, scopeStack);
    }
}

} // namespace langservice
} // namespace nlang
