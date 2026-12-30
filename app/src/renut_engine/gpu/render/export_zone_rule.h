// banjo-nx (2026-12-30): the memory that shaders' exports went to lately, for the threads that record command buffers. In this game some export
// is pending at every draw (about ten a frame, written back a frame or two later), so each draw asked for each of its textures whether one of
// them lies there: 2.4 million questions in 10 s, 12,000 a frame, and the answer was no. But the exports go to the same places in every frame.
// So the places of the last seconds are kept together here, in pieces of 64 KB. They change seldom, and a number names each state of them: a
// recording thread, which has the texture in its hands anyway, looks once and writes down "far from all of them, at number N", and the draw
// compares N (a new number for each place that joins). Every pending export is in the set (it is put in before it is pending, and Sweep keeps the pending ones), so far from the set is
// far from each pending export. Rule and test: tools/tests/export_zone_test.py.
//
// Threads: the drawing thread alone changes the set and its number; any thread may look, with a number it took from Told() before.
#pragma once

#include <atomic>
#include <cstdint>

namespace renut::gpu::export_zone {

constexpr uint32_t kGranuleShift = 16, kGranules = 0x20000000u >> kGranuleShift, kWords = kGranules / 64;
constexpr uint32_t kSettleFrames = 2;    // frames without a change before the recording threads are told a number again
constexpr uint32_t kSweepFrames = 600;   // then what no export wrote in that time leaves the set

struct Zone {
  // The recording threads': 0 while the set is changing (a recording then keeps what it kept before this rule).
  alignas(64) std::atomic<uint32_t> told{0};
  uint32_t number = 1;                      // the drawing thread's: the set's now; never 0
  uint32_t settled = 0, seen = 0, age = 0;  // Frame's
  std::atomic<uint64_t> pieces{0};          // bit p: words 2p or 2p + 1 hold a granule (8 MB)
  alignas(64) std::atomic<uint64_t> words[kWords] = {};
  uint64_t lately[kWords] = {};  // what was exported since the last sweep or was pending then
};

struct Span {
  uint32_t first, last;
};
// The granules of [base, base + size), size not 0; the last at most the memory's.
constexpr Span SpanOf(uint32_t base, uint32_t size) {
  const uint32_t at = base & 0x1FFFFFFFu, last = (at + size - 1) >> kGranuleShift;
  return {at >> kGranuleShift, last < kGranules ? last : kGranules - 1};
}
constexpr uint64_t WordMask(const Span &s, uint32_t w) {
  const uint64_t from = w == s.first / 64 ? ~uint64_t(0) << (s.first % 64) : ~uint64_t(0);
  return w == s.last / 64 ? from & (~uint64_t(0) >> (63 - s.last % 64)) : from;
}

inline uint32_t Told(const Zone &z) { return z.told.load(std::memory_order_acquire); }

// Whether [base, base + size) holds memory of the set. What it says holds for the number that Told gave before the call.
inline bool Near(const Zone &z, uint32_t base, uint32_t size) {
  if (!size)
    return false;
  const Span s = SpanOf(base, size);
  if (s.last < s.first)
    return false;
  const uint64_t pieces = (~uint64_t(0) << (s.first / 128)) & (~uint64_t(0) >> (63 - s.last / 128));
  if (!(z.pieces.load(std::memory_order_relaxed) & pieces))
    return false;
  for (uint32_t w = s.first / 64; w <= s.last / 64; ++w)
    if (z.words[w].load(std::memory_order_relaxed) & WordMask(s, w))
      return true;
  return false;
}

// An export to [base, base + size) is about to be pending.
inline void Add(Zone &z, uint32_t base, uint32_t size) {
  if (!size)
    return;
  const Span s = SpanOf(base, size);
  bool moved = false;
  for (uint32_t w = s.first / 64; w <= s.last / 64 && s.first <= s.last; ++w) {
    const uint64_t mine = WordMask(s, w), had = z.words[w].load(std::memory_order_relaxed);
    z.lately[w] |= mine;
    if (mine & ~had) {
      z.words[w].store(had | mine, std::memory_order_relaxed);
      z.pieces.store(z.pieces.load(std::memory_order_relaxed) | uint64_t(1) << (w / 2), std::memory_order_relaxed);
      moved = true;
    }
  }
  if (!moved)
    return;
  z.told.store(0, std::memory_order_release);
  if (!++z.number)
    z.number = 1;
}

// What no export wrote since the last sweep leaves the set ('pending': the granules of the exports pending now, which the next sweep keeps too).
// The number stays: what was far from the set is far from a smaller one, and a place that comes back is a new one (Add).
inline void Sweep(Zone &z, const uint64_t (&pending)[kWords]) {
  uint64_t pieces = 0;
  for (uint32_t w = 0; w < kWords; ++w) {
    const uint64_t keep = z.lately[w];  // (every pending export: queued since, or pending at the sweep before)
    if (keep != z.words[w].load(std::memory_order_relaxed))
      z.words[w].store(keep, std::memory_order_relaxed);
    pieces |= uint64_t(keep != 0) << (w / 2);
    z.lately[w] = pending[w];
  }
  z.pieces.store(pieces, std::memory_order_relaxed);
}

// Once a frame, on the drawing thread. 'on': the recording threads are told the number.
inline void Frame(Zone &z, const uint64_t (&pending)[kWords], bool on) {
  if (++z.age >= kSweepFrames) {
    z.age = 0;
    Sweep(z, pending);
  }
  if (z.seen != z.number) {
    z.seen = z.number;
    z.settled = 0;
  } else if (z.settled < kSettleFrames) {
    ++z.settled;
  }
  const uint32_t tell = on && z.settled == kSettleFrames ? z.number : 0u;
  if (z.told.load(std::memory_order_relaxed) != tell)
    z.told.store(tell, std::memory_order_release);
}

}  // namespace renut::gpu::export_zone
