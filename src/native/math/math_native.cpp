// math native module — the dynamically-loaded implementation of the `math`
// namespace. Built as nlang_math.dll / libnlang_math.so; the VM loads it
// through the same mechanism as a third-party native library.
//
// This module depends only on the stable NativeHost ABI, the C++ standard
// library and the OS random source — it does not link nlang_vm. The PRNG
// state is owned by the VM, so random/srand/randomi go through the host
// callbacks instead of keeping a local generator. randomBytes is the
// deliberate exception: it pulls from the OS CSPRNG, because callers use it
// for session ids and multipart boundaries, which must stay unpredictable
// across runs and across processes.
//
// Error model: argument/range errors (clampi lo>hi, randomi min>max) and
// int64-overflow guards (floor/ceil/round out of range or NaN, absi of
// INT_MIN) raise the BASE Exception class. Domain errors of the
// transcendental family (sqrt of negatives, log of non-positives, asin
// outside [-1,1]) deliberately propagate NaN per C semantics.
//
// The float-typed family runs at double precision: arguments are read as
// 8-byte doubles and results written back the same way.
#include <nlang/vm/NativeHost.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/random.h>
#include <unistd.h>
#endif

using nlang::native::ArgDouble;
using nlang::native::ArgInt;
using nlang::native::NewArray;
using nlang::native::ReturnDouble;
using nlang::native::ReturnInt;
using nlang::native::ReturnLong;

namespace {

//PRNG granularity: (rng() >> 8) is a 24-bit value; scaling by 2^-24 maps
//it exactly onto [0,1) with no rounding. The double carrier widens the
//presentation only — one draw still yields 2^24 distinct values.
constexpr unsigned kRngFloatShift = 8u;
constexpr double kRngFloatScale = 1.0 / 16777216.0;

//int64 conversion bounds as doubles: -2^63 is exactly representable,
//2^63 itself is one past int64 max (2^63-1 is not representable).
constexpr double kInt64MinAsDouble = -9223372036854775808.0;
constexpr double kInt64EndAsDouble = 9223372036854775808.0;

//DoS bound for one randomBytes request: the same 16 MiB ceiling
//fs.readFile enforces, so a script cannot ask the CSPRNG for a gigabyte.
constexpr unsigned long long kMaxRandomBytes = 16ull * 1024ull * 1024ull;

// Raise the base Exception (math argument/range errors).
void RaiseBase(NativeHost* host, const std::string& msg) {
    nlang::native::Raise(host, NEXC_Base, msg);
}

// Pull count bytes from the OS CSPRNG into buf (count > 0). Returns false
// when the platform entropy source is unreachable; the caller raises.
bool FillRandom(unsigned char* buf, size_t count) {
#ifdef _WIN32
    //BCRYPT_USE_SYSTEM_PREFERRED_RNG: no provider handle to keep alive, the
    //system picks the algorithm; NTSTATUS 0 (S_OK) means the buffer is full.
    NTSTATUS status = BCryptGenRandom(nullptr, buf, static_cast<ULONG>(count),
                                      BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return status == 0;
#else
    size_t filled = 0;
    bool useUrandom = false;   // set once getrandom() proves unavailable
    int fd = -1;
    while (filled < count) {
        if (!useUrandom) {
            //getrandom() blocks until the pool is initialised, so it is the
            //preferred entry point; it may still return a short count.
            ssize_t n = getrandom(buf + filled, count - filled, 0);
            if (n > 0) { filled += static_cast<size_t>(n); continue; }
            if (n < 0 && errno == EINTR) continue;
            if (!(n < 0 && errno == ENOSYS)) return false;
            useUrandom = true;  // pre-2.25 kernel: no syscall, read the device
        }
        if (fd < 0) {
            fd = open("/dev/urandom", O_RDONLY);
            if (fd < 0) return false;
        }
        ssize_t n = read(fd, buf + filled, count - filled);
        if (n > 0) { filled += static_cast<size_t>(n); continue; }
        if (n < 0 && errno == EINTR) continue;
        if (fd >= 0) close(fd);
        return false;
    }
    if (fd >= 0) close(fd);
    return true;
#endif
}

//--- unary double -> double --------------------------------------------------
void MathSqrt(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::sqrt(ArgDouble(a, 0)));
}
void MathSin(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::sin(ArgDouble(a, 0)));
}
void MathCos(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::cos(ArgDouble(a, 0)));
}
void MathTan(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::tan(ArgDouble(a, 0)));
}
void MathAsin(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::asin(ArgDouble(a, 0)));
}
void MathAcos(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::acos(ArgDouble(a, 0)));
}
void MathAtan(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::atan(ArgDouble(a, 0)));
}
void MathExp(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::exp(ArgDouble(a, 0)));
}
void MathLog(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::log(ArgDouble(a, 0)));  // natural logarithm
}

