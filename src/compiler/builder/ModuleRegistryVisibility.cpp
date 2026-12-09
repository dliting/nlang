/*---
ModuleRegistryVisibility.cpp - the module-tier visibility verdicts of the
compile-time module registry: which namespace-level members a foreign
accessor may see (private / protected-by-package / public, spec D-2) and
the package identity those verdicts decide on. Extracted from
ModuleRegistry.cpp (maintainability refactor, zero behavior change).
---*/
#include "ModuleRegistry.h"
#include "SyntaxTree.h"
#include <string>

namespace nlang
{

//See the header declaration. The holder arm is the 0.13.13b shape: a
//module variable's Parent() is the hidden $mod_ holder class, so a bare
//Kind() test would classify every module variable as a class member and
//keep it out of the tier verdicts (D-2's cross-package protected
//explanation and the same-package relaxation both silently missed
//module variables). The NF_ModuleHolder flag answers for compiled-in
//holders (parser-set, nlang.tab) and stub-rebuild holders
//(CompiledModuleNodeBuilder) alike.
bool ModuleRegistry::IsNamespaceLevelMember(const SnField& member) const
{
	const SyntaxNode* pParent = member.Parent();
	if (pParent == nullptr)
		return true;                       //detached stub (R10-1)
	if (pParent->Kind() == NK_Namespace)
		return true;                       //includes the root namespace
	return pParent->Kind() == NK_ClassDecl
		&& pParent->ContainFlags(NF_ModuleHolder);
}

//0.13.8 item 5 (Task 4): see the declaration. The shape test is
//IsNamespaceLevelMember; class-body members fail it and keep the
//geometric rules.
bool ModuleRegistry::ForeignNamespaceAccessDenied(const SnField& member,
	uint32_t accessorModule) const
{
	const uint32_t owner = OwnerOf(member);
	if (owner == NO_OWNER || owner == accessorModule)
		return false;
	if (!IsNamespaceLevelMember(member))
		return false;   //class-body member: the geometric rules decide
	//Protected's package rule (spec D5.2, realized by spec D-2): an
	//accessor whose module shares the owner's package — the first full
	//segment of the dotted path — is admitted; every other foreign
	//accessor is denied. Private stays owner-only, public crosses module
	//borders as before. FA_Default never reaches this verdict: source
	//nodes resolve it to FA_Public on wiring and stub rows carry a
	//spelled level (ModuleLoader's corrupt-byte checks), so the levels
	//here are exactly {private, protected, public}.
	const FieldAccessType access = member.AccessType();
	if (access == FA_Public)
		return false;
	if (access == FA_Protected
		&& SamePackage(owner, accessorModule))
		return false;   //D-2: top-level protected admits same-package siblings
	return true;
}

//See the declaration. Deliberately narrower than ForeignNamespaceAccess-
//Denied: this answers only the shape question (namespace level by
//IsNamespaceLevelMember, foreign owner) that says the module tier is the
//whole rule; the access level was already cleared by the denial test, so
//the levels needing no extra test here are exactly the admitted ones.
//Class-body members and own-module/ownerless members answer false so
//their geometric AllowAccess rules keep deciding — spec D-2 moved only
//the namespace-level verdict to the tier. Module variables reach the
//tier through the holder arm of the shape test (M5 of the D-2 brief):
//they are top-level declarations, and a hidden storage class must not
//hide them from the package rule.
bool ModuleRegistry::ForeignNamespaceTierAdmits(const SnField& member,
	uint32_t accessorModule) const
{
	const uint32_t owner = OwnerOf(member);
	if (owner == NO_OWNER || owner == accessorModule)
		return false;
	return IsNamespaceLevelMember(member);
}

bool ModuleRegistry::SamePackage(uint32_t left, uint32_t right) const
{
	//ModulePathOf hands "" for NO_OWNER and stale indexes alike, so the
	//empty-path rule in SamePackagePaths carries the registry's
	//NO_OWNER-never-passes doctrine without a caller-side guard.
	return SamePackagePaths(ModulePathOf(left), ModulePathOf(right));
}

bool ModuleRegistry::SamePackagePaths(const std::string& left,
	const std::string& right)
{
	//Compare each path's first full segment, never a string prefix:
	//find the first dot (npos compares the whole path) and match the
	//two segments. An empty path names no package, so it matches
	//nothing — callers resolve real module paths on both sides.
	if (left.empty() || right.empty())
		return false;
	const size_t leftEnd = left.find('.');
	const size_t rightEnd = right.find('.');
	return left.compare(0, leftEnd, right, 0, rightEnd) == 0;
}

std::string ModuleRegistry::PackageOf(const SnField& member) const
{
	//The unit's dotted path is the package name; an untagged member
	//(built-in type, synthetic generic instantiation) has no package.
	//Deliberately NOT derived from the AST namespace chain: the container
	//exists only where a library file literally writes `namespace <path>`,
	//so the chain cannot express a path-derived package for project units.
	const uint32_t owner = OwnerOf(member);
	if (owner == NO_OWNER || owner >= m_modules.size())
		return std::string();
	return m_modules[owner].path;
}

} //namespace nlang
