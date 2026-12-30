/*-----------------------------------------------------------------------------
    nlang/compiler/builder/RetiredNames.cpp
    v0.16.30: the retirement tables. Package-function entries ride the
    io.print/io.eprint rename (Task 1); class-member entries accrue per
    task (count -> length and friends). Each entry names the deleted
    spelling and the replacement the manual documents.
-----------------------------------------------------------------------------*/
#include "RetiredNames.h"

namespace nlang
{
namespace
{

//Task 1: the io rename. The bare spelling admitted by `import io`
//resolves through the same callee name, so one entry covers both
//spellings; the display form names the qualified spelling the manual
//documents.
const RetiredPackageFunction kRetiredPackageFunctions[] = {
	{"print", "io.print", "io.printLine(...)"},
	{"eprint", "io.eprint", "io.eprintLine(...)"},
};

//Task 1 opens the member table empty (sentinel row only); later tasks
//append their rows above the sentinel.
const RetiredClassMember kRetiredClassMembers[] = {
	{nullptr, nullptr, nullptr},
};

} //namespace

const RetiredPackageFunction *FindRetiredPackageFunction(
	const std::string &calleeName)
{
	for (const RetiredPackageFunction &row : kRetiredPackageFunctions)
		if (calleeName == row.name)
			return &row;
	return nullptr;
}

const RetiredClassMember *FindRetiredClassMember(
	const std::string &className, const std::string &memberName)
{
	for (const RetiredClassMember &row : kRetiredClassMembers)
	{
		if (row.className == nullptr)
			break;
		if (className == row.className && memberName == row.name)
			return &row;
	}
	return nullptr;
}

} //namespace nlang
