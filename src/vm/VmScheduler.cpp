/*---
    VmScheduler.cpp — 上下文调度器实现（并发 K1；K2 多载体化 2026-10-20）
    Slice 4 骨架 + Slice 8 互斥停泊/唤醒 + K2：
    条件变量谓词等待、关停通知、死锁检测、每载体状态。定时器关注点
    在 VmSchedulerTimer.cpp（K5 task 6 拆分）；join 域（停泊/观测/唤醒/
    取值投递，含 selectAny 等待集）在 VmSchedulerJoin.cpp。
---*/
#include "VmScheduler.h"
#include "VmWorkPool.h"   //v11: complete type for the pool member's teardown
#include <algorithm>
#include <cstring>
#include <iterator>
#include <thread>

namespace nlang {

thread_local VmScheduler::CarrierState VmScheduler::t_selfCarrier;
thread_local VmScheduler::CarrierState* VmScheduler::t_carrier = nullptr;

//GIL 内清空：定时器线程常驻跨 run，其谓词在锁内读 m_timers——无锁的
//clear 会与它数据竞争（K1 单载体时代无此读者）。调用时机在池启动之
//前，锁无竞争。定时器线程本身不重置：谓词见空表即回落静默等待，下
//一轮首个 sleep 登记再唤醒它。K7：自守卫（标记获取——见标记不变量）。
void VmScheduler::Reset() {
    GilEnsureGuard g(*this);
    m_contexts.clear();
    m_runQueue.clear();
    m_timers.clear();
    m_stopRequested = false;
    m_idleCarrierCount = 0;
    m_blockedNativeCount = 0;
    m_nextId = 0;
    m_auxDispatchCount = 0;
    //K6 D9: a fresh run generation invalidates zombie carriers still
    //parked inside a blocking native from a previous run — they compare
    //after reacquiring the GIL and exit silently instead of truncating
    //the new run's native roots or dereferencing a destroyed context.
    //K7: atomic (the safepoint poll reads it GIL-free on backedges).
    m_runGeneration.fetch_add(1, std::memory_order_relaxed);
    //K6: rendezvous state resets with the run (no in-flight handshake
    //and no waiters exist between runs).
    m_gcStop.Reset();
    //K4：跨 run 残留的调试焦点会饿死新一轮运行的全部其他上下文——
    //每 run 复位；登记表按既定载体数重新置空（定容由
    //ConfigureCarriers 每 run 重申）。
    m_debugFocusContext = -1;
    m_heldByCarrier.assign(m_carrierCount, -1);
    m_gilWaitersPeak.store(0, std::memory_order_relaxed);
    m_gilWaitNanosTotal.store(0, std::memory_order_relaxed);
    m_gilContendedAcquires.store(0, std::memory_order_relaxed);
    m_timerCv.notify_all();
}

int VmScheduler::RegisterContext() {
    GilEnsureGuard g(*this);
    //RegisterContext is the primary carrier's exclusive step (it runs
    //before the pool launches) — the calling thread is therefore the
    //primary carrier thread; record it for the aux-dispatch counter.
    m_primaryThreadId = std::this_thread::get_id();
    const int id = m_nextId++;
    ExecutionContext ctx;
    ctx.id = id;
    m_contexts.push_back(std::move(ctx));
    m_runQueue.push_back(id);
    m_runQueueCv.notify_all();
    return id;
}

//Promise internal contexts: same registry insertion as RegisterContext
//(GC roots, join targeting and run-end reporting see them through the
//one table) but born ParkedPromise and NEVER queued — no frames exist,
//so a dispatch would be an undefined shape. Completion migrates the
//state from the Promise.complete intrinsics, not from the scheduler.
int VmScheduler::RegisterParkedPromiseContext() {
    GilEnsureGuard g(*this);
    const int id = m_nextId++;
    ExecutionContext ctx;
    ctx.id = id;
    ctx.state = ContextState::ParkedPromise;
    ctx.unclassifiedResult = true;   //complete(T) values carry no RTK
    m_contexts.push_back(std::move(ctx));
    return id;
}

//空队列时的等待分支（须持 GIL，gil 即其锁——wait 期间释放、醒来重
//取）：全部载体在条件变量上纯谓词等待（无截止时间——定时器到期迁
//移由专用线程负责，其入队经同一条件变量唤醒载体）。死锁检测在进入
//等待前：全部在飞载体都将等待（本载体即将成为最后一个空闲者）且队
//列与定时器表皆空——没有任何唤醒源，直接抛错；main 未完成即无法返
//回，与其静默挂死不如拒绝；定时器表非空则必有未来唤醒，不构成死
//锁。K2 slice 4：BlockedNative 在飞同样是唤醒源（原生可能返回），
//与定时器表同为排除项——原生级死锁（等待永不返回）不在检测范围，
//由原生自身负责。等待中的载体计入 m_idleCarrierCount（锁内维护，
//检测的输入）。
//K4：焦点门出队尝试（须持 GIL）。焦点 Runnable 且在队列中→越队首
//摘出焦点、落账分派并返回其 id；其余一切情形返回 -1（不构成出队）。
int VmScheduler::TryStealFocusedRunnable() {
    if (m_debugFocusContext < 0)
        return -1;
    const ExecutionContext* focus = Find(m_debugFocusContext);
    if (!focus || focus->state != ContextState::Runnable)
        return -1;
    const auto it = std::find(m_runQueue.begin(), m_runQueue.end(),
                              m_debugFocusContext);
    if (it == m_runQueue.end())
        return -1;
    const int id = *it;
    m_runQueue.erase(it);
    DispatchedToCarrier(id);
    return id;
}

//K4：焦点被持时的门等待（须持 GIL，gil 即其锁——wait 期间释放、醒
//来重取）。纯谓词等待门开或关停；返回 false = 关停（调用方必须退出
//出队循环——谓词真后回到焦点臂会空转）。
bool VmScheduler::WaitForHeldFocus(std::unique_lock<std::mutex>& gil) {
    ++m_idleCarrierCount;
    m_runQueueCv.wait(gil, [this] {
        return m_stopRequested || FocusGateOpen();
    });
    --m_idleCarrierCount;
    return !m_stopRequested;
}

//K4：亲和出队（须持 GIL、队列非空）。队首 AFFINITY_SCAN_WINDOW 窗内
//取最早的「lastCarrier==自己 或 255（从未分派，无偏好→匹配任意扫描
//者）」项；未命中回退队首。255 记作全匹配让单载体严格退化为纯 FIFO：
//唯一载体的戳非 0 即 255，一切项都命中，最早命中恒为队首。每次出队
//恰消费一项，位次 ≥ 窗口的项只有在前项被消费后才可及——无饥饿。
int VmScheduler::PopAffinity() {
    const uint8_t self =
        static_cast<uint8_t>(t_carrier->carrierId);
    //P2-4: an entry pinned to a foreign pump token is invisible to this
    //dispatcher — its owner serves it through its own loop, never by
    //queue race.
    auto pinnedAway = [this](int id) {
        const ExecutionContext* ctx = Find(id);
        return ctx && ctx->pinnedToken != 0
            && ctx->pinnedToken != carrierSlot().pumpToken;
    };
    const size_t window = m_runQueue.size() < AFFINITY_SCAN_WINDOW
        ? m_runQueue.size() : AFFINITY_SCAN_WINDOW;
    auto it = m_runQueue.begin();
    for (size_t i = 0; i < window; ++i, ++it) {
        const ExecutionContext* ctx = Find(*it);
        if (pinnedAway(*it))
            continue;
        if (ctx->lastCarrier == 255 || ctx->lastCarrier == self) {
            const int id = *it;
            m_runQueue.erase(it);
            if (ctx->lastCarrier == self)
                ++m_affinityHits;
            else
                ++m_affinityMisses;
            return id;
        }
    }
    //Affinity window missed: fall back to the first dispatchable entry
    //anywhere in the queue (pinned entries skipped). All-foreign-pinned
    //means nothing popable by this dispatcher — -1, the caller's
    //empty-queue arm handles the wait/deadlock decision.
    for (it = m_runQueue.begin(); it != m_runQueue.end(); ++it) {
        if (pinnedAway(*it))
            continue;
        const int id = *it;
        m_runQueue.erase(it);
        ++m_affinityMisses;
        return id;
    }
    return -1;
}

//K7 契约翻转：内部自守卫（守卫持有的 unique_lock 供 cv 谓词等待——
//等待期间锁被释放、属主标记保持，见 GilEnsureGuard::Lock()）；一切
//return 位置由守卫析构解锁——**调用方拿到返回值时不持锁**（分派后
//载体无锁进入执行段）。死锁检测的抛出路径同样经守卫析构释放。
int VmScheduler::PopNextRunnable() {
    GilEnsureGuard gilGuard(*this);
    std::unique_lock<std::mutex>& gil = gilGuard.Lock();
    for (;;) {
        //K7 task 5: 调试冻结门——计数非零（冻结窗链开启）期间不开始
        //新分派（见 ArmDebugFreezeGate）。置于焦点门之前：冻结载体不持
        //锁停泊，若焦点臂先行，Step* 冻结会把等待者引入焦点 held-wait
        //（其空闲递增会让死锁检测器把冻结 run 误判为死工作）。门等待不
        //计入空闲载体数——冻结载体本身既非空闲也非排队，检测器的
        //不等式在门后不可达。
        if (m_debugFreezeDepth > 0)
            m_runQueueCv.wait(gil, [this] {
                return m_stopRequested || m_debugFreezeDepth == 0;
            });
        //K4 调试焦点门（D2，见头文件注释）：焦点 Runnable 时它是唯一
        //可分派者。排队中→本次出队取焦点（越过队首非焦点项）；被别的
        //载体持有→无物可分派，等焦点状态迁移（持有者的停泊/终结/重新
        //入队位置都 notify_all）。
        if (m_debugFocusContext >= 0) {
            const ExecutionContext* focus = Find(m_debugFocusContext);
            if (focus && focus->state == ContextState::Runnable) {
                if (const int id = TryStealFocusedRunnable(); id >= 0)
                    return id;
                //焦点被持：不做死锁检测（焦点 Runnable 即存在工作），
                //纯谓词等待门开或关停。关停同空队臂——返回 -1 退出循环
                //（谓词真后 continue 回到焦点臂会空转，必须在此出口）。
                if (!WaitForHeldFocus(gil))
                    return -1;
                continue;
            }
        }
        if (!m_runQueue.empty()) {
            const int id = PopAffinity();
            if (id < 0) {
                //Queue holds only foreign-pinned entries: not work for
                //this dispatcher — fall through to the wait arm (the
                //owners serve their own).
            } else {
                DispatchedToCarrier(id);
                return id;
            }
        }
        if (!WaitForWorkOrStop(gil))
            return -1;
    }
}

//P2-4: the empty-queue arm of PopNextRunnable, shared by every gate
//fall-through (queue drained, all entries foreign-pinned, held focus).
//Returns true when popable work may exist (the loop re-runs the gates),
//false when the run is stopping (the caller returns -1). A pumping
//thread — any OTHER pump than this thread's own — may still produce
//dispatchable work, so it suppresses the deadlock report for everyone
//else; the caller's own pump never does (its true deadlock must still
//fire). Only carriers count in the idle accounting — a host-thread
//pump waiting here is a waiter without being a carrier, so it neither
//inflates m_idleCarrierCount nor adds the +1.
bool VmScheduler::WaitForWorkOrStop(std::unique_lock<std::mutex>& gil) {
    if (m_stopRequested)
        return false;
    const int64_t myToken = carrierSlot().pumpToken;
    const int otherPumps = m_activePumpCount.load()
        - (myToken != 0 ? 1 : 0);
    const bool amCarrier = t_carrier != nullptr
        && t_carrier->carrierId >= 0;
    const int waitingMe = amCarrier ? 1 : 0;
    //v0.13.0 net: m_ioWaits joins the liveness set (poller wakes parked).
    if (otherPumps == 0 && m_timers.empty() && m_ioWaits.empty()
            && m_blockedNativeCount == 0
            && m_idleCarrierCount + waitingMe
                >= m_activeCarrierCount.load()) {
        throw std::runtime_error(
            "NLang VM: deadlock — no runnable contexts remain");
    }
    if (amCarrier)
        ++m_idleCarrierCount;
    m_runQueueCv.wait(gil, [this] {
        return m_stopRequested || HasPopableEntry();
    });
    if (amCarrier)
        --m_idleCarrierCount;
    return true;
}

//P2-4: see the header. Caller holds the GIL (wait predicate context).
bool VmScheduler::HasPopableEntry() {
    for (int id : m_runQueue) {
        const ExecutionContext* ctx = Find(id);
        if (ctx && (ctx->pinnedToken == 0
                    || ctx->pinnedToken == carrierSlot().pumpToken))
            return true;
    }
    return false;
}

//K7 site 1: 停泊过渡（见头文件声明注释）。分派期间 ctx->frames 恒空
//（帧在出队时已被取走），append 语义覆盖阻塞原生嵌套回调形态（其
//停泊帧叠在既有停泊帧之下）——该路径不经本方法（调用点持锁，内联
//偷取保容量），此处只服务载体停泊臂。
void VmScheduler::ParkContextFrames(int id,
                                    std::vector<CallFrame>&& frames) {
    GilEnsureGuard g(*this);
    ExecutionContext* ctx = FindMutable(id);
    if (!ctx)
        return;
    ctx->frames.insert(ctx->frames.end(),
        std::make_move_iterator(frames.begin()),
        std::make_move_iterator(frames.end()));
    //Element-wise moves leave the source size intact with husk frames
    //(func still set, localsBuf emptied) — the source vector IS the
    //carrier slot, whose publication the root scan walks. Clear inside
    //this critical section so slot-empty and ctx->frames-landing stay
    //one indivisible state change (same idiom as the blocking-native
    //steal's EvalStack().clear()).
    frames.clear();
    //K7 握手（见 ExecutionContext::framesParked）：状态迁移发生在
    //park 位置（ParkForJoin 等，GIL 下），ParkSignal 展开期间唤醒可
    //已发生——此处 Runnable 涵盖配额抢占与「展开途中被唤醒」两形，
    //在帧已落位的本临界区内入队；停泊中则置握手标记，交由唤醒路径
    //入队。唤醒路径永不入队未完成停泊者，出队者恒见帧已就位。
    if (ctx->state == ContextState::Runnable) {
        m_runQueue.push_back(id);
        m_runQueueCv.notify_all();
    } else {
        ctx->framesParked = true;
    }
    ReleaseHeldIfCurrent(id);
}

//P2-4 nested-pump primitives (see the header).
int64_t VmScheduler::AcquirePumpToken() {
    //Static-local atomic: one creation sequence per process, 0 reserved for
    //"unbound" so ExecutionContext::pinnedToken needs no initialization
    //pass.
    static std::atomic<int64_t> nextToken{0x1000};
    const int64_t token = nextToken.fetch_add(1);
    carrierSlot().pumpToken = token;
    m_activePumpCount.fetch_add(1);
    return token;
}

void VmScheduler::ReleasePumpToken() {
    carrierSlot().pumpToken = 0;
    //A pump leaving may have been the only prospective dispatcher for
    //waiters that suppressed their deadlock report on its account.
    m_activePumpCount.fetch_sub(1);
    m_runQueueCv.notify_all();
}

void VmScheduler::PinContext(int id, int64_t token) {
    GilEnsureGuard g(*this);
    if (ExecutionContext* ctx = FindMutable(id))
        ctx->pinnedToken = token;
}

//Slice variant of ParkContextFrames (see the header): frames
//[keepBelow..end) land in ctx->frames; [0..keepBelow) stay published on
//the caller's stack — the pinned outer frames the pump's C++ callers
//still walk. Landing + handshake + queue decision stay one critical
//section, exactly like the whole-stack variant above.
void VmScheduler::ParkContextFramesSlice(int id,
    std::vector<CallFrame>& stack, size_t keepBelow,
    bool enqueueIfRunnable) {
    GilEnsureGuard g(*this);
    ExecutionContext* ctx = FindMutable(id);
    if (!ctx)
        return;
    ctx->frames.insert(ctx->frames.end(),
        std::make_move_iterator(stack.begin()
                                    + static_cast<long>(keepBelow)),
        std::make_move_iterator(stack.end()));
    stack.resize(keepBelow);
    if (enqueueIfRunnable && ctx->state == ContextState::Runnable) {
        m_runQueue.push_back(id);
        m_runQueueCv.notify_all();
    } else {
        ctx->framesParked = true;
    }
    ReleaseHeldIfCurrent(id);
}

//K4：分派落账（须持 GIL）。辅助载体计数沿旧位（出队即记）；唤醒亲
//和的 lastCarrier 戳在此盖（焦点窃取与常规出队共用本位置）。
void VmScheduler::DispatchedToCarrier(int id) {
    t_carrier->currentContextId = id;
    if (ExecutionContext* ctx = FindMutable(id))
        ctx->lastCarrier = static_cast<uint8_t>(t_carrier->carrierId);
    if (t_carrier->carrierId >= 0
        && static_cast<size_t>(t_carrier->carrierId)
               < m_heldByCarrier.size())
        m_heldByCarrier[static_cast<size_t>(t_carrier->carrierId)] = id;
    if (std::this_thread::get_id() != m_primaryThreadId)
        ++m_auxDispatchCount;
}

//K4：窗口结束时清集中登记（须持 GIL）。thread_local 槽先行判断——
//登记表只在持有匹配时才写。
void VmScheduler::ReleaseHeldIfCurrent(int id) {
    if (!t_carrier || t_carrier->currentContextId != id)
        return;
    t_carrier->currentContextId = -1;
    if (t_carrier->carrierId >= 0
        && static_cast<size_t>(t_carrier->carrierId)
               < m_heldByCarrier.size())
        m_heldByCarrier[static_cast<size_t>(t_carrier->carrierId)] = -1;
}

//K4：门放开＝焦点无效/不存在/非 Runnable/已在队列。闭门仅一种形态：
//焦点 Runnable 且被别的载体持有（对持有着本身不构成——它不在出队）。
bool VmScheduler::FocusGateOpen() {
    if (m_debugFocusContext < 0)
        return true;
    const ExecutionContext* focus = Find(m_debugFocusContext);
    if (!focus || focus->state != ContextState::Runnable)
        return true;
    return std::find(m_runQueue.begin(), m_runQueue.end(),
                     m_debugFocusContext) != m_runQueue.end();
}

void VmScheduler::NotifyGateWaiters() {
    if (m_debugFocusContext >= 0)
        m_runQueueCv.notify_all();
}

void VmScheduler::Requeue(int id) {
    GilEnsureGuard g(*this);
    m_runQueue.push_back(id);
    m_runQueueCv.notify_all();
    ReleaseHeldIfCurrent(id);
}

void VmScheduler::MarkFinished(int id, int64_t result) {
    GilEnsureGuard g(*this);
    ExecutionContext* ctx = FindMutable(id);
    if (!ctx)
        return;
    ctx->state = ContextState::Finished;
    ctx->suppressCancelOnce = false;
    ctx->resultCell = result;
    ReleaseHeldIfCurrent(id);
    //K4：焦点可能正终结（离开 Runnable）——唤醒门等待者（main 分支的
    //关停通知是重复通知，无害）。
    NotifyGateWaiters();
    //main 终结即本轮运行结束：请求关停，等待中的辅助载体在下次出队
    //看到 -1 退出（挂起上下文静默丢弃——K1 退出策略不变）。
    if (id == kMainThreadId) {
        m_stopRequested = true;
        m_runQueueCv.notify_all();
    }
}

void VmScheduler::MarkFailed(int id, int32_t failExcHeapIdx) {
    GilEnsureGuard g(*this);
    ExecutionContext* ctx = FindMutable(id);
    if (!ctx)
        return;
    ctx->state = ContextState::Failed;
    ctx->suppressCancelOnce = false;
    ctx->failExcHeapIdx = failExcHeapIdx;
    ReleaseHeldIfCurrent(id);
    //K4：同 MarkFinished——焦点终结唤醒门等待者。
    NotifyGateWaiters();
    //main 失败同样终结本轮运行（错误经主载体重抛到宿主）。
    if (id == kMainThreadId) {
        m_stopRequested = true;
        m_runQueueCv.notify_all();
    }
}

//join 域关注点（停泊/观测/唤醒/取值投递，含 selectAny 等待集）在
//VmSchedulerJoin.cpp（Future.selectAny 落地后的 500 行预算拆分）。

//K2 slice 3：析构——置关停、唤醒、join。唯一让定时器线程退出的路径；
//每 run 的关停标志（m_stopRequested）不影响它（常驻执行器，避免每轮
//运行反复创建销毁线程的开销）。定时器关注点的其余实现见
//VmSchedulerTimer.cpp（K5 task 6 拆分）；v0.13.0 net 轮询线程的关停
//（flag/notify/join/句柄关闭）见 VmSchedulerIo.cpp 的 ShutdownIoPollerThread。
VmScheduler::~VmScheduler() {
    {
        GilEnsureGuard g(*this);
        m_timerShutdown = true;
    }
    m_timerCv.notify_all();
    if (m_timerThread.joinable())
        m_timerThread.join();
    ShutdownIoPollerThread();
}

//K2 slice 4（§2.5）：阻塞原生停泊。载体仍持有该上下文（它就是调用
//原生的一方），currentContextId 保持——与 Parked* 家族不同，唤醒不
//经队列事件，而是载体在原生返回后原地续跑。计数供死锁检测排除。
void VmScheduler::MarkBlockedNative(int id) {
    GilEnsureGuard g(*this);
    ExecutionContext* ctx = FindMutable(id);
    if (!ctx)
        return;
    ctx->state = ContextState::BlockedNative;
    ++m_blockedNativeCount;
}

//K2 slice 4（§2.5）：阻塞原生复原——载体已重取 GIL、帧已搬回
//载体求值栈；状态回 Runnable 但不入队（载体持有，同运行中上下文）。
void VmScheduler::MarkRunnableHeld(int id) {
    GilEnsureGuard g(*this);
    ExecutionContext* ctx = FindMutable(id);
    if (!ctx)
        return;
    ctx->state = ContextState::Runnable;
    --m_blockedNativeCount;
}

const ExecutionContext* VmScheduler::Find(int id) {
    GilEnsureGuard g(*this);
    if (id < 0 || static_cast<size_t>(id) >= m_contexts.size())
        return nullptr;
    return &m_contexts[static_cast<size_t>(id)];
}

ExecutionContext* VmScheduler::FindMutable(int id) {
    GilEnsureGuard g(*this);
    return const_cast<ExecutionContext*>(Find(id));
}

} // namespace nlang
