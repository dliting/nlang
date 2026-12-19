/*---
    EmitExprMember.cpp — 成员表达式发射（读取侧）：Access 分派器、字段读取与内建属性；含成员发射专用 static 辅助族。
    从 VmBackend.cpp 抽取；方法调用族拆至 EmitExprMemberCall.cpp，字符串族拆至 EmitExprMemberString.cpp（2026-09-25 可维护性重构，零行为变化）。
---*/
#include "VmBackend.h"
#include "builder/FieldInitializerChecks.hpp"
#include "builder/TypeParamConstraintChecks.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnArrayTypeToken.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnStatements.h>
#include <nlang/compiler/SnExtraTypes.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/runtime/NodeConsts.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <nlang/runtime/BuiltinGenericNames.h>
#include <cassert>
#include <map>
#include <unordered_set>

namespace nlang {

//Compile-time field-offset solving (FindFieldOffset/FindClassFieldOffset/
//ClassAncestorFieldOffset) lives in backend/FieldOffsets.cpp (0.9.12
//source-size split, zero behavior change).

//Bare identifier that resolved to a type member (implicit this.field,
//e.g. `v = 1;` inside a method or a 0.9.11 D2 struct constructor):
//returns the owning type decl (SnClassDecl or SnStructDecl). For
//inherited fields the field node belongs to the ancestor decl, and
//FindClassFieldOffset walking from that owner yields the same flattened
//offset as from any subclass. Returns null when pField is not a class
//or struct data member (locals, formals, enum members).
SnField* VmBackend::OwningTypeOfMemberField(SnField* pField)
{
    if (!pField)
        return nullptr;
    auto* pParent = pField->Parent();
    if (!pParent)
        return nullptr;
    if (pField->Kind() == NK_ClassField
        && pParent->Kind() == NK_ClassDecl)
        return static_cast<SnClassDecl*>(pParent);
    //0.9.11 D2: struct constructors get the same bare-field binding.
    if (pField->Kind() == NK_StructField
        && pParent->Kind() == NK_StructDecl)
        return static_cast<SnStructDecl*>(pParent);
    return nullptr;
}

//v0.13.19 Task 4 (spec D-4): the layout face of a member receiver — see
//the header declaration. The placeholder itself has an empty member
//table, so an offset solved "on the placeholder" always misses; the
//constraint target's flattened layout is the face the argument shares.
//A null m_pEnv (the in-process test host drives the backend without a
//full environment) passes the receiver through unchanged.
SnField* VmBackend::ConstraintLayoutOfClassReceiver(SnField* pType) {
    if (!m_pEnv || !pType || pType->Kind() != NK_ClassDecl)
        return pType;
    if (!static_cast<SnClassDecl*>(pType)->IsTypeParamPlaceholder())
        return pType;
    //v0.13.21 (D-5): the conjunction's layout face is the first
    //class-kind nominal target — fields solve on its flattened layout
    //and class-method dispatch runs on it. With no class face the
    //first face passes through: interface dispatch is by name with the
    //resolver-bound callee, so any interface face serves the arm
    //choice, exactly as the single-face shape did.
    std::vector<SnField*> targets;
    CollectNominalTargetsOfPlaceholder(*m_pEnv, *pType, targets);
    for (auto* pTarget : targets)
        if (pTarget->Kind() == NK_ClassDecl)
            return pTarget;
    return targets.empty() ? pType : targets.front();
}

//Member-expression entry: snapshots the emission context, then walks the
//dispatch ladder in the original evaluation order. Each phase helper
//consumes one arm family and reports whether it emitted the expression;
//the snapshots are passed down explicitly because nested emission
//rewrites m_pCurrEmitter/m_resultOffset mid-flight.
void VmBackend::Access(SnMemberExpr& expr) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
    uint16_t resultOffset = m_resultOffset;
    auto& member = static_cast<SnMemberExpr&>(expr);
    auto* field = member.Field();
    if (EmitMemberHeaderDispatch(member, field, emitter, resultOffset))
        return;
    if (EmitMemberBuiltinDispatch(member, emitter, resultOffset))
        return;
    //0.9.10: type-name-qualified static call — the resolver bound the
    //inner invoke to an NF_Static callee; no receiver value exists
    //(evaluating the outer identifier would hit the no-codegen-binding
    //throw), no null check, args stage from slot 0.
    if (EmitMemberStaticCall(member, emitter, resultOffset))
        return;
    //v0.12.6: type-name-qualified static field read (Counter.total; the
    //D4 inherited Derived.tag binds the DECLARING class's field). Same
    //reasoning as the static call above: the receiver names a type and
    //has no value to emit.
    if (EmitMemberStaticFieldRead(member, field, emitter, resultOffset))
        return;
    //Static faces on builtin generic type names (Future.selectAny):
    //detection is the qualifier singleton's pointer identity — must
    //run before the typed-receiver dispatch reads the outer's type
    //(nothing ever emits the qualifier as a value).
    if (EmitMemberStaticFaceCall(member, emitter, resultOffset))
        return;
    auto* outerType = member.Outer()->EvalDataType();
    if (EmitMemberTypedReceiverDispatch(member, outerType, emitter,
                                        resultOffset))
        return;
    //v0.13.14 (T7): the former EmitMemberSubscriptElementRead phase is
    //gone — it read sub.EvalDataType(), the SAME value the typed
    //dispatch above already consumed, so both of its arms were
    //unreachable (the typed ladder runs earlier in this function);
    //arr[i].field reads route through the typed arms alike.
    auto* inner = member.Inner();
    EmitMemberStringMethodTail(member, inner, outerType, emitter,
                               resultOffset);
}

