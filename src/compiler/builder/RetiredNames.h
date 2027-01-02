/*-----------------------------------------------------------------------------
    nlang/compiler/builder/RetiredNames.h
    v0.16.30: compile-time named retirement for deleted standard-library
    member names. Precedents: the out-argument marker (ExprResolverValues
    .cpp -- resolver-owned named retirement) and the hard-coded io
    coercing trio (name-keyed compiler behavior). Keyed on the bare
    callee name for package functions (the qualified io.print and the
    bare print share the invoke's callee name at the failure point) and
    on (receiver class, member name) for class members.
    v0.16.30 review fix: a package row also names the module that
    retired the name — the qualified-callee arm fires only under its
    own module path (util.print must never borrow io's text), and the
    bare-call arm fires only while no module in the compilation
    declares a live same-name function.
-----------------------------------------------------------------------------*/
#pragma once

#include <string>

namespace nlang
{

struct RetiredPackageFunction
{
	const char *modulePath;  //owning module ("io"); the qualified gate
	const char *name;        //callee name at the miss ("print")
	const char *retiredForm; //display ("io.print")
	const char *replacement; //display ("io.printLine(...)")
};

struct RetiredClassMember
{
	const char *className;   //receiver class ("Dict")
	const char *name;        //member ("count")
	const char *replacement; //display (".length()")
};

//The package table is consulted first in LogInvokeFailure's
//FFR_FuncNameNotFound arm; the member table needs the receiver class
//the invoke's member-expression callee carries. Both tables are
//compile-time constants -- no import state gates them (the old name is
//gone; the retirement note is the guidance's only source).
const RetiredPackageFunction *FindRetiredPackageFunction(
	const std::string &calleeName);
const RetiredClassMember *FindRetiredClassMember(
	const std::string &className, const std::string &memberName);

} //namespace nlang
