/*---
    VmExecutorOpsDescriptor.cpp — v0.13.1 运行时实例化描述符通道的
    T操作分派臂（D6的==/!=、to-string；Task 6的算术五臂与一元负；
    Task 7的关系四臂）与容器边界归一化对（0.13.1a Task 5）。
    编码契约见CompiledModule.h DescriptorEntry；描述符的组合记录
    拼写族与typeName操作码在VmExecutorOpsCompose.cpp，`as T`机制
    在VmExecutorOpsAsTypeParam.cpp（均为source-size守卫驱动的
    粒度拆分，零行为变化）。
    K8: the arms run lock-free — descriptor reads are benign heap reads
    and CreateNewString takes the intern table's domain lock internally.
---*/
#include "VmExecutor.h"
#include "VmPrimOps.h"
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/RnTypes.h>
#include <cstring>
#include <exception>

namespace nlang {

//v0.13.1 D5: stamp an array allocation's element instantiation
//descriptor on the record's heap slot — the array opcodes' shared tail.
//The stamp rides the same heap-parallel carrier as object descriptors
//(D1: arrays share the heap index space); for an array record the cell
//holds the ELEMENT's descriptor, and the owning allocation always
//resets it first (AllocArrayOnHeap), so a recycled slot never leaks a
//previous tenant's stamp.
void VmExecutor::StampElemDescriptor(int32_t heapIdx, uint16_t descIdx) {
    if (descIdx == 0xFFFF)
        return;
    m_instDescByHeap[static_cast<size_t>(heapIdx)] =
        CastTargetDescriptor(descIdx);
}

//v0.13.1 D5: an array record's element instantiation descriptor — the
//owning record's stamp; a view reads its OWNER's (views validate their
//element kind against the owner at creation, so the owner's element
//descriptor is the view's).
const GenericInstDescriptor* VmExecutor::ArrayElemDescriptorOf(
    int32_t heapIdx) {
    if (m_slotKinds[static_cast<size_t>(heapIdx)] == RTK_ArrayView) {
        const uint8_t rank = static_cast<uint8_t>(
            m_structHeap[static_cast<size_t>(heapIdx)][2]);
        heapIdx = m_structHeap[static_cast<size_t>(heapIdx)][
            ArrayViewTargetCell(rank)];
    }
    return InstDescriptorOf(heapIdx);
}

//v0.13.1 D6, 0.13.1a: the shared context-argument resolution of the T
//opcodes — the executing frame's descriptor cell's ordinal-th type
//argument names the kind this execution dispatches on. A missing
//descriptor (erased-row degradation) or an out-of-range ordinal is a
//named runtime error, not a corrupt image: 0.13.1a lets signatures
//mention T in places the resolver cannot prove instantiated.
//v0.13.20 Task 5: ordinal bit 7 routes the read — plain ordinals stay
//on the owner-context cell, bit-7 ordinals (stripped) read the frame's
//method-own cell. The per-table ordinal domain caps at
//kMaxGenericTypeParams (127), so the bit never carries arity.
const TypeArgDesc& VmExecutor::ContextTypeArgOf(uint8_t ordinal) {
    const GenericInstDescriptor* desc = (ordinal & kTypeArgOwnSlotBit)
        ? ContextOwnDescOf() : ContextInstDescOf();
    ordinal &= kTypeArgOwnSlotMask;
    if (!desc || ordinal >= desc->TypeArgs().size())
        throw std::runtime_error(
            "NLang VM: generic operation without an instance context");
    return desc->TypeArgs()[ordinal];
}

//v0.13.1 D6: two T-typed slot values under the resolved argument kind —
//each kind mirrors its dedicated opcode's semantics exactly (scalar
//inline cells, OP_Eq_str content, OP_Eq_struct field value, func record
//content, class/array handle identity), so a T comparison always agrees
//with the same comparison written on the instantiated type.
bool VmExecutor::TypeArgValuesEqual(const TypeArgDesc& arg,
                                    const uint8_t* lhs,
                                    const uint8_t* rhs) {
    int32_t lh, rh;
    std::memcpy(&lh, lhs, sizeof(lh));
    std::memcpy(&rh, rhs, sizeof(rh));
    //8-byte scalar rows decide on both cells: values can share the low
    //cell while differing in the high cell (1.0 vs 2.0, 2^32 vs 2^33),
    //so the low-cell identity fast path below must not settle them.
    const int scalarRow = ScalarPrimIndexOfRtk(arg.resolvedKind);
    const bool wideScalar = scalarRow >= 0
        && kScalarPrims[scalarRow].slotWidth >= 8;
    //Identity fast path (also settles null == null for every kind before
    //the heap-reading comparators — OpStructEquality's null rule).
    if (lh == rh && !wideScalar)
        return true;
    if (scalarRow >= 0) {
        //Inline cells: narrow rows hold the value-extended low cell (the
        //OpBox/BoxedValuesEqual convention); 8-byte rows carry the high
        //cell too. Raw-cell compare — the family's float rule.
        if (lh != rh)
            return false;
        if (!wideScalar)
            return true;
        int32_t lhi, rhi;
        std::memcpy(&lhi, lhs + 4, sizeof(lhi));
        std::memcpy(&rhi, rhs + 4, sizeof(rhi));
        return lhi == rhi;
    }
    switch (arg.resolvedKind) {
    case RTK_String:
        return StringsEqual(lh, rh);
    case RTK_Struct:
        return StructValuesEqual(lh, rh);
    case RTK_Func:
        return FuncRecordValuesEqual(lh, rh);
    case RTK_Class:
    case RTK_Interface:
    case RTK_Array:
        //Handle identity — the container indexOf rule. An interface-
        //typed T slot holds the implementor's handle (v0.13.16 Task 6's
        //native interface kind lands here, not the default throw).
        return false;  //lh != rh already settled above
    default:
        throw std::runtime_error(
            "NLang VM: equality on an unsupported type argument");
    }
}

//v0.13.1 D6, 0.13.1a: OP_Eq_T/OP_Ne_T — dispatch on the frame context's
//type argument kind. The null-literal side (0xFFFF, no slot) takes the
//kind's
//reference null test: handle kinds compare the other side against 0
//exactly as their dedicated opcodes' null comparisons do (string rides
//StringsEqual, the `s == null` rule), and a scalar kind is never null —
//a zero value is a value, not a null.
void VmExecutor::OpTypeParamEquality(BytecodeReader& reader,
                                     uint8_t* locals, OpCode op) {
    const bool bNeg = (op == OpCode::OP_Ne_T);
    const uint16_t dst = reader.ReadUint16();
    const uint16_t ordinal = reader.ReadUint16();
    const uint16_t lhs = reader.ReadUint16();
    const uint16_t rhs = reader.ReadUint16();
    const TypeArgDesc& arg =
        ContextTypeArgOf(static_cast<uint8_t>(ordinal));
    bool bEqual;
    if (lhs == 0xFFFF || rhs == 0xFFFF) {
        const uint8_t* other =
            (lhs == 0xFFFF) ? locals + rhs : locals + lhs;
        int32_t handle;
        std::memcpy(&handle, other, sizeof(handle));
        if (ScalarPrimIndexOfRtk(arg.resolvedKind) >= 0)
            bEqual = false;
        else if (arg.resolvedKind == RTK_String)
            bEqual = StringsEqual(handle, 0);
        else
            bEqual = (handle == 0);
    } else {
        bEqual = TypeArgValuesEqual(arg, locals + lhs, locals + rhs);
    }
    const int32_t r = ((bEqual != bNeg) ? 1 : 0);
    std::memcpy(locals + dst, &r, sizeof(r));
}

//v0.13.19 D-3 (Task 6): OP_Add_T/OP_Sub_T/OP_Mul_T/OP_Div_T/OP_Mod_T —
//the kind-dispatched arithmetic on a number-constrained T. Each kind's
//arm IS its dedicated opcode's registry row impl (same-value by
//construction: narrow rows wrap in-domain, DivImpl routes the
//signed-min / -1 point through the unsigned carrier, ModInt answers
//MIN % -1 = 0), so a T arithmetic always agrees with the same
//expression written on the instantiated type. The row impls fold
//dst = dst <op> rhs, so the lhs rides the whole-slot copy first
//(dst and lhs alias on the emitted shape — the guard keeps the copy
//legal); narrow rows re-extend the low cell afterwards, the T-slot
//representation TypeArgValuesEqual and the box family read (the
//concrete casts re-read just the carrier byte, so the extension is
//invisible outside T slots). Div/Mod keep the concrete catchable
//zero-divisor exception; a kind outside the numeric registry rows
//cannot reach a body the resolver admitted (the number constraint
//holds at every instantiation) — a corrupt image, the host-level
//named failure like the equality family's default arm.
void VmExecutor::OpTypeParamArithmetic(BytecodeReader& reader,
                                       uint8_t* locals, OpCode op) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t ordinal = reader.ReadUint16();
    const uint16_t lhs = reader.ReadUint16();
    const uint16_t rhs = reader.ReadUint16();
    const TypeArgDesc& arg =
        ContextTypeArgOf(static_cast<uint8_t>(ordinal));
    const int row = ScalarPrimIndexOfRtk(arg.resolvedKind);
    PrimBinFn fn = nullptr;
    if (row >= 0) {
        switch (op) {
        case OpCode::OP_Add_T: fn = kAddTable[row]; break;
        case OpCode::OP_Sub_T: fn = kSubTable[row]; break;
        case OpCode::OP_Mul_T: fn = kMulTable[row]; break;
        case OpCode::OP_Div_T: fn = kDivTable[row]; break;
        case OpCode::OP_Mod_T: fn = kModTable[row]; break;
        default: break;
        }
    }
    if (!fn)
        throw std::runtime_error(
            "NLang VM: arithmetic on an unsupported type argument");
    if ((op == OpCode::OP_Div_T || op == OpCode::OP_Mod_T)
            && SlotIsZeroDivisor(row, locals + rhs))
        RaiseNlangException(m_divZeroExcClassIdx,
            op == OpCode::OP_Div_T
                ? "NLang VM: division by zero"
                : "NLang VM: modulo by zero");
    if (dst != lhs)
        std::memcpy(locals + dst, locals + lhs, kFrameSlotBytes);
    fn(locals + dst, locals + rhs);
    if (kScalarPrims[row].slotWidth < 4) {
        const int32_t cell =
            static_cast<int32_t>(ReadScalarAsInt64(row, locals + dst));
        std::memcpy(locals + dst, &cell, sizeof(cell));
    }
}

