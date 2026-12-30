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

} // namespace nlang
