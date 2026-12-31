/**
 * @file        system/spin_wait.cpp
 * @brief       Port 1188 (mf2_nx, MasaGratoR, 2026-12-05): see rex/ppc/spin_wait.h.
 *
 * The peer's own half of this (mf2_spin_barrier.cpp) is not in its repository: written anew. Its loops waited while the word was
 * zero; here a loop waits while the word is what the loop just read, which holds for any condition: a loop that reads one
 * word and does nothing else does the same for the same word.
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <limits>
#include <thread>

#include <rex/chrono/raw_ticks.h>
#include <rex/cvar.h>
#include <rex/latched_switch.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/ppc/spin_wait.h>

#if REX_PLATFORM_SWITCH
#include "../core/threading_switch.h"
#endif

REXCVAR_DEFINE_INT32(guest_spin_wait_us, 1000, "Kernel",
                     "The polling loops listed in app/spin_waits.txt (tools/spin_waits.py; none by default): the longest sleep "
                     "between two reads of the word, in microseconds. It bounds what a store that wakes nobody costs. 0: the "
                     "loops only yield. Read at start")
    .range(0, 100000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Port 2554 (itsv1eds's watchdogs-nx, 2026-12-25; its console's numbers).
REXCVAR_DEFINE_INT32(guest_poll_spin_us, 20, "Kernel",
                     "The waiting loops listed in app/spin_waits.txt as \"ADDRESS rest\" (tools/poll_loops.py finds candidates; none by "
                     "default): how long one looks again and again before it rests, in microseconds. Read at start")
    .range(0, 100000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(guest_poll_rest_us, 25, "Kernel",
                     "Those loops: the rest between two looks from then on, in microseconds. A rest, unlike a yield, lets threads of "
                     "lower priority run too. 0: they never rest, as before (such loops can hold every core). Read at start")
    .range(0, 10000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
std::atomic<uint32_t> g_waiting{0};  // threads asleep in RexWaitWhileSame
std::atomic<uint32_t> g_long_polls{0};  // lines of RexPollTurn's

[[gnu::cold, gnu::noinline]] void NoteLongPoll(uint32_t loop) {
  if (g_long_polls.fetch_add(1, std::memory_order_relaxed) < 16)
    REXSYS_WARN("[threads] the game's loop at {:08X} has waited 100 ms for another thread (app/spin_waits.txt)", loop);
}
}  // namespace

extern "C" void RexPollTurn(uint32_t loop) {
  static std::atomic<int64_t> spin_slot{std::numeric_limits<int64_t>::min()}, rest_slot{std::numeric_limits<int64_t>::min()};
  constexpr uint64_t kPerUs = rex::chrono::RawTicksOfMs(1) / 1000;
  const int32_t spin_us = ::rex::LatchedInt(spin_slot, [] { return int32_t(REXCVAR_GET(guest_poll_spin_us)); });
  const int32_t rest_us = ::rex::LatchedInt(rest_slot, [] { return int32_t(REXCVAR_GET(guest_poll_rest_us)); });
  static thread_local rex::ppc::PollTurns turns;
  if (!turns.Turn(loop, rex::chrono::RawTicks(), 5 * kPerUs, uint64_t(std::max(spin_us, 0)) * kPerUs) || rest_us <= 0) {
#if defined(__aarch64__)
    __asm__ __volatile__("isb");  // (a pause of some tens of cycles; `yield` is none on this core)
#else
    std::this_thread::yield();
#endif
    return;
  }
#if REX_PLATFORM_SWITCH
  std::this_thread::sleep_for(std::chrono::microseconds(rest_us));
#else
  std::this_thread::yield();  // (a PC's shortest sleep is a millisecond or more, and it has the cores)
#endif
  turns.Rested(rex::chrono::RawTicks());
  if (turns.Tell(rex::chrono::RawTicksOfMs(100))) [[unlikely]]
    NoteLongPoll(loop);
}

extern "C" void RexWaitWhileSame(const void* at, uint32_t seen, uint32_t bytes) {
  static std::atomic<int64_t> us_slot{std::numeric_limits<int64_t>::min()};
  const int64_t us = ::rex::LatchedInt(us_slot, [] { return int64_t(REXCVAR_GET(guest_spin_wait_us)); });
  const rex::ppc::SpinField f = rex::ppc::SpinFieldAt(reinterpret_cast<uintptr_t>(at), bytes);
  if (us <= 0 || !f.whole) {
    std::this_thread::yield();
    return;
  }
  auto* word = reinterpret_cast<uint32_t*>(f.word);
  // Counted before the word is read: a store after which nobody is counted (RexWakeWaiters) is one this read sees.
  g_waiting.fetch_add(1, std::memory_order_seq_cst);
  const uint32_t now = __atomic_load_n(word, __ATOMIC_SEQ_CST);
  if (rex::ppc::SpinFieldOf(now, f, bytes) == seen) {
#if REX_PLATFORM_SWITCH
    // The kernel compares the word again before it sleeps. Back at once with the word as it was: it refused (memory it does
    // not wait on), and the loop goes on as one that yields.
    if (RexSwitchWaitIfEqual(word, now, us * 1000) && __atomic_load_n(word, __ATOMIC_RELAXED) == now)
      std::this_thread::yield();
#else
    std::this_thread::yield();
#endif
  }
  g_waiting.fetch_sub(1, std::memory_order_relaxed);
}

extern "C" void RexWakeWaiters(const void* at) {
  std::atomic_thread_fence(std::memory_order_seq_cst);  // the store before this call, then the count
  if (!g_waiting.load(std::memory_order_relaxed)) [[likely]]
    return;
#if REX_PLATFORM_SWITCH
  RexSwitchWakeAddress(reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(at) & ~uintptr_t(3)), -1);
#else
  (void)at;
#endif
}
