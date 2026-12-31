/**
 * @file    renut_engine/gpu/backend/swap_keep_rule.h
 * @brief   Port 2518 (FNV-NX v1.3, CypherNoodle, its Video::Present; 2026-12-30): a Swap without a picture keeps the last one on screen.
 *
 * A Swap names a front buffer that nothing was resolved into, or whose host texture was dropped a moment ago: there is no image to show,
 * and the present cleared the swap image to black, a black flash of one frame. The console shows what the buffer's memory holds, which is
 * an older frame of the game's. Leaving the swap chain alone keeps the last frame on the display. tools/tests/swap_keep_rule_test.py.
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

struct SwapKeep {
  // Swaps in a row that keep the last frame; then black again, as before the port: a game that goes on without a picture (a movie it writes
  // into the front buffer itself, say) is not to stand on an old one.
  static constexpr uint32_t kMost = 30;

  // At each present of the game's. 'has_image': there is a picture; 'taken': a swap image was taken already and has to be shown.
  // True: nothing is presented.
  constexpr bool Keep(bool has_image, bool taken) {
    if (has_image) {
      shown = true;
      kept = 0;
      return false;
    }
    if (!shown || taken || kept >= kMost)
      return false;
    ++kept;
    return true;
  }

  bool shown = false;  // a picture was presented: before the first one the display has nothing to keep
  uint32_t kept = 0;
};

}  // namespace renut::gpu
