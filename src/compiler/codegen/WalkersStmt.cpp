/*---
    WalkersStmt.cpp — 帧尺寸 walker 语句域：
    语句求值峰值深度族 + 调用槽统计入口（maxArgs 走查族在 WalkersMaxArgs.cpp）。
    从 VmBackend.cpp 抽取（2026-09-25 可维护性重构，零行为变化：
    walker 与共享谓词提升为 VmBackend 静态成员，见 VmBackend.h）。
---*/
#include "VmBackend.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnData.h>
#include <unordered_set>

namespace nlang {
uint16_t VmBackend::StmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    NodeKind kind = stmt.Kind();
    if (kind == NK_Paragraph)
        return ParagraphPeakDepth(stmt, visited);
    if (kind == NK_ReturnStmt)
        return ReturnStmtPeakDepth(stmt, visited);
    if (kind == NK_InvokeStmt) {
        auto& invoke = static_cast<SnInvokeStmt&>(stmt);
        //Claim 1 stages the discarded result (codegen, round-9).
        return 1 + ExprPeakDepth(*invoke.Expr(), visited);
    }
    if (kind == NK_DeferStmt)
        return DeferStmtPeakDepth(stmt, visited);
    if (kind == NK_LocalDeclStmt) {
        auto& decl = static_cast<SnLocalDeclStmt&>(stmt);
        //Initializer is handled by a subsequent AssignStmt.
        return 0;
    }
    if (kind == NK_AssignStmt)
        return AssignStmtPeakDepth(stmt, visited);
    if (kind == NK_IfStmt)
        return IfStmtPeakDepth(stmt, visited);
    if (kind == NK_WhileStmt)
        return WhileStmtPeakDepth(stmt, visited);
    if (kind == NK_DoStmt)
        return DoStmtPeakDepth(stmt, visited);
    if (kind == NK_ForStmt)
        return ForStmtPeakDepth(stmt, visited);
    if (kind == NK_SwitchStmt)
        return SwitchStmtPeakDepth(stmt, visited);
    if (kind == NK_ForeachStmt)
        return ForeachStmtPeakDepth(stmt, visited);
    if (kind == NK_BreakStmt || kind == NK_ContinueStmt) {
        return 0;
    }
    if (kind == NK_AssertStmt)
        return static_cast<SnAssertStmt&>(stmt).IsVerification() ? 0 : AssertStmtPeakDepth(stmt, visited);
    if (kind == NK_TryStmt)
        return TryStmtPeakDepth(stmt, visited);
    if (kind == NK_SuperCallStmt)
        return SuperCallStmtPeakDepth(stmt, visited);
    if (kind == NK_ThrowStmt)
        return ThrowStmtPeakDepth(stmt, visited);
    if (kind == NK_CompoundAssignStmt)
        return CompoundAssignStmtPeakDepth(stmt, visited);
    if (kind == NK_SubscriptAssignStmt)
        return SubscriptAssignStmtPeakDepth(stmt, visited);
    return 0;
}

//NK_Paragraph arm of StmtPeakDepth.
uint16_t VmBackend::ParagraphPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& para = static_cast<SnParagraph&>(stmt);
    uint16_t d = 0;
    for (auto& child : para.Statements()) {
        uint16_t cd = StmtPeakDepth(child, visited);
        if (cd > d) d = cd;
    }
    return d;
}

//NK_ReturnStmt arm of StmtPeakDepth.
uint16_t VmBackend::ReturnStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& ret = static_cast<SnReturnStmt&>(stmt);
    return ret.Result() ? ExprPeakDepth(*ret.Result(), visited) : 0;
}

