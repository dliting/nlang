/*---
    EmitStmtDecl.cpp — 局部声明与断言语句发射（赋值族在 EmitStmtAssign.cpp）。
    从 VmBackend.cpp 抽取（2026-09-25 可维护性重构，零行为变化）。
---*/
#include "VmBackend.h"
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

void VmBackend::Access(SnLocalDeclStmt& stmt) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
        auto& decl = static_cast<SnLocalDeclStmt&>(stmt);
        //0.7.3 B: an array type expression binds Field() to its interned
        //array token (alias uses included — the alias pre-pass splices the
        //target type in before resolve), so one Field() read plus
        //RuntimeTypeKind files every local, arrays included. The separate
        //IsArrayType shape branch and element walk are gone.
        SnField* evalType = decl.Type()->Field();
        //v0.12.6 Task 7 (spec §8): a static declarant takes a module
        //slot, not a frame slot — no AllocLocal, no per-declarator
        //allocation opcodes. The decomposed init assign (NF_Generated,
        //the immediately following statement) emits the once-guard.
        if (decl.NodeFlags() & NF_Static) {
            RegisterStaticLocalDeclarators(decl, evalType);
            return;
        }
        for (auto& local : decl.Decls())
            EmitLocalDeclaratorStorage(decl, local, evalType, emitter);
        return;
}

//One non-static declarator's storage: slot allocation plus the
//kind-specific creation opcodes. 0.10.7 D2: per-declarator slot kind —
//a size payload makes only its own slot an array handle (the statement
//type is never re-bound). v0.13.9: a promoted target and a reference
//declarator both take the byref pair representation (the GC roots the
//pair's base handle); the promoted one also gets its activation-time
//box (EmitStmtRef.cpp), the reference one its pair from the binding
//assign that follows.
uint16_t VmBackend::EmitLocalDeclaratorStorage(SnLocalDeclStmt& decl,
    const SnLocalDeclStmt::LocalDecl& local, SnField* evalType,
    BytecodeEmitter& emitter)
{
    auto* pDeclNode = local.pNode.get();
    //0.13.10 Task 6: a captured local owns no frame slot — the display
    //field IS the storage (EmitCaptureStorage.cpp).
    if (EmitCapturedDeclaratorStorage(pDeclNode, evalType, emitter))
        return 0;
    const bool bPromoted = pDeclNode
        && pDeclNode->ContainFlags(NF_Promoted);
    const bool bRefLocal = decl.Type()->ContainFlags(NF_Ref);
    //Task 11: promoted storage and reference bindings take SEPARATE
    //descriptor kinds — both hold a heap handle in the low half (same
    //GC class), but the promoted slot's upper half is stale while the
    //reference slot holds the real (base, cell) pair the debug display
    //dereferences. The & family split (ByrefSlotKindOfType) reads a
    //scalar/string/enum cell-0 pair as first-field storage, not as the
    //whole record (the D9 offset-0 convention).
    uint8_t typeKind = local.bArrayType
        ? static_cast<uint8_t>(RTK_Array)
        : RuntimeTypeKind(evalType);
    if (bRefLocal)
        typeKind = ByrefSlotKindOfType(evalType);
    else if (bPromoted)
        typeKind = RTK_Promoted;
    //0.13.10 Task 9: the slot keys on the declaration descriptor, not
    //the name — a shadowed outer binding keeps its own storage (for-head
    //declarators arrive here through the for-init declaration emission).
    uint16_t offset = AllocDeclSlot(pDeclNode, local.name, typeKind);
    if (bPromoted) {
        EmitPromotedDeclStorage(offset, evalType, emitter);
        return offset;
    }
    if (typeKind == RTK_Struct && evalType
        && evalType->Kind() == NK_StructDecl)
        EmitStructDeclStorage(offset, *evalType, emitter);
    //Class and array types start as null (0) — no allocation needed.
    return offset;
}

//Struct-typed declarator: heap allocation through OP_AllocStruct. A
//cross-unit struct slots as an import placeholder (StructSlotFor); the
//fieldCount operand comes from the AST — a placeholder record carries
//no metadata (the executor allocates from the linked table; the
//operand is a disassembly aid, identical to the table for own
//entries).
void VmBackend::EmitStructDeclStorage(uint16_t offset, SnField& evalType,
    BytecodeEmitter& emitter)
{
    auto& structDecl = static_cast<SnStructDecl&>(evalType);
    //v0.13.21 (M-3): the descriptor word rides every OP_AllocStruct form —
    //the stamp is what the struct T-ops read off the record.
    const uint16_t descIdx = DescriptorIndexFor(structDecl);
    emitter.Emit(OpCode::OP_AllocStruct);
    emitter.EmitUint16(offset);
    emitter.EmitUint16(static_cast<uint16_t>(
        StructSlotFor(structDecl)));
    emitter.EmitUint16(static_cast<uint16_t>(
        structDecl.FieldCount()));
    emitter.EmitUint16(descIdx);
}

