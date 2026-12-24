/*---
    tensor_matrix.cpp — concat and matmul of the `tensor` native
    module. P1 T1.2c migration: the dispatcher keeps operand
    materialization (non-contiguous HOST views copy to dense records
    first — the kernels keep flat addressing; device-resident
    operands pass through strided per R8), shape gates and output
    minting; the run routes per call by the primary operand's
    residency (OpsForResidency — the matmul/concat slots live on both
    tables; concat's byte-level copy is kind-independent).
    transpose/flatten/reshape live in tensor_views.cpp since v0.12.7
    Task 12.
---*/
#include "TensorKernels.h"

#include "TensorOps.h"
#include "backend_registry.h"

#include <cstdint>
#include <string>

using nlang::native::ArgArray;
using nlang::native::ArgInt;
using nlang::native::NewArrayShaped;
using nlang::native::Raise;
using nlang::native::ReturnInt;

namespace tensor {

namespace {

//An operand view for the flat-addressing kernels (matmul/concat):
//materialized to a dense owning record when its strides are not
//row-major dense — EXCEPT a device-resident view under the CUDA plugin,
//which passes through strided: the cuda matmul/concat slots fold each
//load through the recorded strides (per-load fold), so no D2D copy.
//Host-resident striding still materializes on host (the CPU matmul/
//concat slots keep flat dense addressing), and mirror device-resident
//striding still materializes D2D (the cpu table serves it). Returns the
//handle actually backing the computation — the original when it passes
//through. The minted handle stays rooted per the newArray contract
//until this native returns.
//A view of the operand, materialized to a dense owning record when its
//strides are not row-major dense (the copy path needs flat addressing).
//Returns the handle actually backing the computation — the original
//when it was already contiguous. The created handle stays rooted per the
//newArray contract until this native returns.
int32_t ContiguousOperand(NativeHost* host, const uint8_t* args, int slot,
                          NativeArrayView* view) {
    ArgArray(host, args, slot, view);
    //R8 (design 2026-11-16): device-resident operands pass through even
    //when strided — the cuda table (OpsForResidency's device arm is the
    //plugin table exactly when g_backend.ops != nullptr; under mirror it
    //is the cpu table, which still needs the dense materialization)
    //serves the strided-aware slot.
    if (view->reserved[0] == 1 && ActiveDeviceBackend().ops != nullptr)
        return ArgInt(args, slot);
    return MaterializeByResidency(host, ArgInt(args, slot), view);
}

//Concat body: equal ranks, every dim equal except the axis dim (which
//sums); an out-of-range axis raises the bounds family.
void ConcatKernel(NativeHost* host, uint8_t* ret, const uint8_t* args) {
    NativeArrayView a;
    NativeArrayView b;
    ContiguousOperand(host, args, 0, &a);
    ContiguousOperand(host, args, 1, &b);
    if (a.elemKind != b.elemKind)
        Raise(host, NEXC_Base, "tensor.kernel.concat: element type mismatch");
    {
        const NativeArrayView operands[] = {a, b};
        AssertSameDevice(host, operands, 2);
    }
    if (a.rank != b.rank) {
        Raise(host, NEXC_Base, "tensor.kernel.concat: rank mismatch (" + ShapeText(a)
                                   + " vs " + ShapeText(b) + ")");
    }
    const int32_t axis = ArgInt(args, 2);
    if (axis < 0 || axis >= a.rank)
        Raise(host, NEXC_OutOfBounds,
              "tensor.kernel.concat: axis out of range");
    int32_t outDims[nlang::kMaxArrayRank];
    for (int32_t d = 0; d < a.rank; ++d) {
        if (d == axis)
            continue;
        if (a.dims[d] != b.dims[d]) {
            Raise(host, NEXC_Base,
                  std::string("tensor.kernel.concat: shape mismatch (")
                      + ShapeText(a) + " vs " + ShapeText(b) + ")");
        }
        outDims[d] = a.dims[d];
    }
    outDims[axis] = a.dims[axis] + b.dims[axis];
    const int32_t handle = MintOutputLike(host, a.elemKind, a.rank, outDims, a);
    NativeArrayView out;
    host->getArrayView(host, handle, &out);
    const TensorOps& ops = OpsForResidency(host, a);
    switch (a.elemKind) {
        case NEK_Int32:
            ops.concatI32(host, a, b, axis, out); break;
        case NEK_Int64:
            ops.concatI64(host, a, b, axis, out); break;
        case NEK_Float32:
            ops.concatF32(host, a, b, axis, out); break;
        case NEK_Float64:
            ops.concatF64(host, a, b, axis, out); break;
        default:
            Raise(host, NEXC_Base, "tensor.kernel.concat: unknown element kind");
    }
    ReturnInt(ret, handle);
}

//Rank-2 window of an operand at a batch-flat offset (element units,
//the same unit as offset and strides): the window re-reads the
//trailing two axes with the operand's own dims and strides into the
//same payload. Built from scratch, never copied: strides must point
//at the window's own stridesInline (a copied NativeArrayView keeps
//the source's strides pointer — the v0.14.6 sort defect class), so
//the caller owns the storage and the helper only fills it.
void Rank2Window(NativeArrayView* w, const NativeArrayView& src,
                 int64_t batchOffset) {
    w->rank = 2;
    w->dims = src.dims + (src.rank - 2);
    w->stridesInline[0] = src.strides[src.rank - 2];
    w->stridesInline[1] = src.strides[src.rank - 1];
    w->strides = w->stridesInline;
    w->elemCount = static_cast<int64_t>(w->dims[0]) * w->dims[1];
    w->elemKind = src.elemKind;
    w->elemCellBytes = src.elemCellBytes;
    w->reserved[0] = src.reserved[0];
    w->reserved[1] = src.reserved[1];
    //The batch offset folds into `data` and the window reports offset
    //0: the CPU matmul slot reads its dense destination through CellsOf
    //(offset-ignoring — owned arrays sat at 0 before v0.14.23) while it
    //reads operands through FlatCellsOf (offset-folding), and CUDA's
    //ToLaunch computes data + offset * cell — folding here answers all
    //three spellings with one pointer, the same base-pointer fold the
    //dense matmul branch already performs.
    w->offset = 0;
    w->data = static_cast<uint8_t*>(src.data)
        + (src.offset + batchOffset) * src.elemCellBytes;
}

//The shape-mismatch raise shared by the inner-dim gate and the batch
//pairing: the message carries both offending shapes (v0.14.23), so the
//user never has to re-derive which side moved.
void RaiseMatMulShapeMismatch(NativeHost* host, NativeArrayView& a,
                              NativeArrayView& b) {
    Raise(host, NEXC_Base, std::string("tensor.kernel.matmul: shape mismatch (")
          + ShapeText(a) + " vs " + ShapeText(b) + ")");
}

//MatMul entry gates, in order: rank >= 2 (rank-1 pairs reduce with dot),
//equal element kinds, same device, and the inner-dimension contract —
//the shared k must match exactly and never broadcasts (unlike the
//elementwise family). The language-side overloads keep the kinds equal;
//the kind gate guards the ABI surface (a mismatched pair would read b's
//cells through a's carrier and return garbage). Same element-mismatch
//message shape as the elementwise family.
void MatMulGates(NativeHost* host, NativeArrayView& a,
                 NativeArrayView& b) {
    if (a.rank < 2 || b.rank < 2)
        Raise(host, NEXC_Base,
              "tensor.kernel.matmul: rank-1 operands reduce with dot, "
              "not a matmul arm");
    if (a.elemKind != b.elemKind)
        Raise(host, NEXC_Base, "tensor.kernel.matmul: element type mismatch");
    {
        const NativeArrayView operands[] = {a, b};
        AssertSameDevice(host, operands, 2);
    }
    if (a.dims[a.rank - 1] != b.dims[b.rank - 2])
        RaiseMatMulShapeMismatch(host, a, b);
}

//Batch-group broadcast: right-aligned, missing axes read as 1, an
//aligned pair must be equal or one of them 1; a size-1 side stretches
//to the other side's dim (NOT max — an empty batch stack stays empty
//against a shared rank-2 weight: 0 stretched over 1 is 0, there is
//nothing to repeat). BroadcastShapes is not reused here — it aligns
//full-rank views, takes the max (which mis-rounds the (0,1) corner)
//and raises the "tensor:" prefix of the elementwise family; same
//pairing rule, matmul prefix, batch group only. Emits the leading dims
//and the full output shape (lead group + the matrix plane) and returns
//the leading rank.
int32_t MatMulLeadDims(NativeHost* host, NativeArrayView& a,
                       NativeArrayView& b, int32_t* leadDims,
                       int32_t* outDims) {
    const int32_t la = a.rank - 2;
    const int32_t lb = b.rank - 2;
    const int32_t lr = la > lb ? la : lb;
    for (int32_t d = 0; d < lr; ++d) {
        const int32_t ax = d - (lr - la);
        const int32_t bx = d - (lr - lb);
        const int32_t ad = ax < 0 ? 1 : a.dims[ax];
        const int32_t bd = bx < 0 ? 1 : b.dims[bx];
        if (ad != bd && ad != 1 && bd != 1)
            RaiseMatMulShapeMismatch(host, a, b);
        leadDims[d] = ad == 1 ? bd : ad;
    }
    for (int32_t d = 0; d < lr; ++d)
        outDims[d] = leadDims[d];
    outDims[lr] = a.dims[a.rank - 2];
    outDims[lr + 1] = b.dims[b.rank - 1];
    return lr;
}

//Odometer strides for both batch groups: the leading axes alone go
//through BroadcastStrides, so the matrix axes can never be mistaken for
//leading axes. A rank-2 operand's empty batch group degrades the walk
//to a single tick whose windows are the operands themselves.
void MatMulLeadStrides(NativeArrayView& a, NativeArrayView& b,
                       int32_t* sa, int32_t* sb) {
    const int32_t la = a.rank - 2;
    const int32_t lb = b.rank - 2;
    const int32_t lr = la > lb ? la : lb;
    NativeArrayView leadA;
    leadA.rank = la;
    leadA.dims = a.dims;
    for (int32_t d = 0; d < la; ++d)
        leadA.stridesInline[d] = a.strides[d];
    leadA.strides = leadA.stridesInline;
    BroadcastStrides(leadA, lr, sa);
    NativeArrayView leadB;
    leadB.rank = lb;
    leadB.dims = b.dims;
    for (int32_t d = 0; d < lb; ++d)
        leadB.stridesInline[d] = b.strides[d];
    leadB.strides = leadB.stridesInline;
    BroadcastStrides(leadB, lr, sb);
}

//One batch tick through the existing rank-2 kernel slots: CPU tier/ISA
//dispatch (behind the CPU backend's KernelOps) and the CUDA strided
//launch, zero new kernels. int/long wrap around per the language-wide
//arithmetic rule, float/double follow IEEE.
template <typename T>
void MatMulPlane(const TensorOps& ops, NativeHost* host,
                 NativeArrayView& wa, NativeArrayView& wb,
                 NativeArrayView& wo) {
    if constexpr (std::is_same_v<T, float>) {
        ops.matmulF32(host, wa, wb, wo);
    } else if constexpr (std::is_same_v<T, double>) {
        ops.matmulF64(host, wa, wb, wo);
    } else if constexpr (std::is_same_v<T, int32_t>) {
        ops.matmulI32(host, wa, wb, wo);
    } else {
        ops.matmulI64(host, wa, wb, wo);
    }
}

//MatMul body (v0.14.23): gates, then the odometer over the broadcast
//batch group — every tick cuts rank-2 windows out of both operands and
//the dense output (BroadcastStrides/BroadcastAdvance above) and reuses
//the rank-2 kernel slots. The last two axes carry the matrix, the
//leading batch group broadcasts right-aligned; the output is dense, so
//batch tick t starts at element t * aRows * bCols. Operands arrive
//dense (ContiguousOperand in the entry). A zero batch dim runs the
//odometer zero times, a zero inner dim k is the empty product and the
//dense mint's zero fill makes it the all-zero plane.
template <typename T>
void MatMulTyped(NativeHost* host, uint8_t* ret, NativeArrayView& a,
                 NativeArrayView& b) {
    MatMulGates(host, a, b);
    const int32_t aRows = a.dims[a.rank - 2];
    const int32_t bCols = b.dims[b.rank - 1];
    int32_t leadDims[nlang::kMaxArrayRank];
    int32_t outDims[nlang::kMaxArrayRank];
    const int32_t lr = MatMulLeadDims(host, a, b, leadDims, outDims);
    //2 + max(ra-2, rb-2) <= max(ra, rb) <= rank cap: no extra guard.
    const int32_t handle = MintOutputLike(host, a.elemKind, lr + 2,
                                          outDims, a);
    NativeArrayView out;
    host->getArrayView(host, handle, &out);
    const TensorOps& ops = OpsForResidency(host, a);
    int32_t sa[nlang::kMaxArrayRank];
    int32_t sb[nlang::kMaxArrayRank];
    MatMulLeadStrides(a, b, sa, sb);
    int64_t idx[nlang::kMaxArrayRank] = {0};
    int64_t addA = 0;
    int64_t addB = 0;
    int64_t batchTicks = 1;
    for (int32_t d = 0; d < lr; ++d)
        batchTicks *= leadDims[d];
    const int64_t plane = static_cast<int64_t>(aRows) * bCols;
    for (int64_t tick = 0; tick < batchTicks; ++tick) {
        if (tick != 0)
            BroadcastAdvance(sa, sb, leadDims, lr, idx, &addA, &addB);
        NativeArrayView wa;
        NativeArrayView wb;
        NativeArrayView wo;
        Rank2Window(&wa, a, addA);
        Rank2Window(&wb, b, addB);
        Rank2Window(&wo, out, tick * plane);
        MatMulPlane<T>(ops, host, wa, wb, wo);
    }
    ReturnInt(ret, handle);
}

} // namespace

void TensorConcat(NativeHost* host, uint8_t* ret, const uint8_t* args,
                  int argc) {
    (void)argc;
    ConcatKernel(host, ret, args);
}

void TensorMatmul(NativeHost* host, uint8_t* ret, const uint8_t* args,
                  int argc) {
    (void)argc;
    //Kind dispatch off the first operand; a null handle raised in
    //ArgArray already. Non-contiguous operands (views) materialize —
    //the kernel keeps its flat addressing.
    NativeArrayView a;
    NativeArrayView b;
    ContiguousOperand(host, args, 0, &a);
    ContiguousOperand(host, args, 1, &b);
    switch (a.elemKind) {
        case NEK_Int32:
            MatMulTyped<int32_t>(host, ret, a, b); break;
        case NEK_Int64:
            MatMulTyped<int64_t>(host, ret, a, b); break;
        case NEK_Float32:
            MatMulTyped<float>(host, ret, a, b); break;
        case NEK_Float64:
            MatMulTyped<double>(host, ret, a, b); break;
        default:
            Raise(host, NEXC_Base, "tensor.kernel.matmul: unknown element kind");
    }
}

} // namespace tensor
