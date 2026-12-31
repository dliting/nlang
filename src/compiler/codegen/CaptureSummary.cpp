/*---
    CaptureSummary.cpp — v2.37 契约摘要的产码侧捕获（0.16.31 设计 §3，
    裁定 S3-8/S3-9）：GenerateFunction 每条记录臂末尾调用
    CaptureContractSummary，把公开面的 @requires/@ensures/@invariant
    经 contract_summary::Lower 降为规范行，同时收获体的直接效应面
    （共享态写入、own 调用边、native 触达）；FinalizeContractSummaries
    在 GenerateAllBytecode 之后跨 own 调用图闭包 blocking 位。

    信任链的保守性（为何"未知即 blocking"）：
    - 值调用 / new / 未解析构造 → unclassifiable → 整份摘要丢弃；
    - 跨单元被调 → 丢弃（批次 1 只信单单元闭包，跨单元合并延后）；
    - own 被调方摘要被丢（非公开 / 原生不发布 / 体不可分类）→ 它对
      调用方贡献 blocking=true——消费方对 blocking=false 的调用可以
      推理，缺位意味着效应面未知，不得声称干净。
    blocking=false 且 writes 已知时，消费方的推理才有事实可依。

    指纹不在本文件：saver 在写盘时对最终 payload 盖章
    （ModuleSaverRecordsFuncs.cpp 的 WriteFunctionSummary），本文件只
    决定 payload 内容——终值定案后盖章，不留过期指纹。
---*/
#include "VmBackend.h"
#include "ContractSummaryExpr.h"
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnStatements.h>
#include <nlang/compiler/SyntaxNode.h>
#include <nlang/core/TypeArgSpelling.h>
#include <functional>
#include <optional>
#include <string>

