/*---
    ContractSummaryWire.h — v2.37 contract-summary fingerprint input
    (vm-internal, not installed). The saver stamps and the loader
    recomputes; the input construction lives HERE so the two sides
    cannot drift (the split-file rule: a wire contract with two
    independent constructions is a latent corruption). The hash is
    NcuChecksum (FNV-1a 64, accidental-corruption charter): design §3's
    degrade rule is a trust gate, not a security boundary.
---*/
#pragma once
#include "nlang/core/CompiledModule.h"
#include "nlang/core/NcuPackage.h"
#include "nlang/core/TypeDesc.h"
#include <cstdint>
#include <string>
#include <vector>

namespace nlang {

//The summary block's framing (v2.37), one trailing block per function
//record after the access byte:
//  u8 present — absent records carry this one byte and stop
//  present:
//    u64 fingerprint   StampSummary(identity ‖ payload)
//    u32 payloadLen
//    payload bytes (parsed defensively; full consumption required):
//      string signature
//      u16 clauseCount, per clause: u8 mode, u32 rootIndex,
//          u16 rowCount, per row: u8 kind, u8 op, u32 a, u32 b, string text
//      u8 blocking
//      u16 writesCount, per write: string name
//Count caps reuse kMaxPerFunctionRecords; child/root row indexes must
//stay below their clause's rowCount. A malformed payload (or any
//fingerprint mismatch) degrades to present=false — load continues.

//The fingerprint input, built from each side's own record view:
//module path, record name, signature identity (param/return counts,
//kinds, descriptors), the body bytes, then the payload. Identical
//bytes on both sides are the trust contract.
inline std::string BuildSummaryFingerprintInput(const CompiledModule& mod,
    const CompiledFunction& func, const std::string& payload)
{
    std::vector<uint8_t> input;
    auto put = [&input](const void* p, std::size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        input.insert(input.end(), b, b + n);
    };
    auto putStr = [&put](const std::string& s) {
        const uint32_t n = static_cast<uint32_t>(s.size());
        put(&n, sizeof(n));
        put(s.data(), s.size());
    };
    putStr(mod.modulePath);
    putStr(func.name);
    put(&func.paramCount, sizeof(func.paramCount));
    put(&func.returnTypeKind, sizeof(func.returnTypeKind));
    const uint8_t isStatic = func.isStatic ? 1 : 0;
    const uint8_t isInstance = func.isInstanceMethod ? 1 : 0;
    put(&isStatic, 1);
    put(&isInstance, 1);
    put(func.bytecode.data(), func.bytecode.size());
    for (const ParamTypeDesc& ptd : func.paramTypeDescs) {
        put(&ptd.flags, sizeof(ptd.flags));
        AppendTypeDescBytes(input, ptd.type);
    }
    AppendTypeDescBytes(input, func.returnTypeDesc);
    put(payload.data(), payload.size());
    return std::string(input.begin(), input.end());
}

inline uint64_t StampSummary(const CompiledModule& mod,
    const CompiledFunction& func, const std::string& payload)
{
    const std::string input = BuildSummaryFingerprintInput(mod, func, payload);
    return NcuChecksum(input.data(), input.size());
}

//Length-prefixed string — the payload's own framing for the signature
//spelling and the shared-state write names.
inline void AppendWireString(std::string& out, const std::string& s)
{
    const uint32_t n = static_cast<uint32_t>(s.size());
    out.append(reinterpret_cast<const char*>(&n), sizeof(n));
    out.append(s);
}

} //namespace nlang
