/*---
    tensor_matrix.cpp — concat and matmul of the `tensor` native
    module. Both copy into fresh owning records, so a non-contiguous
    operand (a transpose view, a strided slice) materializes first and
    the kernels keep their dense row-major fast paths. transpose/
    flatten/reshape live in tensor_views.cpp since v0.12.7 Task 12.
---*/
#include "TensorKernels.h"

#include "TensorBackends.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>

using nlang::native::ArgArray;
using nlang::native::ArgInt;
using nlang::native::NewArrayShaped;
using nlang::native::Raise;
using nlang::native::ReturnInt;

namespace tensor {

namespace {

//A view of the operand, materialized to a dense owning record when its
//strides are not row-major dense (the copy path needs flat addressing).
//Returns the handle actually backing the computation — the original
//when it was already contiguous. The created handle stays rooted per the
//newArray contract until this native returns.
int32_t ContiguousOperand(NativeHost* host, const uint8_t* args, int slot,
                          NativeArrayView* view) {
    ArgArray(host, args, slot, view);
    if (IsContiguous(*view))
        return ArgInt(args, slot);
    const int32_t handle = Materialize(host, *view);
    view->elemKind = 0xEE;
    host->getArrayView(host, handle, view);
    return handle;
}

//The copy geometry around the concat axis: `outer` slices before it,
//`inner` contiguous cells after it per slice.
void AxisCopyGeometry(const NativeArrayView& a, int32_t axis,
                      int64_t* outer, int64_t* inner) {
    *outer = 1;
    for (int32_t d = 0; d < axis; ++d)
        *outer *= a.dims[d];
    *inner = 1;
    for (int32_t d = axis + 1; d < a.rank; ++d)
        *inner *= a.dims[d];
}

//The concat copy loop: row-major per (outer-slice, source) block — the
//cells after the axis are contiguous, so each block is one memcpy. The
//source bases fold the view offsets in (a contiguous view's element
//zero is at its offset, not at the owner's).
void CopyConcatBlocks(const NativeArrayView& out, const NativeArrayView& a,
                      const NativeArrayView& b, int32_t axis) {
    int64_t outer = 0;
    int64_t inner = 0;
    AxisCopyGeometry(a, axis, &outer, &inner);
    const int64_t cellBytes = a.elemCellBytes;
    const int64_t aAlong = a.dims[axis];
    const int64_t bAlong = b.dims[axis];
    const char* aCells = static_cast<const char*>(a.data)
        + static_cast<int64_t>(a.offset) * cellBytes;
    const char* bCells = static_cast<const char*>(b.data)
        + static_cast<int64_t>(b.offset) * cellBytes;
    char* outCells = static_cast<char*>(out.data);
    for (int64_t o = 0; o < outer; ++o) {
        char* dstA = outCells
            + o * (aAlong + bAlong) * inner * cellBytes;
        std::memcpy(dstA, aCells + o * aAlong * inner * cellBytes,
                    static_cast<size_t>(aAlong * inner) * cellBytes);
        std::memcpy(dstA + aAlong * inner * cellBytes,
                    bCells + o * bAlong * inner * cellBytes,
                    static_cast<size_t>(bAlong * inner) * cellBytes);
    }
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
    const int32_t handle = NewArrayShaped(host, a.elemKind, a.rank, outDims);
    NativeArrayView out;
    host->getArrayView(host, handle, &out);
    CopyConcatBlocks(out, a, b, axis);
    ReturnInt(ret, handle);
}

//MatMul body: shape gates, then the dense flat kernel from the active
//backend table (tier/ISA dispatch lives behind the table; int/long
//wrap around per the language-wide arithmetic rule, float/double
//follow IEEE). Operands arrive dense (ContiguousOperand in the entry).
template <typename T>
void MatMulTyped(NativeHost* host, uint8_t* ret, const NativeArrayView& a,
                 const NativeArrayView& b) {
    if (a.rank != 2 || b.rank != 2)
        Raise(host, NEXC_Base, "tensor.kernel.matmul: expects rank-2 operands");
    //The language-side overloads keep the kinds equal; the gate guards
    //the ABI surface (a mismatched pair would read b's cells through
    //a's carrier and return garbage). Same message shape as the
    //elementwise family.
    if (a.elemKind != b.elemKind)
        Raise(host, NEXC_Base, "tensor.kernel.matmul: element type mismatch");
    const int32_t aRows = a.dims[0];
    const int32_t aCols = a.dims[1];
    const int32_t bRows = b.dims[0];
    const int32_t bCols = b.dims[1];
    if (aCols != bRows) {
        Raise(host, NEXC_Base,
              std::string("tensor.kernel.matmul: shape mismatch (")
                  + ShapeText(a) + " vs " + ShapeText(b) + ")");
    }
    const int32_t outDims[2] = {aRows, bCols};
    const int32_t handle = NewArrayShaped(host, a.elemKind, 2, outDims);
    NativeArrayView out;
    host->getArrayView(host, handle, &out);
    //Flat bases: a contiguous view's element zero is at its offset, not
    //at the owner's (FlatCellsOf folds it; out is freshly created).
    const T* aCells = FlatCellsOf<T>(a);
    const T* bCells = FlatCellsOf<T>(b);
    T* outCells = CellsOf<T>(out);
    const KernelOps& ops = ActiveKernelOps();
    if constexpr (std::is_same_v<T, float>) {
        ops.matmulF32(aRows, aCols, bCols, aCells, bCells, outCells);
    } else if constexpr (std::is_same_v<T, double>) {
        ops.matmulF64(aRows, aCols, bCols, aCells, bCells, outCells);
    } else if constexpr (std::is_same_v<T, int32_t>) {
        ops.matmulI32(aRows, aCols, bCols, aCells, bCells, outCells);
    } else {
        ops.matmulI64(aRows, aCols, bCols, aCells, bCells, outCells);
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
