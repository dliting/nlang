/*---
    tensor_gather.cpp — v0.13.7 phase 2: the index/expression surface
    that removes the last per-element loops from user code.

    P1 T1.2d migration: the dispatcher keeps argument reads, validations
    (axis range, the gather-axis empty guard, index kind/rank, the
    index-count agreement, the argmax rank-1 raise), the rank-1 out
    shape and output minting; the run routes per call by residency (OpsForResidency)
    (gather/argmaxI32/eq/oneHot). uniform stays in tensor_random.cpp —
    its snapshot signature is a P2 artifact (plan M1).
---*/
#include "TensorKernels.h"

#include "TensorOps.h"
#include "backend_registry.h"

#include <cstdint>
#include <string>
#include <vector>

using nlang::native::ArgArray;
using nlang::native::ArgDouble;
using nlang::native::ArgFloat;
using nlang::native::ArgInt;
using nlang::native::ArgLong;
using nlang::native::NewArrayShaped;
using nlang::native::Raise;
using nlang::native::ReturnInt;

namespace tensor {

namespace {

int32_t ElemKindOfArg(NativeHost* host, const uint8_t* args, int slot)
{
    NativeArrayView v;
    v.elemKind = 0xEE;
    host->getArrayView(host, ArgInt(args, slot), &v);
    return v.elemKind;
}

//The index-array gate (lifted from ReadIndexArray's checks — the run
//reads the indices through the slot): rank-1 int32 or raise.
void ValidateIndexArray(NativeHost* host, const NativeArrayView& v,
                        const char* who)
{
    if (v.elemKind != NEK_Int32 || v.rank != 1)
        Raise(host, NEXC_Base, std::string(who)
            + ": expects a rank-1 int index array");
}

//The out shape for a rank-N gather: dims minus the axis, gated on the
//index-count agreement (one index per non-axis position).
int32_t GatherOutShape(NativeHost* host, const NativeArrayView& va,
                       int32_t axis, int64_t indexCount,
                       int32_t* outDims)
{
    const int32_t along = va.dims[axis];
    const int64_t nonAxisCount = va.elemCount / along;
    if (indexCount != nonAxisCount)
        Raise(host, NEXC_Base, "tensor.kernel.gather: index count "
              + std::to_string(indexCount) + " does not match the "
              + std::to_string(nonAxisCount) + " non-axis positions");
    AxisRemovedDims(va, axis, outDims);
    return va.rank - 1;
}

} //namespace

//The source-side validation both entries share: named axis rejection
//plus the empty-axis raise, returning the axis extent. It runs BEFORE
//the indices operand is read — the ordering the pre-split single kernel
//had, which the entries must keep: an invalid axis with a simultaneously
//null indices handle raises the axis diagnostic, not the handle one.
//The empty guard keys on the GATHER AXIS being the zero dim — the
//position family's shape, distinct from the per-line families'
//zero-size-source convention (RejectZeroSizeSource): a zero-size
//source with a nonzero axis gathers empty (take-per-position), but
//a zero axis dim makes the non-axis count below divide by zero.
static int32_t CheckGatherAxis(NativeHost* host, NativeArrayView &va,
                               int32_t axis)
{
    RejectAxisOutOfRange(host, "tensor.kernel.gather", va, axis);
    const int32_t along = va.dims[axis];
    if (along == 0)
        Raise(host, NEXC_Base, "tensor.kernel.gather: empty array");
    return along;
}

//The shared gather body: validate the indices, mint, route. Rank-1
//sources degenerate to plain fancy indexing (out[i] = a[indices[i]],
//out length = indices length) — the dispatcher spells the out shape,
//the slot picks the walk by the source rank. gather spells the axis in
//the arguments; gather1d (the `a[indices]` read sugar's target) forces
//axis 0 behind its own rank gate. Precondition: CheckGatherAxis ran
//for this axis (its diagnostics fire before the indices operand is
//read, fixing the diagnostic precedence). The diagnostics name the
//gather family throughout — the sugar surfaces show the lowering
//target's wording, as the v0.14.2 write sugar already did with
//"tensor.index.scatter".
template <typename T>
void GatherBody(NativeHost* host, uint8_t* ret, NativeArrayView &va,
                int32_t axis, int32_t along, NativeArrayView vIdx)
{
    ValidateIndexArray(host, vIdx, "tensor.kernel.gather");
    {
        const NativeArrayView operands[] = {va, vIdx};
        AssertSameDevice(host, operands, 2);
    }
    //Metadata staging (plan C4): the index count determines the out
    //shape and the slot reads the values — stage a device-resident
    //indices view to host first (memcpy under mirror, D2H under cuda).
    std::vector<uint8_t> idxStage;
    vIdx = StageOperandToHost(host, vIdx, &idxStage);
    //The bounds check rides the staged indices (both bounds, no wrap —
    //the CPU walk's wording verbatim); with the indices host-side
    //anyway this makes the device kernel a pure copy.
    {
        const int32_t* cells =
            static_cast<const int32_t*>(vIdx.data);
        for (int64_t i = 0; i < vIdx.elemCount; ++i) {
            const int32_t index = cells[vIdx.offset + i];
            if (index < 0 || index >= along)
                Raise(host, NEXC_OutOfBounds,
                    "tensor.kernel.gather: index " + std::to_string(index)
                    + " out of bounds for axis " + std::to_string(axis)
                    + " with size " + std::to_string(along));
        }
    }
    int32_t outDims[nlang::kMaxArrayRank];
    int32_t outRank = va.rank - 1;
    if (va.rank == 1)
    {
        outRank = 1;
        outDims[0] = static_cast<int32_t>(vIdx.elemCount);
    }
    else
    {
        outRank = GatherOutShape(host, va, axis, vIdx.elemCount, outDims);
    }
    //v0.14.3 (D1): the device-resident source routes to the device
    //take-per-position kernel directly (the R5 host-walk staging was
    //the kernel's placeholder — superseded); the indices ride the
    //host-staged view and H2D inside the launcher.
    const int32_t handle =
        MintOutputLike(host, va.elemKind, outRank, outDims, va);
    NativeArrayView out;
    host->getArrayView(host, handle, &out);
    const TensorOps& ops = OpsForResidency(host, va);
    if constexpr (std::is_same_v<T, float>) {
        ops.gatherF32(host, va, axis, vIdx, out);
    } else if constexpr (std::is_same_v<T, int32_t>) {
        ops.gatherI32(host, va, axis, vIdx, out);
    } else if constexpr (std::is_same_v<T, double>) {
        ops.gatherF64(host, va, axis, vIdx, out);
    } else {
        ops.gatherI64(host, va, axis, vIdx, out);
    }
    ReturnInt(ret, handle);
}

//gather(a, axis, indices): the kind-dispatched entry parses the three
//arguments and rides the shared body.
template <typename T>
void GatherKernel(NativeHost* host, uint8_t* ret, const uint8_t* args)
{
    NativeArrayView va;
    ArgArray(host, args, 0, &va);
    const int32_t axis = ArgInt(args, 1);
    const int32_t along = CheckGatherAxis(host, va, axis);
    NativeArrayView vIdx;
    ArgArray(host, args, 2, &vIdx);
    GatherBody<T>(host, ret, va, axis, along, vIdx);
}

//gather1d(a, indices): the rank-1 positional selection — arg order
//(a, indices) with axis 0 implicit, the shape of the v0.14.2
//`a[indices] = values` write lowering. The rank gate names gather1d
//(this entry's own surface), then the shared axis/empty check runs
//before the indices operand is read (the gather family's diagnostic
//precedence); everything from the index checks on rides the shared
//gather body — including the host staging of device-resident operands
//(see GatherBody's slot-read and device-route notes).
template <typename T>
void Gather1DKernel(NativeHost* host, uint8_t* ret, const uint8_t* args)
{
    NativeArrayView va;
    ArgArray(host, args, 0, &va);
    if (va.rank != 1)
        Raise(host, NEXC_Base,
            "tensor.index.gather1d: expected a rank-1 array "
            "(use tensor.kernel.gather for axis selection)");
    const int32_t along = CheckGatherAxis(host, va, 0);
    NativeArrayView vIdx;
    ArgArray(host, args, 1, &vIdx);
    GatherBody<T>(host, ret, va, 0, along, vIdx);
}

//argmax/argmin(a, axis): int32 index array over the non-axis dims,
//first-max/min tie along the scan. The dispatcher keeps the axis/rank/
//empty validations and the mint.
template <typename T>
void ExtremeAxisIndicesKernel(NativeHost* host, uint8_t* ret,
                              const uint8_t* args, bool isMax)
{
    const char* who = isMax ? "tensor.kernel.argmax" : "tensor.kernel.argmin";
    NativeArrayView va;
    ArgArray(host, args, 0, &va);
    const int32_t axis = ArgInt(args, 1);
    RejectAxisOutOfRange(host, who, va, axis);
    //The axis arm needs rank >= 2 (the max/min family precedent): the
    //result drops the axis dim, and rank-1 would need a scalar return
    //the Array-typed surface cannot spell.
    if (va.rank == 1)
        Raise(host, NEXC_Base, std::string(who)
              + ": rank-1 arrays have no axis arm");
    RejectZeroSizeSource(host, who, va);

    const int32_t outRank = va.rank - 1;
    int32_t outDims[nlang::kMaxArrayRank];
    AxisRemovedDims(va, axis, outDims);
    const int32_t handle = MintOutputLike(host, NEK_Int32, outRank,
                                          outDims, va);
    NativeArrayView out;
    host->getArrayView(host, handle, &out);
    OpsForResidency(host, va).argmaxI32(host, isMax, va, axis,
                                               out);
    ReturnInt(ret, handle);
}

//eq(a, b): broadcast elementwise equality, int32 0/1 out. Same-kind
//pairs (the binary family rule); IEEE ==/!= for floats. The dispatcher
//keeps the kind gate, the broadcast shape and the mint.
template <typename T>
void EqKernel(NativeHost* host, uint8_t* ret, const uint8_t* args,
              CompareOp op)
{
    NativeArrayView va;
    NativeArrayView vb;
    ArgArray(host, args, 0, &va);
    ArgArray(host, args, 1, &vb);
    if (va.elemKind != vb.elemKind)
        Raise(host, NEXC_Base, "tensor.kernel.eq: element type mismatch");
    int32_t outDims[nlang::kMaxArrayRank];
    const int32_t outRank = BroadcastShapes(host, va, vb, outDims);
    const int32_t handle = MintOutputLike(host, NEK_Int32, outRank,
                                          outDims, va);
    NativeArrayView out;
    host->getArrayView(host, handle, &out);
    const TensorOps& ops = OpsForResidency(host, va);
    if constexpr (std::is_same_v<T, float>) {
        ops.compareF32(host, op, va, vb, out);
    } else if constexpr (std::is_same_v<T, double>) {
        ops.compareF64(host, op, va, vb, out);
    } else if constexpr (std::is_same_v<T, int32_t>) {
        ops.compareI32(host, op, va, vb, out);
    } else {
        ops.compareI64(host, op, va, vb, out);
    }
    ReturnInt(ret, handle);
}

//oneHot(labels, n): float[len, n], row i ones at labels[i]. The
//dispatcher keeps the rank/kind/class-count gates and the mint; the
//labels STAGE to host first under a device backend (the cuda kernel
//reads them from host memory), then the slot runs by the minted
//output's residency.
void OneHotKernel(NativeHost* host, uint8_t* ret, const uint8_t* args)
{
    NativeArrayView v;
    ArgArray(host, args, 0, &v);
    if (v.elemKind != NEK_Int32 || v.rank != 1)
        Raise(host, NEXC_Base,
              "tensor.kernel.oneHot: expects a rank-1 int label array");
    const int32_t n = ArgInt(args, 1);
    if (n <= 0)
        Raise(host, NEXC_Base, "tensor.kernel.oneHot: class count must be "
              "positive");
    std::vector<uint8_t> labelStage;
    v = StageOperandToHost(host, v, &labelStage);
    int32_t outDims[2] = {v.dims[0], n};
    const int32_t handle = MintArray(host, NEK_Float32, 2, outDims);
    NativeArrayView out;
    host->getArrayView(host, handle, &out);
    OpsForResidency(host, out).oneHotI32(host, v, n, out);
    ReturnInt(ret, handle);
}

} //namespace tensor

