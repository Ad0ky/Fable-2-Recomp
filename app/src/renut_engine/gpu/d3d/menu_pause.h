#pragma once

// Port 2182 (naughty-bear-nx, 2026-12-20, its player's wish; 2026-12-30): the game waits between two frames while Renut's menu is open.
// Header only and free of the renderer, so that tools/tests/menu_pause_test.cpp runs it.

namespace renut::gpu {

// The game's thread, right after a frame of its own: returns at once when the menu is shut, else when it closes. 'open' says whether it is,
// 'sleep' waits kMenuPauseSleepMs, 'beat' tells the stall watch that this is no stall: every kMenuPauseBeats sleeps, less than the 100 ms
// from which it counts a hitch. Returns the number of sleeps.
constexpr int kMenuPauseSleepMs = 8;
constexpr unsigned kMenuPauseBeats = 8;
static_assert(kMenuPauseSleepMs * int(kMenuPauseBeats) < 100);

template <typename Open, typename Sleep, typename Beat>
unsigned WaitWhileMenuOpen(const Open &open, const Sleep &sleep, const Beat &beat) {
  unsigned waits = 0;
  while (open()) {
    sleep();
    if (++waits % kMenuPauseBeats == 0)
      beat();
  }
  return waits;
}

} // namespace renut::gpu
