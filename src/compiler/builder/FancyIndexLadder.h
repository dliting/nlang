/*---
    FancyIndexLadder.h — shared admission gates and rung diagnostics
    of the fancy selection family. The read sugar `a[indices]`
    (ExprResolverFancyRead.cpp) and the store sugar
    `a[indices] = values` (StatementResolverTensorAssign.cpp) walk the
    same gates — index cells, base element kind, the multi-item shape
    — and the family's "same ladder" promise holds by sharing this
    implementation rather than by copied wording. The element-kind
    predicate also backs the shape gates of the plain fancy store, the
    slice assign and the compound lowering (and, through
    ExprResolverArrayOps.cpp, array arithmetic's numeric paths): each
    takes exactly the four numeric element kinds the tensor numeric
    lowering family is defined for.
---*/
#pragma once
#include "SnExpressions.h"

namespace nlang
{

class BuildEnvironment;

//The family's positional-selection set: the four numeric rows the
//gather/scatter overloads exist for; every other element row gets the
//honest "no positional selection" answer. Null answers false (the
//callers gate on array-ness before asking).
bool IsFancySelectionElementKind(const SnField *pElemRow);

//The ladder rungs shared by the read and store ladders, worded once
//here and parameterized by the lowering each side points the user at
//(tensor.kernel.gather on the read, tensor.index.scatter on the store); each logs
//at the item's location.
void LogFancyMultiItemRejection(BuildEnvironment &env,
	const SnExpression &item, const char *pTargetName);
void LogFancyIndexCellsRejection(BuildEnvironment &env,
	const SnExpression &item, const SnField *pItemRow,
	const char *pTargetName);
void LogFancyElementKindRejection(BuildEnvironment &env,
	const SnExpression &item, const SnField *pBaseRow);

} //namespace nlang
