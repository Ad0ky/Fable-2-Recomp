/**
 * @file    gpu/render/convert_ahead_rule.h
 * @brief   banjo-nx (2026-12-30, GPU time; banjo_gpu4_convert_ahead): the exported vertex streams that the draws of the frame before read, as a
 *          guess at what this frame's will (render/draw.cpp ConvertAheadLocked). Checked by tools/tests/convert_ahead_test.py.
 *
 * A guess and no more: what is converted for it is found again by the export's window, its offset and the layout, and only the bytes that a draw
 * asks for are given to it. A stream that is not in the list is converted at its draw, and one that no draw reads costs its conversion.
 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace renut::gpu::convert_ahead {

template <uint32_t kWords>
struct Stream {
  uint32_t base, size;                          // the buffer (guest memory), as the draw's fetch constant has it
  uint32_t stride, host_stride, element_count;  // its layout, there and as converted
  uint32_t elements[kWords];                    // two words an element
  uint32_t first, end;                          // the vertices that draws read of it: from the lowest to the highest
  uint64_t read;                                // how many they read, all draws together
};

template <uint32_t kWords>
struct List {
  static constexpr uint32_t kMost = 24;
  uint32_t count = 0;
  Stream<kWords> at[kMost];

  // A draw reads the vertices s.first to s.end - 1 of 's'.
  void Read(const Stream<kWords> &s) {
    for (uint32_t i = 0; i < count; ++i) {
      Stream<kWords> &a = at[i];
      if (a.base == s.base && a.size == s.size && a.stride == s.stride && a.host_stride == s.host_stride && a.element_count == s.element_count &&
          std::memcmp(a.elements, s.elements, sizeof(uint32_t) * std::min(2 * s.element_count, kWords)) == 0) {
        a.first = std::min(a.first, s.first);
        a.end = std::max(a.end, s.end);
        a.read += s.end - s.first;
        return;
      }
    }
    if (count == kMost)
      return;
    at[count] = s;
    at[count++].read = s.end - s.first;
  }
};

template <uint32_t kWords>
struct Lists {
  List<kWords> list[2];
  uint32_t now = 0;
  uint64_t frame = UINT64_MAX;

  // This frame's list, begun anew in a new frame: the one before is then the last frame's, or empty if that had none.
  List<kWords> &Now(uint64_t f) {
    if (f != frame) {
      now ^= 1u;
      list[now].count = 0;
      if (f != frame + 1)
        list[now ^ 1u].count = 0;
      frame = f;
    }
    return list[now];
  }
  List<kWords> &Before() { return list[now ^ 1u]; }
};

// Whether 's' is worth converting whole from its first vertex to its last: not more vertices than the draws read of it. (Two draws at the
// two ends of a large pool are converted by themselves.) 'holes' (A/B 4425): the draws need to read only half of them. A ring keeps a piece that
// nobody draws between its end and its beginning (Nuts & Bolts: 250 of 5,250 particles, 50 of 1,050), and a vertex converted for nothing costs far
// less than a conversion with waits of its own.
template <uint32_t kWords>
inline bool Worth(const Stream<kWords> &s, bool holes) {
  return s.end > s.first && s.end - s.first <= (holes ? 2 * s.read : s.read);
}

// A conversion kept: 'count' vertices of 'stride' bytes from byte 'offset' of a window's buffer. Whether it holds the 'want' vertices from byte
// 'at', and which of its vertices the first of them is.
inline bool Holds(uint32_t offset, uint32_t count, uint32_t stride, uint32_t at, uint32_t want, uint32_t &skip) {
  if (at < offset || !stride)
    return false;
  const uint32_t bytes = at - offset;
  if (bytes % stride)
    return false;
  skip = bytes / stride;
  return skip < count && want <= count - skip;
}

}  // namespace renut::gpu::convert_ahead
