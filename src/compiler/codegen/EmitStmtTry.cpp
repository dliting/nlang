/*---
    EmitStmtTry.cpp — 异常发射：try/catch/finally、throw、super()。
    从 EmitStmtSwitchTry.cpp 抽取（2026-09-29 可维护性重构，零行为变化）。
---*/
#include "VmBackend.h"
#include "EmitPrimOps.h"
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
#include <vector>

namespace nlang {

    //Phase 9d: try { body } catch (Type var) { handler } ...
    //Phase 9d-2: optional finally clause (full Java semantics).
    //
    //Codegen pattern without finally:
    //   tryStart:
    //     <body bytecode>
    //     OP_Jump postTry      ; body completed normally — skip all catches
    //   tryEnd:                 ; (also each handler's startPc for tryBlocks table)
    //   handler1:
    //     <handler1 bytecode>
    //     OP_PopHandler
    //     OP_Jump postTry
    //   handler2:
    //     ...
    //   postTry:
    //
    //Codegen pattern with finally:
    //   tryStart:
    //     <body bytecode>
    //     OP_Jump finallyNormal
    //   tryEnd:
    //   handler1:
    //     <handler1 bytecode>
    //     OP_PopHandler
    //     OP_Jump finallyNormal  ; catch completion also runs finally
    //   handler2:
    //     ...
    //   rangeEnd:                ; finally entry's covered range extends here
    //                             ; so exceptions in catch bodies reach it
    //   finallyHandler:          ; tryBlocks entry (catch-all 0xFFFF), pushed
    //     <finally body copy>    ; LAST so typed catches win first
    //     OP_Rethrow             ; re-raise the in-flight exception
    //   finallyNormal:
    //     <finally body copy>    ; normal/catch-completion path
    //     OP_Jump postTry
    //   postTry:
    //
    //All finally body copies live OUTSIDE the covered range [tryStart,
    //rangeEnd), so an exception thrown inside a finally body propagates
    //outward directly (no double execution by the same handler).
    //break/continue/return leaving the region execute their own inline
    //copies (see NK_BreakStmt/NK_ContinueStmt/NK_ReturnStmt).
    //
    //tryBlocks entries are pushed in declaration order; the runtime scans
    //linearly and the first range+type match wins.
void VmBackend::Access(SnTryStmt& stmt) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
        auto& ts = static_cast<SnTryStmt&>(stmt);
        SnStatement* pFinally = ts.FinallyBody();
        uint16_t tryStart = static_cast<uint16_t>(emitter.CurrentOffset());
        //Register the finally region BEFORE emitting the try body and
        //catch bodies — break/continue/return sites inside them consult
        //m_finallyStack to emit inline copies.
        if (pFinally)
            m_finallyStack.push_back(pFinally);
        if (ts.TryBody())
            EmitStatement(*ts.TryBody(), emitter);
        //Body completed normally — skip catch handlers (to finallyNormal
        //when a finally clause exists, else postTry).
        emitter.Emit(OpCode::OP_Jump);
        size_t tryEndJumpPatch = emitter.CurrentOffset();
        emitter.EmitUint16(0);  //placeholder, patched below
        uint16_t tryEnd = static_cast<uint16_t>(emitter.CurrentOffset());
        std::vector<size_t> catchEndJumpPatches =
            EmitTryCatchClauses(ts, tryStart, tryEnd, emitter);
        if (!pFinally) {
            //No finally: normal and catch-completion jumps go to postTry.
            uint16_t postTry = static_cast<uint16_t>(emitter.CurrentOffset());
            emitter.PatchUint16(tryEndJumpPatch, postTry);
            for (size_t p : catchEndJumpPatches)
                emitter.PatchUint16(p, postTry);
            return;
        }
        EmitTryFinallyTail(pFinally, tryStart, tryEndJumpPatch,
            catchEndJumpPatches, emitter);
        return;
}

