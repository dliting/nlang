#pragma once
#include <cstdint>

namespace nlang::verification::generation {

//The four runtime faults that join the exception path model (v0.16.32
//design §1), each with the VM class the fault surfaces as (stdlib/lang.n
//declares all four as direct children of Exception). This header is the
//fault vocabulary's single home: it sits BELOW the goal layers, so the
//array generators, the exception model and every future fault source
//name the same enum without depending on the exit-path machinery.
enum class FaultSource : uint8_t {
    DivByZero,
    IndexBounds,
    NullPointer,
    RuntimeAssert,
};

inline const char* FaultName(FaultSource source)
{
    switch (source) {
    case FaultSource::DivByZero: return "DivByZeroException";
    case FaultSource::IndexBounds: return "IndexOutOfBoundsException";
    case FaultSource::NullPointer: return "NullPointerException";
    case FaultSource::RuntimeAssert: return "AssertionException";
    }
    return "Exception";
}

}
