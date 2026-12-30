/*---
tensor_native.cpp — registration unit and the creation-kernel family of
the `tensor` package's native module (nlang_tensor.dll). P1 T1.2e
migration: the creation kernels keep their validation (arange's
step/count contracts, the dims gates) and minting; the fill/arange
runs route per call by residency (OpsForResidency). The elementwise binary family
lives in tensor_binary.cpp; every entry point is declared in
TensorKernels.h. See that header and include/nlang/vm/NativeHost.h
for the payload-view contract.

Depends only on the stable NativeHost ABI and the C++ standard library —
it does not link nlang_vm. All kernels register through the blocking
channel: array work is unbounded in element count, so the global lock
must be released for the duration (the staged-argument roots keep the
operands alive).
---*/
#include "TensorKernels.h"

#include "TensorOps.h"
#include "backend_registry.h"

#include <cmath>
#include <cstdint>
#include <vector>

using nlang::native::ArgArray;
using nlang::native::ArgDouble;
using nlang::native::ArgFloat;
using nlang::native::ArgInt;
using nlang::native::ArgLong;
using nlang::native::NewArray;
using nlang::native::NewArrayShaped;
using nlang::native::NewArrayView;
using nlang::native::Raise;
using nlang::native::ReturnInt;


namespace tensor {

namespace {

//Element-count guard for arange: an absurd range with a tiny step must
//fail by name, not by attempting to a multi-GB create.
constexpr int64_t kArangeMaxElems = 100 * 1000 * 1000;

//Forward declaration: FillKernel (the template below) calls FillThroughSlot
//with non-dependent arguments, so the declaration must be available at the
//point of definition (GCC's two-phase lookup; MSVC's single-phase lookup
//finds the later definition).
void FillThroughSlot(NativeHost* host, NativeArrayView& v, double fValue,
                     int64_t iValue);

//full family: create then fill with a constant (the fill rides the slot).
template <typename T>
void FillKernel(NativeHost* host, uint8_t* ret, const uint8_t* args,
                uint8_t kind, T value) {
    const int32_t n = ArgInt(args, 0);
    const int32_t handle = MintArray1(host, kind, n);
    NativeArrayView v;
    host->getArrayView(host, handle, &v);
    FillThroughSlot(host, v, static_cast<double>(value),
        static_cast<int64_t>(value));
    ReturnInt(ret, handle);
}

//The kind-typed fill dispatch shared by both creation twins (the slot
//carries int64/double values; the T narrowing is the kernel's).
void FillThroughSlot(NativeHost* host, NativeArrayView& v, double fValue,
                     int64_t iValue) {
    const TensorOps& ops = OpsForResidency(host, v);
    switch (v.elemKind) {
        case NEK_Int32:  ops.fillI32(host, v, iValue); break;
        case NEK_Int64:  ops.fillI64(host, v, iValue); break;
        case NEK_Float32: ops.fillF32(host, v, fValue); break;
        case NEK_Float64: ops.fillF64(host, v, fValue); break;
        default:
            Raise(host, NEXC_Base, "tensor: unsupported element kind");
    }
}

//full(dims, value): the int[] dims vector shapes the creation, the fill
//value rides slot 1. The dims cells are collected through the shared
//rank-1 collector (stride-aware walk of a view's logical cells, bounded
//length) — a direct linear read would shape the result from the wrong
//cells whenever dims is a strided view. A negative dim raises the
//bounds family (sized creation); NewArrayShaped enforces the
//element-count cap.
template <typename T>
void FullDimsKernel(NativeHost* host, uint8_t* ret, const uint8_t* args,
                    uint8_t kind, T value) {
    NativeArrayView dims;
    ArgArray(host, args, 0, &dims);
    //Metadata staging (plan C4): the dims vector is shape-determining —
    //a device-resident dims view stages to host before the collector.
    std::vector<uint8_t> dimsStage;
    dims = StageOperandToHost(host, dims, &dimsStage);
    int32_t shape[nlang::kMaxArrayRank];
    const int32_t rank =
        CollectIntCells(host, dims, "tensor.full", shape);
    if (rank < 1)
        Raise(host, NEXC_Base, "tensor.full: dims length out of range");
    for (int32_t d = 0; d < rank; ++d) {
        if (shape[d] < 0)
            Raise(host, NEXC_OutOfBounds,
                  "tensor.full: dims dim is negative");
    }
    const int32_t handle = MintArray(host, kind, rank, shape);
    NativeArrayView v;
    host->getArrayView(host, handle, &v);
    FillThroughSlot(host, v, static_cast<double>(value),
        static_cast<int64_t>(value));
    ReturnInt(ret, handle);
}

//Half-open arithmetic progression start, start+step, ... strictly before
//stop. The element count is ceil(|span/step|) — exact for integral steps
//and the standard numpy semantics for fractional steps. long double keeps
//float/double span division from pre-rounding the ceiling. The
//progression generation rides the arange slot (the accumulation stays
//in the element carrier — the historical rounding).
template <typename T>
void ArangeKernel(NativeHost* host, uint8_t* ret, const uint8_t* args,
                  uint8_t kind, T start, T stop, T step) {
    if (step == T(0) || !((stop > start) == (step > 0)))
        Raise(host, NEXC_Base,
              "tensor.arange: step must advance toward stop");
    const long double span = static_cast<long double>(stop)
        - static_cast<long double>(start);
    const long double advance = static_cast<long double>(step);
    //std::fabs with a long double arg selects the long double overload
    //(std::fabsl is not a member of std on libstdc++; the overload exists on
    //both MSVC and GCC and returns the same value).
    const long double ratio = std::fabs(span / advance);
    if (ratio > static_cast<long double>(kArangeMaxElems))
        Raise(host, NEXC_Base, "tensor.arange: range too large");
    const int64_t n = static_cast<int64_t>(std::ceil(ratio));
    const int32_t handle = MintArray1(host, kind, static_cast<int32_t>(n));
    NativeArrayView v;
    host->getArrayView(host, handle, &v);
    const TensorOps& ops = OpsForResidency(host, v);
    if constexpr (std::is_same_v<T, float>) {
        ops.arangeF32(host, v, static_cast<double>(start),
                      static_cast<double>(step));
    } else if constexpr (std::is_same_v<T, double>) {
        ops.arangeF64(host, v, static_cast<double>(start),
                      static_cast<double>(step));
    } else if constexpr (std::is_same_v<T, int32_t>) {
        ops.arangeI32(host, v, static_cast<int64_t>(start),
                      static_cast<int64_t>(step));
    } else {
        ops.arangeI64(host, v, static_cast<int64_t>(start),
                      static_cast<int64_t>(step));
    }
    ReturnInt(ret, handle);
}

//v0.14.x device surface: toDevice/toHost/backend (spec D6). The
//transfers ride the registry's CLASS-2 entry points — a mixed-
//residency copy through a compute slot would dereference the wrong
//side under cuda (the mirror backend masked this). The arity decides:
//the one-argument spelling lands on the current scope's device, the
//device-named spelling (multi-GPU M-G3) routes through the census
//guard and the cross-device copy.
void TensorToDevice(NativeHost* host, uint8_t* ret, const uint8_t* args,
                    int argc) {
    if (argc >= 2) {
        TransferToDeviceD(host, ret, args);
        return;
    }
    TransferToDevice(host, ret, args);
}

void TensorToHost(NativeHost* host, uint8_t* ret, const uint8_t* args,
                  int argc) {
    (void)argc;
    TransferToHost(host, ret, args);
}

void TensorBackend(NativeHost* host, uint8_t* ret, const uint8_t* args,
                   int argc) {
    (void)argc;
    nlang::native::ReturnString(host, ret, ActiveDeviceBackend().name);
}

//M-G2: the device census of the active backend (cpu 0, mirror 1, cuda
//the probe's cudaGetDeviceCount) — the selector bound for
//streamCreate(device).
void TensorDeviceCount(NativeHost* host, uint8_t* ret,
                       const uint8_t* args, int argc) {
    (void)host;
    (void)args;
    (void)argc;
    nlang::native::ReturnInt(ret, ActiveDeviceBackend().deviceCount);
}

} // namespace

#define TENSOR_CONST_FILL(Name, Kind, T, Value)                        \
    void Name(NativeHost* host, uint8_t* ret, const uint8_t* args,     \
              int argc) {                                              \
        (void)argc;                                                    \
        FillKernel<T>(host, ret, args, (Kind), (Value));               \
    }

#define TENSOR_CONST_FILL_BY_ARG(Name, Kind, T, Reader)                \
    void Name(NativeHost* host, uint8_t* ret, const uint8_t* args,     \
              int argc) {                                              \
        (void)argc;                                                    \
        FillKernel<T>(host, ret, args, (Kind),                         \
            static_cast<T>((Reader)(args, 1)));                        \
    }

//Dims-shaped twin: same shape, but the creation is FullDimsKernel (the
//dims vector is slot 0, the fill value slot 1).
#define TENSOR_CONST_FILL_DIMS_BY_ARG(Name, Kind, T, Reader)           \
    void Name(NativeHost* host, uint8_t* ret, const uint8_t* args,     \
              int argc) {                                              \
        (void)argc;                                                    \
        FullDimsKernel<T>(host, ret, args, (Kind),                     \
            static_cast<T>((Reader)(args, 1)));                        \
    }

#define TENSOR_ARANGE(Name, Kind, T, Reader)                           \
    void Name(NativeHost* host, uint8_t* ret, const uint8_t* args,     \
              int argc) {                                              \
        (void)argc;                                                    \
        ArangeKernel<T>(host, ret, args, (Kind),                       \
            static_cast<T>((Reader)(args, 0)),                         \
            static_cast<T>((Reader)(args, 1)),                         \
            static_cast<T>((Reader)(args, 2)));                        \
    }

namespace {
int32_t ReadI(const uint8_t* args, int slot) { return ArgInt(args, slot); }
int64_t ReadL(const uint8_t* args, int slot) { return ArgLong(args, slot); }
float   ReadF(const uint8_t* args, int slot) { return ArgFloat(args, slot); }
double  ReadD(const uint8_t* args, int slot) { return ArgDouble(args, slot); }
} // namespace

TENSOR_CONST_FILL_BY_ARG(FullI, NEK_Int32, int32_t, ReadI)
TENSOR_CONST_FILL_BY_ARG(FullL, NEK_Int64, int64_t, ReadL)
TENSOR_CONST_FILL_BY_ARG(FullF, NEK_Float32, float, ReadF)
TENSOR_CONST_FILL_BY_ARG(FullD, NEK_Float64, double, ReadD)
TENSOR_CONST_FILL_DIMS_BY_ARG(FullDimsI, NEK_Int32, int32_t, ReadI)
TENSOR_CONST_FILL_DIMS_BY_ARG(FullDimsL, NEK_Int64, int64_t, ReadL)
TENSOR_CONST_FILL_DIMS_BY_ARG(FullDimsF, NEK_Float32, float, ReadF)
TENSOR_CONST_FILL_DIMS_BY_ARG(FullDimsD, NEK_Float64, double, ReadD)
TENSOR_ARANGE(ArangeI, NEK_Int32, int32_t, ReadI)
TENSOR_ARANGE(ArangeL, NEK_Int64, int64_t, ReadL)
TENSOR_ARANGE(ArangeF, NEK_Float32, float, ReadF)
TENSOR_ARANGE(ArangeD, NEK_Float64, double, ReadD)

//ABI v10 exercise pair. strideViewI creates a rank-1 view through the
//new newArrayView host entry (len/stride/offset in element units —
//the validation raises exactly like the language's view creation);
//viewSumI walks any rank-1 int array or view through getArrayView,
//addressing elements as data[(offset + i*strides[0]) * elemCellBytes]
//(owning arrays report offset 0 and row-major strides).
void StrideViewI(NativeHost* host, uint8_t* ret, const uint8_t* args,
                 int argc) {
    (void)argc;
    const int32_t target = ArgInt(args, 0);
    const int32_t len = ArgInt(args, 1);
    const int32_t stride = ArgInt(args, 2);
    const int32_t offset = ArgInt(args, 3);
    const int32_t dims[1] = { len };
    const int32_t strides[1] = { stride };
    ReturnInt(ret, NewArrayView(host, target, 1, dims, strides, offset));
}

void ViewSumI(NativeHost* host, uint8_t* ret, const uint8_t* args,
              int argc) {
    (void)argc;
    NativeArrayView view;
    ArgArray(host, args, 0, &view);
    //Under an active device backend the D2 mint gate makes the owner
    //device-resident, so view.data is a device address — walking it on
    //the host segfaulted (array_abi_v10 under backend=cuda, that
    //corpus's first device-pinned run ever). Stage to a dense host
    //copy first; the staging buffer is caller-scoped and outlives the
    //reads below (the StagedWalkOut rule).
    std::vector<uint8_t> stage;
    view = StageOperandToHost(host, view, &stage);
    int64_t sum = 0;
    const int32_t* payload = static_cast<const int32_t*>(view.data);
    for (int64_t i = 0; i < view.elemCount; ++i)
        sum += payload[view.offset + i * view.strides[0]];
    ReturnInt(ret, static_cast<int32_t>(sum));
}

//--- v0.14.9: the stream orchestration — thin wrappers over the
//registry's backend dispatch (no-op on cpu/mirror; the plugin's pool
//on cuda) ---------------------------------------------------------------

void TensorStreamCreate(NativeHost* host, uint8_t* ret, const uint8_t* args,
                        int argc) {
    //M-G2: the one-argument spelling names the target device; the
    //zero-argument spelling keeps riding the scope it is created from
    //(the main stream's device — decode(handle 0)). The census guard
    //lives in BackendStreamCreate: a foreign selector raises by name.
    const int32_t device =
        argc >= 1 ? ArgInt(args, 0) : CurrentScopeDevice();
    //A negative answer means the pool could not create a stream (no
    //context, or the device's slots are exhausted): raise by name — a
    //-1 would flow on as an ordinary int and every later stream call
    //would silently ignore it.
    const int32_t handle = BackendStreamCreate(host, device);
    if (handle < 0)
        Raise(host, NEXC_Base,
              "tensor.device.streamCreate: cannot create a stream on the "
              "current device");
    ReturnInt(ret, handle);
}

void TensorStreamDestroy(NativeHost* host, uint8_t* ret,
                         const uint8_t* args, int argc) {
    (void)host;
    (void)ret;
    BackendStreamDestroy(ArgInt(args, 0));
}

void TensorStreamPush(NativeHost* host, uint8_t* ret,
                      const uint8_t* args, int argc) {
    (void)ret;
    BackendStreamPush(host, ArgInt(args, 0));
}

void TensorStreamPop(NativeHost* host, uint8_t* ret, const uint8_t* args,
                     int argc) {
    (void)ret;
    (void)args;
    (void)argc;
    BackendStreamPop(host);
}

void TensorStreamJoin(NativeHost* host, uint8_t* ret, const uint8_t* args,
                      int argc) {
    (void)host;
    (void)ret;
    BackendStreamJoin(ArgInt(args, 0));
}

//tensor.seed: reseed the global engine (the seedRandom callback the
//math package's srand shares). The engine is entropy-seeded at VM
//start; a seeded program reproduces its draws run to run. The seed
//also resets the chunk-window cursor — the state math.srand cannot
//see — so the stream windows replay with the engine.
void TensorSeed(NativeHost* host, uint8_t* ret, const uint8_t* args,
                int argc) {
    (void)ret;
    (void)argc;
    const int64_t seed = ArgInt(args, 0);
    if (seed < 0)
        Raise(host, NEXC_Base, "tensor.seed: seed is negative");
    host->seedRandom(host, static_cast<int32_t>(seed));
    ResetChunkPrngCursor();
}
} // namespace tensor

