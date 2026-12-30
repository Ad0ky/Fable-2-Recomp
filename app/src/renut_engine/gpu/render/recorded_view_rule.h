// banjo-nx (2026-12-30, banjo_renut_view_cull_recorded, A/B 4110): whether the view sees a recorded draw, asked by the thread that records it. This
// is what it and the replaying thread agree on; the look itself is in view_cull.inl.
//
// The boxes belong to the thread that replays: it alone makes, changes and empties them, and behind each change raises the box's version, by a
// store that orders the change before it. A recording thread reads the version first, then the box. What it concludes goes into the draw's op with
// the box's number and that version, and the replay believes it only while the box still has it: then nothing was written since the version
// was read, so nothing that was read can have been half written. A box caught in the middle of a change costs a look, never a draw.
//
// No other header of the project, so that tools/tests/recorded_view_test.cpp runs this file.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace renut::gpu::recorded_view {

// The word in the op: nothing known (the replay asks), to be drawn, or else outside by a box: a one, the box's number, its version.
constexpr uint32_t kAsk = 0, kDrawn = 1;
constexpr uint32_t kBoxBits = 13, kVersionBits = 18, kVersionMask = (1u << kVersionBits) - 1;
static_assert(kBoxBits + kVersionBits == 31);
constexpr uint32_t Outside(uint32_t box, uint32_t version) { return 1u << 31 | box << kVersionBits | (version & kVersionMask); }
constexpr uint32_t BoxOf(uint32_t view) { return view >> kVersionBits & ((1u << kBoxBits) - 1); }
constexpr bool SameVersion(uint32_t view, uint32_t version) { return ((view ^ version) & kVersionMask) == 0; }

// The replaying thread, behind each change of a box.
inline void Changed(uint32_t &version) { __atomic_store_n(&version, version + 1, __ATOMIC_RELEASE); }

// A pass (its targets) as one recording device sees it. A look costs the recording thread about a sixteenth of what a draw left out saves: where
// fewer are outside, it looks at one draw in sixteen only (unless those outside are large, as in view_cull.inl).
struct Pass {
  static constexpr uint32_t kLooks = 256;
  uint32_t target = 0, looks = 0, outside = 0, indices = 0;
  uint32_t rest = 0;  // so many of its draws are not looked at

  bool Rests(uint32_t now) {
    if (target != now)
      *this = {now};
    if (!rest) [[likely]]
      return false;
    --rest;
    return true;
  }
  void Looked(bool is_outside, uint32_t count) {
    ++looks;
    if (is_outside) {
      ++outside;
      indices += count < 65536 ? count : 65536;
    }
    if (looks >= kLooks) [[unlikely]] {
      if (outside * 16 < looks && indices < looks * 128)
        rest = kLooks * 15;
      looks = outside = indices = 0;
    }
  }
};

// The vertex shaders whose position cannot be read, told by the replay to the recording threads: each by its record's number and the generation of
// the numbers (guest/recorded_shaders_rule.h), so that no entry has to be taken out. One that finds no place, or loses it, is asked about again.
struct Unread {
  static constexpr uint32_t kSets = 2048, kWays = 4;
  alignas(64) std::atomic<uint64_t> at[kSets][kWays] = {};
  uint32_t turn = 0;  // the replaying thread's

  static uint64_t Entry(uint32_t shader, uint32_t generation) { return uint64_t(generation) << 32 | shader; }
  static uint32_t SetOf(uint32_t shader) { return shader * 0x9E3779B1u >> 21; }
  bool Has(uint32_t shader, uint32_t generation) const {
    const std::atomic<uint64_t>(&set)[kWays] = at[SetOf(shader)];
    const uint64_t entry = Entry(shader, generation);
    bool has = false;
    for (const std::atomic<uint64_t> &e : set)
      has |= e.load(std::memory_order_relaxed) == entry;
    return has;
  }
  void Note(uint32_t shader, uint32_t generation) {
    if (Has(shader, generation))
      return;
    std::atomic<uint64_t>(&set)[kWays] = at[SetOf(shader)];
    uint32_t to = turn++ % kWays;
    for (uint32_t i = 0; i < kWays; ++i)
      if (uint32_t(set[i].load(std::memory_order_relaxed) >> 32) != generation)
        to = i;  // (an older generation's: of no use any more)
    set[to].store(Entry(shader, generation), std::memory_order_relaxed);
  }
};

// What a recording device keeps from draw to draw; its thread's alone.
struct Device {
  enum Count : uint32_t { kLooked, kOutside, kUnread, kResting, kNever, kNoBox, kNoConstant, kNoRows, kAgain, kCounts };
  Pass passes[4];
  uint32_t box = ~0u;                          // the draw before's
  uint32_t shader = 0, shader_generation = 0;  // the last shader looked for in Unread, and whether it is there
  bool unread = false;
  uint32_t draws = 0;
  uint32_t count[kCounts] = {};  // since the last time they were added to the report's
};

}  // namespace renut::gpu::recorded_view
