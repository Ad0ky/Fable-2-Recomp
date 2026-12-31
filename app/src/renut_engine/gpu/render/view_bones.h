#pragma once

#include "renut_engine/gpu/render/view_box.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// banjo-nx (2026-12-30, banjo_gpu3_bone_cull and banjo_gpu3_copy_cull): view_box.h for a mesh that is put by more than one matrix.
//
// Copies (position_program.h): one draw has a mesh many times over, each copy by three rows of constants of its own. One box for each copy, of the
// vertices that the draw's indices name for it; the draw is past a side of the view when every copy's box is, by the copy's rows and then the
// shader's constants.
//
// Bones (Skin): the vertices that a
// bone has a hand in are in one box for each bone, as the mesh has them. A vertex is put at the mean of where its bones would put it, by weights
// that are not negative and sum to 1; and each side of the view is a plane, so a mean of points past one side is past it too. So where every
// box, by its own bone's matrix and then the shader's constants, is past the same side, no triangle of the mesh gives a pixel.
//
// Which bones a vertex hangs on is what its shader asks: each whose weight is not 0, and the first whatever its weight is (then its row is still
// read and multiplied: a matrix of no numbers would give no number).
//
// Roundings: the shader sums up to 4 weighted rows (8 roundings of the sum of the sizes), takes a dot of 4 with the position (5) and
// another with its constants (5), each time of values that carry the ones before; a weight as the GPU makes it of a byte is off by 1, the sum of the
// weights so by 4: 23 with z's number. This file's own: 3 sums of products, twice, and a dot: 14. Margin(6), 128, is taken as in SidesPastRows; the size
// is that of all products of the box's own bone. A vertex's error is the mean of its bones' sizes at the most, as its distance is that of theirs.
//
// No renderer in here (tools/tests/position_program_test.cpp).
namespace renut::gpu::view_bones {
using view_box::V4;

inline constexpr uint32_t kRowBytes = 16, kBoneRows = 4;  // (three of the four are read)
inline constexpr uint32_t kMostBones = 1024;

struct BoneBox {  // in the order of a row's columns, the last of which is the 1's
  float center[3];
  uint32_t row;  // where its three rows begin: a bone's in the bones' memory, a copy's among the constants
  float extent[3];
  uint32_t vertices;
};
static_assert(sizeof(BoneBox) == 32);

// The vertex and the first row that an index names, as such a shader takes it apart ('scale': its constant's four numbers). False: not by whole numbers, or
// not where the three rows are constants. All of them are whole and below 2^24, so the sums are exact however a compiler joins them; index
// times scale.x alone is rounded, as every float product is.
inline bool CopyOf(const position_program::Copies &c, const float (&scale)[4], uint32_t index, uint32_t &vertex, uint32_t &row) {
  constexpr float kWhole = 16777216.0f;
  const auto whole = [](float v) { return std::fabs(v) < kWhole && v == std::floor(v); };
  const float i = float(index), v = std::floor(i * scale[c.vertex_lane]), less = v * scale[c.less_lane], copy = less + i;
  const float step = copy * scale[c.step_lane];
  if (index >= 1u << 24 || !whole(v) || v < 0.0f || !whole(scale[c.less_lane]) || !whole(less) || !whole(copy) || copy < 0.0f || copy >= 256.0f ||
      !whole(scale[c.step_lane]) || !whole(step) || step < 0.0f || step + float(c.base) > 253.0f)
    return false;
  vertex = uint32_t(v);
  row = c.base + uint32_t(step);
  return true;
}

// banjo-nx (2026-12-30): a half as the GPU gives it to the shader (exact; an infinity or no number stays one).
inline float HalfFloat(uint16_t h) {
  const uint32_t sign = uint32_t(h & 0x8000u) << 16, exponent = h >> 10 & 31u, mantissa = h & 1023u;
  if (!exponent)
    return std::copysign(float(mantissa) * 0x1p-24f, sign ? -1.0f : 1.0f);
  return std::bit_cast<float>(sign | (exponent == 31 ? 255u : exponent + 112u) << 23 | mantissa << 13);
}
// Such a mesh's position as its shader's fetch gives it, from the vertex's bytes there (each word's turned round: the buffer's order 2).
inline uint32_t PositionBytes(const position_program::Copies &c) { return c.format == 57 ? 12 : 8; }
inline void CopyPosition(const position_program::Copies &c, const uint8_t *at, float (&p)[4]) {
  p[0] = p[1] = p[2] = 0.0f, p[3] = 1.0f;
  for (uint32_t i = 0; i < PositionBytes(c) / 4; ++i) {
    uint32_t word;
    std::memcpy(&word, at + i * 4, 4);
    word = __builtin_bswap32(word);
    if (c.format == 57) {
      p[i] = std::bit_cast<float>(word);
    } else {
      p[i * 2] = HalfFloat(uint16_t(word));
      p[i * 2 + 1] = HalfFloat(uint16_t(word >> 16));
    }
  }
}

// What the boxes of a mesh are made of, a vertex at a time.
class Maker {
public:
  enum class Why : uint8_t { Taken, Order, Number, Weight, Position, One, Many, Count };
  explicit Maker(const position_program::Program &p) : p_(p) {}
  // The columns' components: the last one is the 1, or the attribute's own that has to be 1.
  bool Order() const { return p_.copies.on ? p_.copies.from[3] == 3 : p_.skin.influences && p_.skin.influences <= 4 && p_.skin.from[3] == 3; }
  // A copy's vertex: its position as the shader gets it, and the first of the copy's rows.
  Why AddCopy(const float (&position)[4], uint32_t row) {
    const float at[3] = {position[0], position[1], position[p_.third]};
    for (const float v : at)
      if (!(std::fabs(v) < 1e9f))
        return Why::Position;
    return Into(row, p_.copies.from, at);
  }
  // A vertex's position, numbers and weights as the shader gets them; 'inputs'(attribute): the four floats of it, null where it has none.
  template <class Inputs>
  Why Add(const float (&position)[4], Inputs &&inputs) {
    const float at[3] = {position[0], position[1], position[p_.third]};
    for (const float v : at)
      if (!(std::fabs(v) < 1e9f))
        return Why::Position;
    if (p_.uses_w && position[p_.one] != 1.0f)
      return Why::One;
    int32_t sum = 0;
    for (uint32_t i = 0; i < p_.skin.influences; ++i) {
      const auto &f = p_.skin.influence[i];
      const float *const numbers = inputs(f.number), *const weights = inputs(f.weight);
      if (!numbers || !weights)
        return Why::Order;
      const float weight = weights[f.weight_lane] * 255.0f, whole = std::nearbyint(weight);
      if (!(std::fabs(weight - whole) < 1e-3f) || whole < 0.0f)
        return Why::Weight;
      sum += int32_t(whole);
      if (whole == 0.0f && !f.always)
        continue;
      const float number = numbers[f.number_lane];
      if (!(number >= 0.0f && number < float(kMostBones)) || number != std::floor(number))
        return Why::Number;
      if (const Why why = Into(uint32_t(number), p_.skin.from, at); why != Why::Taken)
        return why;
    }
    return sum == 255 ? Why::Taken : Why::Weight;
  }
  // The boxes, the ones with the most vertices first: they answer soonest.
  void Finish(std::vector<BoneBox> &to) {
    to.clear();
    for (const Made &m : made_) {
      BoneBox b{};
      for (uint32_t k = 0; k < 3; ++k) {
        b.center[k] = (m.least[k] + m.most[k]) * 0.5f;
        b.extent[k] = std::max(m.most[k] - b.center[k], b.center[k] - m.least[k]) * 1.0001f;
      }
      b.row = m.number * (p_.copies.on ? 1 : kBoneRows);
      b.vertices = m.vertices;
      to.push_back(b);
      last_ = std::max(last_, b.row);
    }
    std::stable_sort(to.begin(), to.end(), [](const BoneBox &a, const BoneBox &b) { return a.vertices > b.vertices; });
  }
  // The bytes that are read, from where row 0 lies: up to the last row of the last box.
  uint32_t Reach() const { return (last_ + 3) * kRowBytes; }

private:
  struct Made {
    float least[3], most[3];
    uint32_t number, vertices;
  };
  Why Into(uint32_t number, const uint8_t (&from)[4], const float (&at)[3]) {
    uint16_t &slot = slot_[number];
    if (!slot) {
      if (made_.size() >= kMostBones)
        return Why::Many;
      made_.push_back({{INFINITY, INFINITY, INFINITY}, {-INFINITY, -INFINITY, -INFINITY}, number, 0});
      slot = uint16_t(made_.size());
    }
    Made &m = made_[slot - 1];
    ++m.vertices;
    for (uint32_t k = 0; k < 3; ++k) {
      const float v = from[k] < 3 ? at[from[k]] : 1.0f;
      m.least[k] = std::min(m.least[k], v);
      m.most[k] = std::max(m.most[k], v);
    }
    return Why::Taken;
  }
  const position_program::Program &p_;
  uint16_t slot_[kMostBones] = {};
  std::vector<Made> made_;
  uint32_t last_ = 0;
};

// A row as the game keeps it: four floats, most significant byte first.
[[gnu::always_inline]] inline V4 KeptRow(const uint8_t *at) {
#if defined(__aarch64__)
  return V4(vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(at))));