//Catch clause's type rows, one per listed alternative arm, resolved
//from each arm's EvalDataType (a SnClassDecl*): the class slot
//directly (own entry or import placeholder). If any arm is unresolved
//(earlier resolver error), the whole list collapses to the catch-all
//row {kCatchAllTypeRow} — at runtime a catch-all, but unresolved
//types only occur after a reported
//compile error (v0.13.23 Task 7: the clause keeps one handler row; the
//listed arms ride inside it as several type rows).
//The parallel identity rows (v0.13.24) mint per arm: a catch over a
//CLOSED generic instantiation matches by instantiation identity
//(v0.13.20 Task 9, spec D-8) — each arm carries its own descriptor
//row alongside the class row; plain classes keep kNoInstDescriptor.
//The resolver already rejected open-leaf and bare-parameter shapes at
//its own gate, so every resolved arm is either a plain class row or a
//closed instantiation. The identity vector collapses in lockstep with
//the type vector (the collapsed catch-all carries the sentinel).
void VmBackend::FindCatchTypeIndices(SnCatchClause& pCatch,
    std::vector<uint16_t>& typeRows, std::vector<uint16_t>& armDescRowIdxs) {
    for (auto* pType : pCatch.AlternativeTypeNodes()) {
        auto* pDecl = (pType->IsResolved()) ? pType->Field() : nullptr;
        if (!pDecl || pDecl->Kind() != NK_ClassDecl) {
            typeRows.assign(1, kCatchAllTypeRow);
            armDescRowIdxs.assign(1, kNoInstDescriptor);
            return;
        }
        auto& cls = static_cast<SnClassDecl&>(*pDecl);
        typeRows.push_back(static_cast<uint16_t>(ClassSlotFor(cls)));
        armDescRowIdxs.push_back(DescriptorIndexFor(cls));
    }
    if (typeRows.empty()) {
        typeRows.push_back(kCatchAllTypeRow);
        armDescRowIdxs.push_back(kNoInstDescriptor);
    }
}

//Per catch clause: register the tryBlocks entry ([tryStart, tryEnd) →
//handlerPc, typed by the exception class, catch-var slot), emit the
//handler body bracketed by catch-body depth tracking, then PopHandler +
//the completion jump. Returns the completion jumps' patch offsets (all
//target postTry, or finallyNormal when a finally clause exists).
std::vector<size_t> VmBackend::EmitTryCatchClauses(SnTryStmt& ts,
        uint16_t tryStart, uint16_t tryEnd, BytecodeEmitter& emitter) {
    std::vector<size_t> catchEndJumpPatches;
    for (auto* pCatch : ts.Catches()) {
        uint16_t handlerPc = static_cast<uint16_t>(emitter.CurrentOffset());
        //v0.13.22: the handler entry is a position. The clause's first
        //statement replaces this record when it starts right here; a
        //captured catch variable's display copy keeps it synthetic.
        EmitSyntheticRecord(emitter);
        std::vector<uint16_t> typeRows;
        std::vector<uint16_t> armDescRowIdxs;
        FindCatchTypeIndices(*pCatch, typeRows, armDescRowIdxs);
        //catchLocalOff: allocate a local slot for the catch var. This
        //is where the runtime writes the caught Exception heap idx on
        //handler entry, and where the body's IdentifierExpr resolves.
        //0.13.10 Task 9: the slot keys on the clause's published
        //descriptor so a shadowed outer local keeps its own storage.
        uint8_t typeKind = RTK_Class;
        uint16_t catchOff = AllocDeclSlot(pCatch->VarLocal(),
                                          pCatch->VarName(), typeKind);
        const uint16_t tryIdx = static_cast<uint16_t>(
            m_currFunc->func->tryBlocks.size());
        m_currFunc->func->tryBlocks.push_back(
            {tryStart, tryEnd, handlerPc, std::move(typeRows),
             std::move(armDescRowIdxs), catchOff});
        //v0.13.23 Task 6 (catch filters): a clause with a `when` filter
        //gets a function-tail trampoline the search arms before the
        //handler runs — register the pending emission keyed by the row
        //(filterPc patches at finalize; see EmitPendingFilterTrampolines).
        if (pCatch->FilterExpr())
            m_currFunc->pendingFilters.push_back(
                {tryIdx, catchOff, pCatch});
        //I2: a captured catch variable reads through display storage;
        //the runtime landed the exception in the frame slot, so the
        //handler's first instruction bridges it into the display field
        //(the display exists by construction: the frame prologue or the
        //enclosing loop's activation ran before the protected range).
        if (pCatch->VarLocal()
            && pCatch->VarLocal()->ContainFlags(NF_Captured))
            EmitCatchVarDisplayCopy(*pCatch, catchOff, emitter);
        if (pCatch->Body()) {
            ++m_catchBodyDepth;
            EmitStatement(*pCatch->Body(), emitter);
            --m_catchBodyDepth;
        }
        emitter.Emit(OpCode::OP_PopHandler);
        emitter.Emit(OpCode::OP_Jump);
        catchEndJumpPatches.push_back(emitter.CurrentOffset());
        emitter.EmitUint16(0);  //placeholder
    }
    return catchEndJumpPatches;
}