//NK_AssignStmt arm of StmtPeakDepth.
uint16_t VmBackend::AssignStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& assign = static_cast<SnAssignStmt&>(stmt);
    //Walk the Left() lvalue too: a member-assign whose receiver is a
    //List/Dict subscript (`li[i].f = v`) emits a synthetic get() call
    //claiming 2 evalArea slots — under-reserving evalArea corrupts the
    //frame (walker-symmetry discipline, 5th instance).
    uint16_t l = assign.Left()
        ? ExprPeakDepth(*assign.Left(), visited) : 0;
    uint16_t r = assign.Right()
        ? ExprPeakDepth(*assign.Right(), visited) : 0;
    //Member targets park their staging in EvalAreaClaims (round-4):
    //array member-write (`arr[i].f = v`) claims 3 [array, index,
    //value]; plain member (`obj.f = v`), struct-to-struct and
    //container member-write (`li[i].f = v`) claim 2 [receiver, value].
    //The walker cannot cheaply separate the shapes, so claim a uniform
    //3 — over-reserving is the safe direction (container receivers
    //also count their get() claim inside the SubscriptExpr case).
    uint16_t claim = 0;
    if (assign.Left() && assign.Left()->Kind() == NK_MemberExpr)
    {
        //Stage-2: the array member-write claim is receiver + N indices
        //+ value (rank 1 gives the old uniform 3).
        size_t n = 1;
        auto& member = static_cast<SnMemberExpr&>(*assign.Left());
        if (member.Inner() && member.Inner()->Kind() == NK_SubscriptExpr)
            n = static_cast<SnSubscriptExpr&>(
                *member.Inner()).Indices().size();
        claim = static_cast<uint16_t>(2 + n);
    }
    //Identifier targets stage the RHS in an EvalAreaClaim(1) before
    //copying to the destination (round-7 — aliasing family). The same
    //budget covers the struct shapes: the plain-local struct branch
    //stages via tempSlot2 (no claim), while the implicit this-field
    //branch nests the struct-aware store tail's own claim(1)
    //(EmitStructAwareStoreField) — the uniform identifier claim of 1
    //fits both (over-reserve is the safe direction).
    //0.13.10 Task 6: a CAPTURED target claims 2 — every flavor of
    //EmitCapturedAssign parks [display record, value] in an exclusive
    //claim (the bind-init pair staging included).
    else if (assign.Left()
        && assign.Left()->Kind() == NK_IdentifierExpr)
    {
        claim = 1;
        auto& idExpr = static_cast<SnIdentifierExpr&>(*assign.Left());
        if (IsCapturedField(idExpr.Field()))
            claim = 2;
    }
    return claim + (l > r ? l : r);
}

//NK_IfStmt arm of StmtPeakDepth.
uint16_t VmBackend::IfStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& ifStmt = static_cast<SnIfStmt&>(stmt);
    //Claim 1 stages the condition (codegen, round-9).
    uint16_t d = 1 + ExprPeakDepth(*ifStmt.Cond(), visited);
    if (ifStmt.ThenStmt()) {
        uint16_t td = StmtPeakDepth(*ifStmt.ThenStmt(), visited);
        if (td > d) d = td;
    }
    if (ifStmt.ElseStmt()) {
        uint16_t ed = StmtPeakDepth(*ifStmt.ElseStmt(), visited);
        if (ed > d) d = ed;
    }
    return d;
}

//NK_WhileStmt arm of StmtPeakDepth.
uint16_t VmBackend::WhileStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& whileStmt = static_cast<SnWhileStmt&>(stmt);
    //Claim 1 stages the condition (codegen, round-9).
    uint16_t d = 1 + ExprPeakDepth(*whileStmt.Cond(), visited);
    if (whileStmt.Body()) {
        uint16_t bd = StmtPeakDepth(*whileStmt.Body(), visited);
        if (bd > d) d = bd;
    }
    return d;
}

//NK_DoStmt arm of StmtPeakDepth.
uint16_t VmBackend::DoStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& dw = static_cast<SnDoStmt&>(stmt);
    //Claim 1 stages the condition (codegen, round-9).
    uint16_t d = 1 + ExprPeakDepth(*dw.Cond(), visited);
    if (dw.Body()) {
        uint16_t bd = StmtPeakDepth(*dw.Body(), visited);
        if (bd > d) d = bd;
    }
    return d;
}