#else
  uint32_t w[4];
  std::memcpy(w, at, 16);
  for (uint32_t &v : w)
    v = __builtin_bswap32(v);
  V4 v;
  std::memcpy(&v, w, 16);
  return v;
#endif
}

// The sides that all 'count' boxes are past, of the ones in 'counts' (view_box.h's bits). x, y, w and z: the program's rows (Program::rows), what each
// is made of the x, y and z that the bones give and 1. 'rows': where row 0 lies, and 'reach' the bytes there that may be read (a box that says
// otherwise is one that another thread was just changing: past none). 'looked': how many boxes were asked.
[[gnu::always_inline]] inline uint32_t SidesPastBones(const BoneBox *boxes, uint32_t count, const uint8_t *rows, uint32_t reach_bytes, V4 x, V4 y, V4 w, V4 z,
                                                      bool has_z, float z_plus, uint32_t counts, uint32_t *looked = nullptr) {
  using namespace view_box::detail;
  using view_box::Margin;
  uint32_t sides = count ? counts & (has_z ? 127u : 31u) : 0;
  uint32_t i = 0;
  while (i < count && sides) {
    const BoneBox &b = boxes[i++];
    const size_t first = size_t(__atomic_load_n(&b.row, __ATOMIC_RELAXED)) * kRowBytes;
    if (first + 3 * kRowBytes > reach_bytes) [[unlikely]] {
      sides = 0;
      break;
    }
    if (i < count)
      __builtin_prefetch(rows + size_t(boxes[i].row) * kRowBytes);
    const uint8_t *const at = rows + first;
    const V4 r0 = KeptRow(at), r1 = KeptRow(at + kRowBytes), r2 = KeptRow(at + 2 * kRowBytes);
    const V4 a0 = Abs(r0), a1 = Abs(r1), a2 = Abs(r2);
    const auto through = [&](V4 r) __attribute__((always_inline)) { return r0 * r[0] + r1 * r[1] + r2 * r[2] + V4{0, 0, 0, r[3]}; };
    const auto sizes = [&](V4 r) __attribute__((always_inline)) { return a0 * r[0] + a1 * r[1] + a2 * r[2] + V4{0, 0, 0, r[3]}; };  // (of a row's sizes)
    const V4 center = {b.center[0], b.center[1], b.center[2], 1.0f}, extent = {b.extent[0], b.extent[1], b.extent[2], 0.0f};
    const V4 farthest = Abs(center) + extent;
    const V4 mx = through(x), my = through(y), mw = through(w);
    const auto most = [&](V4 plane) __attribute__((always_inline)) { return Sum(plane * center + Abs(plane) * extent); };
    const auto reach = [&](V4 of, float plus) __attribute__((always_inline)) {  // (as in SidesPastRows)
      const float slack = Margin(6) * (Sum(sizes(of) * farthest) + std::fabs(plus)) + 1e-30f;
      return std::fabs(slack) < INFINITY ? -slack : -INFINITY;
    };
    const float r = reach(Abs(x) + Abs(y) + Abs(w), 0.0f);
    uint32_t past = uint32_t(most(mw + mx) < r) | uint32_t(most(mw - mx) < r) << 1 | uint32_t(most(mw + my) < r) << 2 | uint32_t(most(mw - my) < r) << 3 |
                    uint32_t(most(mw) < r) << 4;
    if (sides & view_box::kNearFar) {
      const V4 mz = through(z);
      const float rz = reach(Abs(z) + Abs(w), z_plus);
      past |= uint32_t(most(mz) + z_plus < rz) << 5 | uint32_t(most(mw - mz) - z_plus < rz) << 6;
    }
    sides &= past;
  }
  if (looked)
    *looked = i;
  return sides;
}

}  // namespace renut::gpu::view_bones
