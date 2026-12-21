/*---
    EmitExprCast.cpp — 转型表达式发射：cast与as。
    从 VmBackend.cpp 抽取（2026-09-25 可维护性重构，零行为变化）；
    下标表达式已拆至EmitContainerSubscript.cpp（2026-11-09）；
    the four boxing/unboxing emitters moved to EmitExprCastBox.cpp
    (2026-12-01).
---*/
#include "VmBackend.h"
#include <nlang/compiler/BuildEnvironment.h>
#include "EmitPrimOps.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnStatements.h>
#include <nlang/compiler/SnExtraTypes.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/runtime/NodeConsts.h>
#include <cassert>
#include <map>
#include <unordered_set>

namespace nlang {

//Cast arm: enum → string emits OP_Enum_to_str (preserves enum identity
//for name lookup). Returns true when it fired.
bool VmBackend::EmitCastEnumToString(SnCastExpr& cast, NodeKind srcKind,
    SnField* sourceType, BytecodeEmitter& emitter, uint16_t resultOffset) {
    //Two detection paths:
    // (a) srcKind == NK_EnumDecl — explicit enum-typed variable cast
    //     (e.g. `(Color) c` where c is some int).
    // (b) Source expression's Field() is SnEnumMember — enum literal
    //     access like Color.Red wrapped by binary strengthening.
    //     EvalDataType is NK_Int32 here (SnEnumMember::EvalDataType
    //     returns NK_Int32), so srcKind is NK_Int32 — we must walk
    //     the Field() chain to discover the enum decl.
    SnEnumDecl* pEnumDecl = nullptr;
    if (srcKind == NK_EnumDecl) {
        pEnumDecl = static_cast<SnEnumDecl*>(sourceType);
    } else {
        //Try Field() chain on source expression.
        auto srcExprKind = cast.Source()->Kind();
        if (srcExprKind == NK_MemberExpr
            || srcExprKind == NK_IdentifierExpr)
        {
            auto& srcFieldExpr = static_cast<SnFieldExpr&>(
                *cast.Source());
            auto* srcField = srcFieldExpr.Field();
            if (srcField
                && srcField->Kind() == NK_EnumMember)
            {
                pEnumDecl = static_cast<SnEnumDecl*>(
                    srcField->Parent());
            }
        }
    }
    if (pEnumDecl) {
        //EnumSlotFor: own enums resolve through the table (a miss throws
        //— the resolver bound an enum the registration never saw), a
        //cross-unit enum lands as a placeholder the linker resolves.
        //The old direct m_enumIndexMap probe degraded foreign enums to
        //the numeric int->string spelling.
        emitter.Emit(OpCode::OP_Enum_to_str);
        emitter.EmitUint16(static_cast<uint16_t>(
            EnumSlotFor(*pEnumDecl)));
        emitter.Emit(OpCode::OP_Assign);
        emitter.EmitUint16(resultOffset);
        return true;
    }
    return false;
}

//Cast arm: func → string renders the handle via OP_Func_to_str.
void VmBackend::EmitCastFuncToString(BytecodeEmitter& emitter,
                                     uint16_t resultOffset) {
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_Func_to_str);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
}

//Cast arm: type parameter → string converts the accumulator's value
//through the receiver's instantiation kind (v0.13.1 D6) — same
//pResult shape as the func arm.
void VmBackend::EmitCastTypeArgToString(BytecodeEmitter& emitter,
                                        uint16_t resultOffset,
                                        uint8_t ordinal) {
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_TypeArg_to_str);
    emitter.EmitByte(ordinal);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
}

//Cast arm: `x as T` — the accumulator's value is re-kindled through the
//receiver's ordinal-th type argument (v0.13.1 D6). The opcode reads
//pResult in and out: a mismatch raises the catchable InvalidCastException,
//null and passing values stay (the assign writes the result slot back).
void VmBackend::EmitAsTypeParamOp(BytecodeEmitter& emitter,
                                  uint16_t resultOffset, uint8_t ordinal) {
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_As_TypeParam);
    emitter.EmitByte(ordinal);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
}