//v0.13.19 D-3 (Task 6): OP_Neg_T — the unary-minus arm of the family
//above: kNegTable's row impl (signed rows route through the unsigned
//carrier — INT_MIN wraps to itself; the unsigned rows are the plain
//modular negation, rev11), the operand rides the whole-slot copy, and
//narrow rows re-extend the low cell. No rhs, no zero-divisor point.
void VmExecutor::OpTypeParamNegate(BytecodeReader& reader,
                                  uint8_t* locals) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t ordinal = reader.ReadUint16();
    const uint16_t lhs = reader.ReadUint16();
    const TypeArgDesc& arg =
        ContextTypeArgOf(static_cast<uint8_t>(ordinal));
    const int row = ScalarPrimIndexOfRtk(arg.resolvedKind);
    const PrimNegFn fn = (row >= 0) ? kNegTable[row] : nullptr;
    if (!fn)
        throw std::runtime_error(
            "NLang VM: negation on an unsupported type argument");
    if (dst != lhs)
        std::memcpy(locals + dst, locals + lhs, kFrameSlotBytes);
    fn(locals + dst);
    if (kScalarPrims[row].slotWidth < 4) {
        const int32_t cell =
            static_cast<int32_t>(ReadScalarAsInt64(row, locals + dst));
        std::memcpy(locals + dst, &cell, sizeof(cell));
    }
}

