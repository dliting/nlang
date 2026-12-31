/*---
    VmSchedulerDomain.cpp — v0.17.3 structured task domains: child
    registration/detach, terminal notification, the unobserved-failure
    ledger, and inline drain completion. Split from VmSchedulerJoin.cpp
    and kept under the source/function size budgets.
---*/
#include "VmScheduler.h"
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

//Pick the smallest-id unobserved failure from the parent's ledger.
int32_t VmScheduler::AdoptDomainFailure(ExecutionContext* parent) {
    int bestId = INT_MAX;
    int32_t bestExc = 0;
    for (const auto& entry : parent->domainFailures) {
        ExecutionContext* child = FindMutable(entry.first);
        if (child && !child->failObserved && entry.first < bestId) {
            bestId = entry.first;
            bestExc = entry.second;
        }
    }
    if (bestExc > 0) {
        ExecutionContext* child = FindMutable(bestId);
        if (child)
            child->failObserved = true;   //the parent's report owns it now
    }
    return bestExc;
}

void VmScheduler::FinishDrainedDomain(ExecutionContext* ctx) {
    const int32_t adopted = AdoptDomainFailure(ctx);
    ContextState terminal = ContextState::Finished;
    if (ctx->domainOutcome == ExecutionContext::DomainOutcome::Failed) {
        terminal = ContextState::Failed;
        if (ctx->domainExcHeapIdx <= 0)
            ctx->failExcHeapIdx = adopted;
    } else if (ctx->domainOutcome
               == ExecutionContext::DomainOutcome::Cancelled) {
        terminal = ContextState::Cancelled;
        ctx->failExcHeapIdx = ctx->domainExcHeapIdx;
        ctx->cancelExcHeapIdx = ctx->domainExcHeapIdx;
    } else if (adopted > 0) {
        terminal = ContextState::Failed;
        ctx->failExcHeapIdx = adopted;
    }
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