//--- binary double -> double -------------------------------------------------
void MathAtan2(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::atan2(ArgDouble(a, 0), ArgDouble(a, 1)));
}
void MathPow(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::pow(ArgDouble(a, 0), ArgDouble(a, 1)));
}

//--- integer / double absolute ----------------------------------------------
void MathAbsi(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    int32_t v = ArgInt(a, 0);
    if (v == INT32_MIN)
        RaiseBase(h, "math.absi: abs of -2147483648 is outside the int32 range.");
    ReturnInt(ret, v < 0 ? -v : v);
}
void MathAbsf(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    ReturnDouble(ret, std::fabs(ArgDouble(a, 0)));
}

//--- min / max --------------------------------------------------------------
void MathMini(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    int32_t x = ArgInt(a, 0), y = ArgInt(a, 1);
    ReturnInt(ret, x < y ? x : y);
}
void MathMaxi(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    int32_t x = ArgInt(a, 0), y = ArgInt(a, 1);
    ReturnInt(ret, x > y ? x : y);
}
void MathMinf(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    double x = ArgDouble(a, 0), y = ArgDouble(a, 1);
    ReturnDouble(ret, x < y ? x : y);
}
void MathMaxf(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    double x = ArgDouble(a, 0), y = ArgDouble(a, 1);
    ReturnDouble(ret, x > y ? x : y);
}

//--- clamp ------------------------------------------------------------------
void MathClampi(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    int32_t v = ArgInt(a, 0), lo = ArgInt(a, 1), hi = ArgInt(a, 2);
    if (lo > hi)
        RaiseBase(h, "math.clampi: low is greater than high.");
    ReturnInt(ret, v < lo ? lo : (v > hi ? hi : v));
}
void MathClampf(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    double v = ArgDouble(a, 0), lo = ArgDouble(a, 1), hi = ArgDouble(a, 2);
    if (lo > hi)
        RaiseBase(h, "math.clampf: low is greater than high.");
    ReturnDouble(ret, v < lo ? lo : (v > hi ? hi : v));
}

//--- floor / ceil / round (double -> long) -----------------------------------
int64_t RoundedLong(NativeHost* h, double d, double x, const char* fn) {
    //C++ double->int64 conversion outside [-2^63, 2^63) is UB (x86
    //silently yields 0x80000000...), so reject loudly before casting.
    //NaN fails the same comparison and lands in the same error.
    if (!(d >= kInt64MinAsDouble && d < kInt64EndAsDouble)) {
        char buf[96];
        std::snprintf(buf, sizeof(buf),
                      "math.%s: value %g is outside the int64 range.", fn, x);
        RaiseBase(h, buf);
    }
    return static_cast<int64_t>(d);
}
void MathFloor(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    double x = ArgDouble(a, 0);
    ReturnLong(ret, RoundedLong(h, std::floor(x), x, "floor"));
}
void MathCeil(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    double x = ArgDouble(a, 0);
    ReturnLong(ret, RoundedLong(h, std::ceil(x), x, "ceil"));
}
void MathRound(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    double x = ArgDouble(a, 0);
    //half away from zero
    ReturnLong(ret, RoundedLong(h, std::round(x), x, "round"));
}