//v0.13.19 D-3 (Task 7): OP_Lt_T/OP_Le_T/OP_Gt_T/OP_Ge_T — the
//kind-dispatched relational comparison on an ordered-family-
//constrained T (the number family's kinds are inside ordered, so
//number-constrained bodies dispatch here too). The arm indexes the
//CONCRETE comparison primitives by the resolved kind — same-value by
//construction: scalar and char rows through OP_Cmp's kCmpTable rows
//(char by its uint32 code point, the float rows keeping the concrete
//NaN order), string through the OP_Less_str family's comparison
//(StrVal byte order; a null handle reads "" like the concrete
//handlers). The verdict is the concrete bool pattern (int32 0/1)
//written to dst — the precedented binary-tail shape (the caller emits
//dst == lhs): the handler reads lhs/rhs in full before writing the
//verdict, so the alias never observes a half-written result (no
//in-place fold). A kind outside the ordered face at runtime (bool
//carries no relational row; class/struct/array/func are not scalars)
//cannot reach a body the resolver admitted (the family constraint
//holds at every instantiation) — a corrupt image, the host-level
//named failure like the equality family's default arm.
void VmExecutor::OpTypeParamRelational(BytecodeReader& reader,
                                       uint8_t* locals, OpCode op) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t ordinal = reader.ReadUint16();
    const uint16_t lhs = reader.ReadUint16();
    const uint16_t rhs = reader.ReadUint16();
    const TypeArgDesc& arg =
        ContextTypeArgOf(static_cast<uint8_t>(ordinal));
    int32_t r;
    if (arg.resolvedKind == RTK_String) {
        int32_t hA, hB;
        std::memcpy(&hA, locals + lhs, sizeof(hA));
        std::memcpy(&hB, locals + rhs, sizeof(hB));
        const std::string& sA = StrVal(hA);
        const std::string& sB = StrVal(hB);
        switch (op) {
        case OpCode::OP_Lt_T: r = sA <  sB ? 1 : 0; break;
        case OpCode::OP_Le_T: r = sA <= sB ? 1 : 0; break;
        case OpCode::OP_Gt_T: r = sA >  sB ? 1 : 0; break;
        default:              r = sA >= sB ? 1 : 0; break;
        }
    } else {
        //kCmpTable's row layout: 0 <, 1 <=, 2 >, 3 >= — OP_Cmp's rows.
        const int cmpOp = op == OpCode::OP_Lt_T ? 0
            : op == OpCode::OP_Le_T ? 1
            : op == OpCode::OP_Gt_T ? 2 : 3;
        const int row = ScalarPrimIndexOfRtk(arg.resolvedKind);
        const PrimCmpFn fn = (row >= 0) ? kCmpTable[cmpOp][row]
                                        : nullptr;
        if (!fn)
            throw std::runtime_error(
                "NLang VM: relational comparison on an unsupported "
                "type argument");
        r = fn(locals + lhs, locals + rhs);
    }
    const int32_t verdict = r ? 1 : 0;
    std::memcpy(locals + dst, &verdict, sizeof(verdict));
}