//NK_ForStmt arm of StmtPeakDepth.
uint16_t VmBackend::ForStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& forStmt = static_cast<SnForStmt&>(stmt);
    uint16_t d = 0;
    if (forStmt.Init()) { uint16_t id = StmtPeakDepth(*forStmt.Init(), visited); if (id > d) d = id; }
    //Round-10: a for-init local decl decomposes into AssignStmts
    //(InitExtras) that the codegen emits after Init() — mirror them or
    //a staged initializer drifts past the reserved frame.
    for (auto* pExtra : forStmt.InitExtras()) {
        uint16_t ed = StmtPeakDepth(*pExtra, visited);
        if (ed > d) d = ed;
    }
    //Claim 1 stages the condition (codegen, round-9).
    if (forStmt.Cond()) { uint16_t cd = 1 + ExprPeakDepth(*forStmt.Cond(), visited); if (cd > d) d = cd; }
    if (forStmt.Fini()) { uint16_t fd = StmtPeakDepth(*forStmt.Fini(), visited); if (fd > d) d = fd; }
    //0.13.10 Task 9: the back-edge display activation claims one eval
    //slot per captured loop-head local to carry the old display's
    //values into the fresh instance (EmitLoopDisplayActivation). The
    //grammar wraps every loop body in a paragraph (WrapLoopBody), so
    //the assert-bearing accessor replaces the old silent kind check.
    {
        SnParagraph& body = *forStmt.BodyParagraph();
        if (body.HasCapturedLoopHeads()) {
            uint16_t ad = static_cast<uint16_t>(
                body.CapturedLoopHeads().size());
            if (ad > d) d = ad;
        }
    }
    if (forStmt.Body()) { uint16_t bd = StmtPeakDepth(*forStmt.Body(), visited); if (bd > d) d = bd; }
    return d;
}

//NK_SwitchStmt arm of StmtPeakDepth.
uint16_t VmBackend::SwitchStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& sw = static_cast<SnSwitchStmt&>(stmt);
    uint16_t d = ExprPeakDepth(*sw.Cond(), visited);
    for (auto* c : sw.Cases()) {
        //SnCaseClause inherits SyntaxNode, not SnStatement — inline the walk.
        //Claim 1 stages each case-label (codegen, round-9; labels are
        //sequential so one claim's worth suffices — Phase 12 multi-label
        //keeps the same reasoning: one label claims at a time).
        for (auto* pLabel : c->Labels()) {
            uint16_t cd = 1 + ExprPeakDepth(*pLabel, visited);
            if (cd > d) d = cd;
        }
        if (c->Body()) {
            for (auto& s : c->Body()->Statements()) {
                uint16_t sd = StmtPeakDepth(s, visited);
                if (sd > d) d = sd;
            }
        }
    }
    //Round-10: the default clause body is emitted after the cases —
    //walk it like a case body (SnParagraph, not SnStatement).
    if (sw.Default()) {
        for (auto& s : sw.Default()->Statements()) {
            uint16_t sd = StmtPeakDepth(s, visited);
            if (sd > d) d = sd;
        }
    }
    return d;
}

//NK_ForeachStmt arm of StmtPeakDepth.
//0.13.10 Task 9 review fix: value-flavor struct heads deep-copy into the
//fresh display's born record through EmitStructAwareStoreField, whose
//tail claims one staging slot inside the activation window. Shared by
//the for/foreach walkers (walker/codegen symmetry).
bool VmBackend::LoopHeadUsesStructTail(SnParagraph& loopBody) const
{
    for (auto* pHead : loopBody.CapturedLoopHeads()) {
        auto* pDisplayField = CapturedDisplayFieldOf(pHead);
        if (!pDisplayField || pDisplayField->ContainFlags(NF_Ref)
            || pDisplayField->ContainFlags(NF_Promoted))
            continue;
        auto* pType = pDisplayField->EvalDataType();
        if (pType && RuntimeTypeKind(pType) == RTK_Struct
            && pType->Kind() == NK_StructDecl)
            return true;
    }
    return false;
}

uint16_t VmBackend::ForeachStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& fe = static_cast<SnForeachStmt&>(stmt);
    uint16_t d = ExprPeakDepth(*fe.Iterable(), visited);
    if (fe.Body()) {
        uint16_t bd = StmtPeakDepth(*fe.Body(), visited);
        if (bd > d) d = bd;
    }
    //0.13.10 Task 9 review fix: the head copies' struct-aware tail
    //claims one staging slot when a value-flavor struct head deep-copies
    //into the display's born record (the activation itself claims
    //nothing — foreach re-derives heads from the iterator each pass).
    if (LoopHeadUsesStructTail(*fe.BodyParagraph()) && d < 1)
        d = 1;
    return d;
}

//NK_AssertStmt arm of StmtPeakDepth.
uint16_t VmBackend::AssertStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& as = static_cast<SnAssertStmt&>(stmt);
    //Claim 1 stages the condition (codegen, round-9).
    return 1 + ExprPeakDepth(*as.Cond(), visited);
}