//v0.13.23 Task 6 (catch filters): the finalize-time trampoline pass
//(GenerateFunction runs it after EmitBodyAndImplicitReturn, before
//TakeBytes). Layout per pending clause:
//   filterPc:
//     [catch-var display copy, if captured]  ;same I2 bridge the handler
//                                            ;body opens with (idempotent
//                                            ;at the same value)
//     <filter expression> → claim slot
//     OP_FilterResult tryBlocksIdx verdictSlot
//The trampoline sits past the body's implicit return, so it is never
//fall-through reachable, and it lies outside every tryBlocks range (all
//ranges end at tryEnd, before the tail) — a throw inside the filter's
//call tree is routed through the armed search (filterEvalPending)
//instead of re-matching this region, the same placement argument as the
//finally body copies above. No peak-isolation dance is needed (unlike
//the defer staging windows): EvalAreaClaim's ctor records the observed
//peak and the slice's GC class, and TryStmtPeakDepth folds the filter's
//depth into the frame's reserved evalArea.
void VmBackend::EmitPendingFilterTrampolines(FuncContext& ctx,
                                             BytecodeEmitter& emitter) {
    for (const auto& pf : ctx.pendingFilters) {
        auto& tb = ctx.func->tryBlocks[pf.tryBlocksIdx];
        tb.filterPc = static_cast<uint16_t>(emitter.CurrentOffset());
        EmitSyntheticRecord(emitter);   //v0.13.22: no statement owns the trampoline
        if (pf.pCatch->VarLocal()
            && pf.pCatch->VarLocal()->ContainFlags(NF_Captured))
            EmitCatchVarDisplayCopy(*pf.pCatch, pf.catchOff, emitter);
        //Verdict slot: the concrete bool pattern (int32 0/1 at the slot
        //offset — the same value OpJumpIfNot tests); the VM's
        //OP_FilterResult reads it back (see VmExecutorOpsUnwind.cpp).
        EvalAreaClaim claim(*this, 1);
        EmitExpression(*pf.pCatch->FilterExpr(), emitter, claim.base());
        emitter.Emit(OpCode::OP_FilterResult);
        emitter.EmitUint16(pf.tryBlocksIdx);
        emitter.EmitUint16(claim.base());
    }
}

//Finally layout. The finally entry's covered range extends past the
//catch handlers so exceptions raised inside a catch body also run the
//finally body (then rethrow outward — a sibling catch must NOT
//intercept it, which the linear scan guarantees because each catch
//entry's endPc is still tryEnd). The handler copy runs the body then
//rethrows; the normal copy (try/catch completion) runs the body then
//jumps past the region. finallyExcOff must be a real slot: the runtime
//writes the caught exception heap idx there on handler entry
//unconditionally — a hidden shared scratch local (name-deduped per
//function) is dead storage; slot 0 would clobber `this` in methods.
void VmBackend::EmitTryFinallyTail(SnStatement* pFinally,
        uint16_t tryStart, size_t tryEndJumpPatch,
        const std::vector<size_t>& catchEndJumpPatches,
        BytecodeEmitter& emitter) {
    uint16_t rangeEnd = static_cast<uint16_t>(emitter.CurrentOffset());
    uint16_t finallyHandlerPc = rangeEnd;
    //finallyHandler: exception path — run body copy, then rethrow.
    uint16_t finallyExcOff = AllocLocal("$finally_exc", kFrameSlotBytes,
                                        RTK_Class, false);
    m_currFunc->func->tryBlocks.push_back(
        {tryStart, rangeEnd, finallyHandlerPc,
         std::vector<uint16_t>{kCatchAllTypeRow},
         std::vector<uint16_t>{kNoInstDescriptor}, finallyExcOff});
    //v0.13.22: the handler entry is a position (the body's first
    //statement replaces the record when it starts right here), and the
    //rethrow opens a synthetic interval no statement owns.
    EmitSyntheticRecord(emitter);
    EmitStatement(*pFinally, emitter);
    EmitSyntheticRecord(emitter);
    emitter.Emit(OpCode::OP_Rethrow);
    //finallyNormal: normal and catch-completion path — body copy, then
    //jump past the region.
    uint16_t finallyNormal = static_cast<uint16_t>(emitter.CurrentOffset());
    EmitStatement(*pFinally, emitter);
    emitter.Emit(OpCode::OP_Jump);
    size_t finallyEndJumpPatch = emitter.CurrentOffset();
    emitter.EmitUint16(0);  //placeholder, patched to postTry
    uint16_t postTry = static_cast<uint16_t>(emitter.CurrentOffset());
    emitter.PatchUint16(tryEndJumpPatch, finallyNormal);
    for (size_t p : catchEndJumpPatches)
        emitter.PatchUint16(p, finallyNormal);
    emitter.PatchUint16(finallyEndJumpPatch, postTry);
    m_finallyStack.pop_back();
}