//Shared shape of a function reference in value position: a function
//field whose inner node is the plain identifier and whose type is the
//expected func declaration (c.foo / lib.seven).
static bool IsValueFuncRefShape(SnField& field, SnMemberExpr& member) {
    return field.Kind() == NK_Function
        && member.Inner()
        && member.Inner()->Kind() == NK_IdentifierExpr
        && member.EvalDataType()
        && member.EvalDataType()->Kind() == NK_ClassDecl
        && static_cast<SnClassDecl*>(
            member.EvalDataType())->IsFuncType();
}

//v2.2: module-qualified free-function reference (`lib.seven`): the
//function is owned by a namespace — or by nothing at all for a detached
//imported stub. 0.9.14 D-new-3: a static method carries no receiver
//either and takes the same bare OP_MakeFunc form.
static bool IsReceiverlessFuncRefTarget(SnField& field) {
    auto* owner = field.Parent();
    return owner == nullptr || owner->Kind() == NK_Namespace
        || field.ContainFlags(NF_Static);
}

//Compile-time constant read phase: an enum member constant (Color.Red)
//and an interface constant (I.NAME) both emit an inline literal. The
//receiver names a type, so no receiver value is emitted. v0.12.6 D3:
//foldable class static consts (MathU.k) join the phase — one predicate
//(StaticConstFoldsAtCompileTime) also drives slot registration and the
//synthesis filter, so a folded const can never fall through to a
//slot-less OP_LoadStatic.
bool VmBackend::EmitMemberConstantRead(SnField* field,
                                       BytecodeEmitter& emitter,
                                       uint16_t resultOffset) {
    if (field && field->Kind() == NK_EnumMember) {
        auto* pEnumMember = static_cast<SnEnumMember*>(field);
        emitter.Emit(OpCode::OP_ConstInt32);
        emitter.EmitInt32(pEnumMember->Value());
    } else if (field && field->Kind() == NK_ClassField
               && StaticConstFoldsAtCompileTime(
                   *static_cast<SnClassField*>(field))) {
        EmitFoldedConstantRead(*static_cast<SnClassField*>(field),
                               emitter);
    } else {
        return false;
    }
    emitter.Emit(OpCode::OP_Assign);
    emitter.EmitUint16(resultOffset);
    return true;
}

//Access head phase: namespace-qualified stdlib call, compile-time
//constants, Phase 13 bound method reference, Phase 12 enum method call.
//Returns true when one of these families emitted the expression.
bool VmBackend::EmitMemberHeaderDispatch(SnMemberExpr& member, SnField* field,
                                         BytecodeEmitter& emitter,
                                         uint16_t resultOffset) {
    //Library calls (stdlib or third-party, native or NLang) resolve to an
    //inlined AST function. A namespace-qualified free call emits ONLY its
    //inner invoke (the outer namespace name is never emitted): the invoke
    //binds an inlined function and dispatches through OP_CallStatic.
    {
        SnField* outerField = nullptr;
        if (member.Outer()
            && member.Outer()->Kind() == NK_IdentifierExpr)
            outerField = static_cast<SnFieldExpr*>(
                member.Outer())->Field();
        if (outerField && outerField->Kind() == NK_Namespace
            && member.Inner()
            && member.Inner()->Kind() == NK_InvokeExpr) {
            EmitExpression(*member.Inner(), emitter, resultOffset);
            return true;
        }
    }
    if (EmitMemberConstantRead(field, emitter, resultOffset))
        return true;
    //Function references in value position: the module form first
    //(lib.seven, v2.2 — receiver-less static OP_MakeFunc), then the
    //bound-method form (c.foo, Phase 13 Step 2). The full shape notes
    //travel with the emission helpers.
    if (field && IsValueFuncRefShape(*field, member)) {
        if (IsReceiverlessFuncRefTarget(*field))
            EmitReceiverlessFuncHandleRef(*field, member, emitter,
                                          resultOffset);
        else
            EmitMemberFuncHandleRef(member, field, emitter, resultOffset);
        return true;
    }
    if (EmitMemberEnumMethodCall(member, emitter, resultOffset))
        return true;
    return false;
}

