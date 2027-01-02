/*---
    StatementResolverFunctionModifiers.cpp — v0.14.32 split of the
    function modifier contract (unused `const`, misplaced `override`).
---*/
#include "StatementResolver.h"

namespace nlang {

void StatementResolveAccessor::CheckFunctionModifierContract(SnFunction &sn)
{
	if (sn.ContainFlags(NF_Const)) {
		m_Env.Log(CLL_Error, sn.Location(),
			"const is not allowed on functions; declare it without const.");
	}
	auto *pParent = sn.Parent();
	if (sn.ContainFlags(NF_Override)
		&& (!pParent || pParent->Kind() != NK_ClassDecl))
		m_Env.Log(CLL_Error, sn.Location(),
			"\"%s\" cannot be 'override': only a class instance method "
			"overrides.", sn.Name().c_str());
}

} // namespace nlang
