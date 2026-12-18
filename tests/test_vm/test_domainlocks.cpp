/*---
    test_domainlocks.cpp - K8 Task 1: domain lock set tests.

    Real threads drive the lock set directly: mutual exclusion, per-domain
    reentrant nesting markers, the fixed acquisition-order tripwire,
    cross-domain overlap, and per-domain telemetry counters.

    Pacing is steady_clock SPIN, not sleep_for: the probe forensics of
    the 2026-12-19 suite flake dumped native stacks of a hung run and
    pinned the whole hang on one sleep_for whose ZwDelayExecution never
    woke (an OS-level wakeup loss on this machine) while the sleeper
    HELD a domain lock — the other racer then waited on the lock forever
    and main on the join. Spin pacing keeps the same hold-window
    semantics with no waitable-timer dependency. The timing subtests
    are gate-time exempted (D-12), so the burned CPU is acceptable.
---*/
#include "ShardFreeList.h"
#include "VmDomainLocks.h"
#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

using namespace nlang;

//Spin pacing helpers: burn reads of the monotonic clock until the
//deadline — never a kernel wait, immune to timer-wakeup loss.
static void SpinUntil(std::chrono::steady_clock::time_point deadline)
{
    while (std::chrono::steady_clock::now() < deadline)
    {
    }
}

static void SpinFor(std::chrono::steady_clock::duration d)
{
    SpinUntil(std::chrono::steady_clock::now() + d);
}

static int g_pass = 0, g_fail = 0;

#define TEST(name) \
    do { std::cerr << "  " << #name << " ... "; } while(0)
#define PASS() \
    do { ++g_pass; std::cerr << "OK\n"; } while(0)
#define FAIL(msg) \
    do { ++g_fail; std::cerr << "FAIL: " << msg << "\n"; } while(0)
#define CHECK(cond, msg) \
    do { if (!(cond)) { FAIL(msg); return; } } while(0)

static void MutualExclusion() {
    TEST(mutual_exclusion);
    DomainLockSet set;
    std::atomic<int> inCritical{0};
    std::atomic<int> violations{0};
    std::atomic<bool> stop{false};
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
        workers.emplace_back([&]() {
            while (!stop.load(std::memory_order_relaxed)) {
                DomainGuard g(set, DomainId::Container);
                if (inCritical.fetch_add(1) != 0) ++violations;
                inCritical.fetch_sub(1);
            }
        });
    }
    SpinFor(std::chrono::milliseconds(200));
    stop = true;
    for (auto& w : workers) w.join();
    CHECK(violations.load() == 0, "critical section overlapped");
    PASS();
}

static void ReentrantNesting() {
    TEST(reentrant_nesting);
    DomainLockSet set;
    {
        DomainGuard outer(set, DomainId::Container);
        {
            DomainGuard inner(set, DomainId::Container);   //marker no-op
        }
        //inner destructor must not release: another thread still cannot lock
        std::thread probe([&]() {
            //try_lock from another thread while outer holds
            std::atomic<bool> locked{false};
            std::thread([&]() {
                if (set.Mutex(DomainId::Container).try_lock()) {
                    set.Mutex(DomainId::Container).unlock();
                    locked = true;
                }
            }).join();
            CHECK(!locked.load(), "inner guard released the outer lock");
        });
        probe.join();
    }
    std::mutex& m = set.Mutex(DomainId::Container);
    CHECK(m.try_lock(), "outer guard did not release");
    m.unlock();
    PASS();
}

static void LockOrderTripwire() {
    TEST(lock_order_tripwire);
    DomainLockSet set;
    std::atomic<int> tripped{0};
    set.SetTripwireCallback([&](DomainId attempted) {
        tripped.fetch_add(1);
        return attempted;   //test mode: record and continue
    });
    {
        DomainGuard ok(set, DomainId::Sync);        //holds Sync (order 1)
        DomainGuard reverse(set, DomainId::Container);   //lower under higher = violation
        CHECK(tripped.load() == 1, "reverse acquisition did not trip");
    }
    {
        DomainGuard ok(set, DomainId::Container);   //holds Container (order 0)
        DomainGuard forward(set, DomainId::Sync);   //higher under lower = legal
        CHECK(tripped.load() == 1, "legal forward order tripped the wire");
    }
    set.SetTripwireCallback(nullptr);   //restore production terminate
    PASS();
}

static void DistinctDomainsOverlap() {
    TEST(distinct_domains_overlap);
    DomainLockSet set;
    std::atomic<bool> aHeld{false}, bHeld{false}, overlapSeen{false};
    std::thread a([&]() {
        DomainGuard g(set, DomainId::Container);
        aHeld = true;
        //Hold the container lock for a bounded spin-paced window: thread
        //b only needs to observe it held to prove the distinct domain
        //locks never exclude each other.
        const auto deadline = std::chrono::steady_clock::now()
            + std::chrono::milliseconds(200);
        while (!overlapSeen.load()
            && std::chrono::steady_clock::now() < deadline)
        {
        }
    });
    std::thread b([&]() {
        while (!aHeld.load()) std::this_thread::yield();
        DomainGuard g(set, DomainId::Sync);
        if (aHeld.load()) overlapSeen = true;
        bHeld = true;
    });
    a.join();
    b.join();
    CHECK(overlapSeen.load(), "container and sync locks never overlapped");
    PASS();
}

