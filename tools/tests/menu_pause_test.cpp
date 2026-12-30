// Port 2182: renut_engine/gpu/d3d/menu_pause.h, the game's wait between two frames while Renut's menu is open (renut_menu_pauses_game).
//  - the menu shut: no wait, no beat; open: a wait until it closes, seen at the next sleep;
//  - the beats come often enough for the stall watch (100 ms) and only while it waits;
//  - the menu's end (its destructor takes the flag back) lets a waiting thread go: with real threads.
// Build and run from the base's root:  clang++ -std=c++20 -O2 -static -I app/src tools/tests/menu_pause_test.cpp -o menu_pause_test.exe
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "renut_engine/gpu/d3d/menu_pause.h"

using renut::gpu::kMenuPauseBeats;
using renut::gpu::kMenuPauseSleepMs;
using renut::gpu::WaitWhileMenuOpen;

static int failed = 0;
static void Check(bool ok, const char *what) {
  std::printf("%s %s\n", ok ? "ok     " : "FAILED ", what);
  failed += !ok;
}

int main() {
  {
    int sleeps = 0, beats = 0;
    Check(WaitWhileMenuOpen([] { return false; }, [&] { ++sleeps; }, [&] { ++beats; }) == 0 && !sleeps && !beats, "menu shut: nothing");
  }
  for (const unsigned open_for : {1u, kMenuPauseBeats - 1, kMenuPauseBeats, 1000u}) {
    unsigned sleeps = 0, beats = 0, since = 0, longest = 0;
    const unsigned waits = WaitWhileMenuOpen([&] { return sleeps < open_for; }, [&] { ++sleeps, ++since; }, [&] {
      ++beats;
      longest = since > longest ? since : longest;
      since = 0;
    });
    Check(waits == open_for && sleeps == open_for && beats == open_for / kMenuPauseBeats, "open for so many sleeps: gone at the next look");
    Check(longest * kMenuPauseSleepMs < 100, "no 100 ms without a beat");
  }
  {
    std::atomic<bool> open{true}, back{false};
    std::thread game([&] {
      WaitWhileMenuOpen([&] { return open.load(std::memory_order_relaxed); },
                        [] { std::this_thread::sleep_for(std::chrono::milliseconds(kMenuPauseSleepMs)); }, [] {});
      back.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    Check(!back.load(), "a thread waits while it is open");
    open.store(false);
    game.join();
    Check(back.load(), "and goes on when it closes");
  }
  std::printf("%s\n", failed ? "FAILED" : "all ok");
  return failed != 0;
}
