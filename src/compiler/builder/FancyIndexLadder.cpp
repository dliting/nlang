/*---
    FancyIndexLadder.cpp — the shared rungs of the fancy selection
    family (see FancyIndexLadder.h): the element-kind predicate and
    the three ladder diagnostics, worded once for the read and store
    ladders to share. The wording stays byte-compatible with the
    corpus expectations the family pins.
---*/
#include "FancyIndexLadder.h"
#include "BuildEnvironment.h"
#include "SnMisc.h"

namespace nlang
{

bool IsFancySelectionElementKind(const SnField *pElemRow)
{
	if (!pElemRow)
		return false;
	switch (pElemRow->Kind())
	{
		case NK_Int32: case NK_Long: case NK_Float: case NK_Double:
			return true;
		default:
			return false;
	}
}

void LogFancyMultiItemRejection(BuildEnvironment &env,
	const SnExpression &item, const char *pTargetName)
{
	env.Log(CLL_Error, item.Location(),
		"an array-valued subscript item is not supported in a"
		" subscript with more than one item; use %s for the fancy"
		" selection.", pTargetName);
}

void LogFancyIndexCellsRejection(BuildEnvironment &env,
	const SnExpression &item, const SnField *pItemRow,
	const char *pTargetName)
{
	env.Log(CLL_Error, item.Location(),
		"an array-valued subscript item must be int32 index"
		" cells, not \"%s\"; use %s for the fancy"
		" selection.", pItemRow->ToString().c_str(), pTargetName);
}

void LogFancyElementKindRejection(BuildEnvironment &env,
	const SnExpression &item, const SnField *pBaseRow)
{
	env.Log(CLL_Error, item.Location(),
		"an array-valued subscript item needs a numeric"
		" element kind; \"%s\" does not support positional"
		" selection.", pBaseRow->ToString().c_str());
}

} //namespace nlang