NLANG_DEFINE_NATIVE_INIT {
    regBlocking(registry, "tensor.kernel", "fullI", &tensor::FullI);
    regBlocking(registry, "tensor.kernel", "fullL", &tensor::FullL);
    regBlocking(registry, "tensor.kernel", "fullF", &tensor::FullF);
    regBlocking(registry, "tensor.kernel", "fullD", &tensor::FullD);
    regBlocking(registry, "tensor.kernel", "fullDimsI", &tensor::FullDimsI);
    regBlocking(registry, "tensor.kernel", "fullDimsL", &tensor::FullDimsL);
    regBlocking(registry, "tensor.kernel", "fullDimsF", &tensor::FullDimsF);
    regBlocking(registry, "tensor.kernel", "fullDimsD", &tensor::FullDimsD);
    regBlocking(registry, "tensor.kernel", "arangeI", &tensor::ArangeI);
    regBlocking(registry, "tensor.kernel", "arangeL", &tensor::ArangeL);
    regBlocking(registry, "tensor.kernel", "arangeF", &tensor::ArangeF);
    regBlocking(registry, "tensor.kernel", "arangeD", &tensor::ArangeD);
    regBlocking(registry, "tensor.kernel", "uniformF", &tensor::TensorUniformF);
    regBlocking(registry, "tensor.kernel", "uniformD", &tensor::TensorUniformD);
    regBlocking(registry, "tensor.kernel", "strideViewI", &tensor::StrideViewI);
    regBlocking(registry, "tensor.kernel", "viewSumI", &tensor::ViewSumI);
    regBlocking(registry, "tensor.kernel", "add", &tensor::TensorAdd);
    regBlocking(registry, "tensor.kernel", "sub", &tensor::TensorSub);
    regBlocking(registry, "tensor.kernel", "mul", &tensor::TensorMul);
    regBlocking(registry, "tensor.kernel", "div", &tensor::TensorDiv);
    regBlocking(registry, "tensor.kernel", "exp", &tensor::TensorExp);
    regBlocking(registry, "tensor.kernel", "log", &tensor::TensorLog);
    regBlocking(registry, "tensor.kernel", "sum", &tensor::TensorSum);
    regBlocking(registry, "tensor.kernel", "max", &tensor::TensorMax);
    regBlocking(registry, "tensor.kernel", "min", &tensor::TensorMin);
    regBlocking(registry, "tensor.kernel", "mean", &tensor::TensorMean);
    regBlocking(registry, "tensor.kernel", "dot", &tensor::TensorDot);
    regBlocking(registry, "tensor.kernel", "transpose", &tensor::TensorTranspose);
    regBlocking(registry, "tensor.kernel", "flatten", &tensor::TensorFlatten);
    //One reshape entry: the target shape rides the int[] argument.
    regBlocking(registry, "tensor.kernel", "reshape", &tensor::TensorReshape);
    regBlocking(registry, "tensor.kernel", "concat", &tensor::TensorConcat);
    regBlocking(registry, "tensor.kernel", "matmul", &tensor::TensorMatmul);
    //v0.12.7 Task 12: the view family and the scalar arms.
    regBlocking(registry, "tensor.kernel", "slice", &tensor::TensorSlice);
    regBlocking(registry, "tensor.kernel", "broadcastTo",
                &tensor::TensorBroadcastTo);
    regBlocking(registry, "tensor.kernel", "contiguous",
                &tensor::TensorContiguous);
    regBlocking(registry, "tensor.kernel", "addScalar",
                &tensor::TensorAddScalar);
    regBlocking(registry, "tensor.kernel", "subScalar",
                &tensor::TensorSubScalar);
    regBlocking(registry, "tensor.kernel", "mulScalar",
                &tensor::TensorMulScalar);
    regBlocking(registry, "tensor.kernel", "divScalar",
                &tensor::TensorDivScalar);
    //v0.13.7 vector-ops surface.
    regBlocking(registry, "tensor.kernel", "neg", &tensor::TensorNeg);
    regBlocking(registry, "tensor.kernel", "rsubScalar",
                &tensor::TensorRsubScalar);
    regBlocking(registry, "tensor.kernel", "rdivScalar",
                &tensor::TensorRdivScalar);
    regBlocking(registry, "tensor.kernel", "maxAxis", &tensor::TensorMaxAxis);
    regBlocking(registry, "tensor.kernel", "minAxis", &tensor::TensorMinAxis);
    regBlocking(registry, "tensor.kernel", "reluGrad", &tensor::TensorReluGrad);
    regBlocking(registry, "tensor.kernel", "tanh", &tensor::TensorTanh);
    //v0.13.7 phase 2: index/expression surface.
    regBlocking(registry, "tensor.kernel", "gather", &tensor::TensorGather);
    regBlocking(registry, "tensor.index", "gather1d", &tensor::TensorGather1D);
    regBlocking(registry, "tensor.kernel", "argmax", &tensor::TensorArgMax);
    regBlocking(registry, "tensor.kernel", "argmin", &tensor::TensorArgMin);
    regBlocking(registry, "tensor.kernel", "eq", &tensor::TensorEq);
    regBlocking(registry, "tensor.kernel", "ne", &tensor::TensorNe);
    regBlocking(registry, "tensor.kernel", "gt", &tensor::TensorGt);
    regBlocking(registry, "tensor.kernel", "ge", &tensor::TensorGe);
    regBlocking(registry, "tensor.kernel", "lt", &tensor::TensorLt);
    regBlocking(registry, "tensor.kernel", "le", &tensor::TensorLe);
    regBlocking(registry, "tensor.kernel", "eqScalar", &tensor::TensorEqScalar);
    regBlocking(registry, "tensor.kernel", "neScalar", &tensor::TensorNeScalar);
    regBlocking(registry, "tensor.kernel", "gtScalar", &tensor::TensorGtScalar);
    regBlocking(registry, "tensor.kernel", "geScalar", &tensor::TensorGeScalar);
    regBlocking(registry, "tensor.kernel", "ltScalar", &tensor::TensorLtScalar);
    regBlocking(registry, "tensor.kernel", "leScalar", &tensor::TensorLeScalar);
    regBlocking(registry, "tensor.index", "where", &tensor::TensorWhere);
    regBlocking(registry, "tensor.index", "whereYScalar",
        &tensor::TensorWhereYScalar);
    regBlocking(registry, "tensor.index", "whereXScalar",
        &tensor::TensorWhereXScalar);
    regBlocking(registry, "tensor.index", "scatter", &tensor::TensorScatter);
    regBlocking(registry, "tensor.index", "scatterScalar",
        &tensor::TensorScatterScalar);
    regBlocking(registry, "tensor.index", "scatterInto",
        &tensor::TensorScatterInto);
    regBlocking(registry, "tensor.index", "scatterIntoScalar",
        &tensor::TensorScatterIntoScalar);
    regBlocking(registry, "tensor.index", "scatterAdd",
        &tensor::TensorScatterAdd);
    regBlocking(registry, "tensor.index", "scatterAddInto",
        &tensor::TensorScatterAddInto);
    regBlocking(registry, "tensor.index", "assignInto",
        &tensor::TensorAssignInto);
    regBlocking(registry, "tensor.index", "assignIntoScalar",
        &tensor::TensorAssignIntoS);
    regBlocking(registry, "tensor.device", "streamCreate",
        &tensor::TensorStreamCreate);
    regBlocking(registry, "tensor.device", "streamDestroy",
        &tensor::TensorStreamDestroy);
    regBlocking(registry, "tensor.device", "streamPush",
        &tensor::TensorStreamPush);
    regBlocking(registry, "tensor.device", "streamPop", &tensor::TensorStreamPop);
    regBlocking(registry, "tensor.device", "streamJoin",
        &tensor::TensorStreamJoin);
    regBlocking(registry, "tensor", "seed", &tensor::TensorSeed);
    regBlocking(registry, "tensor.index", "sort", &tensor::TensorSort);
    regBlocking(registry, "tensor.index", "argsort", &tensor::TensorArgSort);
    regBlocking(registry, "tensor.index", "takeAlongAxis",
        &tensor::TensorTakeAlong);
    regBlocking(registry, "tensor.index", "unique", &tensor::TensorUnique);
    regBlocking(registry, "tensor.index", "uniqueCounts",
        &tensor::TensorUniqueCounts);
    regBlocking(registry, "tensor.kernel", "oneHot", &tensor::TensorOneHot);
    regBlocking(registry, "tensor.device", "toDevice", &tensor::TensorToDevice);
    regBlocking(registry, "tensor.device", "toHost", &tensor::TensorToHost);
    reg(registry, "tensor.device", "backend", &tensor::TensorBackend);
    reg(registry, "tensor.device", "deviceCount", &tensor::TensorDeviceCount);
        tensor::InitBackendSelection(host);
    return NLANG_HOST_ABI_VERSION;
}