//NK_TryStmt arm of StmtPeakDepth.
uint16_t VmBackend::TryStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& ts = static_cast<SnTryStmt&>(stmt);
    uint16_t d = 0;
    if (ts.TryBody()) { uint16_t bd = StmtPeakDepth(*ts.TryBody(), visited); if (bd > d) d = bd; }
    for (auto* c : ts.Catches()) {
        //v0.13.23 Task 6 (catch filters): mirror the trampoline's
        //claim(1) + the filter expression's own peak (the tail emission
        //runs at claim depth 0, so the frame's reserved evalArea must
        //still cover it — same shape as the AssertStmt condition arm).
        if (c->FilterExpr()) { uint16_t fd = 1 + ExprPeakDepth(*c->FilterExpr(), visited); if (fd > d) d = fd; }
        if (c->Body()) { uint16_t bd = StmtPeakDepth(*c->Body(), visited); if (bd > d) d = bd; }
    }
    if (ts.FinallyBody()) { uint16_t fd = StmtPeakDepth(*ts.FinallyBody(), visited); if (fd > d) d = fd; }
    return d;
}

//NK_SuperCallStmt arm of StmtPeakDepth. Instance method: the parent
//class comes from m_pCurrClass (set for the class being emitted).
uint16_t VmBackend::SuperCallStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& sc = static_cast<SnSuperCallStmt&>(stmt);
    //Mirror the codegen's EvalAreaClaim(1 + totalFormals) — omitted
    //trailing formals stage their defaults (P3), so the claim covers
    //the parent ctor's full formal count. peakDepth without the
    //claimSize under-sizes evalArea and super-arg staging writes past
    //the frame (heap-buffer-overflow, deterministic in codegen).
    //0.9.11 T6: the resolver-selected parent ctor (registered filter,
    //walker/codegen symmetry); null (builtin table path, no selection,
    //or an unregistered selection whose call codegen skips) falls back
    //to the caller-arg count — over-reserving, never under.
    SnFunction* pParentCtor = RegisteredCtor(sc.CtorFunction());
    const size_t totalFormals = pParentCtor
        ? pParentCtor->Params().size() : sc.ArgCount();
    uint16_t claimSize = static_cast<uint16_t>(1 + totalFormals);
    uint16_t d = 0;
    for (auto &arg : sc.Args()) {
        uint16_t ad = ExprPeakDepth(arg, visited);
        if (ad > d) d = ad;
    }
    return claimSize + CtorDefaultExprDepth(pParentCtor, visited, d);
}

//NK_ThrowStmt arm of StmtPeakDepth.
uint16_t VmBackend::ThrowStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& th = static_cast<SnThrowStmt&>(stmt);
    //Claim 1 stages the thrown expression (codegen, round-9).
    return th.Expr() ? 1 + ExprPeakDepth(*th.Expr(), visited) : 0;
}

//NK_CompoundAssignStmt arm of StmtPeakDepth.
uint16_t VmBackend::CompoundAssignStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& ca = static_cast<SnCompoundAssignStmt&>(stmt);
    //v0.14.17: a tensor compound body claims 3 slots ([view, value,
    //summed]) plus the read/value subtrees' nested depths — the 0.14.2
    //binary-lowering walker symmetry (claim count + params' depths).
    //Left() is null on a consumed tensor compound.
    if (ca.TensorRead()) {
        uint16_t r = ca.Right()
            ? ExprPeakDepth(*ca.Right(), visited) : 0;
        uint16_t d = ExprPeakDepth(*ca.TensorRead(), visited);
        uint16_t m = r > d ? r : d;
        return 3 + m;
    }
    //0.8.4: a bare subscript LHS (arr[i] += v) parks N indices/old
    //value/RHS in an EvalAreaClaim(rank + 3). Base and indices are
    //emitted directly into the claim slots (no read-path claim of
    //their own — the get()/set() calls ride callParamBase, and the
    //array path is direct element ops), so walk them separately rather
    //than through ExprPeakDepth(*Left()), which would add the read
    //path's own claim(2) on top.
    if (ca.Left() && ca.Left()->Kind() == NK_SubscriptExpr) {
        auto& sub = static_cast<SnSubscriptExpr&>(*ca.Left());
        uint16_t b = ExprPeakDepth(*sub.Array(), visited);
        uint16_t i = 0;
        for (auto *pIndex : sub.Indices())
            i = std::max(i, ExprPeakDepth(*pIndex, visited));
        uint16_t r = ca.Right()
            ? ExprPeakDepth(*ca.Right(), visited) : 0;
        uint16_t m = b > i ? b : i;
        if (r > m) m = r;
        //Stage-2 ND: the claim is N indices + old value + RHS — the
        //same rank + 3 shape EmitCompoundAssignSubscript claims.
        uint16_t claim = 3 + static_cast<uint16_t>(sub.Indices().size());
        return claim + m;
    }
    //Member targets (`obj.f += v` and implicit `this.f += v`) park
    //receiver/old-value/RHS in an EvalAreaClaim(3); the walker cannot
    //distinguish the implicit-this shape (Left is a bare identifier
    //resolving to a this-field at codegen time), so claim 3
    //unconditionally — local targets stage in tempSlot2 and merely
    //over-reserve (the safe direction). Walk the Left() receiver too:
    //`mk().x += 1` hides a call in the receiver.
    uint16_t claim = 3;
    uint16_t l = ca.Left() ? ExprPeakDepth(*ca.Left(), visited) : 0;
    uint16_t r = ca.Right() ? ExprPeakDepth(*ca.Right(), visited) : 0;
    return claim + (l > r ? l : r);
}