void VmBackend::Access(SnThrowStmt& stmt) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
        auto& th = static_cast<SnThrowStmt&>(stmt);
        if (th.IsRethrow()) {
            emitter.Emit(OpCode::OP_Rethrow);
        } else {
            //Expression staging: EvalAreaClaim, never tempSlot (round-9 —
            //uniform statement-staging rule; class-typed exprs write their
            //result last today, but the claim removes the reliance on that
            //luck. StmtPeakDepth's ThrowStmt case tracks the claim=1).
            EvalAreaClaim exprClaim(*this, 1);
            uint16_t exprSlot = exprClaim.base();
            EmitExpression(*th.Expr(), emitter, exprSlot);
            emitter.Emit(OpCode::OP_Throw);
            emitter.EmitUint16(exprSlot);
        }
        return;
}

    //Phase 9d-2: super(args); — forward to the direct parent constructor
    //(EmitSuperCtorCall). No class/parent (resolver already reported) is a
    //no-op.
void VmBackend::Access(SnSuperCallStmt& stmt) {
    auto& sc = static_cast<SnSuperCallStmt&>(stmt);
    if (!m_pCurrClass || !m_pCurrClass->SuperClass())
        return;  //resolver already reported; emit nothing
    EmitSuperCtorCall(sc, m_pCurrClass->SuperClass());
}

//0.9.11 T6 (D10): the super-call tail — the resolver-selected parent ctor
//drives the invocation: a registered selection calls through its function
//slot; a null selection (builtin parent, or a parent without ctors) keeps
//the CtorSlotFor table path (0.9.11 v2.6 stub classes answer their
//rebuilt ctor members there); a selected-but-unregistered ctor emits no
//call. Claim [0]=this, [1..N]=one FormalBinding per formal (caller args
//first, then the defaults of the omitted trailing formals — P3), bulk
//copy to callParamBase, then OP_CallMethodDirect. No parent call (0xFFFF)
//is a legal no-op — the resolver guarantees no args in that case.
void VmBackend::EmitSuperCtorCall(SnSuperCallStmt& sc, SnClassDecl* pParent) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
    //Per-unit: a cross-unit parent slots as an import placeholder
    //(ClassSlotFor).
    const uint16_t parentClassIdx =
        static_cast<uint16_t>(ClassSlotFor(*pParent));
    SnFunction* pParentCtor = RegisteredCtor(sc.CtorFunction());
    uint16_t ctorIdx = 0xFFFF;
    if (pParentCtor)
        ctorIdx = static_cast<uint16_t>(FunctionSlotFor(*pParentCtor));
    else if (!sc.CtorFunction())
        ctorIdx = CtorSlotFor(*pParent, parentClassIdx);
    if (ctorIdx == 0xFFFF)
        return;  //no parent call to emit; args were rejected by resolver
    //Defaults-aware bindings (P3): the builtin table path carries no
    //AST ctor, so BuildCtorBindings returns the caller-arg count and
    //leaves the bindings empty — EmitCtorCallBindings then falls
    //back to the pre-P3 positional shape.
    std::vector<SnExpression*> callerArgs;
    for (auto &arg : sc.Args())
        callerArgs.push_back(&arg);
    std::vector<FormalBinding> bindings;
    const size_t totalFormals = BuildCtorBindings(pParentCtor,
                                                  callerArgs, bindings);
    DefaultEmitGuard defGuard{*this, pParentCtor,
                              BindingsEmitDefaults(bindings)};

    const uint16_t n = static_cast<uint16_t>(1 + totalFormals);
    EvalAreaClaim claim(*this, n);
    const uint16_t claimBase = claim.base();

    //this (local 0 in a method) → claim[0], staged before the
    //bindings (StageReceiverInClaim contract).
    StageReceiverInClaim(1, 0, claimBase, emitter);

    //Bindings → claim[1..N] (positional only; resolver rejected named).
    //thisSlot=0 (local 0 = this): the receiver is staged at claim[0], so
    //0 is where a `this` default would read — a `new` call instead passes
    //UINT16_MAX (its object is not allocated yet). A parent-ctor default
    //can no longer reference `this` (rejected at the parent's declaration).
    EmitCtorCallBindings(bindings, callerArgs, claimBase, emitter, 0);

    //Bulk-copy claim → callParamBase, then call the parent ctor.
    CopyClaimToCallParams(claimBase, n, emitter);
    emitter.Emit(OpCode::OP_CallMethodDirect);
    emitter.EmitUint16(ctorIdx);
    emitter.EmitUint16(m_currFunc->callParamBase);
    emitter.EmitUint16(kInstDescNone);  //own-desc word: ctors declare none
    emitter.Emit(OpCode::OP_ParaEnd);
}

} //namespace nlang
