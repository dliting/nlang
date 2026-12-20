/*--- SymbolIndexScan.h - internal seam between the two scanner
translation units. SymbolIndexParse.cpp owns the line-level machinery:
the shared recognizers (Trim / StripDeclarationMarkers / NetBraces /
MatchDeclaration) defined there, and the top-level consume loop.
SymbolIndexTypeMembers.cpp owns the type-member scan (v0.13.25 spec D-B,
source arm): the open-body scope tracking and the member spelling
recognizers. This header declares what crosses the seam — nothing here
is public API; the public face is nlang/langservice/SymbolIndex.h. ---*/
#pragma once

#include <regex>
#include <string>
#include <vector>

#include "nlang/langservice/SymbolIndex.h"

namespace nlang {
namespace langservice {

//Shared recognizers (defined in SymbolIndexParse.cpp, used by both TUs):
//leading/trailing whitespace strip.
std::string Trim(const std::string& s);
//Peel `native`/access markers off a captured type text, reporting the
//spelled access clause.
DeclAccess StripDeclarationMarkers(std::string& rTypeText, bool& rNative);
//Net '{' minus '}' on a line, literal/comment aware; advances the
//block-comment state.
int NetBraces(const std::string& line, bool& inBlockComment);

//What a text spells, if anything: a function header or a type
//declaration header. Shared by the consume arms and the join guard, so
//the join and the match can never disagree about what completes a
//declaration.
enum class DeclMatch { None, Function, Type };
DeclMatch MatchDeclaration(const std::string& text, std::smatch& rMatch);

//The owner type header that opened the brace scope currently open (if
//any). A pushed scope is always a type body (only the type arm pushes):
//its direct level (bodyDepth == openDepth) is that type's member
//surface, and only there does the member scan read lines — method
//bodies nest one deeper and are never member positions. openDepth is
//the bodyDepth right after the opening line was consumed.
struct TypeScope {
    std::string typeName;    // bare name: a template tail sits outside
                             // the header match, so the record erases it
    std::string typeKind;    // the spelled keyword (class/struct/...)
    DeclAccess ownerAccess = DeclAccess::Public;
    int openDepth = 0;
};

//Member-scan entry points (defined in SymbolIndexTypeMembers.cpp):

//A line inside an open body; scans the type's direct member level and
//advances the brace bookkeeping (closing the scope when its closing
//brace lands).
void ConsumeBodyLine(const std::string& line, const std::string& trimmed,
    const std::string& package, int& bodyDepth, bool& inBlockComment,
    std::vector<TypeMemberInfo>& typeMembers,
    std::vector<TypeScope>& scopeStack);

//The type arm's body bookkeeping for a type-header line: pushes the
//member scope when the body opens here, or harvests a one-line enum
//body's constants. Returns the line's net brace count — NetBraces also
//advanced the block-comment state, so the caller must consume the
//returned count instead of calling NetBraces again.
int TrackTypeBody(const std::string& line, const std::smatch& m,
    const std::string& package, DeclAccess ownerAccess, int bodyDepth,
    bool& inBlockComment, std::vector<TypeMemberInfo>& typeMembers,
    std::vector<TypeScope>& scopeStack);

} // namespace langservice
} // namespace nlang
