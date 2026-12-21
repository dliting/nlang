/*---
    VmBackendSignatures.cpp — the signature face of the body-less record
    family: v1.12 type-descriptor collection (CollectSignatureTypeDescs),
    the three signature-only records (native/Phase 9f, abstract/0.13.1c,
    shared body FillSignatureOnlyRecord), and the signature helpers
    shared with AllocParamsAndDefaults (this-receiver predicate, receiver
    GC kind, generic record metadata). Split from VmBackend.cpp by the
    source-size guard, zero behavior change; one concern per TU, family
    precedent in RegisterInterfaces.cpp.
---*/
#include "VmBackend.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/runtime/NodeConsts.h>
#include <vector>

namespace nlang {

//True when the frame carries a slot-0 `this` receiver: class/struct/enum
//methods only. 0.9.10: a static method has no receiver — its frame starts
//at the first formal, matching the free-function layout it is called with.
//0.9.11 D2: struct constructors join (structs hold no general methods, so
//only ctors reach this predicate).
bool VmBackend::HasThisReceiver(const SnFunction& func) {
    return func.Parent()
        && (func.Parent()->Kind() == NK_ClassDecl
            || func.Parent()->Kind() == NK_StructDecl
            || func.Parent()->Kind() == NK_EnumDecl)
        && !func.ContainFlags(NF_Static);
}

//GC kind of the `this` slot. Phase 12: an enum method's `this` is the enum
//VALUE (int32), not a heap reference — RTK_Class here would make GC root
//scanning treat the integer as a heap index (plan 12b round-1 MAJOR 2/3).
//0.9.11 D2: a struct constructor's `this` is the struct heap handle —
//RTK_Struct keeps GC root scanning on the right pool.
uint8_t VmBackend::ThisReceiverKind(const SnFunction& func) {
    if (func.Parent()->Kind() == NK_EnumDecl)
        return RTK_Int32;
    if (func.Parent()->Kind() == NK_StructDecl)
        return RTK_Struct;
    return RTK_Class;
}

//v0.13.20 Task 5 arm 4 (an independent test, not an else-if: the double
//case — a generic class member declaring its OWN parameters, Box<T>.sm<R>
//— needs both tables): the method-own gate for the VM's second-cell
//resolution, its names for diagnostics, its constraints for the
//call-site check. The free functions duplicate their table here by
//design: the runtime reads the own cell (re-route), so the gate must
//open for them too.
void VmBackend::FillMethodOwnRecordMeta(const SnFunction& func,
                                        CompiledFunction& compiledFunc) {
    if (func.TypeParamNames().empty())
        return;
    compiledFunc.methodOwnGeneric = true;
    compiledFunc.methodOwnTypeParamNames = func.TypeParamNames();
    compiledFunc.methodOwnTypeParamConstraints =
        BuildTypeParamConstraintDescs(func.TypeParamConstraints());
}

//0.13.1a: generic-record metadata — the frame descriptor cell is filled
//only for these records at push, and the cross-module stub rebuild
//matches the declared parameter names to bind placeholder leaves in
//signatures (mirroring CompiledClass::typeParamNames). Task 4: a
//generic FREE function names its own parameters on the declaration —
//one implementation record, signature parameterization retained
//(placeholder leaves), the call-site descriptor row supplies the frame
//cell. 0.13.1c Task 8: a static of a generic INTERFACE joins — the
//template row owns the one record (`Pair<T>.echo` compiles once;
//`Pair<int,string>` static calls ride the call-site descriptor row).
//v0.13.20 Task 5: the split semantics — isGeneric names the OWNER
//context only (the owner arms via FillOwnerGenericRecord; the
//free-function arm: a member of a NON-generic owner must not set it, or
//the receiver-head read gate would read a plain receiver as an
//instantiation head). The record's own declared parameters land on the
//methodOwn table (FillMethodOwnRecordMeta) — member methods of any
//owner kind and the free functions whose own row re-routes to the
//frame's second cell.
//One owner-kind arm of FillGenericRecordMeta: a generic owner puts its
//parameter names on the record (the record compiles once from the
//template row; call sites parameterize through the descriptor row).
//DECL_T is the concrete declaration sibling — the Kind() equality
//inside keeps the static_cast sound (a cast across kinds never runs).
//Extracted from FillGenericRecordMeta for the source-size cap.
template <class DECL_T>
static bool FillOwnerGenericRecord(const SyntaxNode* pOwner,
    NodeKind kind, CompiledFunction& compiledFunc) {
    if (!pOwner || pOwner->Kind() != kind)
        return false;
    const auto* pDecl = static_cast<const DECL_T*>(pOwner);
    if (!pDecl->IsGenericDeclaration())
        return false;
    compiledFunc.isGeneric = true;
    compiledFunc.typeParamNames = pDecl->TypeParamNames();
    return true;
}

void VmBackend::FillGenericRecordMeta(const SnFunction& func,
                                      CompiledFunction& compiledFunc) {
    auto* pOwner = func.Parent();
    const bool bMember = pOwner && (pOwner->Kind() == NK_ClassDecl
        || pOwner->Kind() == NK_InterfaceDecl
        || pOwner->Kind() == NK_StructDecl
        || pOwner->Kind() == NK_EnumDecl);
    //v0.13.21: the struct template's ctor record joins the owner-kind
    //arms — the dictionary model compiles the record once from the
    //template row, and the ctor frame's receiver-head descriptor read
    //gates on this isGeneric bit (the M-3 chain: the heap object's
    //stamped descriptor lands in the frame only for a generic callee).
    const bool bOwnerArm =
        FillOwnerGenericRecord<SnClassDecl>(
            pOwner, NK_ClassDecl, compiledFunc)
        || FillOwnerGenericRecord<SnInterfaceDecl>(
            pOwner, NK_InterfaceDecl, compiledFunc)
        || FillOwnerGenericRecord<SnStructDecl>(
            pOwner, NK_StructDecl, compiledFunc);
    if (!bOwnerArm && !bMember && func.IsGenericDeclaration())
    {
        compiledFunc.isGeneric = true;
        compiledFunc.typeParamNames = func.TypeParamNames();
        //v2.33 (v0.13.19 Task 8): the record's OWN constraint block —
        //the third template row kind (a consumer's call-site inference
        //reads exactly this row). Member records keep the empty vector:
        //their parameters belong to the owner row, whose own block is
        //the authority.
        compiledFunc.typeParamConstraints = BuildTypeParamConstraintDescs(
            func.TypeParamConstraints());
    }
    //v0.13.20 Task 5 arm 4: the method-own table (an independent test,
    //not an else-if — see FillMethodOwnRecordMeta).
    FillMethodOwnRecordMeta(func, compiledFunc);
    //0.13.10 Task 7: the lambda bit — a $lambda_N synthetic method's
    //parent is its $disp_N display class, and display classes are the
    //only NF_Generated classes (the capture analysis stamps it; other
    //NF_Generated functions — static initializers — sit in normal
    //scopes), so the structural predicate identifies a lambda method
    //without a name shape. toString renders "lambda" off this bit; the
    //debugger picks the synthetic name the same way.
    if (pOwner && pOwner->Kind() == NK_ClassDecl
        && pOwner->ContainFlags(NF_Generated))
        compiledFunc.isLambda = true;
}

//v1.12 type descriptors: capture the true formal/return types for
//cross-module stub reconstruction. Runs before the native branch so
//body-less native declarations serialize their signature too. Methods
//contribute one descriptor per AST formal — the implicit this slot
//has none, mirroring defaultValues' sizing (stub consumers never see
//method records; the count field keeps the wire self-describing).
void VmBackend::CollectSignatureTypeDescs(SnFunction& func,
                                          CompiledFunction& compiledFunc) {
    if (func.IsImported() && !func.ImportedParamTypeDescs().empty()) {
        //v0.14.32: an imported stub's synthesized AST may have degraded
        //NonSerialized leaves; the producer's descriptors are the
        //signature authority.
        compiledFunc.paramTypeDescs = func.ImportedParamTypeDescs();
        if (func.HasReturn() && func.ReturnType())
            compiledFunc.returnTypeDesc = BuildTypeDesc(
                func.ReturnType()->Field(), LeafSlotResolvers());
        return;
    }
    for (auto& param : func.Params()) {
        ParamTypeDesc ptd;
        //v2.21: the & and const marks serialize — a consumer that
        //rebuilds `int& v` as plain `int` compiles a by-value call
        //into a pair-reading callee (OP_LoadRef on a raw value). The
        //marks sit on the formal descriptor (resolution propagates
        //them from the type node, ResolveFunctionFormals; the
        //v0.13.9 phase 4 retirement removed the out mark arm).
        if (param.ContainFlags(NF_Ref))
            ptd.flags |= PTDF_Ref;
        if (param.ContainFlags(NF_Const))
            ptd.flags |= PTDF_Const;
        ptd.type = BuildTypeDesc(param.EvalDataType(), LeafSlotResolvers());
        compiledFunc.paramTypeDescs.push_back(std::move(ptd));
    }
    if (func.HasReturn() && func.ReturnType())
        compiledFunc.returnTypeDesc = BuildTypeDesc(
            func.ReturnType()->Field(), LeafSlotResolvers());
}

//Shared signature fill for the two body-less record families — native
//(Phase 9f) and abstract (0.13.1c): flags, locals, param count, defaults.
void VmBackend::FillSignatureOnlyRecord(SnFunction& func,
                                        CompiledFunction& compiledFunc) {
    //0.9.10: static members have no receiver slot (see AllocParamsAndDefaults).
    compiledFunc.isStatic = func.ContainFlags(NF_Static);
    FillGenericRecordMeta(func, compiledFunc);
    const bool isInstanceMethod = HasThisReceiver(func);
    //v2.16: the instance-method flag rides the record (ABI v12 native
    //bridge).
    compiledFunc.isInstanceMethod = isInstanceMethod;
    //Frame-layout locals (this + one per formal) with the true runtime
    //kinds. The native path emits no bytecode, so this is metadata-only —
    //the GC never scans a native function's frame (CallNative stages its
    //args into its own buffer). The kind-adjudication chain's
    //frame-layout fallback
    //reads the param kind from these slots when the v1.12 descriptor
    //degrades the type (func signatures, interface types, depth-cap
    //containers), so a reference cell must carry the reference kind, not
    //the int32 placeholder. Mirrors AllocParamsAndDefaults (the non-native
    //path).
    if (isInstanceMethod)
        AllocLocal("__this", kFrameSlotBytes, ThisReceiverKind(func), true);
    for (auto& param : func.Params())
        AllocLocal(param.Name(), kFrameSlotBytes,
                   RuntimeTypeKind(param.EvalDataType()), true);
    compiledFunc.paramCount = static_cast<uint16_t>(
        func.Params().size() + (isInstanceMethod ? 1 : 0));
    compiledFunc.localsSize = compiledFunc.paramCount * kFrameSlotBytes;
    if (func.HasReturn() && func.ReturnType()) {
        compiledFunc.returnTypeKind = SerializedReturnKind(func);
    } else {
        compiledFunc.returnTypeKind = RTK_Void;
    }
    //Defaults are signature metadata and must be serialized here too:
    //a cross-module consumer's stub (CreateFunctionStub) rebuilds
    //them from defaultValues — same reasoning as Option B. Without
    //this, `native int f(int a, int b = 22)` works in-module (AST
    //path) but loses the default after import.
    for (auto& param : func.Params()) {
        auto dv = ExtractDefaultValue(param.Value(),
                                      RuntimeTypeKind(param.EvalDataType()));
        if (param.Value() && !dv.hasDefault()
            && !EncodeDefaultExpr(func, param.Value(), dv))
            dv.tag = RTK_Unfoldable;
        compiledFunc.defaultValues.push_back(dv);
    }
}

//Phase 9f: `native int f(...);` — host-table dispatch (RegisterNative).
void VmBackend::FillNativeFunctionRecord(SnFunction& func,
                                         CompiledFunction& compiledFunc) {
    compiledFunc.isNative = true;
    FillSignatureOnlyRecord(func, compiledFunc);
}

//0.13.1c: `virtual int f(...);` without a body — the record IS the obligation.
void VmBackend::FillAbstractFunctionRecord(SnFunction& func,
                                           CompiledFunction& compiledFunc) {
    compiledFunc.isAbstract = true;
    FillSignatureOnlyRecord(func, compiledFunc);
}

//AllocParamsAndDefaults' Option B arm: extract constant-foldable
//default values for each formal. A default the fold arms miss goes
//through the v2.3 ExprDesc encoder (formal references, producing-module
//calls, arithmetic over them); whatever remains outside that subset
//stamps RTK_Unfoldable so the consumer side can emit a precise
//"non-constant-foldable default" error rather than silently treating
//it as "no default". In-module callers ignore compiledFunc.default-
//Values entirely; they use the AST default expression directly via
//StatementResolver.
void VmBackend::CollectParamDefaults(SnFunction& func,
                                     CompiledFunction& compiledFunc) {
    for (auto& param : func.Params()) {
        auto dv = ExtractDefaultValue(param.Value(),
                                      RuntimeTypeKind(param.EvalDataType()));
        if (param.Value() && !dv.hasDefault()
            && !EncodeDefaultExpr(func, param.Value(), dv))
            dv.tag = RTK_Unfoldable;
        compiledFunc.defaultValues.push_back(dv);
    }
}

} //namespace nlang