//Cast arm: class → string emits a virtual toString() call — copy
//resultOffset → callParamBase[0], OP_CallMethod by name, copy back.
void VmBackend::EmitCastClassToString(BytecodeEmitter& emitter,
                                      uint16_t resultOffset) {
    emitter.Emit(OpCode::OP_VarLocal);
    emitter.EmitUint16(resultOffset);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(m_currFunc->callParamBase);
    uint16_t nameIdx = AddStringConstant("toString");
    emitter.Emit(OpCode::OP_CallMethod);
    emitter.EmitUint16(nameIdx);
    emitter.EmitUint16(m_currFunc->callParamBase);
    //v0.13.20 Task 5: method-own operand — the Object toString never has
    //one; the op's stride widened to three words.
    emitter.EmitUint16(kInstDescNone);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
}

//Cast arm: array → string emits OP_Array_to_str (Array is a VM primitive,
//not a class, so OP_CallMethod doesn't apply).
void VmBackend::EmitCastArrayToString(BytecodeEmitter& emitter,
                                      uint16_t resultOffset) {
    //A member-source emit ends in OP_LoadField, which
    //writes the slot but leaves the accumulator stale.
    EmitPResultRefresh(emitter, resultOffset);
    emitter.Emit(OpCode::OP_Array_to_str);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
}

//Cast arm: NK_ClassDecl sources to string, in the mandatory precedence
//order — func handle render first (a handle's slot[0] is a function
//index the virtual toString dispatch would misread as a class index),
//then the v0.13.1 D6 type-parameter kind dispatch (a placeholder is an
//NK_ClassDecl with no virtual toString; the kind decides at runtime
//between the scalar registry render, the string itself, and the heap
//value walk), then the Phase 8e-9b virtual toString() call.
bool VmBackend::EmitCastClassSourceToString(SnCastExpr& cast,
                                            SnField* sourceType,
                                            BytecodeEmitter& emitter,
                                            uint16_t resultOffset) {
    if (static_cast<SnClassDecl*>(
            cast.Source()->EvalDataType())->IsFuncType()) {
        EmitCastFuncToString(emitter, resultOffset);
        return true;
    }
    if (static_cast<SnClassDecl*>(sourceType)->IsTypeParamPlaceholder()) {
        EmitCastTypeArgToString(emitter, resultOffset,
            TypeParamOrdinalEncodedOfType(*sourceType));
        return true;
    }
    EmitCastClassToString(emitter, resultOffset);
    return true;
}

//Cast arm: to-string special cases (enum/class-family/array), each
//reporting whether it emitted so the caller returns before the enum→int
//collapse in EmitCastNumericOrStringOp.
bool VmBackend::EmitCastToStringOp(SnCastExpr& cast, NodeKind srcKind,
                                   NodeKind dstKind, SnField* sourceType,
                                   BytecodeEmitter& emitter,
                                   uint16_t resultOffset) {
    //Enum → string MUST be checked before collapsing enum to int below,
    //otherwise OP_Prim_to_str would fire and produce a numeric string
    //instead of the value name.
    if (dstKind == NK_String) {
        if (EmitCastEnumToString(cast, srcKind, sourceType, emitter,
                                 resultOffset))
            return true;
        if (srcKind == NK_ClassDecl
            && EmitCastClassSourceToString(cast, sourceType, emitter,
                                           resultOffset))
            return true;
        //Phase 9b-pre: array → string emits OP_Array_to_str (Array is a
        //VM primitive, not a class, so OP_CallMethod doesn't apply).
        //Array-ness keys on the source expression's array-valued
        //property (the resolver's single channel) — identifier and
        //member sources, invoke results, new-array expressions and
        //container element reads alike. The old Kind/Field() test
        //missed every non-lvalue shape, which then fell through to
        //the Int32→String arm and printed the raw handle index.
        if (cast.Source()->IsArrayValued()) {
            EmitCastArrayToString(emitter, resultOffset);
            return true;
        }
        //A struct value renders through the same kind-immediate opcode:
        //RTK_Struct tells the VM to walk the record via RenderStructValue.
        if (srcKind == NK_StructDecl) {
            EmitPResultRefresh(emitter, resultOffset);
            emitter.Emit(OpCode::OP_Prim_to_str);
            emitter.EmitByte(RTK_Struct);
            emitter.Emit(OpCode::OP_Assign);
            emitter.EmitUint16(resultOffset);
            return true;
        }
    }
    return false;
}