//v0.12.6 Task 7 (spec §8): one module slot per static declarant —
//ownerKind=2, the owning function's record name as ownerKey (display
//and cross-module identity; same-named locals in different functions
//are different slots). hasInitializer starts 0: the decomposed init
//assign's once-guard (EmitStaticLocalInitSequence) flips it at
//emission, so an initializer-less static keeps D9's read-zero
//machinery and an initialized one joins D12's bit discipline.
void VmBackend::RegisterStaticLocalDeclarators(SnLocalDeclStmt& decl,
    SnField* evalType) {
    for (auto& local : decl.Decls()) {
        NLANG_ASSERT(m_compiledModule.staticSlots.size() < 0xFFFF
            && "static slot table overflow");
        const uint16_t slotIdx = static_cast<uint16_t>(
            m_compiledModule.staticSlots.size());
        CompiledStaticSlot slot;
        slot.name = local.name;
        slot.ownerKey = m_currFunc->func->name;
        slot.ownerKind = 2;   //static local
        //v0.13.21 Task 9 (NCU 2.35): the slot table speaks the storage
        //tier — a top-level struct-instantiation leaf re-anchors to the
        //closed row (StorageTierTypeDescOf); a static local has no
        //record twin to keep the signature tier.
        slot.type = StorageTierTypeDescOf(
            BuildTypeDesc(evalType, LeafSlotResolvers()), evalType);
        m_currFunc->staticLocalSlots[local.name] = slotIdx;
        //0.13.10: stamp the descriptor too — a static local captured by
        //an inner lambda resolves through the descriptor's slot index
        //(statics never live in a display; the resolver arm answers
        //before the capture arm).
        if (local.pNode)
            local.pNode->SetStaticSlotIdx(slotIdx);
        m_compiledModule.staticSlots.push_back(std::move(slot));
    }
}

    //Assert statement: assert(cond); - exit(1) on failure.
    //Codegen pattern: evaluate condition, OP_JumpIfNot to fail block,
    //fail block emits OP_AssertFail which throws (caught by main → exit 1).
void VmBackend::Access(SnAssertStmt& stmt) {
    BytecodeEmitter& emitter = *m_pCurrEmitter;
        auto& as = static_cast<SnAssertStmt&>(stmt);
        //Condition staging: EvalAreaClaim, never tempSlot (round-9 — a
        //binary cond parks its LEFT operand in the staging slot across
        //the nested RIGHT emission; the EmitBinding struct deep-copy
        //scratch on tempSlot corrupted it and flipped the verdict).
        //StmtPeakDepth's AssertStmt case tracks the claim=1; scope ends
        //at the JumpIfNot operand.
        size_t jumpToFail;
        {
            EvalAreaClaim condClaim(*this, 1);
            uint16_t condSlot = condClaim.base();
            EmitExpression(*as.Cond(), emitter, condSlot);
            emitter.Emit(OpCode::OP_JumpIfNot);
            jumpToFail = emitter.CurrentOffset();
            emitter.EmitUint16(0);  //placeholder
            emitter.EmitUint16(condSlot);
        }
        //Success path: jump over fail block
        emitter.Emit(OpCode::OP_Jump);
        size_t jumpToEnd = emitter.CurrentOffset();
        emitter.EmitUint16(0);  //placeholder
        //Fail block
        size_t failStart = emitter.CurrentOffset();
        emitter.Emit(OpCode::OP_AssertFail);
        //Message constant: intern the EMPTY string — VmExecutor prints
        //"assertion failed" alone when the message is empty. The index
        //must come from the pool: a unit with no other string constants
        //has no slot 0 at all (nlink's operand bounds check rejected
        //the historical hardcoded 0, which silently named whatever
        //string happened to be interned first).
        emitter.EmitUint16(AddStringConstant(""));
        //End
        size_t endPos = emitter.CurrentOffset();
        emitter.PatchUint16(jumpToFail, static_cast<uint16_t>(failStart));
        emitter.PatchUint16(jumpToEnd, static_cast<uint16_t>(endPos));
        return;
}
} //namespace nlang
