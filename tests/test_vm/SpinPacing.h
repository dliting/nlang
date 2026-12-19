/*---
    SpinPacing.h - spin-based pacing helpers for timing-sensitive tests.

    This machine episodically loses waitable-timer wakeups: a
    std::this_thread::sleep_for whose ZwDelayExecution never returns was
    root-caused (native stack forensics, 2026-12-19) as the whole-suite
    hang of the domain-lock tests, and the threads tests hang the same
    way (a holder sleeping under a lock, a stopper whose RequestStop
    never fires, a main carrier parked in a blocking native). Spin
    pacing keeps the identical hold-window and deadline semantics with
    no kernel wait anywhere, so one lost timer wakeup can no longer
    freeze a run. Timing subtests here are gate-time exempted (D-12),
    so the burned CPU is acceptable.
---*/
#pragma once
#include <chrono>

namespace nlang::test
{

//Burn reads of the monotonic clock until the deadline - never a kernel
//wait, immune to timer-wakeup loss.
inline void SpinUntil(std::chrono::steady_clock::time_point deadline)
{
    while (std::chrono::steady_clock::now() < deadline)
    {
    }
}

//Block the calling thread for the given duration by spinning.
inline void SpinFor(std::chrono::steady_clock::duration duration)
{
    SpinUntil(std::chrono::steady_clock::now() + duration);
}

//Spin until the predicate turns true. The caller's predicate must be
//eventually set by another thread.
template <typename Predicate>
void SpinUntilTrue(Predicate&& predicate)
{
    while (!predicate())
    {
    }
}

}   //namespace nlang::test