//The folded payload in the channel matching its literal kind. Integer
//kinds stay integral (a floating bridge would drop bits above 2^53);
//the float-category kinds widen through double.
static int64_t FoldedSignedValue(const DefaultValueDesc& dv) {
    switch (dv.tag) {
        case RTK_Bool:
        case RTK_Char:
        case RTK_Int32:  return static_cast<int32_t>(dv.intValue);
        case RTK_Long:   return dv.longValue;
        case RTK_ULong:  return static_cast<int64_t>(dv.longValue);
        case RTK_Float:  return static_cast<int64_t>(dv.floatValue);
        case RTK_Double: return static_cast<int64_t>(dv.doubleValue);
        default:
            throw std::runtime_error(
                "NLang backend: interface constant folded tag "
                + std::to_string(static_cast<int>(dv.tag))
                + " has no integer value");
    }
}

static double FoldedFloatingValue(const DefaultValueDesc& dv) {
    switch (dv.tag) {
        case RTK_Int32:  return static_cast<int32_t>(dv.intValue);
        case RTK_Long:   return static_cast<double>(dv.longValue);
        case RTK_ULong:
            return static_cast<double>(
                static_cast<uint64_t>(dv.longValue));
        case RTK_Float:  return dv.floatValue;
        case RTK_Double: return dv.doubleValue;
        default:
            throw std::runtime_error(
                "NLang backend: interface constant folded tag "
                + std::to_string(static_cast<int>(dv.tag))
                + " has no floating value");
    }
}

//0.9.10 D3.5 / v0.12.6 D3: folded-constant use site. The declaration
//contract guarantees the initializer folds and the declared type is
//scalar or string, so emission is a plain inline literal (the caller's
//constant phase assigns it to the result slot). Interface constants and
//compile-time-folded class static consts share the shape.
void VmBackend::EmitFoldedConstantRead(SnClassField& field,
                                       BytecodeEmitter& emitter) {
    DefaultValueDesc dv = ExtractDefaultValue(
        field.Initializer(), RuntimeTypeKind(field.EvalDataType()));
    if (dv.tag == RTK_Void) {
        //Declaration contract violation — an internal invariant break.
        throw std::runtime_error(
            "NLang backend: folded constant without a value: "
            + field.Name());
    }
    SnField* pDeclared = field.EvalDataType();
    const NodeKind declaredKind = pDeclared ? pDeclared->Kind() : NK_Int32;
    if (dv.tag == RTK_Null) {
        //No payload in any declared type; zero the whole uniform cell
        //so an 8-byte slot reads 0 too.
        emitter.Emit(OpCode::OP_ConstZero);
    } else if (declaredKind == NK_String) {
        emitter.Emit(OpCode::OP_ConstString);
        emitter.EmitUint16(static_cast<uint16_t>(dv.stringIdx));
    } else if (declaredKind == NK_Float) {
        emitter.Emit(OpCode::OP_ConstFloat);
        emitter.EmitFloat(static_cast<float>(FoldedFloatingValue(dv)));
    } else if (declaredKind == NK_Double) {
        emitter.Emit(OpCode::OP_ConstDouble);
        emitter.EmitDouble(FoldedFloatingValue(dv));
    } else {
        const int primIdx = ScalarPrimIndexOf(declaredKind);
        const int64_t value = FoldedSignedValue(dv);
        if (primIdx >= 0 && kScalarPrims[primIdx].slotWidth == 8) {
            emitter.Emit(OpCode::OP_ConstInt64);
            emitter.EmitInt64(value);
        } else {
            emitter.Emit(OpCode::OP_ConstInt32);
            emitter.EmitInt32(static_cast<int32_t>(value));
        }
    }
}

//Builtin phase: non-class receiver toString() dispatch, then the array
//length() method. Returns true when either emitted the expression.
bool VmBackend::EmitMemberBuiltinDispatch(SnMemberExpr& member,
                                          BytecodeEmitter& emitter,
                                          uint16_t resultOffset) {
    auto* inner = member.Inner();
    if (inner && inner->Kind() == NK_InvokeExpr)
    {
        auto& invoke = static_cast<SnInvokeExpr&>(*inner);
        if (invoke.CalleeName() == "toString")
        {
            if (EmitMemberToStringNonClass(member, emitter, resultOffset))
                return true;
            //Fall through to struct/class/interface handling below
            //for class receivers (which have their own toString path
            //via OP_CallMethod).
        }
    }
    if (EmitMemberArrayLengthMethod(member, emitter, resultOffset))
        return true;
    if (EmitMemberArrayRankMethod(member, emitter, resultOffset))
        return true;
    if (EmitMemberArrayShapeMethod(member, emitter, resultOffset))
        return true;
    if (EmitMemberArrayProtocolMethod(member, emitter, resultOffset))
        return true;
    return false;
}

