/*---
    VmSchedulerDomain.cpp — v0.17.3 structured task domains: child
    registration/detach, terminal notification, the unobserved-failure
    ledger, and inline drain completion. Split from VmSchedulerJoin.cpp
    and kept under the source/function size budgets.
---*/
#include "VmScheduler.h"
#include <cstdio>
#include <algorithm>
#include <climits>

namespace nlang {

void VmScheduler::RegisterChild(int parentId, int childId) {
    GilEnsureGuard g(*this);
    ExecutionContext* parent = FindMutable(parentId);
    ExecutionContext* child = FindMutable(childId);
    if (!parent || !child)
        return;
    child->parentId = parentId;
    parent->children.push_back(childId);
}

//False when the child already finished or is itself draining: detaching
//a draining subtree would orphan its live children.
bool VmScheduler::DetachChild(int childId) {
    GilEnsureGuard g(*this);
    ExecutionContext* child = FindMutable(childId);
    if (!child || child->parentId < 0
        || child->state == ContextState::ParkedDomain
        || child->state == ContextState::Finished
        || child->state == ContextState::Failed
        || child->state == ContextState::Cancelled)
        return false;
    ExecutionContext* parent = FindMutable(child->parentId);
    child->parentId = -1;
    if (!parent)
        return true;
    auto& kids = parent->children;
    kids.erase(std::remove(kids.begin(), kids.end(), childId), kids.end());
    if (parent->state == ContextState::ParkedDomain && kids.empty())
        NotifyChildTerminalDrain(parent);
    return true;
}

bool VmScheduler::HasDomainState(int id) {
    GilEnsureGuard g(*this);
    const ExecutionContext* ctx = Find(id);
    return ctx && (!ctx->children.empty() || !ctx->domainFailures.empty());
}

std::vector<int> VmScheduler::ChildSnapshot(int id) {
    GilEnsureGuard g(*this);
    const ExecutionContext* ctx = Find(id);
    return ctx ? ctx->children : std::vector<int>();
}

void VmScheduler::CancelParkedDomain(int id) {
    GilEnsureGuard g(*this);
    ExecutionContext* ctx = FindMutable(id);
    if (!ctx)
        return;
    if (!ctx->cancelRequested) {
        ctx->cancelRequested = true;
        ctx->cancelReason = "parent";
    }
    if (ctx->domainOutcome == ExecutionContext::DomainOutcome::Finished)
        ctx->domainOutcome = ExecutionContext::DomainOutcome::Cancelled;
    if (ctx->domainExcHeapIdx <= 0)
        ctx->domainExcHeapIdx = ctx->cancelExcHeapIdx;
    if (ctx->state == ContextState::ParkedDomain && ctx->children.empty())
        NotifyChildTerminalDrain(ctx);
}

//Internal: the parent is draining and its live set just emptied.
void VmScheduler::NotifyChildTerminalDrain(ExecutionContext* parent) {
    FinishDrainedDomain(parent);
}

//Collect every currently-unobserved child failure, ordered by child id.
std::vector<std::pair<int, int32_t>>
VmScheduler::CollectUnobservedFailures(ExecutionContext* parent) {
    std::vector<std::pair<int, int32_t>> out;
    for (const auto& entry : parent->domainFailures) {
        ExecutionContext* child = FindMutable(entry.first);
        if (child && !child->failObserved && entry.second > 0)
            out.emplace_back(entry.first, entry.second);
    }
    std::sort(out.begin(), out.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

void VmScheduler::SetDomainExceptionOps(
        std::function<int32_t(const std::vector<std::pair<int,int32_t>>&)> makeGroup,
        std::function<void(int32_t,int32_t)> appendSuppressed,
        std::function<void(int,int,int32_t,int32_t)> noteAsync) {
    GilEnsureGuard g(*this);
    m_makeGroup = std::move(makeGroup);
    m_appendSuppressed = std::move(appendSuppressed);
    m_noteDomainAsync = std::move(noteAsync);
}

void VmScheduler::MarkFailuresObserved(
        const std::vector<std::pair<int, int32_t>>& failures) {
    for (const auto& f : failures)
        if (ExecutionContext* child = FindMutable(f.first))
            child->failObserved = true;
}

void VmScheduler::DecideDomainOutcome(
        ExecutionContext* ctx,
        const std::vector<std::pair<int, int32_t>>& failures,
        ContextState& terminal, int32_t& terminalExc) {
    bool grouped = false;
    switch (ctx->domainOutcome) {
    case ExecutionContext::DomainOutcome::Failed:
        terminal = ContextState::Failed;
        if (ctx->domainExcHeapIdx > 0) {
            for (const auto& f : failures)
                if (m_appendSuppressed)
                    m_appendSuppressed(ctx->domainExcHeapIdx, f.second);
            MarkFailuresObserved(failures);
            terminalExc = ctx->domainExcHeapIdx;
        } else if (failures.size() >= 2) {
            terminalExc = m_makeGroup ? m_makeGroup(failures) : 0;
            grouped = terminalExc > 0;
            if (terminalExc <= 0) terminalExc = failures.front().second;
            MarkFailuresObserved(failures);
        } else if (failures.size() == 1) {
            terminalExc = failures.front().second;
            MarkFailuresObserved(failures);
        }
        NoteDomainAsync(ctx, failures, grouped ? terminalExc : 0);
        break;
    case ExecutionContext::DomainOutcome::Cancelled:
        terminal = ContextState::Cancelled;
        for (const auto& f : failures)
            if (ctx->domainExcHeapIdx > 0 && m_appendSuppressed)
                m_appendSuppressed(ctx->domainExcHeapIdx, f.second);
        MarkFailuresObserved(failures);
        terminalExc = ctx->domainExcHeapIdx;
        ctx->cancelExcHeapIdx = terminalExc;
        NoteDomainAsync(ctx, failures, 0);
        break;
    default:
        DecideFinishedDomain(ctx, failures, terminal, terminalExc);
        break;
    }
}

void VmScheduler::NoteDomainAsync(
        ExecutionContext* ctx,
        const std::vector<std::pair<int, int32_t>>& failures,
        int32_t groupExc) {
    if (!m_noteDomainAsync)
        return;
    for (const auto& f : failures)
        m_noteDomainAsync(ctx->id, f.first, f.second, groupExc);
    if (groupExc > 0)
        m_noteDomainAsync(ctx->id, -1, 0, groupExc);
}

void VmScheduler::DecideFinishedDomain(
        ExecutionContext* ctx,
        const std::vector<std::pair<int, int32_t>>& failures,
        ContextState& terminal, int32_t& terminalExc) {
    int32_t exc = 0;
    bool grouped = false;
    if (failures.size() >= 2) {
        exc = m_makeGroup ? m_makeGroup(failures) : 0;
        grouped = exc > 0;
        if (exc <= 0) exc = failures.front().second;
    } else if (failures.size() == 1) {
        exc = failures.front().second;
    }
    if (exc > 0) {
        terminal = ContextState::Failed;
        terminalExc = exc;
        MarkFailuresObserved(failures);
    }
    NoteDomainAsync(ctx, failures, grouped ? exc : 0);
}
void VmScheduler::NotifyDomainTerminal(ExecutionContext* ctx,
                                       ContextState terminal) {
    //failExcHeapIdx is set by the caller.
    ctx->domainExcHeapIdx = 0;
    ctx->domainFailures.clear();
    ctx->state = terminal;
    ReleaseHeldIfCurrent(ctx->id);
    NotifyGateWaiters();
    const bool failed = terminal != ContextState::Finished;
    if (!failed)
        DeliverJoinResults(ctx->id, ctx->resultCell);
    WakeJoiners(ctx->id, failed);
    const int parentId = ctx->parentId;
    ctx->parentId = -1;
    if (parentId >= 0 && parentId != ctx->id) {
        ExecutionContext* parent = FindMutable(parentId);
        if (parent) {
            auto& kids = parent->children;
            kids.erase(std::remove(kids.begin(), kids.end(), ctx->id),
                       kids.end());
            if (terminal == ContextState::Failed
                && !ctx->failObserved && ctx->failExcHeapIdx > 0)
                parent->domainFailures.push_back(
                    {ctx->id, ctx->failExcHeapIdx});
            if (parent->state == ContextState::ParkedDomain
                && kids.empty())
                FinishDrainedDomain(parent);
        }
    }
    if (ctx->id == kMainThreadId) {
        m_stopRequested = true;
        m_runQueueCv.notify_all();
    }
}

void VmScheduler::FinishDrainedDomain(ExecutionContext* ctx) {
    auto failures = CollectUnobservedFailures(ctx);
    ContextState terminal = ContextState::Finished;
    int32_t terminalExc = 0;
    DecideDomainOutcome(ctx, failures, terminal, terminalExc);
    ctx->failExcHeapIdx = terminalExc;
    ctx->domainExcHeapIdx = 0;
    ctx->domainFailures.clear();
    ctx->state = terminal;
    NotifyDomainTerminal(ctx, terminal);
}

bool VmScheduler::BeginDomainDrain(
        int id, ExecutionContext::DomainOutcome outcome, int32_t excIdx) {
    GilEnsureGuard g(*this);
    ExecutionContext* ctx = FindMutable(id);
    if (!ctx)
        return false;
    //A request that was already delivered and swallowed (catch returned)
    //does not change a normal completion; only a still-pending request
    //(no safepoint left) upgrades the root outcome.
    if (ctx->cancelRequested && !ctx->cancelDelivered
        && outcome == ExecutionContext::DomainOutcome::Finished) {
        outcome = ExecutionContext::DomainOutcome::Cancelled;
        excIdx = ctx->cancelExcHeapIdx;
    }
    ctx->domainOutcome = outcome;
    ctx->domainExcHeapIdx = excIdx;
    if (ctx->children.empty()) {
        FinishDrainedDomain(ctx);   //inline; never parks with zero children
        return false;
    }
    ctx->state = ContextState::ParkedDomain;
    ReleaseHeldIfCurrent(id);
    NotifyGateWaiters();
    return true;
}

void VmScheduler::NotifyChildTerminal(int childId) {
    GilEnsureGuard g(*this);
    ExecutionContext* child = FindMutable(childId);
    if (!child || child->parentId < 0)
        return;
    ExecutionContext* parent = FindMutable(child->parentId);
    child->parentId = -1;
    if (!parent)
        return;
    auto& kids = parent->children;
    kids.erase(std::remove(kids.begin(), kids.end(), childId), kids.end());
    if (parent->state == ContextState::ParkedDomain && kids.empty())
        FinishDrainedDomain(parent);
}

} // namespace nlang
