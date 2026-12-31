// Port 2311 (LP2-nx, ramonDias07, 2026-12-30): whose turn it is to write the crash report (RexSwitchCrashLog). One thread at a
// time: another one's fault waits its turn, up to 5 s in all (a report can hang: the process ends all the same); a fault
// inside the report, on the thread that writes it, is told no at once. (LP2-nx kept a flag and the writer's id apart, so a
// report ended between the two looked like nobody's; here the id is the flag.)
#pragma once

#include <atomic>
#include <cstdint>

namespace rex::crash {

struct ReportTurn {
  static constexpr int kNaps = 500;  // of 10 ms

  // nap: sleeps 10 ms. True: the turn is this thread's until Give.
  template <class Nap>
  bool Take(uint64_t thread, Nap&& nap) {
    if (!thread) thread = ~uint64_t(0);  // (its id could not be had)
    for (int n = 0;; ++n) {
      uint64_t now = 0;
      if (writer.compare_exchange_strong(now, thread, std::memory_order_acquire, std::memory_order_relaxed)) return true;
      if (now == thread || n == kNaps) return false;
      nap();
    }
  }
  void Give() { writer.store(0, std::memory_order_release); }

  std::atomic<uint64_t> writer{0};  // its thread's id, 0: nobody writes
};

}  // namespace rex::crash