//Cast arm: numeric and primitive→string conversions after the enum
//kinds have collapsed to int. 0.7.5: both shapes ride the
//kind-immediate family — OP_PrimCast for EVERY scalar pair the
//resolver lets through implicitly (the int32↔float special case
//generalized: CommonNumericType widenings like int32→long and
//constant-fit narrowings like int32→byte land here too), OP_Prim_to_str
//for the →string coercion.
void VmBackend::EmitCastNumericOrStringOp(NodeKind srcKind, NodeKind dstKind,
                                          BytecodeEmitter& emitter,
                                          uint16_t resultOffset) {
    if (dstKind == NK_String) {
        //Phase 8e-9a: scalar → string coercion for `int + string` etc.
        EmitPResultRefresh(emitter, resultOffset);
        EmitPrimToStr(emitter, srcKind);
        emitter.Emit(OpCode::OP_Assign);
        emitter.EmitUint16(resultOffset);
    } else if (IsScalarCastPair(srcKind, dstKind)) {
        EmitPResultRefresh(emitter, resultOffset);
        EmitPrimCast(emitter, srcKind, dstKind);
        emitter.Emit(OpCode::OP_Assign);
        emitter.EmitUint16(resultOffset);
    }
}

void VmBackend::Access(SnCastExpr& expr) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
    uint16_t resultOffset = m_resultOffset;
        auto& cast = static_cast<SnCastExpr&>(expr);
        EmitExpression(*cast.Source(), emitter, resultOffset);

        //Phase 8e-1: TCK_Box — primitive → Object implicit boxing.
        //The cast kind was computed by CastInfo when source was primitive
        //and target was Object. Emit OP_Box with the source's type tag
        //(RTK_Int32/RTK_Float/RTK_String) so the VM knows what to wrap.
        if (cast.CastKind() == TCK_Box) {
            EmitCastBoxOp(cast, emitter, resultOffset);
            return;
        }

        auto* targetType = cast.Target();
        auto* sourceType = cast.Source()->EvalDataType();
        if (sourceType && targetType) {
            NodeKind srcKind = sourceType->Kind();
            NodeKind dstKind = targetType->Kind();
            if (EmitCastToStringOp(cast, srcKind, dstKind, sourceType,
                                   emitter, resultOffset)) {
                return;
            }
            srcKind = CastOperandKind(srcKind);
            dstKind = CastOperandKind(dstKind);
            EmitCastNumericOrStringOp(srcKind, dstKind, emitter, resultOffset);
        }
        return;
}

//As arm: TCK_Downcast — target is a subclass, emit OP_CheckCast classIdx.
//v0.13.1: a generic-instantiation target also names its descriptor row
//(the row check alone cannot tell Box<int> from Box<string> — one erased
//row per template); non-instantiations carry the 0xFFFF sentinel, and
//composition record rows compose against the receiver at run time like OP_New.
void VmBackend::EmitAsDowncastOp(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                                 uint16_t resultOffset) {
    auto* targetType = asExpr.ResolvedTarget();
    uint16_t classIdx = 0;
    uint16_t descIdx = kNoInstDescriptor;
    if (targetType && targetType->Kind() == NK_ClassDecl) {
        //Per-unit: own/builtin classes resolve through the table lookup;
        //a cross-unit class becomes an import placeholder slot.
        classIdx = static_cast<uint16_t>(
            ClassSlotFor(static_cast<SnClassDecl&>(*targetType)));
        descIdx = DescriptorIndexFor(
            static_cast<SnClassDecl&>(*targetType));
    }
    emitter.Emit(OpCode::OP_CheckCast);
    emitter.EmitUint16(classIdx);
    emitter.EmitUint16(descIdx);
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
}

