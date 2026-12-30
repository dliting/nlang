/*-----------------------------------------------------------------------------
    nlang/compiler/builder/RetiredNames.cpp
    v0.16.30: the retirement tables. Entries accrue per task (Task 1
    io.print/io.eprint; Task 2 class count -> length; Task 3
    thread.failure -> getFailure). Each entry names the deleted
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
	{"io", "print", "io.print", "io.printLine(...)"},
	{"io", "eprint", "io.eprint", "io.eprintLine(...)"},
	//Task 3: the thread failure-getter aligns on the get- accessor
	//prefix (thread.isFailed stays the predicate); one entry covers
	//the qualified and the import-admitted bare spelling, same as io.
	{"thread", "failure", "thread.failure", "thread.getFailure(...)"},
};

//Task 2: the container size-verb unification. count is retired on
//the four sized containers (Dict, Set, JsonObject, HttpHeaders);
//length() is the one size verb the manual documents.
const RetiredClassMember kRetiredClassMembers[] = {
	{"Dict", "count", ".length()"},
	{"Set", "count", ".length()"},
	{"JsonObject", "count", ".length()"},
	{"HttpHeaders", "count", ".length()"},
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
