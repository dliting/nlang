/*--- SymbolIndexTypeMembers.cpp - the type-member scan of the symbol
index (v0.13.25 spec D-B, source arm): the machinery that reads an open
type body's direct level and records the members reachable through the
owner type's qualified spelling — class static fields and static method
headers, enum constants, interface static method headers and `static
const` constants. Everything else (instance members, constructors,
struct fields, interface instance signatures, ENUM METHODS — the
grammar's EnumMethod has no static arm, so `Type.method` is rejected
for them and they are outside the qualified-spelling surface) records
nothing. Split from SymbolIndexParse.cpp (source-size guard); the
shared recognizers live in that file and cross the seam through
SymbolIndexScan.h. The records land in SymbolIndex's independent
type-member storage — the four module-level query faces never see them.
---*/
#include "SymbolIndexScan.h"

#include <regex>
#include <string>
#include <utility>
#include <vector>

namespace nlang {
namespace langservice {

namespace {

DeclAccess AccessOfSpelling(const std::string& word) {
    if (word == "private") return DeclAccess::Private;
    if (word == "protected") return DeclAccess::Protected;
    return DeclAccess::Public;
}

//Cut the code part of a member line: everything before the first '//'
//or '/*' that sits outside string/char literals — the member
//recognizers then see code only, so a trailing `// note` (the real
//stdlib shape of http/client.n's `shared` field) or a comment opening
//after a declaration stops defeating the line instead of the record.
//Literal-aware like the NetPairs scan in SymbolIndexParse.cpp; the
//caller guarantees the line was entered outside any block comment (the
//ConsumeBodyLine guard), so this helper carries no comment state.
std::string CutLineComment(const std::string& line) {
    bool inLiteral = false;
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (inLiteral) {
            if (ch == '\\' && i + 1 < line.size()) { ++i; continue; }
            if (ch == quote) inLiteral = false;
            continue;
        }
        if (ch == '"' || ch == '\'') { inLiteral = true; quote = ch; continue; }
        if (ch == '/' && i + 1 < line.size()
            && (line[i + 1] == '/' || line[i + 1] == '*'))
            return line.substr(0, i);
    }
    return line;
}

//True when a member header line opens with the `static` marker (after an
//optional access word): the only staticness bit the source face carries.
//The artifact face reads the same fact from the function row's isStatic
//instead — both arms keep exactly the methods this spelling marks.
bool HeaderSpellsStatic(const std::string& text) {
    static const std::regex kStatic(
        R"(^\s*(?:(?:public|protected|private)\s+)*static\s)");
    return std::regex_search(text, kStatic);
}

//`[access] static [const] <type> <name> [= init];` — a class static
//field or an interface constant, the only member lines that end in ';'
//after a type word. The initializer is skipped with [^;]*: an
//initializer spelling ';' inside a string literal makes the line
//unrecognized, and an unrecognized line records nothing — the
//conservative direction (a missed candidate stays a plain miss for the
//caller, a bogus candidate would misadvise).
//Fragment boundary rule: no fragment's raw-string content may END with
//')'. A default raw-string closer IS the two-character sequence ')"',
//so a fragment ending in ')' silently loses that paren to the closer
//and only the regex engine sees the imbalance (error_paren on a
//pattern that reads balanced in the source). Both fragments below end
//in '?' / '$'.
bool SpellsStaticField(const std::string& text, std::string& rName,
                       DeclAccess& rAccess) {
    static const std::regex kField(
        R"(^\s*(?:(public|protected|private)\s+)?static\s+(?:const\s+)?)"
        R"([A-Za-z_][\w<>\[\], . ]*\s+([A-Za-z_]\w*)\s*(?:=[^;]*)?;\s*$)");
    std::smatch m;
    if (!std::regex_match(text, m, kField))
        return false;
    rName = m[2].str();
    rAccess = m[1].matched ? AccessOfSpelling(m[1].str())
                           : DeclAccess::Public;
    return true;
}

//One enum-constant line of a multi-line enum body: `Name`, `Name,` or
//`Name = init`, with an optional trailing ',' or ';' (the final
//constant's ';' is also the constants/methods separator, and the line
//still begins with the identifier). Enum constants never carry generic
//type arguments, so a bare-identifier test is exact.
bool SpellsEnumConstant(const std::string& text, std::string& rName) {
    static const std::regex kConst(
        R"(^\s*([A-Za-z_]\w*)\s*(?:=[^;]*)?[;,]?\s*$)");
    std::smatch m;
    if (!std::regex_match(text, m, kConst))
        return false;
    rName = m[1].str();
    return true;
}

//Assemble one member record from the fields every arm shares: the
//owner-identifying pair (package, bare owner name — template classes
//record under the erased spelling, matching the artifact wire's row
//keys), the member name, its kind, and the two access tiers.
TypeMemberInfo MakeMemberRecord(const std::string& package,
    const std::string& typeName, const std::string& name,
    MemberKind kind, DeclAccess access, DeclAccess ownerAccess) {
    TypeMemberInfo rec;
    rec.pkg = package;
    rec.typeName = typeName;
    rec.name = name;
    rec.kind = kind;
    rec.access = access;
    rec.ownerAccess = ownerAccess;
    return rec;
}

//The one-line enum body shape (stdlib/json.n's
//`enum JsonKind { Null, Bool, ... }`): the header line carries its own
//body, so its constants are harvested from the brace span, cut before
//the first ';' (a method tail after the separator is beyond the source
//arm's one-line reach). Every comma item must read as a bare identifier
//with an optional initializer, or the harvest records none — the same
//conservative direction as the line arms.
void HarvestOneLineEnum(const std::string& line, const std::string& package,
                        const std::string& typeName, DeclAccess ownerAccess,
                        std::vector<TypeMemberInfo>& typeMembers) {
    const size_t open = line.find('{');
    const size_t close = line.rfind('}');
    if (open == std::string::npos || close == std::string::npos
        || close < open)
        return;
    std::string body = line.substr(open + 1, close - open - 1);
    const size_t sep = body.find(';');
    if (sep != std::string::npos)
        body = body.substr(0, sep);
    static const std::regex kItem(R"(^([A-Za-z_]\w*)(?:\s*=\s*.*)?$)");
    std::vector<TypeMemberInfo> harvested;
    size_t pos = 0;
    for (;;) {
        const size_t comma = body.find(',', pos);
        const std::string item = Trim(body.substr(pos,
            comma == std::string::npos ? std::string::npos : comma - pos));
        if (!item.empty()) {
            std::smatch im;
            if (!std::regex_match(item, im, kItem))
                return;   // unexpected shape: record none of the line
            //Constants spell no access word: the tier rides the enum's.
            harvested.push_back(MakeMemberRecord(package, typeName,
                im[1].str(), MemberKind::EnumConstant, DeclAccess::Public,
                ownerAccess));
        }
        if (comma == std::string::npos)
            break;
        pos = comma + 1;
    }
    for (TypeMemberInfo& rec : harvested)
        typeMembers.push_back(std::move(rec));
}

//The method-header arm of the member scan: a Function-match line at
//the direct level. The name-equals-owner check is a defensive backstop:
//every legal constructor spelling is already excluded by the static
//gate (constructors never spell `static`; NLang's grammar gives
//constructors to classes only, spelled as the owner's own name) — the
//check stays because the source arm's only constructor signal IS the
//spelling, and a same-named static method is conservatively dropped
//with it. (The artifact face filters constructors by the ghost-row rule
//instead.) Non-static class/interface methods record nothing; enum
//methods record nothing either — the grammar's EnumMethod has no static
//arm, so `Type.method` is rejected for them and a record would let the
//note advise a spelling the compiler itself refuses (spec D-B).
void ScanMemberMethodLine(const std::string& trimmed,
    const TypeScope& scope, const std::string& package,
    const std::smatch& m, std::vector<TypeMemberInfo>& typeMembers) {
    const std::string name = m[3].str();
    if (name == scope.typeName)
        return;
    //Enum methods are outside the candidate surface (v0.13.25 B3 review
    //Medium): the grammar's EnumMethod has no static arm, so the
    //type-qualified spelling `Type.method` is rejected for them in both
    //the call and the reference form — recording them would let the
    //note advise a spelling the compiler itself refuses.
    if (scope.typeKind == "enum")
        return;
    if ((scope.typeKind == "class" || scope.typeKind == "interface")
        && !HeaderSpellsStatic(trimmed))
        return;   // instance method / interface instance signature
    std::string typeText = Trim(m[2].str());
    bool native = m[1].matched;
    typeMembers.push_back(MakeMemberRecord(package, scope.typeName, name,
        MemberKind::Method, StripDeclarationMarkers(typeText, native),
        scope.ownerAccess));
}

//Read one line sitting at a type body's direct level. The recorded set
//is exactly the qualified-spelling candidate surface (spec D-B): class
//static fields and static method headers, enum constants, interface
//static method headers and `static const` constants. Everything else —
//instance headers, constructors, instance fields, ENUM METHODS (no
//reachable type-qualified spelling), blank and comment-cut lines —
//records nothing, and structs record nothing at all: an NLang struct
//body spells fields and constructors only, so it has no static member
//kind to name. The input is the line's code part (CutLineComment's
//output), so a leading '//' never survives to this dispatch; a one-line
//enum body (its own harvest) and one-line class bodies or
//brace-on-next-line headers are conservative misses — only the enum
//one-line shape harvests. A generic-method header (`pick<R>(...`,
//the v0.13.20 method-level type parameter surface) is a conservative
//miss too: the Function recognizer requires `(` right after the name
//group — the artifact arm still names such a candidate from the wire
//row's bare name key, so the miss is silent advice-wise, never a
//misadvise.
void ScanMemberLine(const std::string& trimmed, const TypeScope& scope,
                    const std::string& package,
                    std::vector<TypeMemberInfo>& typeMembers) {
    if (scope.typeKind == "struct" || trimmed.empty())
        return;
    std::smatch m;
    if (MatchDeclaration(trimmed, m) == DeclMatch::Function) {
        ScanMemberMethodLine(trimmed, scope, package, m, typeMembers);
        return;
    }
    std::string fieldName;
    DeclAccess fieldAccess = DeclAccess::Public;
    if (SpellsStaticField(trimmed, fieldName, fieldAccess)) {
        //Enums declare constants and methods, never fields — a
        //`static ... ;` line inside an enum body is not a record.
        if (scope.typeKind != "enum")
            typeMembers.push_back(MakeMemberRecord(package, scope.typeName,
                fieldName,
                scope.typeKind == "interface"
                    ? MemberKind::InterfaceConstant
                    : MemberKind::StaticField,
                fieldAccess, scope.ownerAccess));
        return;
    }
    std::string constName;
    if (scope.typeKind == "enum" && SpellsEnumConstant(trimmed, constName)) {
        //Constants spell no access word: the tier rides the enum's.
        typeMembers.push_back(MakeMemberRecord(package, scope.typeName,
            constName, MemberKind::EnumConstant, DeclAccess::Public,
            scope.ownerAccess));
    }
}

} // namespace

//A line inside an open body. A line entered inside a block comment is
//comment, not a member — the top-level arm's rule carries into bodies
//(stdlib and third-party sources spell commented-out member code inside
///* */ banners; NetBraces is comment-aware and NetPairs documents the
//state, so the member scan reading raw text would drift from its own
//brace bookkeeping). The scan sees the line's code part only
//(CutLineComment) and runs before the depth update, which may close the
//scope on this very line.
void ConsumeBodyLine(const std::string& line, const std::string& trimmed,
    const std::string& package, int& bodyDepth, bool& inBlockComment,
    std::vector<TypeMemberInfo>& typeMembers,
    std::vector<TypeScope>& scopeStack) {
    if (!scopeStack.empty() && bodyDepth == scopeStack.back().openDepth
        && !inBlockComment)
        ScanMemberLine(CutLineComment(trimmed), scopeStack.back(),
            package, typeMembers);
    bodyDepth += NetBraces(line, inBlockComment);
    if (bodyDepth < 0) bodyDepth = 0;
    if (!scopeStack.empty() && bodyDepth < scopeStack.back().openDepth)
        scopeStack.pop_back();
}

//The type arm's body bookkeeping: a header that opens its body here
//starts the member scope (openDepth = the depth right after this line);
//a one-line enum body closes on the same line, so its constants are
//harvested from the brace span instead. Returns the line's net brace
//count — NetBraces also advances the block-comment state, so the caller
//must consume the returned count instead of calling NetBraces again.
int TrackTypeBody(const std::string& line, const std::smatch& m,
    const std::string& package, DeclAccess ownerAccess, int bodyDepth,
    bool& inBlockComment, std::vector<TypeMemberInfo>& typeMembers,
    std::vector<TypeScope>& scopeStack) {
    const int net = NetBraces(line, inBlockComment);
    if (net > 0) {
        TypeScope scope;
        scope.typeName = m[4].str();
        scope.typeKind = m[3].str();
        scope.ownerAccess = ownerAccess;
        scope.openDepth = bodyDepth + net;
        scopeStack.push_back(std::move(scope));
    } else if (m[3].str() == "enum"
               && line.find('{') != std::string::npos) {
        HarvestOneLineEnum(line, package, m[4].str(), ownerAccess,
            typeMembers);
    }
    return net;
}

} // namespace langservice
} // namespace nlang