//As arm: the scalar conversion arms — TCK_Explicit narrowing (0.7.5:
//C# unchecked semantics, truncation for float→int, wrap for wide→narrow
//integers) and, since 0.13.11, TCK_Auto widenings spelled with `as`. Both
//ride the kind-immediate OP_PrimCast. The enum collapse is mandatory
//here: the resolver decided the kind through CastOperandKind, so an
//unfolded enum operand would find no conversion op and break codegen.
//False = operand/target are not both scalars (the caller tries its next
//arm, and ultimately throws the invariant break).
bool VmBackend::EmitAsPrimCastOp(SnAsExpr& asExpr,
                                 BytecodeEmitter& emitter,
                                 uint16_t resultOffset) {
    auto* srcType = asExpr.Operand()->EvalDataType();
    auto* tgtType = asExpr.ResolvedTarget();
    if (!srcType || !tgtType
        || !IsScalarCastPair(srcType->Kind(), tgtType->Kind())) {
        return false;
    }
    EmitPResultRefresh(emitter, resultOffset);
    EmitPrimCast(emitter, CastOperandKind(srcType->Kind()),
                 CastOperandKind(tgtType->Kind()));
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
    return true;
}

//As arm: `f as string` — a TCK_Auto edge the resolver grants only to a
//function-handle source. Returns true when OP_Func_to_str was emitted.
bool VmBackend::EmitAsFuncToString(SnAsExpr& asExpr, BytecodeEmitter& emitter,
                                   uint16_t resultOffset) {
    auto* srcType = asExpr.Operand()->EvalDataType();
    if (srcType && srcType->Kind() == NK_ClassDecl
        && static_cast<SnClassDecl*>(srcType)->IsFuncType()) {
        EmitPResultRefresh(emitter, resultOffset);
        emitter.Emit(OpCode::OP_Func_to_str);
        emitter.Emit(OpCode::OP_Assign);
        emitter.EmitUint16(resultOffset);
        return true;
    }
    return false;
}

//v0.13.1 D6: the type-parameter-target intercept of `as` — the same
//placeholder (T as T) is compile-time identity (the value already sits
//in the result slot); every admitted source emits OP_As_TypeParam on
//the accumulator. Returns true when the cast was consumed here.
bool VmBackend::EmitAsTypeParamTarget(SnAsExpr& asExpr,
                                      BytecodeEmitter& emitter,
                                      uint16_t resultOffset) {
    auto* pTarget = asExpr.ResolvedTarget();
    if (!(pTarget && pTarget->Kind() == NK_ClassDecl
        && static_cast<SnClassDecl*>(pTarget)->IsTypeParamPlaceholder()))
        return false;
    if (asExpr.Operand()->EvalDataType() == pTarget)
        return true;
    EmitAsTypeParamOp(emitter, resultOffset,
        TypeParamOrdinalEncodedOfType(*pTarget));
    return true;
}

//The per-kind emission arms of `as` — returns false for an uncovered
//kind pair (the caller throws the invariant break).
bool VmBackend::EmitAsCastKindOp(SnAsExpr& asExpr, TypeCastKind kind,
                                 BytecodeEmitter& emitter,
                                 uint16_t resultOffset) {
    if (kind == TCK_Same) {
        //v0.12.7: the boundary rank check; null passes through.
        EmitArrayRankBoundary(asExpr.ResolvedTarget(),
                              asExpr.Operand(), resultOffset, emitter);
        return true;
    }
    if (kind == TCK_Box) {
        EmitAsBoxOp(asExpr, emitter, resultOffset);
        return true;
    }
    if (kind == TCK_Unbox) {
        EmitAsUnboxOp(asExpr, emitter, resultOffset);
        return true;
    }
    if (kind == TCK_Downcast) {
        //v0.12.7 Task 5: array token target checks type identity.
        if (EmitAsArrayDowncastOp(asExpr.ResolvedTarget(),
                                  resultOffset, emitter))
            return true;
        //v0.13.15 Task 11: the Object-slot outbound pair — an
        //interface target walks the chain's implements edges; a func
        //target matches the record against the TypeDesc constant pool.
        if (EmitAsInterfaceDowncastOp(asExpr, emitter, resultOffset))
            return true;
        if (EmitAsFuncDowncastOp(asExpr, emitter, resultOffset))
            return true;
        EmitAsDowncastOp(asExpr, emitter, resultOffset);
        return true;
    }
    if (kind == TCK_Explicit) {
        //Uncovered kind pair — the caller throws the invariant break.
        return EmitAsPrimCastOp(asExpr, emitter, resultOffset);
    }
    if (kind == TCK_Auto) {
        //Two TCK_Auto edges reach codegen: a scalar widening spelled with
        //`as` (0.13.11, PrimCast) and `f as string` (Phase 13, the handle
        //renders as "func <name>"). PrimCast declines the handle because
        //a function reference is not a scalar.
        if (EmitAsPrimCastOp(asExpr, emitter, resultOffset))
            return true;
        return EmitAsFuncToString(asExpr, emitter, resultOffset);
    }
    return false;
}