namespace nlang {

namespace {

//One type row's spelling: keyword leaves through the shared leaf table
//(the canonical spelling source), declared types through the row name.
std::string SpellTypeRow(const SnField* row)
{
    if (!row) return "void";
    if (const auto* kw = FindTypeLeafKeyword(row->Kind()))
        return kw->keyword;
    return row->Name();
}

//A formal's spelling: the resolved row answers everything — keyword
//leaves through the leaf table, declared and array-typed rows through
//the row name (deterministic per AST; the fingerprint binds identity).
std::string SpellParamType(const SnFormalParam& param)
{
    const auto* type = param.Type();
    if (type && type->Field())
        return SpellTypeRow(type->Field());
    return SpellTypeRow(param.EvalDataType());
}

//The quadruple's signature face: "ret name(t1 p1, t2 p2)". Informational
//(the fingerprint binds the binary identity), but still producer-
//deterministic: same AST, same string.
std::string SpellSignature(const SnFunction& fn)
{
    std::string s;
    if (const auto* ret = fn.ReturnType())
        s = SpellTypeRow(ret->Field());
    else
        s = "void";
    s += ' ';
    s += fn.Name();
    s += '(';
    bool first = true;
    for (const auto& param : fn.Params())
    {
        if (!first) s += ", ";
        first = false;
        s += SpellParamType(param);
        s += ' ';
        s += param.Name();
    }
    s += ')';
    return s;
}

//The writes-list name of a shared-state field: owner-qualified when the
//owner is a named declaration, bare otherwise. A bare name can only
//come from a fieldless owner shape, which batch 1 never lowers.
std::string WriteNameOf(const SnField& field)
{
    if (const auto* owner = dynamic_cast<const SnClassDecl*>(field.Parent()))
        return owner->Name() + "." + field.Name();
    if (const auto* owner = dynamic_cast<const SnStructDecl*>(field.Parent()))
        return owner->Name() + "." + field.Name();
    return field.Name();
}

//Classify an lvalue's named storage: shared-state fields land in the
//writes set (parity with the verifier's own rule — identifier Field(),
//or a member expr's inner identifier Field). Params, locals and the
//result are frame storage, not shared state. Returns true when the walk
//may continue (target classified or there is no named target); a
//refusal would mean an unlowerable lvalue shape, which today has none.
bool NoteWriteTarget(const SnExpression& lhs, VmBackend::DirectSummaryEffects& fx)
{
    const SnField* field = nullptr;
    if (lhs.Kind() == NK_IdentifierExpr)
    {
        field = static_cast<const SnIdentifierExpr&>(lhs).Field();
    }
    else if (lhs.Kind() == NK_MemberExpr)
    {
        const auto& member = static_cast<const SnMemberExpr&>(lhs);
        if (member.Inner() && member.Inner()->Kind() == NK_IdentifierExpr)
            field = member.Inner()->Field();
    }
    if (field && (field->Kind() == NK_ClassField
                  || field->Kind() == NK_StructField))
        fx.writes.insert(WriteNameOf(*field));
    return true;
}

//The direct effect walk: one dispatch over the body tree. Statement
//kinds with an lvalue classify the target and keep walking (their
//children re-enter here; only statement kinds write); invoke shapes
//resolve the callee face; everything else recurses. Returns false when
//the shape is unclassifiable (value call, new, unresolved ctor, or a
//cross-unit callee) — the caller drops the whole summary.
//(Non-const node: the list iterators predate const cleanliness — the
//walk never mutates.)
bool WalkEffects(SyntaxNode& node, VmBackend& backend,
                 VmBackend::DirectSummaryEffects& fx)
{
    switch (node.Kind())
    {
    case NK_AssignStmt:
    {
        auto& assign = static_cast<SnAssignStmt&>(node);
        if (!NoteWriteTarget(*assign.Left(), fx)) return false;
        break;
    }
    case NK_CompoundAssignStmt:
    {
        auto& assign = static_cast<SnCompoundAssignStmt&>(node);
        if (!NoteWriteTarget(*assign.Left(), fx)) return false;
        break;
    }
    case NK_SubscriptAssignStmt:
    {
        //Element store: the container's own field (if any) is
        //conservatively a write — the container's contents changed.
        auto& assign = static_cast<SnSubscriptAssignStmt&>(node);
        if (!NoteWriteTarget(*assign.Array(), fx)) return false;
        break;
    }
    case NK_InvokeExpr:
    {
        const auto& call = static_cast<const SnInvokeExpr&>(node);
        if (call.CalleeExpr())
            return false;                    //value/delegate call: opaque
        SnFunction* target = call.Callee();
        if (!target)
            target = call.CtorFunction();
        if (!target)
            return false;                    //unresolved call face: opaque
        if (!backend.OwnFuncIndex(target))
            return false;                    //cross-unit callee: batch 1 drops
        fx.ownCallees.insert(target);
        break;                               //arguments keep walking
    }
    case NK_NewExpr:
        return false;                        //allocation face: unclassifiable
    default:
        break;
    }
    for (auto& child : node.Children())
        if (!WalkEffects(static_cast<SyntaxNode&>(child), backend, fx))
            return false;
    return true;
}

//One clause mode to its wire byte; nullopt for a mode with no wire
//spelling — the caller drops the whole summary rather than guess
//(S3-4's all-or-nothing). Decreases is skipped before this map: it is
//termination metadata, not a caller obligation.
std::optional<uint8_t> SummaryWireMode(SnAssertStmt::Mode mode)
{
    switch (mode) {
    case SnAssertStmt::Mode::Requires:
        return uint8_t{SummaryModeRequires};
    case SnAssertStmt::Mode::Ensures:
        return uint8_t{SummaryModeEnsures};
    case SnAssertStmt::Mode::Invariant:
        return uint8_t{SummaryModeInvariant};
    default:
        return std::nullopt;
    }
}

} //namespace

//GenerateFunction calls this on BOTH record arms, after the record has
//collected its signature descs and (body arm) its final bytecode. The
//summary content lands here; the blocking bit stays false for the
//finalize closure to settle, and the fingerprint stamps at save time.
void VmBackend::CaptureContractSummary(SnFunction& func,
                                       CompiledFunction& compiledFunc,
                                       size_t funcIdx)
{
    const bool native = func.ContainFlags(NF_Native);
    if (!native && !func.Body())
        return;                              //abstract / body-less non-native
    if (func.AccessType() != FA_Public)
        return;                              //the design's public-face scope

    DirectSummaryEffects fx;
    //A native face reaches the host boundary by definition; its field
    //writes are unknowable here (documented semantics: the writes
    //list is not exhaustive for blocking faces).
    if (native)
        fx.nativeCall = true;
    else if (!WalkEffects(*func.Body(), *this, fx) || fx.unclassifiable)
        return;                              //drop: unknown effect face

    ContractSummary summary;
    summary.signature = SpellSignature(func);
    for (const auto& clause : func.Contracts())
    {
        if (clause->AssertionMode() == SnAssertStmt::Mode::Decreases)
            continue;                        //termination metadata, not a
                                             //caller obligation — skip it
        const auto wireMode = SummaryWireMode(clause->AssertionMode());
        if (!wireMode)
            return;                          //not a wire mode: drop, never
                                             //guess (S3-4's all-or-nothing)
        auto lowered = contract_summary::Lower(func, *clause->Cond());
        if (!lowered)
            return;                          //one unlowerable clause drops
                                             //the whole summary
        //Each clause is self-contained: its rows vector and root index
        //are clause-local (the loader bounds rootIndex by the clause's
        //own rowCount; the rebuilder walks the same per-clause table).
        ContractSummaryClause carried;
        carried.mode = *wireMode;
        carried.rootIndex = lowered->rootIndex;
        carried.rows = std::move(lowered->rows);
        summary.clauses.push_back(std::move(carried));
    }

    summary.writes.assign(fx.writes.begin(), fx.writes.end());
    summary.present = true;
    compiledFunc.summary = std::move(summary);
    m_summaryDirectEffects[funcIdx] = std::move(fx);
}

//GenerateUnits calls this per unit, after GenerateAllBytecode: every
//record is final (the intrinsic channel has stamped its flags), the
//own-region indices are stable, and the image is about to be pushed.
//Blocking closes over the own-unit call graph; a summary-less own
//callee contributes blocking — absence of a captured face means the
//effect face is unknown, and unknown outranks clean.
//The callee-scan half of the blocking closure: a native face blocks by
//definition; otherwise any own callee whose face is missing from the
//capture map (unknown → blocking) or that itself reaches an effect
//blocks. The recursion rides the caller's memoized closure.
bool VmBackend::OwnCalleeBlocks(size_t idx,
    const std::function<bool(size_t)>& reachesEffect) const
{
    const DirectSummaryEffects& fx = m_summaryDirectEffects.at(idx);
    if (fx.nativeCall)
        return true;
    for (SnFunction* callee : fx.ownCallees)
    {
        const auto fit = m_funcIndexMap.find(callee);
        if (fit == m_funcIndexMap.end())
            return true;                     //cannot happen for a captured
                                             //face; kept as a sound default
        if (!m_summaryDirectEffects.count(fit->second))
            return true;                     //own callee with no captured
                                             //face: unknown → blocking
        if (reachesEffect(fit->second))
            return true;
    }
    return false;
}

void VmBackend::FinalizeContractSummaries()
{
    if (m_summaryDirectEffects.empty())
        return;
    std::unordered_map<size_t, uint8_t> color;   //0 open, 1 visiting, 2 done
    std::unordered_map<size_t, bool> memo;
    std::function<bool(size_t)> reachesEffect =
        [&](size_t idx) -> bool {
        const auto done = color.find(idx);
        if (done != color.end() && done->second == 2)
            return memo[idx];
        if (done != color.end() && done->second == 1)
            return false;                    //a call cycle contributes
                                             //nothing by itself
        color[idx] = 1;
        const bool blocking = OwnCalleeBlocks(idx, reachesEffect);
        color[idx] = 2;
        memo[idx] = blocking;
        return blocking;
    };
    for (const auto& entry : m_summaryDirectEffects)
    {
        if (entry.first >= m_compiledModule.functions.size())
            continue;                        //defensive: stale index
        auto& record = m_compiledModule.functions[entry.first];
        if (!record.summary.present)
            continue;
        record.summary.blocking = reachesEffect(entry.first);
    }
    //Per-unit state: the next unit's captures must not see this one's.
    m_summaryDirectEffects.clear();
}

} //namespace nlang