//Kind-dispatching entries (the registration surface).
namespace tensor {

void TensorGather(NativeHost* host, uint8_t* ret, const uint8_t* args,
                  int argc)
{
    (void)argc;
    switch (ElemKindOfArg(host, args, 0))
    {
        case NEK_Int32:
            GatherKernel<int32_t>(host, ret, args); break;
        case NEK_Int64:
            GatherKernel<int64_t>(host, ret, args); break;
        case NEK_Float32:
            GatherKernel<float>(host, ret, args); break;
        case NEK_Float64:
            GatherKernel<double>(host, ret, args); break;
        default:
            Raise(host, NEXC_Base,
                  "tensor.kernel.gather: unsupported element kind");
    }
}

void TensorGather1D(NativeHost* host, uint8_t* ret, const uint8_t* args,
                    int argc)
{
    (void)argc;
    switch (ElemKindOfArg(host, args, 0))
    {
        case NEK_Int32:
            Gather1DKernel<int32_t>(host, ret, args); break;
        case NEK_Int64:
            Gather1DKernel<int64_t>(host, ret, args); break;
        case NEK_Float32:
            Gather1DKernel<float>(host, ret, args); break;
        case NEK_Float64:
            Gather1DKernel<double>(host, ret, args); break;
        default:
            Raise(host, NEXC_Base,
                  "tensor.index.gather1d: unsupported element kind");
    }
}

void TensorArgMax(NativeHost* host, uint8_t* ret, const uint8_t* args,
                  int argc)
{
    (void)argc;
    switch (ElemKindOfArg(host, args, 0))
    {
        case NEK_Int32:
            ExtremeAxisIndicesKernel<int32_t>(host, ret, args, true);
            break;
        case NEK_Int64:
            ExtremeAxisIndicesKernel<int64_t>(host, ret, args, true);
            break;
        case NEK_Float32:
            ExtremeAxisIndicesKernel<float>(host, ret, args, true);
            break;
        case NEK_Float64:
            ExtremeAxisIndicesKernel<double>(host, ret, args, true);
            break;
        default:
            Raise(host, NEXC_Base,
                  "tensor.kernel.argmax: unsupported element kind");
    }
}

void TensorArgMin(NativeHost* host, uint8_t* ret, const uint8_t* args,
                  int argc)
{
    (void)argc;
    switch (ElemKindOfArg(host, args, 0))
    {
        case NEK_Int32:
            ExtremeAxisIndicesKernel<int32_t>(host, ret, args, false);
            break;
        case NEK_Int64:
            ExtremeAxisIndicesKernel<int64_t>(host, ret, args, false);
            break;
        case NEK_Float32:
            ExtremeAxisIndicesKernel<float>(host, ret, args, false);
            break;
        case NEK_Float64:
            ExtremeAxisIndicesKernel<double>(host, ret, args, false);
            break;
        default:
            Raise(host, NEXC_Base,
                  "tensor.kernel.argmin: unsupported element kind");
    }
}

void TensorCmp(NativeHost* host, uint8_t* ret, const uint8_t* args,
               int argc, CompareOp op);

void TensorEq(NativeHost* host, uint8_t* ret, const uint8_t* args,
              int argc)
{
    (void)argc;
    TensorCmp(host, ret, args, argc, CompareOp::Eq);
}

//The shared compare entry: one native, six ops (the op rides as the
//third int argument from the stdlib wrappers; tensor.eq passes Eq
//directly). The who prefix keeps each wrapper's diagnostics named.
void TensorCmp(NativeHost* host, uint8_t* ret, const uint8_t* args,
               int argc, CompareOp op)
{
    (void)argc;
    switch (ElemKindOfArg(host, args, 0))
    {
        case NEK_Int32:
            EqKernel<int32_t>(host, ret, args, op); break;
        case NEK_Int64:
            EqKernel<int64_t>(host, ret, args, op); break;
        case NEK_Float32:
            EqKernel<float>(host, ret, args, op); break;
        case NEK_Float64:
            EqKernel<double>(host, ret, args, op); break;
        default:
            Raise(host, NEXC_Base,
                  "tensor.compare: unsupported element kind");
    }
}

//The five op adapters behind the ne/gt/ge/lt/le native spellings (the
//op is prebound; the kind rides the argument views).
void TensorNe(NativeHost* host, uint8_t* ret, const uint8_t* args,
              int argc) { TensorCmp(host, ret, args, argc, CompareOp::Ne); }

//The scalar-arm adapters: (a, scalar) with the kind riding arg0's view
//(the scalar cell is read per the array's element kind — the float
//half-cell rule the uniform family pinned). The mask out mints with
//the array's shape.
template <typename T>
void CmpScalarKernel(NativeHost* host, uint8_t* ret, const uint8_t* args,
                     CompareOp op)
{
    NativeArrayView va;
    ArgArray(host, args, 0, &va);
    const int32_t handle = MintOutputLike(host, NEK_Int32, va.rank,
        va.dims, va);
    NativeArrayView out;
    host->getArrayView(host, handle, &out);
    const TensorOps& ops = OpsForResidency(host, va);
    if constexpr (std::is_same_v<T, float>) {
        ops.compareScalarF32(host, op, va, ArgFloat(args, 1), out);
    } else if constexpr (std::is_same_v<T, double>) {
        ops.compareScalarF64(host, op, va, ArgDouble(args, 1), out);
    } else if constexpr (std::is_same_v<T, int32_t>) {
        ops.compareScalarI32(host, op, va, ArgInt(args, 1), out);
    } else {
        ops.compareScalarI64(host, op, va, ArgLong(args, 1), out);
    }
    ReturnInt(ret, handle);
}

void TensorCmpScalar(NativeHost* host, uint8_t* ret, const uint8_t* args,
                     int argc, CompareOp op)
{
    (void)argc;
    switch (ElemKindOfArg(host, args, 0))
    {
        case NEK_Int32:
            CmpScalarKernel<int32_t>(host, ret, args, op); break;
        case NEK_Int64:
            CmpScalarKernel<int64_t>(host, ret, args, op); break;
        case NEK_Float32:
            CmpScalarKernel<float>(host, ret, args, op); break;
        case NEK_Float64:
            CmpScalarKernel<double>(host, ret, args, op); break;
        default:
            Raise(host, NEXC_Base,
                  "tensor.compare: unsupported element kind");
    }
}

void TensorEqScalar(NativeHost* host, uint8_t* ret, const uint8_t* args,
                    int argc)
{
    TensorCmpScalar(host, ret, args, argc, CompareOp::Eq);
}
void TensorNeScalar(NativeHost* host, uint8_t* ret, const uint8_t* args,
                    int argc)
{
    TensorCmpScalar(host, ret, args, argc, CompareOp::Ne);
}
void TensorGtScalar(NativeHost* host, uint8_t* ret, const uint8_t* args,
                    int argc)
{
    TensorCmpScalar(host, ret, args, argc, CompareOp::Gt);
}
void TensorGeScalar(NativeHost* host, uint8_t* ret, const uint8_t* args,
                    int argc)
{
    TensorCmpScalar(host, ret, args, argc, CompareOp::Ge);
}
void TensorLtScalar(NativeHost* host, uint8_t* ret, const uint8_t* args,
                    int argc)
{
    TensorCmpScalar(host, ret, args, argc, CompareOp::Lt);
}
void TensorLeScalar(NativeHost* host, uint8_t* ret, const uint8_t* args,
                    int argc)
{
    TensorCmpScalar(host, ret, args, argc, CompareOp::Le);
}
void TensorGt(NativeHost* host, uint8_t* ret, const uint8_t* args,
              int argc) { TensorCmp(host, ret, args, argc, CompareOp::Gt); }
void TensorGe(NativeHost* host, uint8_t* ret, const uint8_t* args,
              int argc) { TensorCmp(host, ret, args, argc, CompareOp::Ge); }
void TensorLt(NativeHost* host, uint8_t* ret, const uint8_t* args,
              int argc) { TensorCmp(host, ret, args, argc, CompareOp::Lt); }
void TensorLe(NativeHost* host, uint8_t* ret, const uint8_t* args,
              int argc) { TensorCmp(host, ret, args, argc, CompareOp::Le); }

void TensorOneHot(NativeHost* host, uint8_t* ret, const uint8_t* args,
                  int argc)
{
    (void)argc;
    OneHotKernel(host, ret, args);
}

} // namespace tensor
