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

// The word in the op: nothing known (the replay asks), to be drawn, or else outside by a box: a one, a zero, the box's number, its version.
// banjo-nx (2026-12-30, depth_twins.inl): or to be drawn, with other indices if it writes depth alone: a zero, a one, the box, its version.
constexpr uint32_t kAsk = 0, kDrawn = 1;
// banjo-nx (2026-12-30, range_cull.inl): or to be drawn in parts: two zeros and the place of what is said of it among the recording's (recorded_view::Cut), from 2 on.
constexpr uint32_t kInParts = 2;
constexpr uint32_t InParts(uint32_t place) { return kInParts + place; }
constexpr bool IsInParts(uint32_t view) { return view - kInParts < (1u << 30) - kInParts; }
constexpr uint32_t PlaceOf(uint32_t view) { return view - kInParts; }
struct Piece {
  uint32_t first, count;
};
// What the recording says of a draw that is to be made in parts.
struct Cut {
  static constexpr uint32_t kPieces = 4;
  uint32_t view = 0;    // the draw's word without this: drawn, or a twin's
  uint32_t box = 0;     // its box and the box's version (Outside)
  uint32_t serial = 0;  // the ranges' (index_ranges.h Table)
  uint32_t count = 0;   // the indices of the list that the pieces are of
  uint32_t left = 0;    // ... of them that no piece has
  uint8_t pieces = 0;
  bool twin = false;    // the list is the box's twin's (depth_twins.inl), not the game's
  bool copies = false;
  Piece piece[kPieces];
};
static_assert(sizeof(Cut) == 56);
constexpr uint32_t kBoxBits = 13, kVersionBits = 17, kVersionMask = (1u << kVersionBits) - 1;
static_assert(kBoxBits + kVersionBits == 30);
constexpr uint32_t Outside(uint32_t box, uint32_t version) { return 1u << 31 | box << kVersionBits | (version & kVersionMask); }
constexpr uint32_t Twin(uint32_t box, uint32_t version) { return 1u << 30 | box << kVersionBits | (version & kVersionMask); }
constexpr bool IsOutside(uint32_t view) { return int32_t(view) < 0; }
constexpr bool IsTwin(uint32_t view) { return view >> 30 == 1; }
constexpr uint32_t BoxOf(uint32_t view) { return view >> kVersionBits & ((1u << kBoxBits) - 1); }
constexpr bool SameVersion(uint32_t view, uint32_t version) { return ((view ^ version) & kVersionMask) == 0; }

// Where a box of a name (as a 64 bit key) may lie: a pair of neighbours, or two such pairs (banjo_gpu3_view_every).
struct Places {
  uint32_t at[4];
  explicit Places(uint64_t key) {
    constexpr uint32_t kMask = (1u << kBoxBits) - 1;
    at[0] = uint32_t(key >> 40) & kMask, at[1] = at[0] ^ 1;
    at[2] = uint32_t(key >> 20) & kMask, at[3] = at[2] ^ 1;
  }
  // The place of the first 'count' that 'is'(place) says it lies at; kNone.
  static constexpr uint32_t kNone = ~0u;
  template <class Is>
  uint32_t Find(uint32_t count, Is &&is) const {
    for (uint32_t i = 0; i < count; ++i)
      if (is(at[i]))
        return at[i];
    return kNone;
  }
  // The place a new box takes: an empty one ('age'(place) ~0u), else the one that was not used for longest, if that is more than 'kInUse' frames.
  static constexpr uint32_t kInUse = 4;
  template <class Age>
  uint32_t ForNew(uint32_t count, Age &&age) const {
    uint32_t to = at[0], oldest = age(at[0]);
    for (uint32_t i = 1; i < count; ++i)
      if (const uint32_t a = age(at[i]); a > oldest)
        to = at[i], oldest = a;
    return oldest > kInUse ? to : kNone;
  }
};

// The replaying thread, behind each change of a box.
inline void Changed(uint32_t &version) { __atomic_store_n(&version, version + 1, __ATOMIC_RELEASE); }

// A pass (its targets) as one recording device sees it. A look costs the recording thread about a sixteenth of what a draw left out saves: where
// fewer are outside, it looks at one draw in sixteen only (unless those outside are large, as in view_cull.inl).
// banjo-nx (2026-12-30, banjo_gpu3_view_every, 'every'): the draws outside come in heaps: Showdown Town's passes have an eighth to two thirds of their
// draws outside, and still 256 in a row with fewer than a sixteenth: then the next 3,840 were not looked at, a whole pass and more. Of the
// console's 1,057 draws outside a frame the recording threads found 560, and passed over 2,800. Now a pass rests for 256 draws behind 256 without any.
// The draws that are looked at by rows (copies, vertices on bones) counted among the 256 as well: one in seven of them is outside, in heaps, so a pass
// rested more often for their sake, and more plain draws were passed over than they left out (r31: 135 a frame more drawn with A/B 4340 on than
// off). With 'every' only those that are outside count (LookedByRows), and they can but keep a pass from its rest.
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
  void Looked(bool is_outside, uint32_t count, bool every) {
    ++looks;
    if (is_outside) {
      ++outside;
      indices += count < 65536 ? count : 65536;
    }
    if (looks >= kLooks) [[unlikely]] {
      if (every)
        rest = outside ? 0 : kLooks;
      else if (outside * 16 < looks && indices < looks * 128)
        rest = kLooks * 15;
      looks = outside = indices = 0;
    }
  }
  void LookedByRows(bool is_outside, uint32_t count, bool every) {
    if (!every)
      Looked(is_outside, count, false);
    else
      outside += is_outside;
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

// The bytes that were last found readable, while no page of the process has lost read access ('generation' then); 'ask' looks (it takes a lock).
struct Readable {
  uint64_t from = 0, to = 0, generation = 0;
  template <class Ask>
  bool Has(uint64_t p, uint64_t bytes, uint64_t now, Ask &&ask) {
    if (generation == now && from <= p && p + bytes <= to) [[likely]]
      return true;
    // (The 64 KB blocks around it, if they are: its neighbours are asked for next.)
    const uint64_t lo = p & ~uint64_t(0xFFFF), hi = (p + bytes + 0xFFFF) & ~uint64_t(0xFFFF);
    if (ask(lo, hi - lo))
      from = lo, to = hi, generation = now;
    else if (ask(p, bytes))
      from = p, to = p + bytes, generation = now;
    else
      return false;
    return true;
  }
};

// What a recording device keeps from draw to draw; its thread's alone.
struct Device {
  // (The last seven, 2026-12-30: draws of copies looked at, those outside, the boxes asked; the same of vertices on bones; draws with a twin's word.)
  enum Count : uint32_t { kLooked, kOutside, kUnread, kResting, kNever, kNoBox, kNoConstant, kNoRows, kAgain, kCopies, kCopiesOutside, kCopiesAsked,
                          kOnBones, kOnBonesOutside, kOnBonesAsked, kTwins, kNoRanges, kInside, kRangesAsked, kRangesLooked, kParts, kCounts };
  Pass passes[4];
  uint32_t box = ~0u;                          // the draw before's
  uint32_t shader = 0, shader_generation = 0;  // the last shader looked for in Unread, and whether it is there
  bool unread = false;
  Readable readable;  // the bones' memory
  uint32_t draws = 0;
  uint32_t count[kCounts] = {};  // since the last time they were added to the report's
};

}  // namespace renut::gpu::recorded_view