static void TelemetryCounts() {
    TEST(telemetry_counts);
    DomainLockSet set;
    {
        DomainGuard g(set, DomainId::Stream);
    }
    CHECK(set.Acquisitions(DomainId::Stream) >= 1, "acquisition not counted");
    CHECK(set.Contended(DomainId::Stream) == 0, "uncontended acquire marked contended");

    const int kRounds = 2000;
    std::atomic<bool> go{false};
    std::vector<std::thread> racers;
    for (int t = 0; t < 2; ++t) {
        racers.emplace_back([&]() {
            while (!go.load()) std::this_thread::yield();
            for (int i = 0; i < kRounds; ++i) {
                DomainGuard g(set, DomainId::Growth);
            }
        });
    }
    go = true;
    for (auto& r : racers) r.join();
    CHECK(set.Acquisitions(DomainId::Growth) >= 2 * kRounds, "racing acquisitions not counted");
    //Contention accounting: one holder provably owns the mutex for a
    //fixed window while a second thread bursts acquire attempts through
    //it. Empty-critical-section racers above can pass each other without
    //ever overlapping (observed flake); a 1ms hold with 10us-attempt
    //bursts makes a missed collision require total scheduler starvation.
    const int kHoldRounds = 50;
    std::atomic<bool> stop{false};
    std::thread holder([&]() {
        for (int r = 0; r < kHoldRounds; ++r) {
            DomainGuard g(set, DomainId::Growth);
            SpinFor(std::chrono::microseconds(1000));
        }
        stop.store(true);
    });
    std::thread burster([&]() {
        while (!stop.load()) {
            DomainGuard g(set, DomainId::Growth);
            SpinFor(std::chrono::microseconds(10));
        }
    });
    holder.join();
    burster.join();
    CHECK(set.Contended(DomainId::Growth) > 0, "contended acquisitions never recorded");
    CHECK(set.WaitUs(DomainId::Growth) > 0, "wait time never recorded");
    PASS();
}

//K8 Task 5: ShardFreeList — the sweep-redistribution contract. The
//fixed block->shard mapping is what makes the collector's repartition
//safe to reason about: every free index lands in exactly one shard by
//INDEX RANGE (block round-robin), never by the freeing thread, so a
//quiescent single-threaded sweep rebuilds identical state from any
//carrier's death pattern.
static void ShardSweepMapping() {
    TEST(shard_sweep_mapping);
    ShardFreeList shards;
    shards.Configure(4);
    CHECK(shards.SweepShardOf(0) == 0 && shards.SweepShardOf(1023) == 0,
          "block 0 maps to shard 0");
    CHECK(shards.SweepShardOf(1024) == 1 && shards.SweepShardOf(2047) == 1,
          "block 1 maps to shard 1");
    CHECK(shards.SweepShardOf(4096) == 0 && shards.SweepShardOf(7168) == 3,
          "block 4 wraps round-robin to 0, block 7 to 3");
    PASS();
}

//The redistribution invariant: after a full ClearAll + re-push of a
//known free set, each shard pops back exactly that set — a lost or
//duplicated index (the monotone-growth leak the sweep comment warns
//about) fails the equality.
static void ShardSweepRedistributionExact() {
    TEST(shard_sweep_redistribution_exact);
    ShardFreeList shards;
    shards.Configure(3);
    const int32_t freed[] = {1, 2, 7, 1024, 1500, 2048, 3072, 5120, 6144};
    shards.ClearAll();
    for (int32_t idx : freed)
        shards.Push(shards.SweepShardOf(idx), idx);
    std::vector<int32_t> popped;
    for (size_t s = 0; s < shards.ShardCount(); ++s)
        while (!shards.Empty(s))
            popped.push_back(shards.Pop(s));
    std::sort(popped.begin(), popped.end());
    const int32_t expected[] = {1, 2, 7, 1024, 1500, 2048, 3072, 5120, 6144};
    CHECK(popped.size() == 9
          && std::equal(popped.begin(), popped.end(), expected),
          "redistribution loses or duplicates no free index");
    PASS();
}

//Single-carrier determinism: one shard, a fresh growth block pushes
//descending so pops yield ascending indices — the unsharded store's
//fresh-allocation order this design must reproduce byte-for-byte.
static void ShardSingleCarrierAscendingPops() {
    TEST(shard_single_carrier_ascending_pops);
    ShardFreeList shards;
    shards.Configure(1);
    shards.PushBlockDescending(0, 5, 4);
    CHECK(shards.SweepShardOf(12345) == 0, "identity mapping at one shard");
    CHECK(!shards.Empty(0) && shards.Pop(0) == 5, "first pop = block base");
    CHECK(shards.Pop(0) == 6 && shards.Pop(0) == 7 && shards.Pop(0) == 8,
          "pops ascend through the block");
    CHECK(shards.Empty(0), "block exhausted");
    PASS();
}

int main() {
    std::cerr << "test_domainlocks:\n";
    MutualExclusion();
    ReentrantNesting();
    LockOrderTripwire();
    DistinctDomainsOverlap();
    TelemetryCounts();
    ShardSweepMapping();
    ShardSweepRedistributionExact();
    ShardSingleCarrierAscendingPops();
    std::cerr << "  " << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
