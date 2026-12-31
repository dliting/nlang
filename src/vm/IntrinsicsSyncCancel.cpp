/*---
    IntrinsicsSyncCancel.cpp — v0.17.2 parked sync-waiter cancellation.
    The executor owns the primitive side tables, so the scan lives here
    (split from IntrinsicsMutex.cpp's size budget).
---*/
#include "VmExecutor.h"

namespace nlang {

//v0.17.2: erase a parked sync waiter by context id. Scans the primitive
//store of the given kind (the executor owns the side tables; the
//scheduler only holds state). A kAcquired / kValue / kClosed entry is
//a committed handoff — leave it. No entry means a waker already popped
//it (the cancel path still sets the sticky request).
bool VmExecutor::EraseSyncWaiter(std::deque<VmExecutor::SyncWaiter>& waiters, int targetId)
{
    for (auto it = waiters.begin(); it != waiters.end(); ++it)
        if (it->contextId == targetId) {
            if (it->phase == VmExecutor::SyncWaiter::Phase::kAcquired)
                return false;
            waiters.erase(it);
            return true;
        }
    return false;
}

bool VmExecutor::EraseChannelWaiter(
    std::deque<VmExecutor::ChannelWaiter>& waiters, int targetId)
{
    for (auto it = waiters.begin(); it != waiters.end(); ++it)
        if (it->contextId == targetId) {
            if (it->phase == VmExecutor::ChannelWaiter::Phase::kValue
                || it->phase == VmExecutor::ChannelWaiter::Phase::kClosed)
                return false;
            waiters.erase(it);
            return true;
        }
    return false;
}

bool VmExecutor::ErasePendingSend(
    std::deque<VmExecutor::PendingSend>& pending, int targetId)
{
    for (auto it = pending.begin(); it != pending.end(); ++it)
        if (it->senderId == targetId) {
            if (it->phase == VmExecutor::PendingSend::Phase::kValue
                || it->phase == VmExecutor::PendingSend::Phase::kClosed)
                return false;
            pending.erase(it);
            return true;
        }
    return false;
}

bool VmExecutor::CancelSyncWaiter(int targetId, ContextState kind)
{
    DomainGuard g(m_domainLocks, DomainId::Sync);
    switch (kind) {
    case ContextState::ParkedMutex:
        for (MutexSlot& slot : m_mutexStore)
            if (EraseSyncWaiter(slot.waiters, targetId))
                return true;
        for (RMutexSlot& slot : m_rmutexStore)
            if (EraseSyncWaiter(slot.waiters, targetId))
                return true;
        return false;
    case ContextState::ParkedSemaphore:
        for (SemaphoreSlot& slot : m_semaphoreStore)
            if (EraseSyncWaiter(slot.waiters, targetId))
                return true;
        return false;
    case ContextState::ParkedChanRecv:
        for (ChannelSlot& slot : m_channelStore)
            if (EraseChannelWaiter(slot.waiters, targetId))
                return true;
        return false;
    case ContextState::ParkedChanSend:
        for (ChannelSlot& slot : m_channelStore)
            if (ErasePendingSend(slot.pending, targetId))
                return true;
        return false;
    default:
        return false;
    }
}

bool VmExecutor::RequestCancelTarget(int id, const std::string& reason)
{
    const ExecutionContext* ctx = m_spScheduler->Find(id);
    if (!ctx)
        return false;
    switch (ctx->state) {
    case ContextState::ParkedMutex:
    case ContextState::ParkedSemaphore:
    case ContextState::ParkedChanRecv:
    case ContextState::ParkedChanSend: {
        const ContextState kind = ctx->state;
        m_spScheduler->SetCancelPending(id, reason);
        const bool removed = CancelSyncWaiter(id, kind);
        if (removed)
            m_spScheduler->RequestCancelState(id);
        else if (ExecutionContext* target = m_spScheduler->FindMutable(id))
            target->suppressCancelOnce = true;   //committed handoff
        return true;
    }
    case ContextState::ParkedDomain: {
        //The draining parent never re-enters a safe point, so its
        //Cancelled object must be built here for joiners.
        const ExecutionContext* target = m_spScheduler->Find(id);
        if (target && target->cancelExcHeapIdx <= 0) {
            const int32_t exc = BuildCancelled(reason);
            m_spScheduler->SetCancelException(id, exc);
        }
        m_spScheduler->CancelParkedDomain(id);
        CancelDomainChildren(id);
        return true;
    }
    default:
        return m_spScheduler->RequestCancel(id, reason);
    }
}

void VmExecutor::CancelDomainChildren(int parentId)
{
    const ExecutionContext* parent = m_spScheduler->Find(parentId);
    if (!parent)
        return;
    const std::vector<int> kids = parent->children;   //snapshot under GIL
    for (int childId : kids)
        RequestCancelTarget(childId, "parent");
}

bool VmExecutor::IsAncestorOrSelf(int targetId, int selfId)
{
    int cur = selfId;
    while (cur >= 0) {
        if (cur == targetId)
            return true;
        const ExecutionContext* ctx = m_spScheduler->Find(cur);
        cur = ctx ? ctx->parentId : -1;
    }
    return false;
}

} // namespace nlang
