#pragma once
/**
 * @file    renut_engine/gpu/render/patch_cull.h
 * @brief   Which patches of the game's tessellated water lie outside the view (banjo_gpu2_water_patches, A/B 4332): the rules alone.
 *
 * banjo-nx (2026-12-30). The water of a level is one draw of all its patches (851 in Showdown Town, at 16 segments a side 217,856 triangles),
 * whatever the camera sees of it: 9,305 of those triangles were left after clipping in the frame of 2026-12-30's census, and the vertex
 * shader's 0.78 ms was the whole price, no pixel of it was seen. Here a patch whose every vertex is past the same side of the view is not
 * given to the GPU. The others are drawn in the same order, at the same level, with the same control points, so what reaches a pixel is the
 * same to the last bit.
 *
 * Why every vertex is past that side. Vertex shader F09B139EE9188255 (its own arithmetic, r = c<n> the constants of the moment):
 *   P    = its place in the patch: the three control points weighed by three numbers that are not negative and add up to 1
 *   P.y += ((b - a) * (flow.w * flow.z) + a) * (1 - shore.z) + c230.x,   a = height.x * c253.z,   b = curve.y * c253.x
 *   clip = (P . c0, P . c1, P . c2, P . c3)
 * - P before the waves is in the control points' box (weights as said).
 * - What is added to P.y is, of each of the five fetched numbers alone, a straight line (it is multilinear in them). Its extremes over all values
 *   they can take are therefore at the ends of their ranges: 32 places, all tried (Lift). The ranges come from the textures' formats and the
 *   fetch's own scale (Fetched), never from what the waves looked like.
 * - The clip position is a linear map of P, so the largest value of w + x (w - x, w + y, w - y, w) over the box is at a corner of it, and one
 *   that is below 0 there is below 0 at every vertex of the patch, at every point of its triangles: none is left after clipping.
 * Roundings: all to the side of keeping the patch. The shader's P is off by some 7 roundings of the largest control point (a weight, which is
 * a division by the level, 3; its product 1; the sums 2; that the weights so rounded do not add up to 1 is in the first): the boxes are wider by
 * 16 of the largest. The lift is off by some 10 of its sizes: wider by 256. The products and sums of the test itself, the shader's and this
 * one's together, by at most 20 of the sum of the sizes: a patch has to be past by 128 (view_box.h's Margin for its rows). A not-a-number or an
 * infinity in any of it makes the comparison false, and the patch is drawn.
 * Near and far are not asked: what is behind the camera is past 'w', and hardly any water is beyond the far plane.
 */
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace renut::gpu::patch_cull {

typedef float V4 __attribute__((vector_size(16)));
typedef int32_t I4 __attribute__((vector_size(16)));

inline constexpr uint64_t kWaterShader = 0xF09B139EE9188255ull;  // (its microcode's hash: another arithmetic is another hash)
// Its registers: the matrix's rows of x, y and w, the level, the waves' heights. (c2 makes z, which is not asked.)
inline constexpr uint32_t kRegisters[] = {0, 1, 3, 230, 253};
// Its fetches: the waves' height (a volume), the flow, the shore, the curve; which of their numbers it takes.
enum Fetch : uint32_t { kHeight, kFlow, kShore, kCurve, kFetches };
inline constexpr uint32_t kFetchSlot[kFetches] = {0, 4, 5, 9};

struct Range {
  float lo = 0.0f, hi = 0.0f;
};
// What a fetch can give: of a format whose texels are 0 to 1 ('signs' false) or -1 to 1, filtered (a mean of texels), taken as it is, through
// the gamma curve or as 2x - 1 ('signs' true then), times 2^exponent and by a factor of at most 1. A 256th more to each side. (An exponent below
// 0 is not made use of: the shader has a way that leaves it out.)
inline Range Fetched(bool signs, int exponent) {
  const float most = std::ldexp(1.0f, exponent > 0 ? exponent : 0), more = most / 256.0f;
  return {signs ? -most - more : -more, most + more};
}

struct Waves {
  Range height, flow_z, flow_w, shore, curve;
  float height_scale = 0.0f, curve_scale = 0.0f, level = 0.0f;  // c253.z, c253.x, c230.x
};
// What the shader adds to a vertex's y: never outside this. A number that is none makes one of the two none.
inline Range Lift(const Waves &w) {
  double lo = INFINITY, hi = -INFINITY, size = 0.0;
  bool number = std::isfinite(w.level);
  for (uint32_t at = 0; at < 32; ++at) {
    const double a = double(at & 1 ? w.height.hi : w.height.lo) * w.height_scale, b = double(at & 2 ? w.curve.hi : w.curve.lo) * w.curve_scale;
    const double f = double(at & 4 ? w.flow_z.hi : w.flow_z.lo) * double(at & 8 ? w.flow_w.hi : w.flow_w.lo);
    const double m = 1.0 - double(at & 16 ? w.shore.hi : w.shore.lo);
    const double y = ((b - a) * f + a) * m;
    number = number && std::isfinite(y);
    lo = y < lo ? y : lo;
    hi = y > hi ? y : hi;
    const double s = ((std::fabs(a) + std::fabs(b)) * std::fabs(f) + std::fabs(a)) * (1.0 + std::fabs(m));
    size = s > size ? s : size;
  }
  const double more = (size + std::fabs(double(w.level))) / 65536.0;
  return number ? Range{float(lo + w.level - more), float(hi + w.level + more)} : Range{-INFINITY, INFINITY};
}

// The boxes of a mesh's patches, four at a time: six rows of four floats (the least x, the largest x, then y, then z), and of every eight
// patches one more.
constexpr uint32_t kGroup = 8;
struct Boxes {
  uint32_t patches = 0;
  float farthest[3] = {};  // the largest |x|, |y|, |z| of any box
  std::vector<V4> patch, group;
};
inline float BigEndianFloat(const uint8_t *p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  v = __builtin_bswap32(v);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
// From the control points as the game has them: 'count' patches, 'stride' bytes apart, three floats at each of the three offsets.
inline void MakeBoxes(Boxes &b, const uint8_t *data, uint32_t count, uint32_t stride, const uint32_t (&offsets)[3]) {
  const auto room = [](uint32_t n) { return size_t((n + 3) / 4) * 6; };
  const uint32_t groups = (count + kGroup - 1) / kGroup;
  b.patches = count;
  b.patch.assign(room(count), V4{});
  b.group.assign(room(groups), V4{});
  for (uint32_t axis = 0; axis < 3; ++axis) {
    float farthest = 0.0f;
    for (uint32_t g = 0; g < groups; ++g) {
      float least = INFINITY, largest = -INFINITY;
      const uint32_t end = count - g * kGroup < kGroup ? count : (g + 1) * kGroup;
      for (uint32_t i = g * kGroup; i < end; ++i) {
        float lo = INFINITY, hi = -INFINITY;
        bool number = true;
        for (const uint32_t offset : offsets) {
          const float v = BigEndianFloat(data + size_t(i) * stride + offset + axis * 4);
          number = number && std::fabs(v) < 1e18f;
          lo = v < lo ? v : lo;
          hi = v > hi ? v : hi;
        }
        const float size = std::fmax(std::fabs(lo), std::fabs(hi)), more = size * 0x1p-20f;
        lo = number ? lo - more : -INFINITY;  // (one that is no number: a box without an end, never outside)
        hi = number ? hi + more : INFINITY;
        farthest = number && size > farthest ? size : farthest;
        b.patch[size_t(i / 4) * 6 + axis * 2][i & 3] = lo;
        b.patch[size_t(i / 4) * 6 + axis * 2 + 1][i & 3] = hi;
        least = lo < least ? lo : least;
        largest = hi > largest ? hi : largest;
      }
      b.group[size_t(g / 4) * 6 + axis * 2][g & 3] = least;
      b.group[size_t(g / 4) * 6 + axis * 2 + 1][g & 3] = largest;
    }
    b.farthest[axis] = farthest;
  }
}

// The five sides, w + x, w - x, w + y, w - y and w, with the lift in them. The largest value of one over a box is at the corner its signs
// name; the box is past the side when that is below the limit.
struct View {
  float n[5][4], limit[5];
  uint8_t corner[5][3];  // which row of the box: 0 to 5
};
inline View ViewOf(const float (&x)[4], const float (&y)[4], const float (&w)[4], Range lift, const Boxes &b) {
  View v;
  const float farthest[4] = {b.farthest[0], b.farthest[1] + std::fmax(std::fabs(lift.lo), std::fabs(lift.hi)), b.farthest[2], 1.0f};
  float all = 0.0f;
  for (uint32_t s = 0; s < 5; ++s) {
    const float *const other = s < 2 ? x : y;
    const float sign = s == 4 ? 0.0f : s & 1 ? -1.0f : 1.0f;
    float sizes = 0.0f;
    for (uint32_t i = 0; i < 4; ++i) {
      v.n[s][i] = w[i] + sign * other[i];
      sizes += (std::fabs(w[i]) + (s == 4 ? 0.0f : std::fabs(other[i]))) * farthest[i];
    }
    for (uint32_t i = 0; i < 3; ++i)
      v.corner[s][i] = uint8_t(i * 2 + (v.n[s][i] > 0.0f));
    v.n[s][3] += v.n[s][1] * (v.n[s][1] > 0.0f ? lift.hi : lift.lo);
    v.limit[s] = -(sizes * (128.0f / 16777216.0f) + 1e-30f);
    all += sizes;
  }
  if (!(all < INFINITY))  // a number that is none in any row: nothing is past anything
    for (float &limit : v.limit)
      limit = -INFINITY;
  return v;
}
// Of four boxes, all ones in the lanes of those past a side.
[[gnu::always_inline]] inline I4 Past(const View &v, const V4 *b) {
  I4 past{};
  for (uint32_t s = 0; s < 5; ++s) {
    const float *const n = v.n[s];
    const uint8_t *const c = v.corner[s];
    past |= n[0] * b[c[0]] + n[1] * b[c[1]] + n[2] * b[c[2]] + n[3] < v.limit[s];
  }
  return past;
}
// The patches to draw, in their order, into 'kept' (room for all of them); the number of them.
inline uint32_t Keep(const View &v, const Boxes &b, uint16_t *kept) {
  uint32_t n = 0;
  const uint32_t groups = (b.patches + kGroup - 1) / kGroup;
  for (uint32_t g = 0; g < groups; g += 4) {
    const I4 out = Past(v, &b.group[size_t(g / 4) * 6]);
    for (uint32_t k = 0; k < 4 && g + k < groups; ++k) {
      if (out[k])
        continue;
      const uint32_t first = (g + k) * kGroup;
      for (uint32_t at = first; at < first + kGroup && at < b.patches; at += 4) {
        const I4 gone = Past(v, &b.patch[size_t(at / 4) * 6]);
        for (uint32_t i = 0; i < 4 && at + i < b.patches; ++i) {
          kept[n] = uint16_t(at + i);
          n += !gone[i];
        }
      }
    }
  }
  return n;
}

}  // namespace renut::gpu::patch_cull
