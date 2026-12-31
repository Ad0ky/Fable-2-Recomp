#pragma once

#include "renut_engine/gpu/render/position_program.h"

#include <cmath>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

// Port 2166 (2026-12-30): whether a box lies wholly outside one side of the view, by the vertex shader's own position program
// (position_program.h) and its constants of the moment. Every vertex of the mesh is in the box; the clip position is a linear map of the
// vertex, so where w - x, w + x, w - y, w + y or w is below 0 at every corner, it is below 0 at every vertex, at every point of every
// triangle, and none of them gives a pixel. The same of z and w - z where the pipeline clips at the near and far planes (the game's clipping
// on, D3D's depth of 0 to w). Leaving such a draw out is the same picture to the last bit.
//
// Roundings: beside each value goes the sum of the sizes of all products in it (with the box's farthest corner). In single precision an
// instruction of n terms is off by at most n + 1 roundings of that sum, the shader's and this one's together by less than Margin; a side
// counts only when the box is past it by more. A not-a-number or an infinity anywhere makes the comparison false, and the draw is drawn.
namespace renut::gpu::view_box {

typedef float V4 __attribute__((vector_size(16)));
typedef int32_t I4 __attribute__((vector_size(16)));

struct Box {
  float center[3], extent[3];  // holds every vertex, its own rounding too
};
inline float Margin(uint32_t instructions) { return float(instructions * 16 + 32) / 16777216.0f; }

namespace detail {
using position_program::Kind;
using position_program::Op;
using position_program::Program;
using position_program::Source;

inline V4 Abs(V4 v) { return V4(I4(v) & 0x7FFFFFFF); }
inline float Sum(V4 v) {
#if defined(__aarch64__)
  return vaddvq_f32(float32x4_t(v));
#else
  return v[0] + v[1] + v[2] + v[3];
#endif
}
struct Value {
  V4 lane[4];  // of px, py, pz and 1
  V4 size;     // each lane's sum of sizes
};
}  // namespace detail

// The sides the whole box is past: 1 x < -w, 2 x > w, 4 y < -w, 8 y > w, 16 w < 0, 32 z < 0, 64 z > w (kNearFar: only where the pipeline clips
// there); 0: it has to be drawn. 'constant'(r) gives the register's four floats, 'boolean'(b) the bool constant. 'how_far' (a diagnosis): the
// largest value of w + x, w - x, w + y, w - y, w, z and w - z over the box, below 0 where all of it is past.
constexpr uint32_t kNearFar = 32 | 64;
template <class Constant, class Boolean>
inline uint32_t SidesPast(const position_program::Program &p, const Box &box, Constant &&constant, Boolean &&boolean, float *how_far = nullptr,
                          detail::Value *exported = nullptr) {  // (port 2281: 'exported' gets the register the position is exported from)
  using namespace detail;
  Value regs[Program::kRegisters];
  regs[0].lane[0] = V4{1, 0, 0, 0};
  regs[0].lane[1] = V4{0, 1, 0, 0};
  regs[0].lane[2] = V4{0, 0, 1, 0};
  regs[0].lane[3] = V4{0, 0, 0, 1};
  regs[0].size = V4{std::fabs(box.center[0]) + box.extent[0], std::fabs(box.center[1]) + box.extent[1], std::fabs(box.center[2]) + box.extent[2], 1.0f};

  // An operand's lanes: what each is made of, and as a plain number (its part without a position), and its size.
  struct Read {
    V4 lane[4], plain, size;
  };
  const auto numbers = [&](const Source &s) {
    V4 v;
    if (s.place == 2)
      std::memcpy(&v, p.literals.data() + size_t(s.reg) * 4, 16);
    else
      v = constant(s.reg);
    return v;
  };
  const auto swizzled = [](V4 v, uint32_t swizzle) {
    return V4{v[swizzle & 3], v[(swizzle >> 2) & 3], v[(swizzle >> 4) & 3], v[(swizzle >> 6) & 3]};
  };
  const auto plain_of = [&](const Source &s, V4 &value, V4 &size) {
    if (s.place) {
      value = swizzled(numbers(s), s.swizzle);
      size = Abs(value);
    } else {
      const Value &r = regs[s.reg];
      value = swizzled(V4{r.lane[0][3], r.lane[1][3], r.lane[2][3], r.lane[3][3]}, s.swizzle);
      size = swizzled(r.size, s.swizzle);
    }
    if (s.sign & 2)
      value = Abs(value);
    if (s.sign & 1)
      value = -value;
  };
  const auto wide_of = [&](const Source &s, uint32_t lanes, V4 (&value)[4], V4 &size) {
    if (s.place || (s.sign & 2)) {  // (an absolute value has no position in it)
      V4 v;
      plain_of(s, v, size);
      for (uint32_t i = 0; i < 4; ++i)
        value[i] = V4{0, 0, 0, v[i]};
      return;
    }
    const Value &r = regs[s.reg];
    for (uint32_t i = 0; i < 4; ++i)
      if ((lanes >> i) & 1) {
        const V4 v = r.lane[(s.swizzle >> (i * 2)) & 3];
        value[i] = s.sign ? -v : v;
      }
    size = swizzled(r.size, s.swizzle);
  };

  for (const Op &o : p.ops) {
    if (o.condition && boolean(o.boolean) != (o.condition == 2))
      continue;
    Value out;
    V4 a[4], b, sb, c[4], sa, sc;
    switch (o.kind) {
    case Kind::Move:
      wide_of(o.a, o.lanes, out.lane, out.size);
      break;
    case Kind::Mul:
    case Kind::MulAdd:
      wide_of(o.a, o.lanes, a, sa);
      plain_of(o.b, b, sb);
      out.size = sa * sb;
      for (uint32_t i = 0; i < 4; ++i)
        if ((o.lanes >> i) & 1)
          out.lane[i] = a[i] * b[i];
      if (o.kind == Kind::MulAdd) {
        wide_of(o.c, o.lanes, c, sc);
        out.size += sc;
        for (uint32_t i = 0; i < 4; ++i)
          if ((o.lanes >> i) & 1)
            out.lane[i] += c[i];
      }
      break;
    case Kind::Add:
      wide_of(o.a, o.lanes, a, sa);
      wide_of(o.b, o.lanes, c, sc);
      out.size = sa + sc;
      for (uint32_t i = 0; i < 4; ++i)
        if ((o.lanes >> i) & 1)
          out.lane[i] = a[i] + c[i];
      break;
    case Kind::Dot: {
      const uint32_t terms = (1u << o.terms) - 1;
      wide_of(o.a, terms, a, sa);
      plain_of(o.b, b, sb);
      const V4 sizes = sa * sb;
      V4 sum = a[0] * b[0] + a[1] * b[1];
      float size = sizes[0] + sizes[1];
      for (uint32_t i = 2; i < o.terms; ++i) {
        sum += a[i] * b[i];
        size += sizes[i];
      }
      if (o.plus) {
        wide_of(o.c, 1, c, sc);
        sum += c[0];
        size += sc[0];
      }
      for (uint32_t i = 0; i < 4; ++i)
        out.lane[i] = sum;
      out.size = V4{size, size, size, size};
      break;
    }
    default: {  // of numbers alone
      V4 va, vb{}, vc{}, s2{}, s3{};
      const uint32_t operands = Operands(o);
      if (o.kind == Kind::One) {
        wide_of(o.a, o.lanes, a, sa);
        for (uint32_t i = 0; i < 4; ++i)
          if ((o.lanes >> i) & 1) {
            const float zero = 0.0f * (Sum(Abs(a[i])) + sa[i]);  // (not a number if 'a' may be none)
            out.lane[i] = V4{0, 0, 0, 1.0f + zero};
          }
        out.size = V4{1, 1, 1, 1};
        break;
      }
      plain_of(o.a, va, sa);
      if (operands > 1)
        plain_of(o.b, vb, s2);
      if (operands > 2)
        plain_of(o.c, vc, s3);
      out.size = V4{0, 0, 0, 0};
      for (uint32_t i = 0; i < 4; ++i) {
        if (!((o.lanes >> i) & 1))
          continue;
        const float x = va[i], y = vb[i], z = vc[i];
        // What x is off by, as a part of it, is what the result is off by; a comparison or a step close to its edge gives no number.
        const float part = x != 0.0f ? sa[i] / std::fabs(x) : INFINITY;
        const float edge = 1e-3f * (sa[i] + s2[i]);
        const auto chosen = [&](bool yes, bool sure) { return !sure ? NAN : yes ? 1.0f : 0.0f; };
        const bool exact = o.a.place && (operands < 2 || o.b.place);  // (constants as they are, no sums)
        float value = NAN, size = 0.0f;
        switch (o.kind) {
        case Kind::Max: value = x > y ? x : y; size = std::fmax(sa[i], s2[i]); break;
        case Kind::Min: value = x < y ? x : y; size = std::fmax(sa[i], s2[i]); break;
        case Kind::Rcp: value = 1.0f / x; size = std::fabs(value) * part; break;
        case Kind::Rsq: value = 1.0f / std::sqrt(x); size = value * part; break;
        case Kind::Sqrt: value = std::sqrt(x); size = value * part; break;
        case Kind::Seq: value = chosen(x == y, exact); size = 1.0f; break;
        case Kind::Sne: value = chosen(x != y, exact); size = 1.0f; break;
        case Kind::Sgt: value = chosen(x > y, exact || std::fabs(x - y) > edge); size = 1.0f; break;
        case Kind::Sge: value = chosen(x >= y, exact || std::fabs(x - y) > edge); size = 1.0f; break;
        case Kind::CndEq: value = o.a.place ? (x == 0.0f ? y : z) : NAN; size = std::fmax(s2[i], s3[i]); break;
        case Kind::CndGe: value = o.a.place || std::fabs(x) > 1e-3f * sa[i] ? (x >= 0.0f ? y : z) : NAN; size = std::fmax(s2[i], s3[i]); break;
        case Kind::CndGt: value = o.a.place || std::fabs(x) > 1e-3f * sa[i] ? (x > 0.0f ? y : z) : NAN; size = std::fmax(s2[i], s3[i]); break;
        default: break;  // (Frc, Floor, Trunc: no number, so the draw is drawn)
        }
        if (o.kind == Kind::Floor && o.a.place)
          value = std::floor(x), size = std::fabs(value);
        else if (o.kind == Kind::Trunc && o.a.place)
          value = std::trunc(x), size = std::fabs(value);
        else if (o.kind == Kind::Frc && o.a.place)
          value = x - std::floor(x), size = 1.0f + std::fabs(x);
        out.lane[i] = V4{0, 0, 0, value};
        out.size[i] = size;
      }
      break;
    }
    }
    Value &to = regs[o.dst];
    if (o.lanes == 15) {
      to = out;
    } else {
      for (uint32_t i = 0; i < 4; ++i)
        if ((o.lanes >> i) & 1) {
          to.lane[i] = out.lane[i];
          to.size[i] = out.size[i];
        }
    }
  }

  const Value &position = regs[p.x >> 2];
  if (exported)
    *exported = position;
  const V4 x = position.lane[p.x & 3], y = position.lane[p.y & 3], w = position.lane[p.w & 3];
  const V4 center = {box.center[0], box.center[1], box.center[2], 1.0f}, extent = {box.extent[0], box.extent[1], box.extent[2], 0.0f};
  const auto most = [&](V4 plane) { return Sum(plane * center + Abs(plane) * extent); };  // its largest value over the box
  const float slack = Margin(uint32_t(p.ops.size())) * (position.size[p.x & 3] + position.size[p.y & 3] + position.size[p.w & 3]) + 1e-30f;
  const float reach = std::fabs(slack) < INFINITY ? -slack : -INFINITY;
  uint32_t sides = uint32_t(most(w + x) < reach) | uint32_t(most(w - x) < reach) << 1 | uint32_t(most(w + y) < reach) << 2 |
                   uint32_t(most(w - y) < reach) << 3 | uint32_t(most(w) < reach) << 4;
  const V4 z = position.lane[p.z & 3];
  if (p.has_z) {  // (with a margin of its own: a z that is no number leaves the other sides as they are)
    const float slack_z = Margin(uint32_t(p.ops.size())) * (position.size[p.z & 3] + position.size[p.w & 3]) + 1e-30f;
    const float reach_z = std::fabs(slack_z) < INFINITY ? -slack_z : -INFINITY;
    sides |= uint32_t(most(z) < reach_z) << 5 | uint32_t(most(w - z) < reach_z) << 6;
  }
  if (how_far) {
    const V4 planes[7] = {w + x, w - x, w + y, w - y, w, p.has_z ? z : V4{}, p.has_z ? w - z : V4{}};
    for (uint32_t i = 0; i < 7; ++i)
      how_far[i] = most(planes[i]);
  }
  return sides;
}

// banjo-nx (2026-12-30): the same for a program that is rows (Program::rows), without going through its instructions. Row: such a constant's
// factors of px, py, pz and 1, from the register as the game keeps it.
[[gnu::always_inline]] inline V4 Row(const uint8_t *constant, const uint8_t (&bytes)[16]) {
#if defined(__aarch64__)
  return V4(vreinterpretq_f32_u8(vqtbl1q_u8(vld1q_u8(constant), vld1q_u8(bytes))));
#else
  uint8_t to[16];
  for (uint32_t i = 0; i < 16; ++i)
    to[i] = constant[bytes[i]];
  V4 v;
  std::memcpy(&v, to, 16);
  return v;
#endif
}
// The margin. The shader's own dot is off by 5 roundings of the sum of the sizes at the most (4 products, 3 sums, z's number), this one's by 7:
// 12 would do. SidesPast takes 80 to 112, by the 3 to 5 instructions such a program has. 128 is more than each of them by more than the two
// ways' own roundings differ, so a box that is past a side here is past it there too; the other way round it happens, some two in 100,000 draws of a
// game, and costs that draw. (tools/tests/position_program_test.cpp puts boxes there: the shader's arithmetic was off by 1 rounding.)
[[gnu::always_inline]] inline uint32_t SidesPastRows(const Box &box, V4 x, V4 y, V4 w, V4 z, bool has_z, float z_plus) {
  using namespace detail;
  const V4 center = {box.center[0], box.center[1], box.center[2], 1.0f}, extent = {box.extent[0], box.extent[1], box.extent[2], 0.0f};
  const V4 farthest = Abs(center) + extent;
  const auto most = [&](V4 plane) { return Sum(plane * center + Abs(plane) * extent); };
  const auto reach = [&](V4 sizes, float plus) {  // (as in SidesPast: past by more than the roundings; a z that is no number is z's alone)
    const float slack = Margin(6) * (Sum(sizes * farthest) + std::fabs(plus)) + 1e-30f;
    return std::fabs(slack) < INFINITY ? -slack : -INFINITY;
  };
  const float r = reach(Abs(x) + Abs(y) + Abs(w), 0.0f);
  uint32_t sides = uint32_t(most(w + x) < r) | uint32_t(most(w - x) < r) << 1 | uint32_t(most(w + y) < r) << 2 | uint32_t(most(w - y) < r) << 3 |
                   uint32_t(most(w) < r) << 4;
  if (has_z) {
    const float rz = reach(Abs(z) + Abs(w), z_plus);
    sides |= uint32_t(most(z) + z_plus < rz) << 5 | uint32_t(most(w - z) - z_plus < rz) << 6;
  }
  return sides;
}

}  // namespace renut::gpu::view_box
