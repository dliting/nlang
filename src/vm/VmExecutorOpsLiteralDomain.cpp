/*---
    VmExecutorOpsLiteralDomain.cpp — the v0.13.21 Task 6 guard arm for
    type-parameter mixed literals: OP_CheckLiteralDomain (admission in
    the type gate of ExprResolverTypeGates.cpp, emission in
    EmitExprTypeParamArith.cpp). The guard validates then normalizes:
    it rewrites the literal slot in place to the instantiated kind's
    representation, after which the T operators read both operands in
    that uniform kind representation; an out-of-domain literal throws
    DomainException through the trappable channel (the same channel
    as the divide-by-zero arm). A separate TU for the source-size
    guard-driven granularity split, zero behavior change.
---*/
#include "VmExecutor.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <cstdio>
#include <cstring>

namespace nlang {

namespace {
//The literal form byte rides BytecodeOps.h (the wire contract).

//Does the literal fit the kind's domain? Integer kinds: signed kinds
//compare the signed view (an ulong literal above INT64_MAX fits no
//signed kind), unsigned kinds the unsigned view (a negative view fits
//no unsigned kind); a float/double FORM against an integer kind is the
//domain error (no silent truncation of a fractional value). Float/
//double kinds mirror the concrete conversions instead: integer forms
//ride the implicit widening, a float form widens exactly, and a
//double form against the float kind takes the constant-fit rule
//(round-trips through the float representation or refuses).
bool LiteralFitsKind(uint8_t kind, uint8_t form, int32_t v32,
                     int64_t v64, uint64_t vu64, float vf, double vd) {
    int64_t lo = 0;
    uint64_t hi = 0;
    bool unsignedKind = false;
    switch (kind) {
    case RTK_Float:
        //The concrete constant-fit rule: a double-form literal rides
        //only when the float representation carries it unchanged.
        if (form == kLiteralFormDouble)
            return static_cast<double>(static_cast<float>(vd)) == vd;
        return true;
    case RTK_Double:
        return true;
    case RTK_Byte:   lo = -128;    hi = 0x7F;       break;
    case RTK_UByte:  hi = 0xFF;    unsignedKind = true; break;
    case RTK_Short:  lo = -32768;  hi = 0x7FFF;     break;
    case RTK_UShort: hi = 0xFFFF;  unsignedKind = true; break;
    case RTK_Int32:  lo = INT32_MIN; hi = INT32_MAX; break;
    case RTK_UInt32: hi = UINT32_MAX; unsignedKind = true; break;
    case RTK_Long:   lo = INT64_MIN; hi = INT64_MAX; break;
    case RTK_ULong:  hi = UINT64_MAX; unsignedKind = true; break;
    default: return false;  //char/bool rows: corrupt image, not a domain
    }
    //Integer kinds: a float/double form is the domain error (no
    //silent truncation of a fractional value).
    if (form == kLiteralFormFloat || form == kLiteralFormDouble)
        return false;
    if (unsignedKind) {
        switch (form) {
        case kLiteralFormInt32:
            return v32 >= 0 && static_cast<uint64_t>(v32) <= hi;
        case kLiteralFormLong:
            return v64 >= 0 && static_cast<uint64_t>(v64) <= hi;
        default:
            return vu64 <= hi;
        }
    }
    switch (form) {
    case kLiteralFormInt32:
        return static_cast<int64_t>(v32) >= lo
            && static_cast<int64_t>(v32) <= static_cast<int64_t>(hi);
    case kLiteralFormLong:
        return v64 >= lo && v64 <= static_cast<int64_t>(hi);
    default:
        return vu64 <= static_cast<uint64_t>(INT64_MAX)
            && static_cast<int64_t>(vu64) >= lo
            && static_cast<int64_t>(vu64) <= static_cast<int64_t>(hi);
    }
}

//Rewrites the literal slot into the kind's own representation. Only
//reached after the fit verdict, so the canonical views are exact: the
//narrow and Int32 rows take the value-extended int32 cell (the
//OpBox/BoxedValuesEqual convention the T-ops' narrow re-extension
//reads), UInt32 the raw word, the 8-byte rows the raw wide value, and
//the integer forms convert on the float rows (the following T-op then
//reads uniform kind representations).
void WriteNormalizedLiteral(uint8_t* slot, uint8_t kind, uint8_t form,
                            int64_t asSigned, uint64_t asUnsigned,
                            float vf, double vd) {
    switch (kind) {
    case RTK_Byte: case RTK_UByte: case RTK_Short: case RTK_UShort:
    case RTK_Int32: {
        const int32_t cell = static_cast<int32_t>(asSigned);
        std::memcpy(slot, &cell, sizeof(cell));
        return;
    }
    case RTK_UInt32: {
        const uint32_t word = static_cast<uint32_t>(asUnsigned);
        std::memcpy(slot, &word, sizeof(word));
        return;
    }
    case RTK_Long:
        std::memcpy(slot, &asSigned, sizeof(asSigned));
        return;
    case RTK_ULong:
        std::memcpy(slot, &asUnsigned, sizeof(asUnsigned));
        return;
    case RTK_Float: {
        const float f = form == kLiteralFormDouble
            ? static_cast<float>(vd)
            : form == kLiteralFormFloat ? vf
            : form == kLiteralFormUlong
                ? static_cast<float>(asUnsigned)
                : static_cast<float>(asSigned);
        std::memcpy(slot, &f, sizeof(f));
        return;
    }
    default: {  //RTK_Double
        const double d = form == kLiteralFormFloat
            ? static_cast<double>(vf)
            : form == kLiteralFormDouble ? vd
            : form == kLiteralFormUlong
                ? static_cast<double>(asUnsigned)
                : static_cast<double>(asSigned);
        std::memcpy(slot, &d, sizeof(d));
        return;
    }
    }
}

//The literal's value as the message names it: the integer forms print
//their canonical value, the float forms print compactly (%.6g).
std::string LiteralValueText(uint8_t form, int64_t asSigned,
                             uint64_t vu64, float vf, double vd) {
    char text[32];
    if (form == kLiteralFormFloat || form == kLiteralFormDouble)
        std::snprintf(text, sizeof(text), "%.6g",
            form == kLiteralFormFloat ? static_cast<double>(vf) : vd);
    else if (form == kLiteralFormUlong)
        std::snprintf(text, sizeof(text), "%llu",
            static_cast<unsigned long long>(vu64));
    else
        std::snprintf(text, sizeof(text), "%lld",
            static_cast<long long>(asSigned));
    return std::string(text);
}
} //namespace

//v0.13.21 Task 6: OP_CheckLiteralDomain — the guard before a T-op on
//a mixed literal pair (either operand order). Validates the literal
//against the ordinal-th type argument's kind AND rewrites the slot
//into that kind's representation, so the following T-op reads uniform
//kind representations (an integer literal on a double instantiation
//would otherwise be re-read as double bit patterns — garbage). An
//out-of-domain literal raises the catchable DomainException (the
//div-zero channel); the message names the value, the kind and the
//parameter (nameIdx carries the parameter's spelling — the
//descriptor's own spelling is the argument's, not the parameter's).
void VmExecutor::OpCheckLiteralDomain(BytecodeReader& reader,
                                      uint8_t* locals) {
    const uint16_t slot = reader.ReadUint16();
    const uint16_t packed = reader.ReadUint16();
    const uint16_t nameIdx = reader.ReadUint16();
    const TypeArgDesc& arg = ContextTypeArgOf(static_cast<uint8_t>(packed));
    const auto form = static_cast<uint8_t>(packed >> 8);
    const int row = ScalarPrimIndexOfRtk(arg.resolvedKind);
    if (row < 0)
        throw std::runtime_error(
            "NLang VM: literal check on an unsupported type argument");
    const uint8_t* p = locals + slot;
    int32_t v32 = 0;
    int64_t v64 = 0;
    uint64_t vu64 = 0;
    float vf = 0.0f;
    double vd = 0.0;
    switch (form) {
    case kLiteralFormInt32:  std::memcpy(&v32, p, sizeof(v32)); break;
    case kLiteralFormLong:   std::memcpy(&v64, p, sizeof(v64)); break;
    case kLiteralFormUlong:  std::memcpy(&vu64, p, sizeof(vu64)); break;
    case kLiteralFormFloat:  std::memcpy(&vf, p, sizeof(vf)); break;
    default:                 std::memcpy(&vd, p, sizeof(vd)); break;
    }
    //The canonical views the rewrite shares. Sentinels (0 for a folded
    //view) only feed the write path, which runs after the fit verdict —
    //the verdict derives from the raw values, not these.
    const int64_t asSigned = form == kLiteralFormUlong
        ? (vu64 <= static_cast<uint64_t>(INT64_MAX)
            ? static_cast<int64_t>(vu64) : 0)
        : form == kLiteralFormLong ? v64 : static_cast<int64_t>(v32);
    const uint64_t asUnsigned = form == kLiteralFormUlong ? vu64
        : form == kLiteralFormLong
            ? (v64 >= 0 ? static_cast<uint64_t>(v64) : 0)
            : (v32 >= 0 ? static_cast<uint64_t>(v32) : 0);
    if (LiteralFitsKind(arg.resolvedKind, form, v32, v64, vu64, vf, vd)) {
        WriteNormalizedLiteral(locals + slot, arg.resolvedKind, form,
                               asSigned, asUnsigned, vf, vd);
        return;
    }
    if (nameIdx >= m_constStrCache.size())
        throw std::runtime_error(
            "NLang VM: string constant index out of range");
    RaiseNlangException(m_domainExcClassIdx,
        "NLang VM: the literal "
        + LiteralValueText(form, asSigned, vu64, vf, vd)
        + " does not fit the kind \"" + kScalarPrims[row].name
        + "\" of the type parameter \""
        + StrVal(m_constStrCache[nameIdx]) + "\"");
}

} //namespace nlang
