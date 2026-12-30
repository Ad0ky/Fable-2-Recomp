// Port 2180 (naughty-bear-nx 4680d612, 2026-12-20; reworked): which frames a console overlay (Status Monitor) counts.
// Counter 0 is the game's presents, one a real frame. With frame generation the display gets more, put up by the generator's own thread, and the
// overlay read half of what is on screen (naughty-bear-nx: 29 for the 58 its own counter showed). While the generator reports the images it
// shows, those are the frames (the generated and the real ones; a real one left out is none) and the game's presents are not counted
// besides; a quarter of a second after its last one the presents count again. One caller at a time in either stretch.
// Header only: tools/tests/overlay_frames_test.cpp checks it on the host.
#pragma once

#include <atomic>
#include <cstdint>

namespace rex::ui {

class OverlayFrames {
 public:
  // The generator's thread showed an image. True: it is a frame of the overlay's.
  bool Shown(uint64_t now) {
    if (!on_.load(std::memory_order_relaxed)) return false;
    shown_at_.store(now ? now : 1, std::memory_order_relaxed);
    frames_.fetch_add(1, std::memory_order_relaxed);
    return true;
  }
  // The game presented. True: it is a frame of the overlay's (no generator is showing any).
  bool Presented(uint64_t now, uint64_t freq) {
    const uint64_t at = shown_at_.load(std::memory_order_relaxed);
    if (at) [[unlikely]] {
      if (now < at || now - at < freq / 4) return false;
      shown_at_.store(0, std::memory_order_relaxed);
    }
    frames_.fetch_add(1, std::memory_order_relaxed);
    return true;
  }
  uint64_t Count() const { return frames_.load(std::memory_order_relaxed); }
  void Enable(bool on) {  // off: the game's presents alone, as before
    on_.store(on, std::memory_order_relaxed);
    if (!on) shown_at_.store(0, std::memory_order_relaxed);
  }

 private:
  std::atomic<uint64_t> shown_at_{0};  // 0: none is showing any
  std::atomic<uint64_t> frames_{0};
  std::atomic<bool> on_{true};
};

}  // namespace rex::ui
