#pragma once
#include "BytecodeOps.h"
#include <cstddef>
#include <cstdint>
#include <cstring>  //std::memcpy (EmitFloat/EmitDouble bit copies)
#include <string>
#include <vector>

namespace nlang {

//Jump operands encode an absolute in-function pc as uint16 (the executor
//reads them with BytecodeReader::ReadUint16 + Seek), so one function's
//compiled code must stay under this ceiling or its branch targets wrap
//silently to low addresses. Enforced at function finalization
//(VmBackend::CheckFunctionBytecodeSize); the tryBlock rows' u16 pcs
//share the same width (CompiledModuleRecords.h). The line table's pcs
//are u32 (LineTable.h) and only index this bytecode.
constexpr size_t kMaxFunctionBytecodeBytes = 0x10000;

//v0.13.23 defer: tap observing opcode emissions to record a deferred
//call's tail region — armed only around a defer statement's expression
//emission (DeferTailTapGuard). The region is [outermost call opcode,
//closing ParaEnd]: argument staging emits its nested calls first, so the
//LAST Call* opcode before the final ParaEnd is the defer target's own
//call, and last-write-wins on the pair yields exactly the outermost
//tail. An expression shape that emits no Call*+ParaEnd pair (the grammar
//already gates defer to calls; a codegen path with no such pair is a
//shape the replay cannot serve) leaves "recorded" false and the defer
//emission reports the named compile error.
//OP_ParaEnd is a bare one-byte opcode (no operands). The tail tap's
//region end is "one past the closing ParaEnd", so it adds exactly this
//width — if ParaEnd ever gains an operand, this constant is the only
//site to update.
constexpr size_t kParaEndByteWidth = 1;

struct DeferTailTap {
    size_t tailStart = 0;
    size_t tailEnd = 0;   //one past the closing ParaEnd
    bool recorded = false;
    void OnEmit(OpCode op, size_t offset) {
        switch (op) {
        case OpCode::OP_CallStatic:
        case OpCode::OP_CallMethod:
        case OpCode::OP_CallMethodDirect:
        case OpCode::OP_CallIntrinsic:
        case OpCode::OP_CallDelegate:
            tailStart = offset;
            break;
        case OpCode::OP_ParaEnd:
            tailEnd = offset + kParaEndByteWidth;
            recorded = true;
            break;
        default:
            break;
        }
    }
};

class BytecodeEmitter {
public:
    void Emit(OpCode op) {
        const size_t offset = m_bytes.size();
        m_bytes.push_back(static_cast<uint8_t>(op));
        if (m_pTailTap)
            m_pTailTap->OnEmit(op, offset);
    }

    //Phase 8e-1: emit a raw byte operand (e.g. type tag for OP_Box).
    void EmitByte(uint8_t v) {
        m_bytes.push_back(v);
    }

    void EmitUint16(uint16_t v) {
        m_bytes.push_back(static_cast<uint8_t>(v & 0xFF));
        m_bytes.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    }

    void EmitInt16(int16_t v) {
        EmitUint16(static_cast<uint16_t>(v));
    }

    void EmitInt32(int32_t v) {
        for (size_t i = 0; i < sizeof(int32_t); ++i) {
            m_bytes.push_back(static_cast<uint8_t>(
                (v >> (i * 8)) & 0xFF));
        }
    }

    void EmitFloat(float v) {
        uint32_t bits;
        std::memcpy(&bits, &v, sizeof(bits));
        for (size_t i = 0; i < sizeof(uint32_t); ++i) {
            m_bytes.push_back(static_cast<uint8_t>(
                (bits >> (i * 8)) & 0xFF));
        }
    }

    //0.7.5: 8-byte immediates for OP_ConstInt64/OP_ConstDouble (same
    //little-endian byte-at-a-time shape as EmitFloat).
    void EmitInt64(int64_t v) {
        for (size_t i = 0; i < sizeof(int64_t); ++i) {
            m_bytes.push_back(static_cast<uint8_t>(
                (v >> (i * 8)) & 0xFF));
        }
    }

    void EmitDouble(double v) {
        int64_t bits;
        std::memcpy(&bits, &v, sizeof(bits));
        EmitInt64(bits);
    }

    uint16_t AddStringConstant(const std::string& s) {
        for (uint16_t i = 0; i < static_cast<uint16_t>(
            m_stringConstants.size()); ++i) {
            if (m_stringConstants[i] == s)
                return i;
        }
        m_stringConstants.push_back(s);
        return static_cast<uint16_t>(m_stringConstants.size() - 1);
    }

    void EmitStringConstant(uint16_t poolIndex) {
        Emit(OpCode::OP_ConstString);
        EmitUint16(poolIndex);
    }

    size_t CurrentOffset() const { return m_bytes.size(); }

    void PatchUint16(size_t offset, uint16_t value) {
        m_bytes[offset]     = static_cast<uint8_t>(value & 0xFF);
        m_bytes[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
    }

    //v0.13.23 defer tail replay: byte-level rewrite and copy helpers.
    //PatchByte rewrites one emitted byte (the defer emission neutralizes
    //the original call-tail region after duplicating it); CopyByteRange
    //snapshots a region before the rewrite; AppendBytes re-emits the
    //snapshot as the executable copy (self-insert into the same vector
    //goes through the snapshot, never through iterators aliasing it).
    void PatchByte(size_t offset, uint8_t value) {
        m_bytes[offset] = value;
    }
    std::vector<uint8_t> CopyByteRange(size_t from, size_t to) const {
        return std::vector<uint8_t>(m_bytes.begin() + static_cast<std::ptrdiff_t>(from),
                                    m_bytes.begin() + static_cast<std::ptrdiff_t>(to));
    }
    void AppendBytes(const std::vector<uint8_t>& bytes) {
        m_bytes.insert(m_bytes.end(), bytes.begin(), bytes.end());
    }
    //Arm/disarm the tail tap. One tap at a time (a defer statement
    //emits alone; lambda bodies use their own emitter object); the
    //guard below restores null on every exit path.
    void ArmTailTap(DeferTailTap* pTap) { m_pTailTap = pTap; }

    std::vector<uint8_t> TakeBytes() {
        return std::move(m_bytes);
    }

    const std::vector<std::string>& StringConstants() const {
        return m_stringConstants;
    }

private:
    std::vector<uint8_t> m_bytes;
    std::vector<std::string> m_stringConstants;
    DeferTailTap* m_pTailTap = nullptr;
};

//RAII arm for the tail tap: disarm on every exit path so a compile error
//mid-expression cannot leave a dangling stack pointer on the emitter.
class DeferTailTapGuard {
public:
    explicit DeferTailTapGuard(BytecodeEmitter& emitter)
        : m_rEmitter(emitter) {
        emitter.ArmTailTap(&m_rTap);
    }
    ~DeferTailTapGuard() { m_rEmitter.ArmTailTap(nullptr); }
    const DeferTailTap& Tap() const { return m_rTap; }
private:
    BytecodeEmitter& m_rEmitter;
    DeferTailTap m_rTap;
};

} // namespace nlang