//Struct-receiver member emission (v0.13.14 T7, M4): the receiver
//evaluates to its heap record index at resultOffset, then a plain
//member name reads the field, and an invoke inner is a delegate
//invoke on a func-typed field — the struct twin of the class arm's
//delegate route. A not-delegate invoke is an internal error, not a
//silent no-op: structs have no methods, so no legitimate non-delegate
//invoke can reach here (the interface arm's no-bound-method throw is
//the precedent; the silent skip was the defect itself).
void VmBackend::EmitStructMemberAccess(SnMemberExpr& member,
                                       SnStructDecl& structDecl,
                                       BytecodeEmitter& emitter,
                                       uint16_t resultOffset,
                                       bool bRawRefResult) {
    //Evaluate outer expression to resultOffset (gets heap index)
    EmitExpression(*member.Outer(), emitter, resultOffset);
    auto* inner = member.Inner();
    if (inner && inner->Kind() == NK_IdentifierExpr) {
        auto fieldName = static_cast<SnIdentifierExpr*>(inner)->Name();
        EmitStructFieldLoad(structDecl, fieldName, emitter, resultOffset);
        return;
    }
    if (inner && inner->Kind() == NK_InvokeExpr) {
        auto& invoke = static_cast<SnInvokeExpr&>(*inner);
        if (!IsDelegateInvoke(invoke))
            throw std::runtime_error(
                "NLang backend: struct receiver invoke without a "
                "func-typed field: " + invoke.CalleeName());
        //v0.13.21 Task 1: the receiver is a struct record — the
        //delegate field's operand is the declaration ordinal.
        int off = FindFieldOrdinal(structDecl, invoke.CalleeName());
        if (off < 0)
            throw std::runtime_error(
                "NLang backend: struct field ordinal not found: "
                + invoke.CalleeName());
        EmitMemberDelegateInvoke(invoke, off, emitter, resultOffset,
                                 bRawRefResult);
    }
}

//Typed-receiver phase: struct field read or delegate invoke, class
//field read or method call, interface method call. Returns true when
//the receiver type matched. bRawRefResult (Task 6) threads to the
//dispatch tails: the MakeRef &-return arm drives this entry directly
//with true.
bool VmBackend::EmitMemberTypedReceiverDispatch(SnMemberExpr& member,
                                                SnField* outerType,
                                                BytecodeEmitter& emitter,
                                                uint16_t resultOffset,
                                                bool bRawRefResult) {
    //v0.13.19 Task 4: a placeholder class receiver adopts the nominal
    //constraint target's member face at this throat — the single point
    //every read-side member emission flows through. Field offsets then
    //solve on the target's flattened layout (the argument-point check
    //guarantees the argument shares it) and method calls dispatch on
    //the target's own arms: interface targets ride the by-name arm,
    //class targets ride NLang's own dispatch (virtual methods by name,
    //non-virtual by slot — an override can only exist when the base
    //method is virtual, so the slot arm has no override to miss).
    //Unconstrained or family-constrained placeholders pass through.
    outerType = ConstraintLayoutOfClassReceiver(outerType);
    //Struct member access (e.g. pt.x, pt.inner.x, w.h(14))
    if (outerType && outerType->Kind() == NK_StructDecl) {
        EmitStructMemberAccess(member,
                               *static_cast<SnStructDecl*>(outerType),
                               emitter, resultOffset, bRawRefResult);
        return true;
    }
    //Class field access / method call (e.g. obj.x, obj.foo())
    if (outerType && outerType->Kind() == NK_ClassDecl) {
        auto* classDecl = static_cast<SnClassDecl*>(outerType);
        //Evaluate outer expression to resultOffset (gets heap index)
        EmitExpression(*member.Outer(), emitter, resultOffset);
        //Null check
        emitter.Emit(OpCode::OP_NullCheck);
        emitter.EmitUint16(resultOffset);
        auto* inner = member.Inner();
        if (inner && inner->Kind() == NK_IdentifierExpr) {
            auto fieldName = static_cast<SnIdentifierExpr*>(inner)->Name();
            EmitClassFieldLoad(*classDecl, fieldName, emitter, resultOffset);
        } else if (inner && inner->Kind() == NK_InvokeExpr) {
            auto& invoke = static_cast<SnInvokeExpr&>(*inner);
            EmitMemberClassMethodCall(invoke, *classDecl, emitter,
                                      resultOffset, bRawRefResult);
        }
        return true;
    }
    //Interface dispatch — always virtual by name (see the helper).
    if (outerType && outerType->Kind() == NK_InterfaceDecl) {
        EmitMemberInterfaceCall(member, emitter, resultOffset);
        return true;
    }
    return false;
}

} //namespace nlang