//NK_SubscriptAssignStmt arm of StmtPeakDepth.
uint16_t VmBackend::SubscriptAssignStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& sa = static_cast<SnSubscriptAssignStmt&>(stmt);
    //v0.14.2: a bound tensor body IS a 3-arg tensor call — the claim is
    //the arg count plus the params' nested depths (the binary-lowering
    //walker symmetry).
    if (sa.TensorBody()) {
        uint16_t argDepth = 0;
        for (auto &param : sa.TensorBody()->Params()) {
            uint16_t d = ExprPeakDepth(param, visited);
            if (d > argDepth) argDepth = d;
        }
        return 3 + argDepth;
    }
    //Stage-2: the store claim is receiver + N indices + value (the
    //container path lowers to a set() call — same count). Walker
    //symmetry with EmitArrayElementStore's claim(rank + 2), plus one
    //element-handle slot on the stabilization path (struct element
    //type) — the same predicate codegen uses, shared via
    //ArrayElementStoreType.
    const bool elemIsStruct = [this, &sa]() {
        SnField* elemType = ArrayElementStoreType(sa);
        return elemType && RuntimeTypeKind(elemType) == RTK_Struct
            && elemType->Kind() == NK_StructDecl;
    }();
    const uint16_t claim = static_cast<uint16_t>(
        (elemIsStruct ? 3 : 2) + sa.Indices().size());
    uint16_t d = 0;
    for (auto *pIndex : sa.Indices())
        d = std::max(d, ExprPeakDepth(*pIndex, visited));
    uint16_t v = ExprPeakDepth(*sa.Value(), visited);
    uint16_t a = ExprPeakDepth(*sa.Array(), visited);
    uint16_t m = d > v ? d : v;
    if (a > m) m = a;
    return claim + m;
}

//NK_DeferStmt arm of StmtPeakDepth (v0.13.23 defer).
uint16_t VmBackend::DeferStmtPeakDepth(SnStatement& stmt,
    const std::unordered_set<SnFunction*>& visited) {
    auto& defer = static_cast<SnDeferStmt&>(stmt);
    //Claim 1 stages the discarded result: the deferred call stages
    //exactly like an invoke statement's expression at registration time
    //(Access(SnDeferStmt) mirrors Access(SnInvokeStmt) claim-for-claim;
    //the drain replays the staged tail inside the same frame band, so it
    //demands nothing beyond this arm).
    return 1 + ExprPeakDepth(*defer.Call(), visited);
}

VmBackend::CallSlotStats VmBackend::ComputeCallSlotStats(SnFunction& sn) {
    CallSlotStats stats{1, 1};  //min 1 slot each
    std::unordered_set<SnFunction*> visited;
    visited.insert(&sn);

    //Walk body for peakDepth.
    if (sn.Body()) {
        for (auto& stmt : sn.Body()->Statements()) {
            uint16_t d = StmtPeakDepth(stmt, visited);
            if (d > stats.peakDepth) stats.peakDepth = d;
        }
    }

    //Walk body for maxArgs (max callee formal count + slotBase).
    //Reuse a simple recursive helper.
    uint16_t maxArgs = 1;
    if (sn.Body()) {
        for (auto& stmt : sn.Body()->Statements())
            MaxArgsWalkStmt(stmt, maxArgs);
    }
    stats.maxArgs = maxArgs;
    return stats;
}
} //namespace nlang
