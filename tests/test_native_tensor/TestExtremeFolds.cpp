/*---
    TestExtremeFolds.cpp — one NaN law across every extreme fold.

    The fold seeds with the first scanned cell and only a strictly
    greater/less cell replaces it, so a leading NaN poisons the result
    while a later NaN never challenges — the package's ordered-
    comparison law (NaN loses every comparison, as in the comparison
    and clamp families; not numpy's propagate-NaN rule). The law is
    documented for the flat extreme carriers (Elementwise.h: the NaN/
    tie rule is identical to the general walk) and pinned end-to-end
    by the corpus stdlib_tensor_axis_nan; this suite pins it at unit
    level against a single scalar-walk reference for the flat
    carriers, both arms of the axis folds (the contiguous last-axis
    flat fast path and the odometer walk), the index folds, over dense
    and strided views. The ctest entries run the binary once per
    NLANG_TENSOR_TIER tier, so the vector-sweep, lane-fold and scalar-
    tail segments of every carrier land under the same pins.
---*/
#include "TestHarness.h"
#include "TestViewUtil.h"
#include "TensorBackends.h"
#include "TensorOps.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace test_native_tensor {

namespace {

//The ctest links only the CPU object library: host residency always
//resolves to the CPU table (the device table is never active here).
const tensor::TensorOps& Ops() {
    return tensor::CpuTensorOps();
}

//The law, spelled once: seed with the first cell, replace only on a
//strictly greater/less cell.
template <typename T>
T ScalarExtreme(const T* cells, int64_t count, bool isMax) {
    T best = cells[0];
    for (int64_t i = 1; i < count; ++i) {
        const T cur = cells[i];
        if (isMax ? cur > best : cur < best) {
            best = cur;
        }
    }
    return best;
}

//The index twin of the same walk: a tie keeps the earlier position and
//a NaN seed keeps its index forever (nothing is ever strictly beyond it).
template <typename T>
int32_t ScalarArgExtreme(const T* cells, int64_t count, bool isMax) {
    int32_t best = 0;
    T bestVal = cells[0];
    for (int64_t i = 1; i < count; ++i) {
        const T cur = cells[i];
        if (isMax ? cur > bestVal : cur < bestVal) {
            bestVal = cur;
            best = static_cast<int32_t>(i);
        }
    }
    return best;
}

//Exact compare with the one exception the law forces: two NaN results
//are the same fold outcome even though == denies it.
template <typename T>
bool ExtremeEqual(T got, T want) {
    return got == want
        || (std::isnan(static_cast<double>(got))
            && std::isnan(static_cast<double>(want)));
}

//Lengths crossing both vector widths' lane thresholds (f32 lanes 4/8,
//f64 lanes 2/4) so every case lands in the vector sweep, the lane fold
//or the scalar tail on at least one tier.
constexpr int64_t kFoldLens[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 15,
                                 16, 17, 24};

//Pin one flat carrier slot against the walk for the NaN placements the
//law distinguishes: none, the seed, the first sweep step, the lane-
//mixed middle and the last cell.
template <typename T>
void CheckFlatKind(bool isMax, void (*slot)(const T*, int64_t, T*)) {
    const T qNaN = std::numeric_limits<T>::quiet_NaN();
    for (const int64_t n : kFoldLens) {
        const int64_t positions[] = {-1, 0, 1, n / 2, n - 1};
        std::vector<T> cells(static_cast<size_t>(n));
        for (const int64_t pos : positions) {
            if (pos >= n) continue;   //len-1 row: 1 lands past the cells
            for (int64_t i = 0; i < n; ++i)
                cells[static_cast<size_t>(i)] = static_cast<T>(i + 1);
            if (pos >= 0) cells[static_cast<size_t>(pos)] = qNaN;
            T got = T(0);
            slot(cells.data(), n, &got);
            const T want = ScalarExtreme(cells.data(), n, isMax);
            NTT_CHECK(ExtremeEqual(got, want),
                std::string(isMax ? "max" : "min") + " len "
                + std::to_string(n) + " NaN@" + std::to_string(pos));
        }
    }
}

void CheckFlatCarriers() {
    NTT_TEST(ExtremeFolds_flat_carriers_match_scalar_walk);
    CheckFlatKind<float>(true, tensor::ActiveKernelOps().maxF32);
    CheckFlatKind<float>(false, tensor::ActiveKernelOps().minF32);
    CheckFlatKind<double>(true, tensor::ActiveKernelOps().maxF64);
    CheckFlatKind<double>(false, tensor::ActiveKernelOps().minF64);
    NTT_PASS();
}

//Fold one rank-2 view over one axis through the reduceAxis slot and
//compare every out cell against the walk over the view-addressed
//sequence (the fast path and the odometer both answer this reference).
template <typename T>
void CheckAxisFold(const char* what, std::vector<T>& owner,
                   const int32_t* strides, int32_t R, int32_t C,
                   int32_t axis, bool isMax) {
    const int32_t dims[2] = {R, C};
    NativeArrayView src = {};
    MakeView(src, owner.data(), dims, strides, 2, KindOf<T>(),
             static_cast<uint8_t>(sizeof(T)), 0,
             static_cast<int64_t>(R) * C);
    const int32_t along = axis == 1 ? C : R;
    const int32_t outCount = axis == 1 ? R : C;
    std::vector<T> outBuf(static_cast<size_t>(outCount), T(0));
    const int32_t outDims[1] = {outCount};
    const int32_t outStr[1] = {1};
    NativeArrayView dst = {};
    MakeView(dst, outBuf.data(), outDims, outStr, 1, KindOf<T>(),
             static_cast<uint8_t>(sizeof(T)), 0, outCount);
    const auto op = isMax ? tensor::ReduceAxisOp::Max
                          : tensor::ReduceAxisOp::Min;
    if constexpr (std::is_same_v<T, float>) {
        Ops().reduceAxisF32(nullptr, op, src, axis, dst);
    } else {
        Ops().reduceAxisF64(nullptr, op, src, axis, dst);
    }
    const auto dense = DenseEquivalent<T>(src);
    std::vector<T> seq(static_cast<size_t>(along));
    for (int32_t o = 0; o < outCount; ++o) {
        for (int32_t s = 0; s < along; ++s) {
            const int64_t flat = axis == 1
                ? static_cast<int64_t>(o) * C + s
                : static_cast<int64_t>(s) * C + o;
            seq[static_cast<size_t>(s)] = dense[static_cast<size_t>(flat)];
        }
        const T want = ScalarExtreme(seq.data(), along, isMax);
        NTT_CHECK(ExtremeEqual(outBuf[static_cast<size_t>(o)], want),
            std::string(what) + " axis " + std::to_string(axis)
            + " cell " + std::to_string(o));
    }
}

void CheckAxisFoldsMatchWalk() {
    NTT_TEST(ExtremeFolds_axis_folds_match_scalar_walk);
    const float qNaN = std::numeric_limits<float>::quiet_NaN();
    const double qNaNd = std::numeric_limits<double>::quiet_NaN();

    //dense (2,9), last axis: the contiguous flat fast path. Row 0 starts
    //with NaN (poisons), row 1 meets NaN mid-scan (never challenges).
    {
        const int32_t strides[2] = {9, 1};
        std::vector<float> owner(18);
        for (size_t i = 0; i < owner.size(); ++i)
            owner[i] = static_cast<float>(i % 9 + 1);
        owner[0] = qNaN;
        owner[9 + 5] = qNaN;
        CheckAxisFold<float>("maxF32", owner, strides, 2, 9, 1, true);
        CheckAxisFold<float>("minF32", owner, strides, 2, 9, 1, false);
    }
    //dense (9,2), first axis: the odometer walk. Column 0 starts with
    //NaN, column 1 meets it on the second row.
    {
        const int32_t strides[2] = {2, 1};
        std::vector<float> owner(18);
        for (size_t i = 0; i < owner.size(); ++i)
            owner[i] = static_cast<float>(i + 1);
        owner[0] = qNaN;
        owner[3] = qNaN;
        CheckAxisFold<float>("maxF32", owner, strides, 9, 2, 0, true);
        CheckAxisFold<float>("minF32", owner, strides, 9, 2, 0, false);
    }
    //transposed (5,4) (strides [1,5]): the inner axis is stride-1 but the
    //view is not contiguous, so the odometer serves it; both axes run.
    {
        const int32_t strides[2] = {1, 5};
        std::vector<float> owner(20);
        for (size_t i = 0; i < owner.size(); ++i)
            owner[i] = static_cast<float>(i + 1);
        owner[0] = qNaN;        //view coord (0, 0): the column seed
        owner[2 + 3 * 5] = qNaN; //view coord (2, 3): mid-sequence
        CheckAxisFold<float>("maxF32T", owner, strides, 5, 4, 1, true);
        CheckAxisFold<float>("minF32T", owner, strides, 5, 4, 1, false);
        CheckAxisFold<float>("maxF32Ta0", owner, strides, 5, 4, 0, true);
        CheckAxisFold<float>("minF32Ta0", owner, strides, 5, 4, 0, false);
    }
    //dense (2,5) doubles: an axis of 5 crosses both f64 vector widths.
    {
        const int32_t strides[2] = {5, 1};
        std::vector<double> owner(10);
        for (size_t i = 0; i < owner.size(); ++i)
            owner[i] = static_cast<double>(i % 5 + 1);
        owner[0] = qNaNd;
        owner[7] = qNaNd;
        CheckAxisFold<double>("maxF64", owner, strides, 2, 5, 1, true);
        CheckAxisFold<double>("minF64", owner, strides, 2, 5, 1, false);
    }
    NTT_PASS();
}

//Index fold: same views, same NaN placements, compared against the
//walk's index law (a NaN seed keeps index 0 forever).
template <typename T>
void CheckArgFold(const char* what, std::vector<T>& owner,
                  const int32_t* strides, int32_t R, int32_t C,
                  int32_t axis, bool isMax) {
    const int32_t dims[2] = {R, C};
    NativeArrayView src = {};
    MakeView(src, owner.data(), dims, strides, 2, KindOf<T>(),
             static_cast<uint8_t>(sizeof(T)), 0,
             static_cast<int64_t>(R) * C);
    const int32_t along = axis == 1 ? C : R;
    const int32_t outCount = axis == 1 ? R : C;
    std::vector<int32_t> outBuf(static_cast<size_t>(outCount), -1);
    const int32_t outDims[1] = {outCount};
    const int32_t outStr[1] = {1};
    NativeArrayView dst = {};
    MakeView(dst, outBuf.data(), outDims, outStr, 1, KindOf<int32_t>(),
             static_cast<uint8_t>(sizeof(int32_t)), 0, outCount);
    Ops().argmaxI32(nullptr, isMax, src, axis, dst);
    const auto dense = DenseEquivalent<T>(src);
    std::vector<T> seq(static_cast<size_t>(along));
    for (int32_t o = 0; o < outCount; ++o) {
        for (int32_t s = 0; s < along; ++s) {
            const int64_t flat = axis == 1
                ? static_cast<int64_t>(o) * C + s
                : static_cast<int64_t>(s) * C + o;
            seq[static_cast<size_t>(s)] = dense[static_cast<size_t>(flat)];
        }
        const int32_t want = ScalarArgExtreme(seq.data(), along, isMax);
        NTT_CHECK(outBuf[static_cast<size_t>(o)] == want,
            std::string(what) + " axis " + std::to_string(axis)
            + " cell " + std::to_string(o));
    }
}

void CheckArgFoldsMatchWalk() {
    NTT_TEST(ExtremeFolds_index_folds_match_scalar_walk);
    const float qNaN = std::numeric_limits<float>::quiet_NaN();

    {
        const int32_t strides[2] = {9, 1};
        std::vector<float> owner(18);
        for (size_t i = 0; i < owner.size(); ++i)
            owner[i] = static_cast<float>(i % 9 + 1);
        owner[0] = qNaN;
        owner[9 + 5] = qNaN;
        CheckArgFold<float>("argmaxF32", owner, strides, 2, 9, 1, true);
        CheckArgFold<float>("argminF32", owner, strides, 2, 9, 1, false);
    }
    {
        const int32_t strides[2] = {2, 1};
        std::vector<float> owner(18);
        for (size_t i = 0; i < owner.size(); ++i)
            owner[i] = static_cast<float>(i + 1);
        owner[0] = qNaN;
        owner[3] = qNaN;
        CheckArgFold<float>("argmaxF32", owner, strides, 9, 2, 0, true);
        CheckArgFold<float>("argminF32", owner, strides, 9, 2, 0, false);
    }
    {
        const int32_t strides[2] = {1, 5};
        std::vector<float> owner(20);
        for (size_t i = 0; i < owner.size(); ++i)
            owner[i] = static_cast<float>(i + 1);
        owner[0] = qNaN;
        owner[2 + 3 * 5] = qNaN;
        CheckArgFold<float>("argmaxF32T", owner, strides, 5, 4, 1, true);
        CheckArgFold<float>("argminF32T", owner, strides, 5, 4, 1, false);
    }
    NTT_PASS();
}

} // namespace

int RunExtremeFoldsTests() {
    CheckFlatCarriers();
    CheckAxisFoldsMatchWalk();
    CheckArgFoldsMatchWalk();
    std::cerr << "extremefolds suites: " << g_pass << " passed, "
              << g_fail << " failed\n";
    return g_fail;
}

} // namespace test_native_tensor
