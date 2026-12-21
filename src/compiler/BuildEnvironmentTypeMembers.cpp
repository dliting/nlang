/*-----------------------------------------------------------------------------
	nlang/compiler/BuildEnvironmentTypeMembers.cpp
	v0.13.25 (spec D-B): the owner-type dimension of the reverse lookup —
	SubModulesDeclaringTypeMember and its two arms. Split from
	BuildEnvironment.cpp (source-size guard); the shared discovery faces
	(EffectiveLibraryDirs, FindLibrarySourceMatches,
	SubtreeUnitModulePaths, CollectPackageMemberUnion, FindArtifactUnit)
	stay in their owning TUs and cross the seam with external linkage
	(the same rule the module-dimension probes use).
-----------------------------------------------------------------------------*/

#include "BuildEnvironment.h"
#include "ModuleBuilderImports.h"
#include "builder/ModuleRegistry.h"
#include <nlang/core/CompiledModule.h>
#include <nlang/langservice/SymbolIndex.h>
#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace nlang
{
namespace
{

//v0.13.25 (spec D-B): the owner-layer + member-layer visibility gate for
//the type-member reverse lookup, shared by every owner kind so the
//candidate rule cannot drift between them. The owner layer mirrors
//OwnRangePubliclyDeclares's tier rule (FA_Public always;
//FA_Protected same-package; FA_Default — the cross-unit placeholder
//row — and FA_Private refused), the member layer applies the same rule
//to the member's own byte. membersInheritOwner covers the members that
//spell no access word (enum constants and interface members are
//implicitly public by the declaration contract, so the owner layer's
//verdict is their verdict).
bool TypeMemberAdmitted(const uint8_t ownerAccess, const uint8_t memberAccess,
	bool membersInheritOwner, const std::string &accessorPath,
	const std::string &candidatePath)
{
	const FieldAccessType owner =
		static_cast<FieldAccessType>(ownerAccess);
	if (owner != FA_Public
		&& !(owner == FA_Protected
			&& ModuleRegistry::SamePackagePaths(accessorPath, candidatePath)))
		return false;
	if (membersInheritOwner)
		return true;
	const FieldAccessType member =
		static_cast<FieldAccessType>(memberAccess);
	return member == FA_Public
		|| (member == FA_Protected
			&& ModuleRegistry::SamePackagePaths(accessorPath, candidatePath));
}

//The same two-layer rule in the langservice record's DeclAccess domain
//(the source arm's record carries no FA_* bytes). DeclAccess has no
//unset state — the language's "no clause means public" default — so
//this overload never refuses on a missing tier. One rule, two domains:
//the wire overload above and this one are edited together.
bool TypeMemberAdmitted(const langservice::DeclAccess ownerAccess,
	const langservice::DeclAccess memberAccess,
	const std::string &accessorPath, const std::string &candidatePath)
{
	using langservice::DeclAccess;
	auto tierAdmitted = [&](DeclAccess tier)
	{
		return tier == DeclAccess::Public
			|| (tier == DeclAccess::Protected
				&& ModuleRegistry::SamePackagePaths(
					accessorPath, candidatePath));
	};
	return tierAdmitted(ownerAccess) && tierAdmitted(memberAccess);
}

//v0.13.25 (spec D-B): the artifact arm's row enumeration — does image
//declare the member memberName on the TYPE typeName as a candidate of
//the qualified spelling, per the candidate surface:
//  class rows: staticFields (the instance fieldNames table is never a
//    source — an instance field is unreachable through Type.member) and
//    the static entries of methodIndices (functions[idx].isStatic; the
//    access byte comes from methodAccess — FA_* only, never the static
//    bit), with constructorIndices entries skipped: constructors sit in
//    methodIndices too and are not candidates;
//  enum rows: the enumNames constants (they spell no access byte, so
//    the owner row's verdict is theirs — inherited) and the
//    enumMethodIndices methods (per-method enumMethodAccess byte);
//  interface rows: staticMethodIndices and constants only (the
//    instanceMethods signature table is never a source — an instance
//    method needs a receiver and is unreachable through IFace.member);
//    interface members are implicitly public by the declaration
//    contract, so the owner row's verdict is theirs — inherited;
//  struct rows: nothing at all — an NLang struct has no static member
//    kind to name (the miss keeps its distinguishing wording instead
//    of a candidate list);
//  template rows: a generic CLASS's template row keys the bare erasure
//    name (the dictionary model) — accepted beside the qualified key,
//    which clears the generic blind spot on the artifact side; a struct
//    row never enumerates (see the struct clause above) and the template
//    struct row inherits that: nothing to name.
//Wire naming (KeyOf/LinkKeyOf, builder/TypeArgSpelling.cpp): a CLASS
//method row keys the BARE name (methods dispatch by name through their
//receiver — a package prefix would break every lookup); an enum method
//or an interface STATIC method keys the three-segment
//"<unit>.<Type>.<method>" (EnclosureMethodKey); free functions key
//"<unit>.<name>". The three shapes are what the comparisons below read.
//Own rows only, for the arms that have an own range: the own count
//excludes the cross-unit placeholder slots codegen pushed, so a
//placeholder never enters the class or enum walk. The INTERFACE table
//carries no import list, so the walk is bounded differently: a foreign
//placeholder row keys its PRODUCER's qualified name
//(RegisterForeignInterfacePlaceholders), which can never equal this
//candidate's rowKey (the probe's own module path + type), own rows
//precede placeholders in table order, and a placeholder is contentless
//— all three keep the import-placeholder blind spot out of the notes;
//do NOT rely on the access byte: placeholder rows carry FA_Public on
//the wire (the loader refuses FA_Default outright).
//Class-row arm: static fields and static method entries (constructors
//skipped). One owner row per qualified name per image, so a row found
//and refused ends the arm's answer (false), never another row's.
bool ClassRowDeclaresTypeMember(const CompiledModule &image,
	const CompiledClass &cls, const std::string &memberName,
	const std::string &accessorPath, const std::string &candidatePath)
{
	if (!TypeMemberAdmitted(cls.access, 0, true,
			accessorPath, candidatePath))
		return false;
	for (const CompiledStaticField &field : cls.staticFields)
		if (field.name == memberName
			&& TypeMemberAdmitted(cls.access, field.access, false,
				accessorPath, candidatePath))
			return true;
	for (size_t mi = 0; mi < cls.methodIndices.size(); ++mi)
	{
		//Constructors ride methodIndices too — a hit on the
		//constructorIndices table is not a member candidate.
		const uint16_t fnIdx = cls.methodIndices[mi];
		if (std::find(cls.constructorIndices.begin(),
				cls.constructorIndices.end(), fnIdx)
			!= cls.constructorIndices.end())
			continue;
		if (image.functions[fnIdx].isStatic
			&& image.functions[fnIdx].name == memberName
			&& TypeMemberAdmitted(cls.access,
				mi < cls.methodAccess.size()
					? cls.methodAccess[mi]
					: static_cast<uint8_t>(FA_Public), false,
				accessorPath, candidatePath))
			return true;
	}
	return false;
}

//Enum-row arm: constants (inheriting the enum row's verdict) and
//methods (per-method byte, three-segment enclosure key).
bool EnumRowDeclaresTypeMember(const CompiledModule &image,
	size_t ei, const std::string &memberName,
	const std::string &enclosureKey,
	const std::string &accessorPath, const std::string &candidatePath)
{
	//A row older than the access table spells no tier, which at
	//namespace level means public — the same default the module
	//dimension's enum arm reads (the stub-rebuild rule). The lockstep
	//contract keeps the branch dead on any loaded image.
	const uint8_t enumTier =
		ei < image.enumAccess.size() ? image.enumAccess[ei] : FA_Public;
	if (!TypeMemberAdmitted(enumTier, 0, true,
			accessorPath, candidatePath))
		return false;
	for (const std::string &constant : image.enumNames[ei])
		if (constant == memberName)
			return true;   //constants inherit the enum row's verdict
	for (size_t mi = 0; mi < image.enumMethodIndices[ei].size(); ++mi)
	{
		//An enum method keys the three-segment enclosure spelling
		//(EnclosureMethodKey) — name-based dispatch cannot serve
		//enum methods, so their rows never spell bare.
		const uint16_t fnIdx = image.enumMethodIndices[ei][mi];
		if (image.functions[fnIdx].name == enclosureKey
			&& TypeMemberAdmitted(enumTier,
				mi < image.enumMethodAccess[ei].size()
					? image.enumMethodAccess[ei][mi]
					: static_cast<uint8_t>(FA_Public), false,
				accessorPath, candidatePath))
			return true;
	}
	return false;
}

//Interface-row arm: static methods (three-segment enclosure key) and
//constants, both inheriting the row's verdict (interface members are
//implicitly public by the declaration contract).
bool InterfaceRowDeclaresTypeMember(const CompiledModule &image,
	const CompiledInterface &iface, const std::string &memberName,
	const std::string &enclosureKey,
	const std::string &accessorPath, const std::string &candidatePath)
{
	if (!TypeMemberAdmitted(iface.access, 0, true,
			accessorPath, candidatePath))
		return false;
	for (const uint16_t fnIdx : iface.staticMethodIndices)
		if (image.functions[fnIdx].name == enclosureKey)
			return true;
	for (const CompiledInterfaceConstant &constant : iface.constants)
		if (constant.name == memberName)
			return true;
	return false;
}

//The dispatcher: walks the three owner tables (own ranges only), finds
//the row keyed for the probed type, and delegates to that owner kind's
//arm. One owner row per qualified name per image, so the found row's
//verdict is the arm's whole answer.
bool ImageDeclaresTypeMember(const CompiledModule &image,
	const std::string &typeName, const std::string &memberName,
	const std::string &accessorPath, const std::string &candidatePath)
{
	const std::string rowKey = candidatePath + "." + typeName;
	const std::string enclosureKey = rowKey + "." + memberName;
	const size_t ownClasses = image.classes.size()
		> image.classImports.size()
		? image.classes.size() - image.classImports.size()
		: image.classes.size();
	for (size_t ci = 0; ci < ownClasses; ++ci)
	{
		const CompiledClass &cls = image.classes[ci];
		//A plain class row keys "<unit>.<Type>"; the generic TEMPLATE
		//row keys the bare erasure name (QualifiedName's dictionary-model
		//arm), so a template row matches on the bare spelling — which is
		//exactly the qualified probe's type segment. isPreludeMirror rows
		//are the prelude's own records riding this image, never this
		//unit's declaration.
		if ((cls.name != rowKey && !(cls.isTemplate && cls.name == typeName))
			|| cls.isPreludeMirror)
			continue;
		return ClassRowDeclaresTypeMember(image, cls, memberName,
			accessorPath, candidatePath);
	}
	const size_t ownEnums = image.enumKeys.size()
		> image.enumImports.size()
		? image.enumKeys.size() - image.enumImports.size()
		: image.enumKeys.size();
	for (size_t ei = 0; ei < ownEnums; ++ei)
	{
		if (image.enumKeys[ei] != rowKey)
			continue;
		return EnumRowDeclaresTypeMember(image, ei, memberName,
			enclosureKey, accessorPath, candidatePath);
	}
	//No import list on this table: foreign placeholder rows ride it, but
	//they key their producer's qualified name (never this rowKey), come
	//after own rows, and are contentless — the protection is that key
	//shape, never the access byte (see the walk note above
	//ClassRowDeclaresTypeMember).
	for (const CompiledInterface &iface : image.interfaces)
	{
		if (iface.name != rowKey)
			continue;
		return InterfaceRowDeclaresTypeMember(image, iface, memberName,
			enclosureKey, accessorPath, candidatePath);
	}
	return false;
}

//v0.13.25 (spec D-B): the artifact arm of the owner-type dimension —
//the row enumeration over each candidate's unit image
//(ImageDeclaresTypeMember is the walk). Same memoization soundness as
//ProbeMemberTableSubtree: discovery already looked every import name up,
//so this probe only adds images no TU imports.
//UNLIKE the module dimension, the package ROOT joins the candidates: a
//`Pkg.Type.member` miss says nothing about Pkg's own members — the
//missed member belongs to the TYPE, so the root module that declares
//the type is exactly where the note should point (the module dimension
//excludes the root because its own miss already ruled the root out).
std::set<std::string> ProbeTypeMemberTableSubtree(
	const BuildParams &params, ArtifactPackageCache &cache,
	const std::string &packagePath, const std::string &typeName,
	const std::string &memberName,
	const std::set<std::string> &knownHits,
	const std::string &accessorPath)
{
	std::set<std::string> hits;
	for (const std::string &candidate
		: CollectPackageMemberUnion(params, cache, packagePath))
	{
		if (knownHits.count(candidate) > 0)
			continue;
		const ArtifactUnit &unit =
			FindArtifactUnit(params, cache, candidate);
		if (unit.found
			&& ImageDeclaresTypeMember(unit.image, typeName, memberName,
				accessorPath, candidate))
		{
			hits.insert(candidate);
		}
	}
	return hits;
}

//The source arm of the owner-type dimension: the scratch-index query —
//the same discovery discipline as ProbeLibrarySubtree (a throwaway
//index, never the build's library index, so the probe cannot make an
//unimported module knowable). The langservice member records carry both
//tiers, so the two-layer gate is one check against the record; the
//source arm's misses (a shape the scanner does not harvest) stay misses
//here — conservative, never misadvise.
//UNLIKE the module dimension, the package ROOT joins the candidates:
//the miss says `Type.member` is not a member of the package's own
//module-level surface, but the TYPE (and so its statics) may well live
//in the root unit file — the root is exactly where a single-file
//package's candidates sit. SubtreeUnitModulePaths walks only the
//sub-directories, so the root file is probed explicitly, first.
std::set<std::string> ProbeTypeMemberSubtree(const BuildParams &params,
	const std::string &packagePath, const std::string &typeName,
	const std::string &memberName, const std::string &accessorPath)
{
	std::set<std::string> hits;
	langservice::SymbolIndex scratch;
	const auto admit = [&](const std::string &candidate)
	{
		const langservice::TypeMemberInfo *pMember =
			scratch.ResolveTypeMember(candidate, typeName, memberName);
		if (pMember != nullptr
			&& TypeMemberAdmitted(pMember->ownerAccess, pMember->access,
				accessorPath, candidate))
			hits.insert(candidate);
	};
	for (const auto &match : FindLibrarySourceMatches(params, packagePath))
	{
		scratch.LoadFileOnce(match.first, packagePath);
		admit(packagePath);
		if (hits.count(packagePath) > 0)
			break;
	}
	for (const std::string &candidate
		: SubtreeUnitModulePaths(params, packagePath))
	{
		if (hits.count(candidate) > 0)
			continue;
		for (const auto &match : FindLibrarySourceMatches(params, candidate))
		{
			scratch.LoadFileOnce(match.first, candidate);
			admit(candidate);
			if (hits.count(candidate) > 0)
				break;
		}
	}
	return hits;
}

} //namespace

//Seam declaration in BuildEnvironment.h (v0.13.25, spec D-B). The
//owner-type dimension of the reverse lookup: same two-arm shape as
//SubModulesDeclaringMember — the library-source subtree probe and the
//package member-table probe — over the type-qualified candidate surface,
//with the two-layer gate inside each arm (the source arm reads it from
//the langservice record, the artifact arm from the owner row + member
//byte).
std::vector<std::string> BuildEnvironment::SubModulesDeclaringTypeMember(
	const std::string &packagePath, const std::string &typeName,
	const std::string &memberName, uint32_t accessorModule) const
{
	if (packagePath.empty() || typeName.empty() || memberName.empty())
		return { };
	const std::string accessorPath =
		accessorModule != ModuleRegistry::NO_OWNER
			? m_upRegistry->ModulePathOf(accessorModule)
			: std::string();
	std::set<std::string> hits = ProbeTypeMemberSubtree(
		m_Params, packagePath, typeName, memberName, accessorPath);
	if (const auto &spCache = ArtifactPackages())
	{
		const std::set<std::string> artifactHits =
			ProbeTypeMemberTableSubtree(m_Params, *spCache, packagePath,
				typeName, memberName, hits, accessorPath);
		hits.insert(artifactHits.begin(), artifactHits.end());
	}
	return { hits.begin(), hits.end() };
}

} // namespace nlang
