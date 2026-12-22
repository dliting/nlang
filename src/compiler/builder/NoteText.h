/*-----------------------------------------------------------------------------
    nlang/compiler/builder/NoteText.h
    v0.13.25 B3: the D-9 note family's shared text skeleton. The family's
    two faces (SubmoduleNoteText for the module dimension, the type-member
    note for the owner-type dimension) delegate here so the listing and
    import-clause machinery cannot drift apart. Internal seam — included
    by the note TUs only, not installed.
-----------------------------------------------------------------------------*/
#ifndef NLANG_COMPILER_BUILDER_NOTETEXT_H
#define NLANG_COMPILER_BUILDER_NOTETEXT_H

#include <string>
#include <vector>

namespace nlang
{

//Render the D-9 family note. owningClause carries the family-specific
//middle ("is provided by" for the module dimension, "is a member of type
//'T' in" for the owner-type dimension); referenceSuffix renders the
//advised spelling for one candidate ("." + memberName, or "." + typeName
//"." + memberName). A single candidate is quoted by name, so both its
//qualified spelling and its import can be spelled out concretely; several
//candidates are listed, and there the advice names the shape
//(`<module>`) instead of repeating every path twice. needsImport is false
//when the consuming TU is already admitted to every listed module, which
//leaves the qualified spelling as the whole fix.
std::string MemberNoteText(const std::string &memberName,
	const std::string &owningClause, const std::string &packagePath,
	const std::string &referenceSuffix,
	const std::vector<std::string> &candidates, bool needsImport);

} //namespace nlang

#endif
