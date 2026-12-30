// sub_8225D1D0 - a character's matrices as the vertex shader wants its bones: a turn (a unit quaternion) and a move, 28 bytes.
//
//   r3 = the bones (x, y, z, w, then the matrix's last row: seven floats each), r4 = the matrices (64 bytes, rows xyzw), r5 = how many.
//
// Of each matrix M, its largest among the trace and the three on the diagonal says which of x, y, z, w is found by a root and which three by a
// quotient (sub_8223BDE0, called for each):
//     s = sqrt(2 * largest - trace + 1) / 2, i = 0.25 / s      (for the trace itself: trace + 1)
//     trace: w = s, (x, y, z) = (M12 - M21, M20 - M02, M01 - M10) * i            M00: x = s, y = (M01 + M10) * i, z = (M02 + M20) * i, w = (M12 - M21) * i
//     M11: y = s, x = (M01 + M10) * i, z = (M12 + M21) * i, w = (M20 - M02) * i  M22: z = s, x = (M02 + M20) * i, y = (M12 + M21) * i, w = (M01 - M10) * i
// and the four are divided by their length: * (1 / sqrt(((z * z + w * w) + y * y) + x * x)). A matrix whose first number is not finite: no turn.
//
// Here:
//   - four matrices at a time, a register for each number of four bones: one root and one quotient for the four, and no branch: the four cases
//     differ only in which sums they take, and 2 * trace - trace is the trace.
//   - the length is 1 but for rounding, as the matrices only turn. Within kNear floats of 1 its root and the quotient of that are known
//     without either: d floats above 1 the factor is d / 2 floats (rounded down) of the same size below, and d floats below, d / 4 (rounded up)
//     above; a float below 1 is half the size of one above. (All of them checked: tools/tests/bone_turns_test.cpp.) That one test is also the
//     one for odd numbers: whatever is infinite, not a number or without a root on the way has no length near 1, and goes to Far.
//   - a count that is no multiple of four ends with the last four again, or takes the last one several times.
//   - nothing goes through a stack frame, and the store cards are marked once.
//
// Refused: bones that lie over their matrices, a length of 0 or beyond the floats, a move that is not a number (the game makes a signalling one
// quiet). What is written by then the machine copy writes again.
//
// Cortex-A57 (llvm-mca on the instructions executed for 182, 1, 182, 3, 182, 5, 182 and 7 matrices of sub_82155A10's recordings), the
// recompiled function with the one it calls against this: 11,620 cycles a call against 3,721 (32 %). There is no recording of sub_8225D1D0 itself:
// it was compared on calls made of those matrices and of made-up ones.
#pragma once

#include "cpu/hot/natives/tt_simd.h"

namespace tt::native {

namespace bones_8225D1D0 {

constexpr uint32_t kMatrix = 64, kMove = 48, kBone = 28;
constexpr int kOne = 0x3F800000, kNear = 2048;

TT_INLINE i4 raw(f4 v) { return simde_mm_castps_si128(v); }
TT_INLINE f4 floats(i4 v) { return simde_mm_castsi128_ps(v); }
TT_INLINE i4 same(int v) { return simde_mm_set1_epi32(v); }

// a * b + c with one rounding, as fmadds. (madd is vmaddfp, which has two on the PC.)
TT_INLINE f4 fused(f4 a, f4 b, f4 c) {
#if defined(__aarch64__)
  return simde__m128_from_neon_f32(vfmaq_f32(simde__m128_to_neon_f32(c), simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b)));
#else
  alignas(16) float x[4], y[4], z[4];
  simde_mm_store_ps(x, a), simde_mm_store_ps(y, b), simde_mm_store_ps(z, c);
  for (int k = 0; k < 4; ++k) z[k] = float(std::fma(double(x[k]), double(y[k]), double(z[k])));
  return simde_mm_load_ps(z);
#endif
}

// Rows of four matrices to one register for each of their first three numbers.
TT_INLINE void Columns(f4 a, f4 b, f4 c, f4 d, f4& x, f4& y, f4& z) {
  transpose(a, b, c, d);
  x = swap(a), y = swap(b), z = swap(c);
}

// The factor where a length is not close to 1, or a matrix whose first number (`first`) is not finite. False: neither.
[[gnu::noinline, gnu::cold]] inline bool Far(f4 first, f4 length, f4& x, f4& y, f4& z, f4& w, f4& factor) {
  const f4 none = floats(simde_mm_cmpeq_epi32(simde_mm_and_si128(raw(first), same(0x7F800000)), same(0x7F800000)));
  const f4 fine = band(gt(length, zero()), gt(floats(same(0x7F800000)), length));
  if (!all(bor(none, fine))) return false;
  const f4 one = splat(1.0f);
  factor = sel(none, one, simde_mm_div_ps(one, simde_mm_sqrt_ps(sel(none, one, length))));
  x = bandn(x, none), y = bandn(y, none), z = bandn(z, none), w = sel(none, one, w);
  return true;
}

}  // namespace bones_8225D1D0

