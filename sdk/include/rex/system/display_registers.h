/**
 * @file        rex/system/display_registers.h
 * @brief       Port 2070 (tf2rotf-nx, mzy1996, 2026-12-28): what the GPU's registers answer the game's own code when there
 *              is no emulated GPU to ask (Renut draws). The values are GraphicsSystem::ReadRegister's.
 *              Port 2390 (familyguy-nx, 16bryxn, 2026-12-25): the display's line counter moves.
 *
 * No other header of the SDK needed (tools/tests/display_registers_test.cpp).
 */
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace rex::system::display_registers {

// The window GraphicsSystem registers: 0x7FC80000 to 0x7FC8FFFF, a word each four bytes.
constexpr uint32_t kBase = 0x7FC80000;
constexpr uint32_t kMask = 0xFFFF0000;
constexpr bool Inside(uint32_t address) { return (address & kMask) == kBase; }
constexpr uint32_t RegisterOf(uint32_t address) { return (address & 0xFFFF) / 4; }

// (line: the display's line now, port 2390; negative: not asked for, the counter stands in the blank)
struct Mode {
  uint32_t width;
  uint32_t height;
  int32_t line = -1;
};

// The registers with an answer of their own.
constexpr bool IsFixed(uint32_t r) {
  return r == 0x0F00 || r == 0x0F01 || r == 0x194C || r == 0x1951 || r == 0x1961;
}
constexpr bool NeedsMode(uint32_t r) { return r == 0x194C || r == 0x1961; }
constexpr uint32_t Fixed(uint32_t r, Mode mode) {
  const uint32_t width = std::min(mode.width, uint32_t(0x0FFF));
  const uint32_t height = std::min(mode.height, uint32_t(0x0FFF));
  switch (r) {
    case 0x0F00: return 0x08100748;                // RB_EDRAM_TIMING
    case 0x0F01: return 0x0000200E;                // RB_BC_CONTROL
    case 0x194C:                                   // D1MODE_V_COUNTER: port 2390; before it, always in the vertical blank
      return mode.line < 0 ? height : std::min(uint32_t(mode.line), uint32_t(0x0FFF));
    case 0x1951: return 1;                         // the interrupt status: a vertical blank (Direct3D's handler asks for it)
    case 0x1961: return (width << 16) | height;    // D1MODE_VIEWPORT_SIZE
    default: return 0;
  }
}

// The display's block (0x1800 to 0x1BFF) keeps what the game writes, as the emulated GPU's register file does; a write
// elsewhere (the ring's write pointer) has nobody to go to, and those registers read 0.
constexpr uint32_t kFirstKept = 0x1800;
constexpr uint32_t kKept = 0x400;

class File {
 public:
  template <class ModeOf>
  uint32_t Read(uint32_t address, ModeOf&& mode_of) const {
    const uint32_t r = RegisterOf(address);
    if (IsFixed(r)) {
      return Fixed(r, NeedsMode(r) ? mode_of() : Mode{});
    }
    const uint32_t k = r - kFirstKept;
    return k < kKept ? words_[k].load(std::memory_order_relaxed) : 0;
  }
  void Write(uint32_t address, uint32_t value) {
    const uint32_t k = RegisterOf(address) - kFirstKept;
    if (k < kKept) {
      words_[k].store(value, std::memory_order_relaxed);
    }
  }

 private:
  std::array<std::atomic<uint32_t>, kKept> words_{};
};

// The vertical blanks of a host thread (port 295's fallback): the next one's time after the one due at `due`, looked at at
// `now`. The grid stays, so the rate is the display's whatever a call takes; after a hold of more than four, a new grid.
constexpr int64_t PeriodNs(double hz) { return int64_t(1e9 / (hz >= 24.0 && hz <= 240.0 ? hz : 60.0)); }
constexpr int64_t NextDue(int64_t due, int64_t now, int64_t period) {
  return now - due > period * 4 ? now + period : due + period;
}

// Port 2390 (familyguy-nx, 16bryxn, 2026-12-25): the line the display is at. Direct3D's GetRasterStatus reads the counter and
// calls everything from the picture's height on the vertical blank; it stood at the height, so a game that waits for the
// blank's end, or for the next blank, never got out (Family Guy before its movies). It sweeps the picture and then the blank
// (height / 24 lines: 750 in all at 720, the display standard's) in one period of the display. The blank begins where the
// last vertical blank was given to the game; with none given yet, or a clock that went back, at the clock's own grid.
constexpr uint32_t LinesOf(uint32_t height) { return height + std::max(height / 24, uint32_t(1)); }
constexpr int32_t LineAt(int64_t now, int64_t last_blank, int64_t period, uint32_t height) {
  height = std::clamp(height, uint32_t(1), uint32_t(0x0F00));  // (with its blank inside the counter's 12 bits)
  period = std::max(period, int64_t(1));
  int64_t since = last_blank > 0 && now >= last_blank ? now - last_blank : now;
  since = ((since % period) + period) % period;
  const uint32_t lines = LinesOf(height);
  return int32_t((height + uint32_t(uint64_t(since) * lines / uint64_t(period))) % lines);
}

// When a vertical blank was last given to the game (steady clock, ns; 0: none yet).
inline std::atomic<int64_t> g_last_blank_ns{0};
inline int64_t SteadyNs() {
  return int64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
                     .count());
}
inline void NoteBlank() { g_last_blank_ns.store(SteadyNs(), std::memory_order_relaxed); }
inline int32_t LineNow(double hz, uint32_t height) {
  const int64_t blank = g_last_blank_ns.load(std::memory_order_relaxed);
  return LineAt(SteadyNs(), blank, PeriodNs(hz), height);
}

}  // namespace rex::system::display_registers
