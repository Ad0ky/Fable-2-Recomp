#pragma once

#include "renut_engine/gpu/render/recorded_view_rule.h"
#include "renut_engine/gpu/render/view_bones.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

// banjo-nx (2026-12-30, banjo_gpu7_index_ranges, A/B 4454): a draw of which the view (or a shadow map) sees a part takes only the parts of its index list
// that may be seen. view_cull.inl leaves out a draw whose box lies outside; one that is half outside ran all its vertices, for triangles that are clipped
// away whole. No renderer in here (tools/tests/index_ranges_test.cpp).
//
// - A triangle list is cut into ranges, in the order it has, each with a box of its vertices (Make: once a mesh).
// - A range whose box is past one side of the view, by the very test that leaves out a whole draw (view_box.h SidesPastRows, view_bones.h
//   SidesPastBones: by more than all roundings), has no triangle of which a pixel could come.
// - The other ranges are drawn, neighbours in one piece, by the same state: the same triangles in the same order with the same vertices, less some
//   that the GPU would have thrown away. So every pixel is the same, blended ones and those of equal depth among them.
// - A piece more costs the GPU a draw's beginning (0.1 to 0.3 us, what 50 to 150 runs of a vertex shader cost) and the main thread a few words: a gap between two
//   pieces has to be worth it, and there are four pieces at the most. What is left out at the two ends costs nothing.
namespace renut::gpu::index_ranges {

using recorded_view::Cut;
using view_box::V4;

struct Range {  // as view_bones::BoneBox
  float center[3];
  uint32_t row;    // copies: where the three rows of its copy begin
  float extent[3];
  uint32_t first;  // its first index in the list, a multiple of 3; it ends where the next one begins. (Behind the last one stands another without a box: the list's end.)
};
static_assert(sizeof(Range) == 32 && sizeof(Range) == sizeof(view_bones::BoneBox) && offsetof(Range, row) == offsetof(view_bones::BoneBox, row) &&
              offsetof(Range, extent) == offsetof(view_bones::BoneBox, extent));

inline constexpr uint32_t kTriangles = 64;      // in a range; more where a list would have too many of them
inline constexpr uint32_t kMost = 96;           // ranges of a list
inline constexpr uint32_t kFewest = 3 * 192;    // indices of a list that is worth having ranges
inline constexpr uint32_t kLeastLeft = 3 * 96;  // indices left out for which a draw is made in parts at all
inline constexpr uint32_t kLeastGap = 3 * 128;  // ... and for which it gets another piece
inline constexpr uint32_t kPieces = Cut::kPieces;

// The ranges of a list of 'count' indices. 'corner'(i, p, row): the i-th index's vertex as the rows take it (three numbers, the 1 left out), and its copy's
// first row; false: not known. False: the list has none. 'to' has one more: the list's end.
template <class Corner>
inline bool Make(uint32_t count, Corner &&corner, std::vector<Range> &to) {
  const uint32_t triangles = count / 3;
  to.clear();
  if (count < kFewest)
    return false;
  for (uint32_t size = std::max(kTriangles, (triangles + kMost - 1) / kMost);; size *= 2) {
    float least[3], most[3];
    uint32_t in = 0, of_row = 0, first = 0;
    to.clear();
    const auto close = [&] {
      Range r{};
      for (uint32_t k = 0; k < 3; ++k) {  // (as Make in view_cull.inl)
        r.center[k] = (least[k] + most[k]) * 0.5f;
        r.extent[k] = std::max(most[k] - r.center[k], r.center[k] - least[k]) * 1.0001f;
      }
      r.row = of_row;
      r.first = first;
      to.push_back(r);
    };
    bool fits = true;
    for (uint32_t t = 0; t < triangles && fits; ++t) {
      float p[3][3];
      uint32_t row[3];
      for (uint32_t c = 0; c < 3; ++c) {
        if (!corner(t * 3 + c, p[c], row[c]))
          return to.clear(), false;
        for (const float v : p[c])
          if (!(std::fabs(v) < 1e9f))
            return to.clear(), false;
      }
      if (row[0] != row[1] || row[1] != row[2])  // (a triangle between two copies: no box holds it)
        return to.clear(), false;
      if (in && (in == size || row[0] != of_row)) {
        close();
        in = 0;
        fits = to.size() < kMost;
      }
      if (!in) {
        for (uint32_t k = 0; k < 3; ++k)
          least[k] = INFINITY, most[k] = -INFINITY;
        of_row = row[0];
        first = t * 3;
      }
      ++in;
      for (const auto &v : p)
        for (uint32_t k = 0; k < 3; ++k)
          least[k] = std::min(least[k], v[k]), most[k] = std::max(most[k], v[k]);
    }
    if (fits) {
      close();
      if (to.size() < 2)
        return to.clear(), false;
      to.push_back({{}, 0, {}, count});
      return true;
    }
    if (size >= triangles)  // (more copies than there may be ranges)
      return to.clear(), false;
  }
}

// What a box is asked by: the sides of the view as planes in the box's space, with the sizes that say how far a rounding may reach.
struct Planes {
  V4 of[7];           // w + x, w - x, w + y, w - y, w, z, w - z
  V4 sizes, sizes_z;  // |x| + |y| + |w| and |z| + |w|
  float plus = 0;     // z's number
  uint32_t sides = 0;  // the ones that count: view_box.h's bits
};
[[gnu::always_inline]] inline Planes PlanesOf(V4 x, V4 y, V4 w, V4 z, bool has_z, float z_plus, uint32_t counts) {
  using view_box::detail::Abs;
  Planes p;
  p.of[0] = w + x, p.of[1] = w - x, p.of[2] = w + y, p.of[3] = w - y, p.of[4] = w, p.of[5] = z, p.of[6] = w - z;
  p.sizes = Abs(x) + Abs(y) + Abs(w);
  p.sizes_z = Abs(z) + Abs(w);
  p.plus = z_plus;
  p.sides = counts & (has_z ? 127u : 31u);
  return p;
}
// The same for the copy whose rows are r0 to r2: 'program' is what it makes of the three numbers they give.
[[gnu::always_inline]] inline Planes Through(const Planes &program, V4 r0, V4 r1, V4 r2) {
  using view_box::detail::Abs;
  const V4 a0 = Abs(r0), a1 = Abs(r1), a2 = Abs(r2);
  const auto through = [&](V4 r) __attribute__((always_inline)) { return r0 * r[0] + r1 * r[1] + r2 * r[2] + V4{0, 0, 0, r[3]}; };
  const auto sizes = [&](V4 r) __attribute__((always_inline)) { return a0 * r[0] + a1 * r[1] + a2 * r[2] + V4{0, 0, 0, r[3]}; };
  Planes p;
  for (uint32_t i = 0; i < 7; ++i)
    p.of[i] = through(program.of[i]);
  p.sizes = sizes(program.sizes);
  p.sizes_z = sizes(program.sizes_z);
  p.plus = program.plus;
  p.sides = program.sides;
  return p;
}
// The sides among 'sides' that all of a box is past. The margin and the sums are SidesPastRows' (view_box.h says why they hold; the planes of a copy are joined the
// other way round than SidesPastBones joins them, w + x before the rows instead of behind: two roundings more of the same sizes, and there is room for five times as many).
[[gnu::always_inline]] inline uint32_t Past(const Planes &p, V4 center, V4 extent, uint32_t sides) {
  using namespace view_box::detail;
  const V4 farthest = Abs(center) + extent;
  const auto most = [&](V4 plane) __attribute__((always_inline)) { return Sum(plane * center + Abs(plane) * extent); };
  const auto reach = [&](V4 sizes, float plus) __attribute__((always_inline)) {
    const float slack = view_box::Margin(6) * (Sum(sizes * farthest) + std::fabs(plus)) + 1e-30f;
    return std::fabs(slack) < INFINITY ? -slack : -INFINITY;
  };
  uint32_t past = 0;
  if (sides & 31u) {
    const float r = reach(p.sizes, 0.0f);
    for (uint32_t i = 0; i < 5; ++i)
      if (sides >> i & 1u)
        past |= uint32_t(most(p.of[i]) < r) << i;
  }
  if (sides & view_box::kNearFar) {
    const float r = reach(p.sizes_z, p.plus);
    past |= uint32_t(most(p.of[5]) + p.plus < r) << 5 | uint32_t(most(p.of[6]) - p.plus < r) << 6;
  }
  return past & sides;
}
// The sides that a part of a box may be past: not those that all of it is inside of. (Only to spare questions: one side less leaves nothing out.)
[[gnu::always_inline]] inline uint32_t Crossed(const Planes &p, V4 center, V4 extent) {
  using namespace view_box::detail;
  uint32_t crossed = 0;
  for (uint32_t i = 0; i < 7; ++i) {
    const float least = Sum(p.of[i] * center - Abs(p.of[i]) * extent) + (i == 5 ? p.plus : i == 6 ? -p.plus : 0.0f);
    crossed |= uint32_t(!(least > 0.0f)) << i;
  }
  return crossed & p.sides;
}

// The pieces of a list of 'n' ranges (and its end behind them) whose range i is outside if 'past'(i) says so. False: it is to be drawn whole.
// (What another thread is just changing may come in here: whatever it is, the answer is some answer, and the replay does not take it.)
template <class Past>
inline bool Choose(const Range *ranges, uint32_t n, Past &&past, Cut &to) {
  const uint32_t count = ranges[n].first, end = count / 3 * 3;
  const auto first_of = [&](uint32_t i) { return i < n ? ranges[i].first : end; };
  struct Gap {
    uint32_t from, to;
  } gap[kPieces];  // the largest ones between two ranges that are drawn, in their order
  uint32_t gaps = 0, begin = ~0u, last = 0, since = 0;
  bool open = false;  // (behind a range that is drawn, one or more that are not)
  for (uint32_t i = 0; i < n; ++i) {
    if (past(i)) {
      if (!open)
        since = first_of(i);
      open = true;
      continue;
    }
    const uint32_t at = first_of(i);
    if (begin == ~0u) {
      begin = at;
    } else if (open && at - since >= kLeastGap) {
      gap[gaps++] = {since, at};
      if (gaps == kPieces) {  // (one too many: the smallest goes)
        uint32_t least = 0;
        for (uint32_t k = 1; k < gaps; ++k)
          if (gap[k].to - gap[k].from < gap[least].to - gap[least].from)
            least = k;
        std::move(gap + least + 1, gap + gaps, gap + least);
        --gaps;
      }
    }
    open = false;
    last = first_of(i + 1);
  }
  if (begin == ~0u) {  // Nothing of it is seen, though the whole box is past no single side. A draw is made all the same, as the state around it expects: of the least range.
    uint32_t least = 0;
    for (uint32_t i = 1; i < n; ++i)
      if (first_of(i + 1) - first_of(i) < first_of(least + 1) - first_of(least))
        least = i;
    begin = first_of(least);
    last = first_of(least + 1);
  }
  uint32_t drawn = 0, at = begin;
  to.pieces = 0;
  for (uint32_t k = 0; k <= gaps; ++k) {
    const uint32_t stop = k < gaps ? gap[k].from : last;
    to.piece[to.pieces++] = {at, stop - at};
    drawn += stop - at;
    at = k < gaps ? gap[k].to : 0;
  }
  to.count = count;
  to.left = end - drawn;
  return to.left >= kLeastLeft;
}

// Where the ranges lie: one block of memory that never goes, and a word for each box. One thread changes them, any thread reads: the word first (Find), then
// the ranges it names. What comes of them goes back to the changing thread, which finds the box's serial raised if their place has been given to others since: if not, they
// were read whole and right.
class Table {
public:
  static constexpr uint32_t kSlots = 1u << 13, kRanges = 1u << 15, kLeast = 4;  // 1 MB of ranges
  struct Found {
    const Range *ranges;  // 'count' of them, and the list's end
    uint32_t count, serial;
    bool twin;
  };
  Table() : ranges_(new Range[kRanges]), words_(new std::atomic<uint64_t>[kSlots]()) {}

