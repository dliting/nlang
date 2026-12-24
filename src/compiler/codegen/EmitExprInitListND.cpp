/*---
    EmitExprInitListND.cpp - ND (rank >= 2) array initializer emission.
    Static arm (stage-2): a validated rectangular literal lowers to one
    OP_AllocArrayN (constant dims) plus per-leaf OP_StoreElementN at
    constant row-major coordinates. Dynamic arm (stage-3 D3): a literal
    holding expression rows lowers to OP_AssembleArrayN over evaluated
    row handles - the runtime validates and assembles the shape. Split
    from EmitExprInitList.cpp (2026-10-25, source-size governance).
    The ND peak-depth walkers (InitListExprPeakDepth and the two ND
    helpers, the ExprPeakDepth mirrors of this file's emission) were
    split in from WalkersExpr.cpp (2026-12-01, same guard).
---*/
#include "VmBackend.h"
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnData.h>
#include <nlang/runtime/BuiltinGenericNames.h>
#include <unordered_set>
#include <vector>
#include <cstdint>

namespace nlang {

//Stage-3 D3: true when any above-leaf entry is not a bracket row -
//a plain expression, or a brace-form row the resolver let through.
//Such literals take the dynamic OP_AssembleArrayN arm (their shapes
//are runtime values). Shared by the emitter dispatch and the walker's
//peak-depth mirror so the two cannot drift. The resolver rejects
//brace rows with its own depth diagnostic before emit sees one;
//counting them here keeps the emitter total - the static arm's dims
//walk cannot follow a brace row, and the dynamic arm emits any
//resolved row literal as a row handle.
bool VmBackend::NDInitListHasExpressionRow(SnInitListExpr &node,
    uint8_t aboveLeaf) {
    for (auto &entry : node.Entries()) {
        if (!entry.pValue)
            continue;
        if (SnInitListExpr::IsBracketForm(entry.pValue)) {
            if (aboveLeaf > 1 && NDInitListHasExpressionRow(
                    *static_cast<SnInitListExpr *>(entry.pValue),
                    static_cast<uint8_t>(aboveLeaf - 1)))
                return true;
        } else {
            return true;
        }
    }
    return false;
}

//Dims walk of the validated ND literal: counts ride the first path —
//the resolver's rectangular gate made every sibling agree with it.
//False = a non-list row where a row belongs (resolver contract
//breach; the caller logs and bails instead of walking through it).
static bool CollectNDInitListDims(SnInitListExpr &node,
    uint8_t remaining, std::vector<int32_t> &dims) {
    dims.push_back(static_cast<int32_t>(node.Entries().size()));
    if (remaining <= 1)
        return true;
    if (node.Entries().empty())
        return true;  //deeper dims are 0-width rows
    auto *pFirst = node.Entries()[0].pValue;
    auto *pRow = SnInitListExpr::IsBracketForm(pFirst)
        ? static_cast<SnInitListExpr*>(pFirst) : nullptr;
    if (!pRow)
        return false;
    return CollectNDInitListDims(*pRow,
        static_cast<uint8_t>(remaining - 1), dims);
}

//Stage-2 ND arm: a rank>=2 array literal. The resolver validated the
//compile-time rectangular shape (nest depth == rank, equal row
//widths), so the dims feed one OP_AllocArrayN and each leaf lands
//through OP_StoreElementN at its constant row-major coordinate.
//The dynamic dispatch runs before the array-type registration: the
//dynamic arm registers the type itself, so a literal never registers
//the same entry twice.
void VmBackend::EmitInitListArrayND(SnInitListExpr &initList,
    SnArrayTypeToken &token, BytecodeEmitter &emitter,
    uint16_t resultOffset) {
    const uint8_t rank = token.Rank();
    //Expression rows mean runtime shapes: the dynamic arm owns them.
    if (NDInitListHasExpressionRow(initList, static_cast<uint8_t>(rank - 1)))
        return EmitInitListArrayNDynamic(initList, token, emitter,
                                         resultOffset);
    uint16_t arrayTypeIdx = RegisterArrayType(token.ElemTypeOf(), rank);
    std::vector<int32_t> dims;
    if (!CollectNDInitListDims(initList, rank, dims)) {
        //Resolver breach: only bracket rows ride the static arm.
        m_pEnv->Log(CLL_Error, initList.Location(),
            "internal error: ND literal lost its bracket row form");
        return;
    }
    {
        //The dims staging claim spans only the alloc emission; the
        //leaf loop below reclaims the same band for its value slot.
        EvalAreaClaim dimsClaim(*this, rank);
        uint16_t dimsBase = dimsClaim.base();
        for (uint8_t d = 0; d < rank; ++d) {
            emitter.Emit(OpCode::OP_ConstInt32);
            emitter.EmitInt32(dims[d]);
            emitter.Emit(OpCode::OP_Assign);
            emitter.EmitUint16(
                static_cast<uint16_t>(dimsBase + d * kFrameSlotBytes));
        }
        EmitAllocArrayN(resultOffset, arrayTypeIdx, rank, dimsBase,
                        token.ElemTypeOf(), emitter);
    }
    //Leaves in row-major order; the constant coordinates and the
    //staged value share one exclusive claim [coords | value]. The
    //rank-1 entry path parks its single index in callParamBase, but
    //for rank>=2 the decl temp (resultOffset) sits directly above
    //callParamBase — the top coordinate slot would alias the array
    //handle itself. Nested emissions inside a leaf value claim fresh
    //slots above the claim. ExprPeakDepth's InitListExpr case
    //mirrors: dims claim released before the leaf claim, so the band
    //peak is (rank + 1 + deepest leaf).
    EvalAreaClaim leafClaim(*this, rank + 1);
    uint16_t coordBase = leafClaim.base();
    uint16_t valueSlot = coordBase + rank * kFrameSlotBytes;
    std::vector<int32_t> coords;
    EmitNDInitListLeaves(initList, token, coords, coordBase, valueSlot,
        emitter, resultOffset);
}

//Stage-3 D3 dynamic arm: at least one above-leaf entry is an
//expression, so the dims are runtime values. Every entry - bracket
//rows lower through the normal expression path as complete nested
//literals, expression rows by their own emission - evaluates into one
//row-handle claim, then OP_AssembleArrayN validates the shared row
//shape and builds the record at runtime. Keep in lockstep with the
//dynamic case of InitListExprPeakDepth (claim band + entry depths).
void VmBackend::EmitInitListArrayNDynamic(SnInitListExpr &initList,
    SnArrayTypeToken &token, BytecodeEmitter &emitter,
    uint16_t resultOffset) {
    SnField *pElemField = token.ElemTypeOf();
    uint16_t arrayTypeIdx = RegisterArrayType(pElemField, token.Rank());
    const uint16_t rowCount =
        static_cast<uint16_t>(initList.Entries().size());
    //HeapIndex class: every parked slot ends holding an array handle
    //(the opcode re-validates each row before use).
    EvalAreaClaim rowsClaim(*this, rowCount, ESC_HeapIndex);
    const uint16_t rowsBase = rowsClaim.base();
    for (uint16_t i = 0; i < rowCount; ++i) {
        auto &entry = initList.Entries()[i];
        EmitExpression(*entry.pValue, emitter,
            static_cast<uint16_t>(rowsBase + i * kFrameSlotBytes));
    }
    EmitAssembleArrayN(resultOffset, arrayTypeIdx, rowsBase, rowCount,
                       pElemField, emitter);
}

//Row-major leaf walk: coords accumulates the constant coordinate
//prefix; at leaf depth the value emits into the claim's value slot
//(struct elements deep-copy first, mirroring the rank-1 entry path)
//and the coordinate constants land in claim coordBase[0..rank-1].
void VmBackend::EmitNDInitListLeaves(SnInitListExpr &node,
    SnArrayTypeToken &token, std::vector<int32_t> &coords,
    uint16_t coordBase, uint16_t valueSlot, BytecodeEmitter &emitter,
    uint16_t resultOffset) {
    const uint8_t rank = token.Rank();
    SnField *pElemField = token.ElemTypeOf();
    for (size_t i = 0; i < node.Entries().size(); ++i) {
        auto &entry = node.Entries()[i];
        if (!entry.pValue)
            continue;
        coords.push_back(static_cast<int32_t>(i));
        if (SnInitListExpr::IsBracketForm(entry.pValue)) {
            EmitNDInitListLeaves(
                *static_cast<SnInitListExpr*>(entry.pValue), token,
                coords, coordBase, valueSlot, emitter, resultOffset);
        } else {
            EmitExpression(*entry.pValue, emitter, valueSlot);
            if (RuntimeTypeKind(pElemField) == RTK_Struct
                && pElemField && pElemField->Kind() == NK_StructDecl) {
                EmitStructDeepCopy(valueSlot, valueSlot,
                    static_cast<SnStructDecl&>(*pElemField), emitter);
            }
            for (uint8_t d = 0; d < rank; ++d) {
                emitter.Emit(OpCode::OP_ConstInt32);
                emitter.EmitInt32(coords[d]);
                emitter.Emit(OpCode::OP_Assign);
                emitter.EmitUint16(static_cast<uint16_t>(
                    coordBase + d * kFrameSlotBytes));
            }
            emitter.Emit(OpCode::OP_StoreElementN);
            emitter.EmitUint16(resultOffset);
            emitter.EmitUint16(coordBase);
            emitter.EmitUint16(valueSlot);
            emitter.EmitUint16(rank);
        }
        coords.pop_back();
    }
}

//NK_InitListExpr arm of ExprPeakDepth.
//Phase 9c follow-up + Phase 10 audit round-8: mirror the codegen's
//claim pattern.
//  - Dict form: per-entry EvalAreaClaim(3) [this, key, value]
//  - List form: per-entry EvalAreaClaim(2) [this, value] (Phase 10
//    audit C2 — was callParamBase staging, clobbered by nested calls)
//  - Array/Struct/Class forms: EvalAreaClaim(1) stages each entry
//    value (Phase 10 audit round-8 — was PickTempSlot temp staging,
//    clobbered by struct-argument deep-copy scratch in EmitBinding)
uint16_t VmBackend::InitListExprPeakDepth(SnExpression& expr,
    const std::unordered_set<SnFunction*>& visited) {
    auto& init = static_cast<SnInitListExpr&>(expr);
    SnField* pTarget = init.EvalDataType();
    uint16_t claimSize = 1;
    if (pTarget && pTarget->Kind() == NK_ClassDecl) {
        auto* pClassDecl = static_cast<SnClassDecl*>(pTarget);
        const std::string& baseName = pClassDecl->BaseName();
        if (baseName == kBuiltinDictTypeName) claimSize = 3;
        else if (baseName == kBuiltinListTypeName) claimSize = 2;
    }
    //Stage-2 ND: a rank>=2 token target lowers as one flat leaf walk —
    //the dims claim (rank slots) releases before the leaf loop's value
    //claim, so the band peak is (rank + 1 + deepest leaf). Rows are
    //structural (never emitted); only the leaves' depths count.
    if (pTarget && pTarget->Kind() == NK_ArrayTypeToken
        && static_cast<SnArrayTypeToken*>(pTarget)->Rank() >= 2) {
        const uint8_t rank =
            static_cast<SnArrayTypeToken*>(pTarget)->Rank();
        if (NDInitListHasExpressionRow(init,
                static_cast<uint8_t>(rank - 1)))
            return NDInitListDynamicPeakDepth(init, visited);
        //The leaf claim is [coords | value] = rank + 1 slots; nested
        //emissions inside a leaf value climb above it.
        uint16_t claim = static_cast<uint16_t>(rank + 1);
        uint16_t leafMax = NDLeafPeakDepth(init, visited);
        claim = static_cast<uint16_t>(claim + leafMax);
        return claim;
    }
    uint16_t maxChild = 0;
    for (auto& entry : init.Entries()) {
        //0.10.10: the Dict key stages into the claim's key slot, so its
        //nested depth rides the same claimSize — count it like the value.
        if (entry.pKey) {
            uint16_t cd = ExprPeakDepth(*entry.pKey, visited);
            if (cd > maxChild) maxChild = cd;
        }
        if (entry.pValue) {
            uint16_t cd = ExprPeakDepth(*entry.pValue, visited);
            if (cd > maxChild) maxChild = cd;
        }
    }
    return claimSize + maxChild;
}

//Stage-3 dynamic arm of the ND depth: the row-handle claim (one slot
//per entry) hosts every entry's full emission depth.
uint16_t VmBackend::NDInitListDynamicPeakDepth(SnInitListExpr& init,
    const std::unordered_set<SnFunction*>& visited) {
    uint16_t rowMax = 0;
    for (auto& entry : init.Entries()) {
        if (!entry.pValue) continue;
        uint16_t cd = ExprPeakDepth(*entry.pValue, visited);
        if (cd > rowMax) rowMax = cd;
    }
    return static_cast<uint16_t>(init.Entries().size() + rowMax);
}

//Deepest leaf-expression claim of an ND literal: rows are structural
//and emit nothing, so the walk descends through them without charging
//a row claim and takes the max ExprPeakDepth over the leaves.
uint16_t VmBackend::NDLeafPeakDepth(SnInitListExpr& init,
    const std::unordered_set<SnFunction*>& visited) {
    uint16_t deepest = 0;
    for (auto& entry : init.Entries()) {
        if (!entry.pValue)
            continue;
        uint16_t cd;
        if (SnInitListExpr::IsBracketForm(entry.pValue)) {
            cd = NDLeafPeakDepth(
                static_cast<SnInitListExpr&>(*entry.pValue), visited);
        } else {
            cd = ExprPeakDepth(*entry.pValue, visited);
        }
        if (cd > deepest) deepest = cd;
    }
    return deepest;
}

} //namespace nlang