//v0.14.31: a value-typed operand's `is` verdict is fully known here —
//value types are final, so the answer is exact type identity. Reference
//operands stay dynamic (a subclass or a second interface can make an
//unrelated-looking pairing true). Returns false when the operand needs
//the runtime opcode.
static bool StaticIsVerdict(SnField* pSrc, SnField* pTgt, bool& verdict) {
    const NodeKind srcKind = pSrc->Kind();
    if (srcKind == NK_ClassDecl || srcKind == NK_InterfaceDecl
        || srcKind == NK_ArrayTypeToken)
        return false;
    const NodeKind tgtKind = pTgt->Kind();
    if (tgtKind == NK_ClassDecl || tgtKind == NK_InterfaceDecl
        || tgtKind == NK_ArrayTypeToken) {
        verdict = false;
        return true;
    }
    if (srcKind == NK_String || tgtKind == NK_String ||
        srcKind == NK_StructDecl || tgtKind == NK_StructDecl ||
        srcKind == NK_EnumDecl || tgtKind == NK_EnumDecl) {
        verdict = srcKind == tgtKind && (srcKind == NK_String || pSrc == pTgt);
        return true;
    }
    verdict = srcKind == tgtKind;
    return true;
}

//Phase 8e-1.5: `expr as T` runtime-checked cast. Valid kinds:
//TCK_Same (no-op; v0.12.7 adds the array rank boundary), TCK_Box,
//TCK_Unbox, TCK_Downcast (ancestor→subclass), TCK_Explicit, TCK_Auto for
//a scalar pair (0.13.11) or a func→string render; v0.13.1 D6 adds the
//type-parameter target (the runtime kind decides).
void VmBackend::Access(SnAsExpr& expr) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
    uint16_t resultOffset = m_resultOffset;
    auto& asExpr = static_cast<SnAsExpr&>(expr);
    if (asExpr.IsTypeTest()) {
        bool verdict = false;
        if (StaticIsVerdict(asExpr.Operand()->EvalDataType(),
                asExpr.ResolvedTarget(), verdict)) {
            emitter.Emit(OpCode::OP_ConstInt32);
            emitter.EmitInt32(verdict ? 1 : 0);
        } else {
            //Evaluate the handle, then let the VM run the same predicate
            //an as-cast runs against the target descriptor.
            EmitExpression(*asExpr.Operand(), emitter, resultOffset);
            EmitPResultRefresh(emitter, resultOffset);
            const TypeDesc target = BuildTypeDesc(asExpr.ResolvedTarget(),
                LeafSlotResolvers());
            emitter.Emit(OpCode::OP_IsType);
            emitter.EmitUint16(TypeDescConstantIndexFor(target));
        }
        emitter.Emit(OpCode::OP_Assign);
        emitter.EmitUint16(resultOffset);
        return;
    }
    //Evaluate operand to resultOffset (heap idx for ref types).
    EmitExpression(*asExpr.Operand(), emitter, resultOffset);
    if (EmitAsTypeParamTarget(asExpr, emitter, resultOffset))
        return;
    if (EmitAsCastKindOp(asExpr, asExpr.CastKind(), emitter,
                         resultOffset))
        return;
    //Other kinds are resolver-rejected — invariant break if reached
    //(round-13: used to silently leave a stale value).
    throw std::runtime_error(
        "NLang backend: unhandled `as` cast kind in codegen: "
        + std::to_string(static_cast<int>(asExpr.CastKind())) + " at "
        + (expr.Location() ? expr.Location()->ToString()
                           : std::string("?")));
}

} //namespace nlang