  Found Find(uint32_t slot) const {
    const uint64_t word = words_[slot].load(std::memory_order_acquire);
    const uint32_t low = uint32_t(word);
    return {ranges_.get() + (low >> 8 & (kRanges - 1)), low & 127u, uint32_t(word >> 32), (low & 128u) != 0};
  }
  uint32_t Serial(uint32_t slot) const { return uint32_t(words_[slot].load(std::memory_order_relaxed) >> 32); }
  // The changing thread's. False: no room.
  bool Keep(uint32_t slot, const std::vector<Range> &ranges, bool twin) {
    Drop(slot);
    if (ranges.size() < 2)
      return true;
    const uint32_t n = uint32_t(ranges.size()) - 1, kind = KindOf(n), size = kLeast << kind;
    uint32_t at;
    if (!free_[kind].empty()) {
      at = free_[kind].back();
      free_[kind].pop_back();
    } else if (used_ + size <= kRanges) {
      at = used_;
      used_ += size;
    } else {
      return false;
    }
    std::memcpy(static_cast<void *>(&ranges_[at]), ranges.data(), (n + 1) * sizeof(Range));
    const uint32_t serial = Serial(slot) + 1;
    words_[slot].store(uint64_t(serial) << 32 | at << 8 | uint32_t(twin) << 7 | n, std::memory_order_release);
    ++lists;
    in_use += size;
    return true;
  }
  void Drop(uint32_t slot) {
    const uint64_t word = words_[slot].load(std::memory_order_relaxed);
    const uint32_t n = uint32_t(word) & 127u;
    if (!n)
      return;
    words_[slot].store(((word >> 32) + 1) << 32, std::memory_order_release);
    free_[KindOf(n)].push_back(uint32_t(word) >> 8 & (kRanges - 1));
    --lists;
    in_use -= kLeast << KindOf(n);
  }
  uint32_t lists = 0, in_use = 0;

private:
  static uint32_t KindOf(uint32_t n) {  // (with the end)
    uint32_t kind = 0;
    while (kLeast << kind < n + 1)
      ++kind;
    return kind;
  }
  std::unique_ptr<Range[]> ranges_;
  std::unique_ptr<std::atomic<uint64_t>[]> words_;
  std::vector<uint32_t> free_[6];
  uint32_t used_ = 0;
  static_assert(kMost <= 127 && kMost + 1 <= kLeast << 5);
};

// For the verify and the test, by nothing of the above: whether every triangle that no piece has lies with all its corners past one and the same side. 'corner': as Make's;
// 'clip'(p, row, to): the clip position's x, y, w and z of it by the shader's rows. 'sides': the ones that count.
template <class Corner, class Clip>
inline bool AllPast(const Cut &cut, uint32_t sides, Corner &&corner, Clip &&clip) {
  uint32_t k = 0, seen = 0;
  for (uint32_t i = 0; i + 3 <= cut.count; i += 3) {
    while (k < cut.pieces && i >= cut.piece[k].first + cut.piece[k].count)
      ++k;
    if (k < cut.pieces && i >= cut.piece[k].first)
      continue;
    seen += 3;
    uint32_t past = sides;
    for (uint32_t c = 0; c < 3 && past; ++c) {
      float p[3];
      uint32_t row = 0;
      double at[4];
      if (!corner(i + c, p, row))
        return false;
      clip(p, row, at);
      const double x = at[0], y = at[1], w = at[2], z = at[3];
      past &= uint32_t(w + x < 0) | uint32_t(w - x < 0) << 1 | uint32_t(w + y < 0) << 2 | uint32_t(w - y < 0) << 3 | uint32_t(w < 0) << 4 | uint32_t(z < 0) << 5 |
              uint32_t(w - z < 0) << 6;
    }
    if (!past)
      return false;
  }
  return seen == cut.left;
}

}  // namespace renut::gpu::index_ranges
