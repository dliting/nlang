/*---
    VmExecutorOpsCompose.cpp — v0.13.1 运行时实例化描述符的组合记录
    拼写族与typeName操作码（编码契约见CompiledModule.h DescriptorEntry；
    OP_New的写入位与StampElemDescriptor在VmExecutorOpsObjects.cpp与本TU
    之外的既有位置不变）。2026-12-10 source-size 守卫驱动的粒度拆分，
    从 VmExecutorOpsDescriptor.cpp 移出，零行为变化（描述符通道的
    T操作分派臂与容器边界归一化对留在原TU）。
    K8: the arms run lock-free — descriptor reads are benign heap reads
    and CreateNewString takes the intern table's domain lock internally.
---*/
#include "VmExecutor.h"
#include <nlang/runtime/RnTypes.h>
#include <stdexcept>

namespace nlang {

namespace
{
//Little-endian u16 read at pos, advancing it (composition record's wire order).
uint16_t CompositionU16(const std::vector<uint8_t>& composition, size_t& pos)
{
    if (pos + 2 > composition.size())
        throw std::runtime_error("NLang VM: truncated composition record");
    const uint16_t v = static_cast<uint16_t>(composition[pos])
        | (static_cast<uint16_t>(composition[pos + 1]) << 8);
    pos += 2;
    return v;
}
} //namespace

//v0.13.1 D3, 0.13.1a: compose this execution's descriptor from a
//composition record row — ARG_CONTEXT reads the executing frame's descriptor cell
//(instance frames carry the receiver's head descriptor; static/free
//frames carry the call-site's). OP_New rows are TEMPLATE_HEAD-led
//instantiation compositions; the composed canonical name round-trips
//through the parser, so structure and leaf kinds resolve in one place;
//the intern pool folds repeated compositions into one descriptor.
GenericInstDescriptor* VmExecutor::ComposeInstDescriptor(
    const std::vector<uint8_t>& composition) {
    size_t pos = 0;
    const std::string spelling =
        ComposeRecordSpelling(composition, pos, composition.size());
    return InternDescriptorFromSpelling(spelling, *m_currModule);
}

//v0.13.1: one whole composition record row's spelling, no interning — typeName
//renders the string; only object stamping (OP_New) needs a descriptor.
//Rows are self-describing by leading tag: 0 walks the TEMPLATE_HEAD
//instantiation form, anything else is a single argument encoding
//(typeName of T[] rides ARG_ARRAY).
std::string VmExecutor::ComposeRecordRowSpelling(
    const std::vector<uint8_t>& composition) {
    size_t pos = 0;
    if (!composition.empty() && composition[0] == 0)
        return ComposeRecordSpelling(composition, pos, composition.size());
    return ComposeArgSpelling(composition, pos);
}

//One argument encoding's canonical name (see DescriptorEntry).
std::string VmExecutor::ComposeArgSpelling(
    const std::vector<uint8_t>& composition, size_t& pos)
{
    if (pos >= composition.size())
        throw std::runtime_error("NLang VM: truncated composition record");
    const uint8_t tag = composition[pos++];
    if (tag == 1) {  //ARG_CONST: the complete leaf form
        const uint16_t len = CompositionU16(composition, pos);
        if (pos + len > composition.size())
            throw std::runtime_error("NLang VM: truncated composition record");
        std::string s(composition.begin() + static_cast<long>(pos),
                      composition.begin() + static_cast<long>(pos + len));
        pos += len;
        return s;
    }
    if (tag == 2) {  //ARG_CONTEXT: the frame context's argument
        //v0.13.20 Task 5: the byte carries the slot bit — bit 7 reads
        //the frame's method-own cell, plain ordinals the owner cell
        //(ContextTypeArgOf's routing; composition rows a method-own
        //placeholder contributed encode the bit at mint time).
        const uint8_t paramIdx = composition[pos++];
        const TypeArgDesc& arg = ContextTypeArgOf(paramIdx);
        return CanonicalArgSpelling(arg);
    }
    if (tag == 3) {  //ARG_ARRAY: element spelling + the bracket run
        const uint8_t rank = composition[pos++];
        std::string s = ComposeArgSpelling(composition, pos);
        s += "[";
        for (uint8_t i = 1; i < rank; ++i) s += ",";
        s += "]";
        return s;
    }
    if (tag == 4) {  //ARG_NESTED: a complete child composition record range
        const uint16_t len = CompositionU16(composition, pos);
        const size_t childEnd = pos + len;
        if (childEnd > composition.size())
            throw std::runtime_error("NLang VM: truncated composition record");
        return ComposeRecordSpelling(composition, pos, childEnd);
    }
    throw std::runtime_error("NLang VM: unknown composition record tag");
}

//One composition range's canonical name: TEMPLATE_HEAD, then argument
//encodings until end.
std::string VmExecutor::ComposeRecordSpelling(
    const std::vector<uint8_t>& composition, size_t& pos, size_t end)
{
    if (pos >= end || composition[pos] != 0)
        throw std::runtime_error("NLang VM: malformed composition record");
    ++pos;
    const uint16_t nameLen = CompositionU16(composition, pos);
    if (pos + nameLen > end)
        throw std::runtime_error("NLang VM: truncated composition record");
    std::string spelling(composition.begin() + static_cast<long>(pos),
                         composition.begin() + static_cast<long>(pos + nameLen));
    pos += nameLen;
    spelling += "<";
    bool first = true;
    while (pos < end) {
        if (!first) spelling += ",";
        spelling += ComposeArgSpelling(composition, pos);
        first = false;
    }
    spelling += ">";
    return spelling;
}

//v0.13.1, 0.13.1a: typeName(T) — read the executing frame's context
//descriptor and take the ordinal-th type argument's canonical name.
//A missing descriptor is a corrupt image (the resolver rejects T reads
//outside generic records), not a user error.
void VmExecutor::OpTypeNameArg(BytecodeReader& reader, uint8_t* locals) {
    uint16_t dst = reader.ReadUint16();
    uint8_t ordinal = reader.ReadByte();
    const TypeArgDesc& arg = ContextTypeArgOf(ordinal);
    const int32_t handle = CreateNewString(CanonicalArgSpelling(arg));
    std::memcpy(locals + dst, &handle, sizeof(handle));
}

//v0.13.1: typeName(Hold<T>) / typeName(T[]) — compose the composition record row's
//spelling against the receiver's instantiation (ARG_THIS steps read
//this) and create the canonical string. No descriptor is interned: only
//object stamping (OP_New) needs one.
void VmExecutor::OpTypeNameCompose(BytecodeReader& reader, uint8_t* locals) {
    uint16_t dst = reader.ReadUint16();
    uint16_t compositionIdx = reader.ReadUint16();
    if (compositionIdx >= m_currModule->descriptorTable.size())
        throw std::runtime_error(
            "NLang VM: invalid descriptor index in typeName");
    const int32_t handle = CreateNewString(ComposeRecordRowSpelling(
        m_currModule->descriptorTable[compositionIdx].composition));
    std::memcpy(locals + dst, &handle, sizeof(handle));
}

//v0.13.20 Task 10 (spec D-9): the open arm of default(T) — materialize
//the documented zero of the ordinal-th type argument's kind into dst
//(u16 dst, u8 ordinal; bit 7 routes the frame cell through
//ContextTypeArgOf). The zero IS the full zero cell for every scalar,
//string and pointer kind (frame cells read zeroed bits as 0, the empty
//string handle, null — the same value an uninitialized slot already
//reads); a struct kind is the one arm that must allocate (the linked
//table row's zero record, nested zero-structs included). K8: same
//lock-free contract as the typeName arms above.
void VmExecutor::OpDefaultTypeParam(BytecodeReader& reader, uint8_t* locals) {
    const uint16_t dst = reader.ReadUint16();
    const TypeArgDesc& arg = ContextTypeArgOf(reader.ReadByte());
    if (arg.resolvedKind != RTK_Struct) {
        std::memset(locals + dst, 0, kFrameSlotBytes);
        return;
    }
    const int32_t handle = AllocStructOnHeap(
        static_cast<uint16_t>(arg.rowRef));
    std::memcpy(locals + dst, &handle, sizeof(handle));
}

} // namespace nlang