//--- PRNG (state owned by the VM) ------------------------------------------
void MathRandom(NativeHost* h, uint8_t* ret, const uint8_t*, int) {
    double r = static_cast<double>(h->nextRandom(h) >> kRngFloatShift)
             * kRngFloatScale;
    ReturnDouble(ret, r);
}
void MathSrand(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    h->seedRandom(h, ArgInt(a, 0));
}
void MathRandomi(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    int32_t lo = ArgInt(a, 0), hi = ArgInt(a, 1);
    if (lo > hi)
        RaiseBase(h, "math.randomi: min is greater than max.");
    //Modulo bias exists for ranges not dividing 2^32; documented as
    //acceptable for a scripting PRNG (deterministic, no adapter).
    //The span is computed in int64: (uint32)(hi-lo)+1 wrapped for the
    //full range INT32_MIN..INT32_MAX (hi-lo overflows int32), the span
    //became 0 and the modulo divided by zero (R-4). Max span is 2^32,
    //so int64 holds it and lo + (r % span) stays inside [lo, hi] —
    //both endpoints int32, the result fits by construction.
    const int64_t span =
        static_cast<int64_t>(hi) - static_cast<int64_t>(lo) + 1;
    const int64_t r = static_cast<int64_t>(lo)
        + static_cast<int64_t>(h->nextRandom(h) % static_cast<uint64_t>(span));
    ReturnInt(ret, static_cast<int32_t>(r));
}

//--- CSPRNG bytes (OS entropy, independent of the VM-owned PRNG) ----------
void MathRandomBytes(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    const int32_t count = ArgInt(a, 0);
    if (count < 0) {
        RaiseBase(h, "math.randomBytes: count is negative.");
        return;
    }
    if (static_cast<unsigned long long>(count) > kMaxRandomBytes) {
        RaiseBase(h, "math.randomBytes: count is too large.");
        return;
    }
    //Fill the host buffer before allocating the script array, so a failing
    //entropy source leaves no half-filled array behind. A zero-length
    //request skips the syscall: some entry points reject an empty buffer.
    std::vector<unsigned char> buf(static_cast<size_t>(count));
    if (count > 0 && !FillRandom(buf.data(), buf.size())) {
        RaiseBase(h, "math.randomBytes: the system random source is unavailable.");
        return;
    }
    //Same NEK_Byte return recipe as gzip's ReturnBytes: one int32 cell per
    //byte holding 0..255; a script reader sees the byte domain (-128..127).
    const int32_t handle = NewArray(h, NEK_Byte, count);
    NativeArrayView view;
    h->getArrayView(h, handle, &view);
    int32_t* cells = static_cast<int32_t*>(view.data);
    for (int32_t i = 0; i < count; ++i) {
        cells[i] = buf[static_cast<size_t>(i)];
    }
    ReturnInt(ret, handle);
}

} // namespace

// Module entry point: register every math function under the "math"
// namespace. All of them are pure computation except randomBytes, which may
// enter the kernel to take entropy, so that one uses the blocking registrar
// and the rest use the non-blocking channel.
NLANG_DEFINE_NATIVE_INIT {
    reg(registry, "math", "sqrt",   &MathSqrt);
    reg(registry, "math", "sin",    &MathSin);
    reg(registry, "math", "cos",    &MathCos);
    reg(registry, "math", "tan",    &MathTan);
    reg(registry, "math", "asin",   &MathAsin);
    reg(registry, "math", "acos",   &MathAcos);
    reg(registry, "math", "atan",   &MathAtan);
    reg(registry, "math", "exp",    &MathExp);
    reg(registry, "math", "log",    &MathLog);
    reg(registry, "math", "atan2",  &MathAtan2);
    reg(registry, "math", "pow",    &MathPow);
    reg(registry, "math", "absi",   &MathAbsi);
    reg(registry, "math", "absf",   &MathAbsf);
    reg(registry, "math", "mini",   &MathMini);
    reg(registry, "math", "maxi",   &MathMaxi);
    reg(registry, "math", "minf",   &MathMinf);
    reg(registry, "math", "maxf",   &MathMaxf);
    reg(registry, "math", "clampi", &MathClampi);
    reg(registry, "math", "clampf", &MathClampf);
    reg(registry, "math", "floor",  &MathFloor);
    reg(registry, "math", "ceil",   &MathCeil);
    reg(registry, "math", "round",  &MathRound);
    reg(registry, "math", "random", &MathRandom);
    reg(registry, "math", "srand",  &MathSrand);
    reg(registry, "math", "randomi", &MathRandomi);
    regBlocking(registry, "math", "randomBytes", &MathRandomBytes);
    return NLANG_HOST_ABI_VERSION;
}