//v0.13.21 Task 6: OP_BitAnd_T/OP_BitXor_T/OP_BitOr_T — the T bitwise
//family, the arithmetic arm's exact shape over the CONCRETE bitwise
//tables (kBitAndTable family — the rows OP_BitAnd dispatches). result
//= T per D-3: the row impl folds dst in place, narrow rows re-extend
//the low cell. A float/double instantiation has no bitwise row — the
//family defines the closed face, so the failure is the CONCRETE
//family's named error through the same catchable channel (the OpBitOp
//guard's message), not a corrupt-image throw: the constraint admits
//the instantiation, the capability is the gap.
void VmExecutor::OpTypeParamBitwise(BytecodeReader& reader,
                                    uint8_t* locals, OpCode op) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t ordinal = reader.ReadUint16();
    const uint16_t lhs = reader.ReadUint16();
    const uint16_t rhs = reader.ReadUint16();
    const TypeArgDesc& arg =
        ContextTypeArgOf(static_cast<uint8_t>(ordinal));
    const int row = ScalarPrimIndexOfRtk(arg.resolvedKind);
    const PrimBinFn fn = (row >= 0)
        ? (op == OpCode::OP_BitAnd_T ? kBitAndTable[row]
            : op == OpCode::OP_BitXor_T ? kBitXorTable[row]
                                        : kBitOrTable[row])
        : nullptr;
    if (!fn)
        RaiseNlangException(m_exceptionClassIdx,
            "NLang VM: bitwise op on unsupported kind");
    if (dst != lhs)
        std::memcpy(locals + dst, locals + lhs, kFrameSlotBytes);
    fn(locals + dst, locals + rhs);
    if (kScalarPrims[row].slotWidth < 4) {
        const int32_t cell =
            static_cast<int32_t>(ReadScalarAsInt64(row, locals + dst));
        std::memcpy(locals + dst, &cell, sizeof(cell));
    }
}

//v0.13.21 Task 6: OP_BitNot_T — the complement arm of the family
//above: kBitNotTable's row impl, the same closed-face failure channel.
void VmExecutor::OpTypeParamBitNot(BytecodeReader& reader,
                                   uint8_t* locals) {
    const uint16_t dst = reader.ReadUint16();
    const uint16_t ordinal = reader.ReadUint16();
    const uint16_t lhs = reader.ReadUint16();
    const TypeArgDesc& arg =
        ContextTypeArgOf(static_cast<uint8_t>(ordinal));
    const int row = ScalarPrimIndexOfRtk(arg.resolvedKind);
    const PrimNegFn fn = (row >= 0) ? kBitNotTable[row] : nullptr;
    if (!fn)
        RaiseNlangException(m_exceptionClassIdx,
            "NLang VM: bitwise op on unsupported kind");
    if (dst != lhs)
        std::memcpy(locals + dst, locals + lhs, kFrameSlotBytes);
    fn(locals + dst);
    if (kScalarPrims[row].slotWidth < 4) {
        const int32_t cell =
            static_cast<int32_t>(ReadScalarAsInt64(row, locals + dst));
        std::memcpy(locals + dst, &cell, sizeof(cell));
    }
}

