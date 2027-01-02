/*---
    TestViewUtil.h — the shared view fixtures of the tensor suites:
    the spec-addressing dense-equivalent reader, the element-kind tag
    and the host-owner view builder established by TestReduceStrided,
    reused by the extreme-fold suite (same fixtures, same laws).
---*/
#pragma once

#include <nlang/vm/NativeHost.h>

#include <cstdint>
#include <vector>

namespace test_native_tensor {

//The spec-defined addressing (NativeArrayView doc): element (i0, i1, ...)
//lives at data + (offset + sum(i_k * strides[k])) * elemCellBytes. This
//reference decomposes each flat index into row-major coordinates and applies
//that formula directly — independent of any slot's odometer walk.
template <typename T>
std::vector<T> DenseEquivalent(const NativeArrayView& v) {
    const T* owner = static_cast<const T*>(v.data);
    std::vector<T> dense(static_cast<size_t>(v.elemCount));
    for (int64_t flat = 0; flat < v.elemCount; ++flat) {
        int64_t idx[64] = {0};
        int64_t rem = flat;
        for (int32_t d = v.rank - 1; d >= 0; --d) {
            idx[d] = rem % v.dims[d];
            rem /= v.dims[d];
        }
        int64_t addr = v.offset;
        for (int32_t d = 0; d < v.rank; ++d)
            addr += idx[d] * v.strides[d];
        dense[static_cast<size_t>(flat)] = owner[static_cast<size_t>(addr)];
    }
    return dense;
}

template <typename T>
uint8_t KindOf() {
    if constexpr (std::is_same_v<T, float>) return NEK_Float32;
    if constexpr (std::is_same_v<T, double>) return NEK_Float64;
    if constexpr (std::is_same_v<T, int32_t>) return NEK_Int32;
    return NEK_Int64;
}

//Build a NativeArrayView over a host owner buffer for one strided variant.
//The caller owns `owner` (sized ownerCells) and `dims`/`strides` (each
//sized rank). reserved[0] is host residency (0) — the ctest's table.
inline void MakeView(NativeArrayView& v, void* owner, const int32_t* dims,
                     const int32_t* strides, int32_t rank, uint8_t kind,
                     uint8_t cellBytes, int64_t offset, int64_t count) {
    v = NativeArrayView{};
    v.data = owner;
    v.dims = dims;
    v.strides = v.stridesInline;
    for (int32_t d = 0; d < rank; ++d)
        v.stridesInline[d] = strides[d];
    v.rank = rank;
    v.elemKind = kind;
    v.elemCellBytes = cellBytes;
    v.reserved[0] = 0; //host
    v.offset = offset;
    v.elemCount = count;
}

} // namespace test_native_tensor
