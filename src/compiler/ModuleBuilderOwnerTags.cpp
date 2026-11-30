/*---
ModuleBuilderOwnerTags.cpp - the module-owner tagging pair of
ModuleBuilder: TagUnitMembers tags every member of a translation
unit's namespace tree with the unit's module index (descending one
level into the hidden module holder, v0.13.13b D-1), and
EraseUnitOwners is its mirror for the nodes that did not survive the
merge in MergeTransUnits (ModuleBuilder.cpp). Split from
ModuleBuilder.cpp (2026-11-29 source-size split, zero behavior
change).
---*/

#include "ModuleBuilder.h"
#include "builder/ModuleRegistry.h"

namespace nlang
{

//Tag the direct members of a (unit-root or nested) namespace with the
//owning module index; nested namespaces recurse. v0.13.13b D-1: the hidden
//module holder's variables belong to the holder's module — the post-merge
//conflict pairing (DuplicateFieldChecker) and the resolution arms read the
//field owners through OwnerOf, so the tagger descends one level into
//holder classes (class members otherwise carry no owner tag at all).
void ModuleBuilder::TagUnitMembers(SnNamespace &ns, uint32_t moduleIndex)
{
	for (auto &member : ns.Members())
	{
		m_upEnv->Registry().TagOwner(member, moduleIndex);
		if (member.Kind() == NK_Namespace)
			TagUnitMembers(static_cast<SnNamespace &>(member),
				moduleIndex);
		else if (member.Kind() == NK_ClassDecl
			&& member.ContainFlags(NF_ModuleHolder))
		{
			for (auto &field :
				static_cast<SnClassDecl &>(member).Members())
				m_upEnv->Registry().TagOwner(field, moduleIndex);
		}
	}
}

//Mirror image of TagUnitMembers: erase the owner tags of everything
//still hanging under a (unit-root or nested) namespace — the nodes
//that did not survive the merge and are about to die with the unit
//root (see MergeTransUnits).
void ModuleBuilder::EraseUnitOwners(SnNamespace &ns)
{
	for (auto &member : ns.Members())
	{
		m_upEnv->Registry().EraseOwner(member);
		if (member.Kind() == NK_Namespace)
			EraseUnitOwners(static_cast<SnNamespace &>(member));
		else if (member.Kind() == NK_ClassDecl
			&& member.ContainFlags(NF_ModuleHolder))
		{
			//Mirror of the TagUnitMembers descent: only reached when the
			//holder itself did not survive the merge (error paths), where
			//its variable tags must die with it.
			for (auto &field :
				static_cast<SnClassDecl &>(member).Members())
				m_upEnv->Registry().EraseOwner(field);
		}
	}
}

} //namespace nlang