//v0.13.1 D6: the kind's own to-string on the accumulator's T value —
//scalars through the registry renderer (the OP_Prim_to_str body), a
//string value is already the result, and handle kinds render through
//the shared FormatHeapValue walk (list/dict formats, the class's
//virtual toString, "<struct>", the array bracket walk, "<null>").
void VmExecutor::OpTypeArgToStr(BytecodeReader& reader,
                                const uint8_t* locals, uint8_t* pResult) {
    const TypeArgDesc& arg = ContextTypeArgOf(reader.ReadByte());
    if (arg.resolvedKind == RTK_String)
        return;
    if (int row = ScalarPrimIndexOfRtk(arg.resolvedKind); row >= 0) {
        std::string s = RnBuiltinDataType::InstanceOf(
            kScalarPrims[row].kind)->ValueToString(pResult);
        const int32_t handle = CreateNewString(std::move(s));
        std::memcpy(pResult, &handle, sizeof(handle));
        return;
    }
    int32_t heapIdx;
    std::memcpy(&heapIdx, pResult, sizeof(heapIdx));
    const int32_t handle = CreateNewString(FormatHeapValue(heapIdx, 0));
    std::memcpy(pResult, &handle, sizeof(handle));
}

//0.13.1a Task 5: the erased-container boundary of a generic body — the
//uniform-T-representation invariant. In a T-typed frame a value is raw
//iff the descriptor's kind is scalar, while List/Dict/Channel store
//every element as a heap handle. Where the static boxing plan cannot
//resolve the tag (the receiver's type argument is the calling body's
//own placeholder), these opcodes let the executing frame's descriptor
//decide: scalar kinds cross the boundary through the box (the
//OpBox/OpUnbox mechanics under the descriptor's own tag), reference
//kinds pass through unchanged (the handle is the stored form).
//The descriptor-dispatched boundary pair mirrors the compiler's boxing
//domain (BoxingTagFor): registry scalar rows AND string (the boxed-
//string carrier tag, RTK_String) cross via the box mechanics; every
//reference kind (class/interface/struct/array/func) is already stored
//as its heap handle and passes through. Enums resolve to RTK_Int32 and
//ride that row (the enum≡int32 convention).
//v0.13.15 D-K: a STRUCT binding still passes through here — the
//erased element form of a struct T is the raw record handle, uniform
//with the static container path (which plans no box for struct
//elements). The Object entry's box for a struct binding is a DIFFERENT
//site with its own opcode (OP_Box_ObjectTypeArg): one frame argument
//feeds both channels, but the two boundaries keep opposite struct
//policies by design.
inline bool BoundaryKindBoxes(uint8_t rtk) {
    return ScalarPrimIndexOfRtk(rtk) >= 0 || rtk == RTK_String;
}

void VmExecutor::OpBoxTypeArg(BytecodeReader& reader, uint8_t* pResult) {
    const TypeArgDesc& arg = ContextTypeArgOf(reader.ReadByte());
    if (!BoundaryKindBoxes(arg.resolvedKind))
        return;  //a reference element is already the stored form
    BoxAccumulatorAs(arg.resolvedKind, pResult);
}

void VmExecutor::OpUnboxTypeArg(BytecodeReader& reader, uint8_t* pResult) {
    const TypeArgDesc& arg = ContextTypeArgOf(reader.ReadByte());
    if (!BoundaryKindBoxes(arg.resolvedKind))
        return;  //a reference element passes through as the handle
    UnboxAccumulatorAs(arg.resolvedKind, pResult);
}

//v0.13.15 D-K: the generic-body Object entry — a T-typed value (the
//frame's own placeholder) flowing into an Object slot. The executing
//frame's ordinal-th type argument decides the normalization: scalar and
//string bindings box through the shared mechanics, a STRUCT binding
//boxes as an independent deep copy (the Object form of a struct is the
//box — raw record handles are not legal Object values), and the other
//reference kinds pass the handle through (a class instance, interface
//implementor, array or
//func handle IS its Object form). NOT the erased-container boundary:
//that channel is OP_Box_TypeArg, where struct elements stay raw
//records — the two sites share no runtime context, so a shared opcode
//could not serve both policies.
void VmExecutor::OpBoxObjectTypeArg(BytecodeReader& reader,
                                     uint8_t* pResult) {
    const TypeArgDesc& arg = ContextTypeArgOf(reader.ReadByte());
    if (arg.resolvedKind == RTK_Struct) {
        BoxStructAccumulator(pResult);
        return;
    }
    if (!BoundaryKindBoxes(arg.resolvedKind))
        return;  //class/array/func: the handle is the Object form
    BoxAccumulatorAs(arg.resolvedKind, pResult);
}

} // namespace nlang