inline bool n_8225D1D0(PPCContext& ctx, uint8_t* base) {
  using namespace bones_8225D1D0;
  const int32_t count = ctx.r5.s32;
  if (count <= 0) return true;
  ctx.fpscr.disableFlushMode();
  const uint32_t to_ea = ctx.r3.u32, from_ea = ctx.r4.u32;
  if (to_ea < uint64_t(from_ea) + uint64_t(count) * kMatrix && from_ea < uint64_t(to_ea) + uint64_t(count) * kBone) [[unlikely]] return false;
  const float quarter_value = ldf(at(base, 0x825D80F8u));  // (the one number of these that is not a constant of the program)
  const f4 quarter = splat(quarter_value), half = splat(0.5f), one = splat(1.0f), two = splat(2.0f);
  uint8_t* const to = at(base, to_ea);
  const uint8_t* const from = at(base, from_ea);
  const uint32_t last = uint32_t(count) - 1;
  const auto lane_of = [&](uint32_t k) { return k < last ? k : last; };
  const uint32_t one_on = lane_of(1), two_on = lane_of(2), three_on = lane_of(3);
  const size_t m1 = one_on * kMatrix, m2 = two_on * kMatrix, m3 = three_on * kMatrix;
  const size_t b1 = one_on * kBone, b2 = two_on * kBone, b3 = three_on * kBone;
  i4 moves = simde_mm_setzero_si128();  // the largest of the moves' words, without signs
  for (uint32_t k = 0;;) {
    const uint8_t* const m = from + size_t(k) * kMatrix;
    uint8_t* const b = to + size_t(k) * kBone;
    f4 m00, m01, m02, m10, m11, m12, m20, m21, m22;
    Columns(ldraw(m), ldraw(m + m1), ldraw(m + m2), ldraw(m + m3), m00, m01, m02);
    Columns(ldraw(m + 16), ldraw(m + m1 + 16), ldraw(m + m2 + 16), ldraw(m + m3 + 16), m10, m11, m12);
    Columns(ldraw(m + 32), ldraw(m + m1 + 32), ldraw(m + m2 + 32), ldraw(m + m3 + 32), m20, m21, m22);
    const f4 trace = add(add(m00, m11), m22);
    f4 largest = trace;
    const f4 over0 = gt(m00, largest);
    largest = sel(over0, m00, largest);
    const f4 over1 = gt(m11, largest);
    largest = sel(over1, m11, largest);
    const f4 over2 = gt(m22, largest);
    largest = sel(over2, m22, largest);
    const f4 s = mul(simde_mm_sqrt_ps(add(fused(largest, two, bxor(trace, floats(same(int(0x80000000))))), one)), half);
    const f4 i = simde_mm_div_ps(quarter, s);
    const f4 dx = sub(m12, m21), dy = sub(m20, m02), dz = sub(m01, m10);
    const f4 yz = add(m12, m21), xz = add(m20, m02), xy = add(m01, m10);
    // (over2 is right wherever it is set, over1 where over2 is not, over0 where neither is. Where one takes s, any number stands before it.)
    const f4 over12 = bor(over1, over2);
    f4 x = mul(sel(over2, xz, sel(over1, xy, dx)), i);
    f4 y = mul(sel(over2, yz, sel(over0, xy, dy)), i);
    f4 z = mul(sel(over1, yz, sel(over0, xz, dz)), i);
    f4 w = mul(sel(over2, dz, sel(over1, dy, dx)), i);
    x = sel(bandn(over0, over12), s, x);
    y = sel(bandn(over1, over2), s, y);
    z = sel(over2, s, z);
    w = sel(bor(over0, over12), w, s);
    const f4 length = fused(x, x, fused(y, y, fused(w, w, mul(z, z))));
    const i4 off = simde_mm_sub_epi32(raw(length), same(kOne));
    const i4 below = simde_mm_srai_epi32(simde_mm_sub_epi32(same(3), off), 2);
    const i4 above = simde_mm_sub_epi32(simde_mm_and_si128(off, same(1)), off);
    f4 factor = floats(simde_mm_add_epi32(same(kOne), raw(sel(floats(simde_mm_srai_epi32(off, 31)), floats(below), floats(above)))));
    if (any(floats(simde_mm_cmpgt_epi32(simde_mm_abs_epi32(off), same(kNear))))) [[unlikely]]
      if (!Far(m00, length, x, y, z, w, factor)) return false;
    x = mul(factor, x), y = mul(factor, y), z = mul(factor, z), w = mul(factor, w);
    x = swap(x), y = swap(y), z = swap(z), w = swap(w);
    transpose(x, y, z, w);
    const auto put = [&](size_t bone, size_t matrix, f4 turn) __attribute__((always_inline)) {
      const f4 move = ldraw(m + matrix + kMove);
      straw(b + bone, turn);
      const uint64_t xy_ = uint64_t(simde_mm_cvtsi128_si64(raw(move)));
      const uint32_t z_ = uint32_t(simde_mm_extract_epi32(raw(move), 2));
      std::memcpy(b + bone + 16, &xy_, 8), std::memcpy(b + bone + 24, &z_, 4);
      moves = simde_mm_max_epi32(moves, simde_mm_and_si128(raw(swap(move)), simde_mm_setr_epi32(0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0)));
    };
    put(0, 0, x), put(b1, m1, y), put(b2, m2, z), put(b3, m3, w);
    k += 4;
    if (k > last) break;
    if (k + 3 > last) k = last - 3;
  }
  if (any(floats(simde_mm_cmpgt_epi32(moves, same(0x7F800000))))) [[unlikely]] return false;
  card(base, to_ea, uint32_t(count) * kBone);
  return true;
}

}  // namespace tt::native
