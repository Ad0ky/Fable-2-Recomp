// From banjo-nx's app/src/cpu/hot/nb_natives_model.h (30 December 2026). Reference code, not built: see natives/README.md.
// banjo-nx (2026-12-29): hand-written natives for the game's own hot functions on the main thread, the part that updates a placed model
// each frame (pose, moving texture coordinates, node transforms). Written from what each function computes, not from its instructions: the
// comment in front of each says what it does, what is done differently, and the cycles of both by llvm-mca (Cortex-A57, first cache).
// Their addresses are in own_natives.h, their keys renut_hand_natives (all) and renut_hand_off (a list), their lines in hand.txt.
// tools/tests/nb_natives_model_test.py runs each against the recompiled original on made-up calls, bit for bit.
//
// f4 holds four floats in the guest's order (lane k = the guest's word k). Only which of two NaNs is left may differ from the original.
// The words an original leaves in its own dead stack frame are not written.
#pragma once

#include <bit>
#include <initializer_list>

extern "C" void sub_822216C8(PPCContext& __restrict, uint8_t*);
extern "C" void sub_8221AC00(PPCContext& __restrict, uint8_t*);
extern "C" void sub_8221AD00(PPCContext& __restrict, uint8_t*);
extern "C" void sub_8221AF80(PPCContext& __restrict, uint8_t*);

namespace banjo::hand {

// The place of a native in own_natives.h's list, whatever order a merge gave it.
consteval uint32_t OwnId(uint32_t address) {
  for (uint32_t k = 0; k < kOwnAddresses.size(); ++k)
    if (kOwnAddresses[k] == address) return kBaseNatives + k;
  throw "not in own_natives.h";
}

namespace nb {

using f4 = simde__m128;

// A native's in-run A/B: its off half runs the machine copy.
[[gnu::always_inline]] inline bool Off([[maybe_unused]] int target) {
#if defined(SSASR_NO_AB)
  return false;
#else
  return ::banjo::renut_gpu::g_ab_off_plain == target;
#endif
}

// renut_hand_verify, a test (banjo_hot_guest.cpp): each call is made a second time by the original on the same memory, and the places the native
// writes are compared. The original's results stay. Not for a call that calls something else.
struct Place {
  uint32_t at, bytes;
};
enum VerifyState : uint8_t { kVerifyEach, kVerifyNative, kVerifyOriginal };
extern bool g_verify;
extern constinit thread_local VerifyState t_verify;
bool VerifyCall(PPCContext& ctx, uint8_t* base, uint32_t address, void (*original)(PPCContext& __restrict, uint8_t*), bool (*native)(PPCContext&, uint8_t*),
                std::initializer_list<Place> places, bool r3);

[[gnu::always_inline]] inline uint32_t L32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}
[[gnu::always_inline]] inline uint32_t L16(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return __builtin_bswap16(v);
}
[[gnu::always_inline]] inline void S32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

// [a, a + n) and [b, b + m) have a byte in common (guest addresses, neither wraps; n, m >= 1, together under 4 GB).
[[gnu::always_inline]] inline bool Meet(uint32_t a, uint32_t n, uint32_t b, uint32_t m) { return a - b + (n - 1) < n + m - 1; }

#if defined(__aarch64__)
[[gnu::always_inline]] inline f4 Of(float32x4_t v) { return simde__m128_from_neon_f32(v); }
[[gnu::always_inline]] inline float32x4_t To(f4 v) { return simde__m128_to_neon_f32(v); }
[[gnu::always_inline]] inline f4 Swapped(f4 v) { return Of(vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_f32(To(v))))); }
[[gnu::always_inline]] inline f4 Ld(const uint8_t* p) { return Of(vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p)))); }
[[gnu::always_inline]] inline void St(uint8_t* p, f4 v) { vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(To(v)))); }
// a * v.K, and a * v.K + c with one rounding
template <int K>
[[gnu::always_inline]] inline f4 MulK(f4 a, f4 v) { return Of(vmulq_laneq_f32(To(a), To(v), K)); }
template <int K>
[[gnu::always_inline]] inline f4 MaddK(f4 a, f4 v, f4 c) { return Of(vfmaq_laneq_f32(To(c), To(a), To(v), K)); }
template <int K>
[[gnu::always_inline]] inline f4 Lane(f4 v) { return Of(vdupq_laneq_f32(To(v), K)); }
[[gnu::always_inline]] inline bool Any(f4 mask) { return vmaxvq_u32(vreinterpretq_u32_f32(To(mask))) != 0; }
// Two floats, in the guest's order as f4.
using f2 = float32x2_t;
[[gnu::always_inline]] inline f2 Ld2(const uint8_t* p) { return vreinterpret_f32_u8(vrev32_u8(vld1_u8(p))); }
[[gnu::always_inline]] inline void St2(uint8_t* p, f2 v) { vst1_u8(p, vrev32_u8(vreinterpret_u8_f32(v))); }
[[gnu::always_inline]] inline f2 Madd2(f2 a, float b, f2 c) { return vfma_n_f32(c, a, b); }  // a * b + c, one rounding (fmadds)
[[gnu::always_inline]] inline f2 Set2(float a, float b) { return vset_lane_f32(b, vdup_n_f32(a), 1); }
[[gnu::always_inline]] inline uint64_t Bits2(f2 v) { return vget_lane_u64(vreinterpret_u64_f32(v), 0); }
[[gnu::always_inline]] inline f2 OfBits2(uint64_t v) { return vreinterpret_f32_u64(vdup_n_u64(v)); }
// above hi: less hi; else below lo: plus hi; else as it is
[[gnu::always_inline]] inline f2 Wrap2(f2 v, float hi, float lo) {
  const uint32x2_t over = vcgt_f32(v, vdup_n_f32(hi)), under = vclt_f32(v, vdup_n_f32(lo));
  const f2 turned = vsub_f32(v, vbsl_f32(over, vdup_n_f32(hi), vdup_n_f32(-hi)));
  return vbsl_f32(vorr_u32(over, under), turned, v);
}
[[gnu::always_inline]] inline f4 Four2(f2 a, f2 b) { return Of(vcombine_f32(a, b)); }
// a0 a1 b2 b3, a2 a3 b2 b3, a0 a1 b0 b1, and a with v.K for its last
[[gnu::always_inline]] inline f4 LowHigh(f4 a, f4 b) { return Of(vreinterpretq_f32_f64(vcopyq_laneq_f64(vreinterpretq_f64_f32(To(b)), 0, vreinterpretq_f64_f32(To(a)), 0))); }
[[gnu::always_inline]] inline f4 HighHigh(f4 a, f4 b) { return Of(vreinterpretq_f32_f64(vtrn2q_f64(vreinterpretq_f64_f32(To(a)), vreinterpretq_f64_f32(To(b))))); }
[[gnu::always_inline]] inline f4 LowLow(f4 a, f4 b) { return Of(vreinterpretq_f32_f64(vtrn1q_f64(vreinterpretq_f64_f32(To(a)), vreinterpretq_f64_f32(To(b))))); }
template <int K>
[[gnu::always_inline]] inline f4 PutLast(f4 a, f4 v) { return Of(vcopyq_laneq_f32(To(a), 3, To(v), K)); }
[[gnu::always_inline]] inline void Ahead(const uint8_t* p) { __builtin_prefetch(p, 0, 3); }
#else
[[gnu::always_inline]] inline f4 Swapped(f4 v) {
  return simde_mm_castsi128_ps(simde_mm_shuffle_epi8(simde_mm_castps_si128(v), simde_mm_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3)));
}
[[gnu::always_inline]] inline f4 Ld(const uint8_t* p) { return Swapped(simde_mm_loadu_ps(reinterpret_cast<const float*>(p))); }
[[gnu::always_inline]] inline void St(uint8_t* p, f4 v) { simde_mm_storeu_ps(reinterpret_cast<float*>(p), Swapped(v)); }
template <int K>
[[gnu::always_inline]] inline f4 Lane(f4 v) { return simde_mm_shuffle_ps(v, v, K * 0x55); }
template <int K>
[[gnu::always_inline]] inline f4 MulK(f4 a, f4 v) { return simde_mm_mul_ps(a, Lane<K>(v)); }
template <int K>
[[gnu::always_inline]] inline f4 MaddK(f4 a, f4 v, f4 c) { return REX_VMADDFP(a, Lane<K>(v), c); }
[[gnu::always_inline]] inline bool Any(f4 mask) { return simde_mm_movemask_ps(mask) != 0; }
struct f2 {
  float a, b;
};
[[gnu::always_inline]] inline f2 Ld2(const uint8_t* p) { return {std::bit_cast<float>(L32(p)), std::bit_cast<float>(L32(p + 4))}; }
[[gnu::always_inline]] inline void St2(uint8_t* p, f2 v) { S32(p, std::bit_cast<uint32_t>(v.a)), S32(p + 4, std::bit_cast<uint32_t>(v.b)); }
[[gnu::always_inline]] inline f2 Madd2(f2 a, float b, f2 c) { return {std::fmaf(a.a, b, c.a), std::fmaf(a.b, b, c.b)}; }
[[gnu::always_inline]] inline f2 Set2(float a, float b) { return {a, b}; }
[[gnu::always_inline]] inline uint64_t Bits2(f2 v) { return std::bit_cast<uint64_t>(v); }
[[gnu::always_inline]] inline f2 OfBits2(uint64_t v) { return std::bit_cast<f2>(v); }
[[gnu::always_inline]] inline float Wrap1(float v, float hi, float lo) { return v > hi ? v - hi : v < lo ? v + hi : v; }
[[gnu::always_inline]] inline f2 Wrap2(f2 v, float hi, float lo) { return {Wrap1(v.a, hi, lo), Wrap1(v.b, hi, lo)}; }
[[gnu::always_inline]] inline f4 Four2(f2 a, f2 b) { return simde_mm_setr_ps(a.a, a.b, b.a, b.b); }
[[gnu::always_inline]] inline f4 LowHigh(f4 a, f4 b) { return simde_mm_shuffle_ps(a, b, SIMDE_MM_SHUFFLE(3, 2, 1, 0)); }
[[gnu::always_inline]] inline f4 HighHigh(f4 a, f4 b) { return simde_mm_shuffle_ps(a, b, SIMDE_MM_SHUFFLE(3, 2, 3, 2)); }
[[gnu::always_inline]] inline f4 LowLow(f4 a, f4 b) { return simde_mm_shuffle_ps(a, b, SIMDE_MM_SHUFFLE(1, 0, 1, 0)); }
template <int K>
[[gnu::always_inline]] inline f4 PutLast(f4 a, f4 v) { return simde_mm_insert_ps(a, v, (K << 6) | (3 << 4)); }
[[gnu::always_inline]] inline void Ahead(const uint8_t*) {}
#endif
// The four words as they lie in memory (for moving them about; Swapped makes numbers of them).
[[gnu::always_inline]] inline f4 LdAsIs(const uint8_t* p) { return simde_mm_loadu_ps(reinterpret_cast<const float*>(p)); }
[[gnu::always_inline]] inline void StAsIs(uint8_t* p, f4 v) { simde_mm_storeu_ps(reinterpret_cast<float*>(p), v); }
[[gnu::always_inline]] inline f4 Mul(f4 a, f4 b) { return simde_mm_mul_ps(a, b); }
[[gnu::always_inline]] inline f4 Add(f4 a, f4 b) { return simde_mm_add_ps(a, b); }
[[gnu::always_inline]] inline f4 Sub(f4 a, f4 b) { return simde_mm_sub_ps(a, b); }
[[gnu::always_inline]] inline float LF(const uint8_t* p) { return std::bit_cast<float>(L32(p)); }
[[gnu::always_inline]] inline void SF(uint8_t* p, float v) { S32(p, std::bit_cast<uint32_t>(v)); }
[[gnu::always_inline]] inline void Transpose(f4& a, f4& b, f4& c, f4& d) {
  const f4 p = simde_mm_unpacklo_ps(a, c), q = simde_mm_unpackhi_ps(a, c), r = simde_mm_unpacklo_ps(b, d), s = simde_mm_unpackhi_ps(b, d);
  a = simde_mm_unpacklo_ps(p, r), b = simde_mm_unpackhi_ps(p, r), c = simde_mm_unpacklo_ps(q, s), d = simde_mm_unpackhi_ps(q, s);
}
// The four sums of a dot product each, (x + y) + (z + w) as the recompiled vmsum4fp makes it, from the four products.
[[gnu::always_inline]] inline f4 Sums(f4 a, f4 b, f4 c, f4 d) { return simde_mm_hadd_ps(simde_mm_hadd_ps(a, b), simde_mm_hadd_ps(c, d)); }

}  // namespace nb

// ---- sub_822216C8: the blend of two poses ------------------------------------------------------------------------------------------------
// Two key poses of an animation become the pose of this frame: for each bone (48 bytes: a rotation quaternion, a position, a scale)
//   rotation = normalize(a (1 - t) + b (dot(a, b) <= 0 ? -t : t)),   position = a + t (b - a),   scale = a + t (b - a).
// r3 the job (+48 t, +56 bones, +64 a byte a bone or 0, +68 the rest pose, +84 the clip: +0 its poses, +4 bytes a pose, +8 which pose a key is,
// +40 bytes to clear), r4 the two keys (+4, +8), r5 the pose to write. A bone whose byte is 0 stays zero, and the rest pose's first bone goes to
// the FIRST bone of the result each time (so the game does it).
// Different here: the rotations of four bones are worked out together. Their eight sums across a vector become six, and one reciprocal root with its
// step serves all four; the original waited for one bone's root at a time and turned each vector with two shuffles. The pose is not cleared first:
// every byte of it is written (the machine copy cleared it and wrote it again).
// Cycles a bone: 30.9 against 82.4 for the copy (37 %), its first-cache loop; the copy clears the pose as well, which is not counted.
// Refused: poses that lie over one another or over the job, addresses off 16 bytes, no bones.
namespace n_822216C8 {

constexpr int kAb = 4350;

struct Blend {
  nb::f4 t, one_t, sign, half;
};

// Bones 0 to 3 of a and b into o; the three poses do not overlap.
[[gnu::always_inline]] inline void Four(uint8_t* o, const uint8_t* a, const uint8_t* b, const Blend& k) {
  using namespace nb;
  const f4 a0 = Ld(a), a1 = Ld(a + 48), a2 = Ld(a + 96), a3 = Ld(a + 144);
  const f4 b0 = Ld(b), b1 = Ld(b + 48), b2 = Ld(b + 96), b3 = Ld(b + 144);
  // -t for a bone whose rotations point away from each other, t for the others
  const f4 dots = Sums(Mul(a0, b0), Mul(a1, b1), Mul(a2, b2), Mul(a3, b3));
  const f4 w = simde_mm_xor_ps(k.t, simde_mm_and_ps(simde_mm_cmpge_ps(simde_mm_setzero_ps(), dots), k.sign));
  const f4 r0 = MaddK<0>(b0, w, Mul(a0, k.one_t)), r1 = MaddK<1>(b1, w, Mul(a1, k.one_t));
  const f4 r2 = MaddK<2>(b2, w, Mul(a2, k.one_t)), r3 = MaddK<3>(b3, w, Mul(a3, k.one_t));
  const f4 len2 = Sums(Mul(r0, r0), Mul(r1, r1), Mul(r2, r2), Mul(r3, r3));
  const f4 y = REX_VRSQRTEFP(len2);
  const f4 root = REX_VMADDFP(y, REX_VNMSUBFP(Mul(len2, k.half), Mul(y, y), k.half), y);
  // The other two vectors of each bone, while the root is on its way.
  for (uint32_t v = 0; v < 4; ++v) {
    const f4 p = Ld(a + 48 * v + 16), q = Ld(a + 48 * v + 32);
    St(o + 48 * v + 16, REX_VMADDFP(k.t, Sub(Ld(b + 48 * v + 16), p), p));
    St(o + 48 * v + 32, REX_VMADDFP(k.t, Sub(Ld(b + 48 * v + 32), q), q));
  }
  f4 n0 = MulK<0>(r0, root), n1 = MulK<1>(r1, root), n2 = MulK<2>(r2, root), n3 = MulK<3>(r3, root);
  const f4 none = simde_mm_cmpeq_ps(len2, simde_mm_setzero_ps());
  if (Any(none)) [[unlikely]] {  // a rotation of no length stays zero
    n0 = simde_mm_andnot_ps(Lane<0>(none), n0), n1 = simde_mm_andnot_ps(Lane<1>(none), n1);
    n2 = simde_mm_andnot_ps(Lane<2>(none), n2), n3 = simde_mm_andnot_ps(Lane<3>(none), n3);
  }
  St(o, n0), St(o + 48, n1), St(o + 96, n2), St(o + 144, n3);
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace nb;
  if (!On(OwnId(0x822216C8)) || Off(kAb)) [[unlikely]] return false;
  const uint32_t job = ctx.r3.u32, keys = ctx.r4.u32, out = ctx.r5.u32;
  const auto at = [base](uint32_t a) { return ::banjo::hot::Raw(base, a); };
  const uint32_t clip = L32(at(job + 84)), bones = L16(at(job + 56)), chosen = L32(at(job + 64)), rest = L32(at(job + 68));
  const uint32_t poses = L32(at(clip)), stride = L32(at(clip + 4)), which = L32(at(clip + 8)), clear = L32(at(clip + 40));
  const uint32_t which_a = which + L32(at(keys + 4)), which_b = which + L32(at(keys + 8));
  const uint32_t pa = poses + *at(which_a) * stride, pb = poses + *at(which_b) * stride;
  const uint32_t bytes = bones * 48u, all = bytes > clear ? bytes : clear;
  if (bool(bones == 0) | bool((pa | pb | out) & 15u) | bool(out > 0u - all) | bool(pa > 0u - bytes) | bool(pb > 0u - bytes)) [[unlikely]] return false;
  if (Meet(out, all, pa, bytes) | Meet(out, all, pb, bytes) | Meet(out, all, job + 48, 40) | Meet(out, all, clip, 44) | Meet(out, all, keys + 4, 8) |
      bool(which_a - out < all) | bool(which_b - out < all) | bool(::banjo::hot::PhysOff(out) != ::banjo::hot::PhysOff(out + all - 1))) [[unlikely]]
    return false;
  uint32_t left_out = 0;  // bones whose byte is 0
  if (chosen) {
    if (Meet(out, all, chosen, bones) | Meet(out, all, rest, 48) | bool(clear < bytes)) [[unlikely]] return false;
    const uint8_t* const c = at(chosen);
    for (uint32_t k = 0; k < bones; ++k) left_out += c[k] == 0;
    if (left_out == bones) [[unlikely]] return false;
  }
  if (g_verify) [[unlikely]] {
    if (t_verify == kVerifyOriginal) return false;
    if (t_verify == kVerifyEach)
      return VerifyCall(ctx, base, 0x822216C8, sub_822216C8, [](PPCContext& c, uint8_t* b) __attribute__((cold)) { ::banjo::hot::Fast f; return Native(c, b, f); }, {{out, all}}, true);
  }
  if (!s.Note(out, all)) [[unlikely]] return true;
  ctx.fpscr.enableFlushMode();
  Blend k;
  k.t = simde_mm_castsi128_ps(simde_mm_set1_epi32(int32_t(rex::ppc::QuietSingleBits(L32(at(job + 48))))));
  k.sign = simde_mm_castsi128_ps(simde_mm_set1_epi32(int32_t(0x80000000u)));
  k.one_t = Add(simde_mm_xor_ps(k.t, k.sign), simde_mm_set1_ps(1.0f));
  k.half = simde_mm_set1_ps(0.5f);
  uint8_t* const o = at(out);
  const uint8_t* const a = at(pa);
  const uint8_t* const b = at(pb);
  if (bones >= 4) [[likely]] {
    const uint32_t last = bytes - 4 * 48;
    for (uint32_t i = 0;; i = i + 192 < last ? i + 192 : last) {
      Ahead(a + i + 320), Ahead(a + i + 384), Ahead(a + i + 448);
      Ahead(b + i + 320), Ahead(b + i + 384), Ahead(b + i + 448);
      Four(o + i, a + i, b + i, k);
      if (i == last) break;  // (the last four may repeat some: the same numbers again)
    }
  } else {
    alignas(16) uint8_t few[3][192] = {};
    std::memcpy(few[1], a, bytes);
    std::memcpy(few[2], b, bytes);
    Four(few[0], few[1], few[2], k);
    std::memcpy(o, few[0], bytes);
  }
  if (left_out) [[unlikely]] {
    const uint8_t* const c = at(chosen);
    for (uint32_t j = 0; j < bones; ++j)
      if (c[j] == 0) std::memset(o + 48 * j, 0, 48);
    std::memcpy(o, at(rest), 48);
  }
  if (clear > bytes) RexFillUp(o + bytes, 0, clear - bytes);
  ::banjo::hot::Card(base, out, all);
  ctx.r3.u64 = ctx.r5.u64;
  return true;
}
}  // namespace n_822216C8

// ---- sub_8221AF80, sub_8221AD00: moving texture coordinates -----------------------------------------------------------------------------------
// An animated model part has a list of texture movements; each has a record of the asset (100 bytes: turning speeds +56 +60, scale +68 +72,
// frames +76, length +84, held +92, the matrices it feeds +24 .. +40) and a state (160 bytes: its matrix, +68 offset u v w, +80 angles x y z,
// +96 the function that moves it, 0 the usual one, +100 direction, +104 frame, +108 kind of cycle, +112 +140 +144 +148 speeds, +116 .. +136
// pointers to values that replace the six numbers).
//   sub_8221AF80 (r3 record, r4 the list, r5 state, f1 seconds) moves one on and makes its matrix;
//   sub_8221AD00 (r3 the list: +0 the asset's part, +4 matrices to go in front or 0, +8 the output, +12 the states; f1 seconds) does it for all
//   and writes each matrix, turned over and scaled, to every place that uses it, with a byte that says so.
// Different here: nearly every movement only shifts. Then the matrix is the unit matrix with a last row, and what is written is known without
// building, transposing and multiplying one: the original stored it number by number, read it back by vectors and scaled it in memory. The six
// numbers go two at a time. Movements that turn, or have a function of their own, are left to the original one by one.
// Cycles: one movement 60 against 114 for the copy (53 %); a part with one 165 against 257 (64 %), with three 377 against 717 (53 %), each with
// the movements in it.
// Refused: places to write that lie over what is read, addresses off 16 bytes.
namespace n_8221AF80 {

constexpr int kAb = 4351;
constexpr uint32_t kUsual = 0x8221AF80;

// Moves the state at `inst` on. False with nothing written: it turns, asks a function for a value, or a pointer leads into the state itself.
[[gnu::always_inline]] inline bool Step(uint8_t* base, const uint8_t* list, const uint8_t* part, const uint8_t* rec, uint32_t inst, float dt, nb::f4& offset) {
  using namespace nb;
  uint8_t* const i = ::banjo::hot::Raw(base, inst);
  f2 uv = Madd2(Ld2(i + 140), dt, Ld2(i + 68));
  f2 xy = Madd2(Ld2(rec + 56), dt, Ld2(i + 80));
  float z = std::fmaf(LF(i + 148), dt, LF(i + 88));
  int32_t way = int32_t(L32(i + 100));
  float w = std::fmaf(float(way) * LF(i + 112), dt, LF(i + 76));
  uint64_t given[3];
  std::memcpy(given, i + 116, 24);
  if (given[0] | given[1] | given[2]) {
    uint32_t v[6];  // u v w x y z
    const uint64_t uv0 = Bits2(uv), xy0 = Bits2(xy);
    std::memcpy(v, &uv0, 8), std::memcpy(v + 3, &xy0, 8);
    v[2] = std::bit_cast<uint32_t>(w), v[5] = std::bit_cast<uint32_t>(z);
    static constexpr uint8_t kAsk[6] = {20, 24, 28, 36, 40, 32};
    for (uint32_t k = 0; k < 6; ++k) {
      const uint32_t p = L32(i + 116 + 4 * k);
      if (!p) continue;
      if (bool(L32(list + kAsk[k])) | bool(p - (inst - 3) < 163)) [[unlikely]] return false;
      v[k] = rex::ppc::QuietSingleBits(L32(::banjo::hot::Raw(base, p)));
    }
    uint64_t uv1, xy1;
    std::memcpy(&uv1, v, 8), std::memcpy(&xy1, v + 3, 8);
    uv = OfBits2(uv1), xy = OfBits2(xy1), w = std::bit_cast<float>(v[2]), z = std::bit_cast<float>(v[5]);
  }
  if (bool((Bits2(xy) & 0x7FFFFFFF7FFFFFFFull) | (std::bit_cast<uint32_t>(z) & 0x7FFFFFFFu)) | bool(L32(part))) [[unlikely]] return false;
  uv = Wrap2(uv, 2.0f, -2.0f);
  const int32_t frames = int32_t(L32(rec + 76)), way0 = way;
  const float most = LF(rec + 84);
  const bool bounces = L32(i + 108) == 2, held = L32(rec + 92) != 0;
  if (!bounces & !held) [[likely]] {
    w = w > most ? w - most : w < 0.0f ? most + w : w;
  } else if (held) {
    const float one = 1.0f / (float(frames) * 2.0f), last = most - one;
    if (bounces)
      way = bool(w > last) & bool(way == 1) ? -1 : bool(w < one) & bool(way == -1) ? 1 : way;
    else
      w = w > last ? w - most : w < -one ? most + w : w;
  } else if (bool(w > most) & bool(way == 1)) {
    way = -1, w = w - 1.0f / float(frames);
  } else if (bool(w < 0.0f) & bool(way == -1)) {
    way = 1, w = 1.0f / float(frames) + w;
  }
  if (!held) {
    const int32_t at = int32_t(rex::ppc::fctiwz(double(float(frames) * w)));
    S32(i + 104, uint32_t(at >= frames ? frames - 1 : at < 0 ? 0 : at));
  }
  const f4 row0 = simde_mm_castsi128_ps(simde_mm_setr_epi32(0x803F, 0, 0, 0)), row1 = simde_mm_castsi128_ps(simde_mm_setr_epi32(0, 0x803F, 0, 0));
  const f4 row2 = simde_mm_castsi128_ps(simde_mm_setr_epi32(0, 0, 0x803F, 0));  // 1.0 in the guest's byte order
  simde_mm_storeu_ps(reinterpret_cast<float*>(i), row0), simde_mm_storeu_ps(reinterpret_cast<float*>(i + 16), row1);
  simde_mm_storeu_ps(reinterpret_cast<float*>(i + 32), row2);
  offset = Four2(uv, Set2(w, 1.0f));
  St(i + 48, offset);
  St2(i + 68, uv), SF(i + 76, w), St2(i + 80, xy), SF(i + 88, z);
  if (way != way0) S32(i + 100, uint32_t(way));
  ::banjo::hot::Card(base, inst, 112);
  return true;
}

// (renut_hand_verify) The step calls nothing.
[[gnu::noinline]] static bool Alone(uint8_t* base, uint32_t list, uint32_t inst) {
  for (uint32_t k = 20; k < 44; k += 4)
    if (nb::L32(::banjo::hot::Raw(base, list + k))) return false;
  const uint32_t function = nb::L32(::banjo::hot::Raw(base, inst + 96));
  return function == 0 || function == kUsual;
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace nb;
  if (!On(OwnId(0x8221AF80)) || Off(kAb)) [[unlikely]] return false;
  const uint32_t rec = ctx.r3.u32, list = ctx.r4.u32, inst = ctx.r5.u32, part = L32(::banjo::hot::Raw(base, list));
  const float dt = float(ctx.f1.f64);
  if (double(dt) != ctx.f1.f64) [[unlikely]] return false;
  if (Meet(inst, 112, rec, 96) | Meet(inst, 112, list, 44) | Meet(inst, 112, part, 4) | bool(inst > 0xFFFFFF00u)) [[unlikely]] return false;
  if (g_verify) [[unlikely]] {
    if (t_verify == kVerifyOriginal) return false;
    if (t_verify == kVerifyEach && Alone(base, list, inst))
      return VerifyCall(ctx, base, 0x8221AF80, sub_8221AF80, [](PPCContext& c, uint8_t* b) __attribute__((cold)) { ::banjo::hot::Fast f; return Native(c, b, f); }, {{inst, 112}}, false);
  }
  if (!s.Note(inst, 112)) [[unlikely]] return true;
  ctx.fpscr.disableFlushMode();
  f4 offset;
  return Step(base, ::banjo::hot::Raw(base, list), ::banjo::hot::Raw(base, part), ::banjo::hot::Raw(base, rec), inst, dt, offset);
}
}  // namespace n_8221AF80

namespace n_8221AD00 {

constexpr int kAb = n_8221AF80::kAb;  // (both off in its off half)

// The asset's pieces one by one against [a, a + n): when the span from the first to the last of them has something else in between.
[[gnu::noinline]] static bool PiecesMeet(const uint8_t* base, uint32_t part, uint32_t recs, uint32_t count, uint32_t a, uint32_t n) {
  using nb::L32, nb::Meet;
  bool meet = Meet(a, n, part, 16) | Meet(a, n, recs, 100 * count);
  for (uint32_t k = 0; k < count; ++k) {
    const uint8_t* const r = ::banjo::hot::Raw(const_cast<uint8_t*>(base), recs + 100 * k);
    const int32_t uses = int32_t(L32(r + 32)), marks = int32_t(L32(r + 40));
    if (uses > 0) meet |= bool(uses > 4096) || Meet(a, n, L32(r + 24), 4 * uint32_t(uses)) | Meet(a, n, L32(r + 28), 4 * uint32_t(uses));
    if (marks > 0) meet |= bool(marks > 4096) || Meet(a, n, L32(r + 36), 4 * uint32_t(marks));
  }
  return meet;
}

[[gnu::noinline]] static bool AllAlone(uint8_t* base, uint32_t list, uint32_t insts, uint32_t count) {
  for (uint32_t k = 0; k < count; ++k)
    if (!n_8221AF80::Alone(base, list, insts + 160 * k)) return false;
  return true;
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace nb;
  if (!On(OwnId(0x8221AD00)) || Off(kAb)) [[unlikely]] return false;
  const auto at = [base](uint32_t a) { return ::banjo::hot::Raw(base, a); };
  const uint32_t list = ctx.r3.u32;
  const uint8_t* const l = at(list);
  uint32_t part = L32(l), recs = L32(at(part + 12)), insts = L32(l + 12), out = L32(l + 8), front = L32(l + 4);
  int32_t count = int32_t(L32(at(part + 8)));
  if (count <= 0) return true;
  const float dt = float(ctx.f1.f64);
  // One look at every place that will be written, [out + lo, out + hi + 64): none may lie on what is read on the way, the asset's part
  // [first, last) with its records and their lists, the list, the states and the matrices in front. It asks for the states' lines, too.
  const uint32_t n = uint32_t(count);
  if (bool(double(dt) != ctx.f1.f64) | bool(n > 4096)) [[unlikely]] return false;
  uint32_t lo = ~0u, hi = 0, odd = out | insts | front, first = std::min(part, recs), last = std::max(part + 16, recs + 100 * n);
  for (uint32_t k = 0; k < n; ++k) {
    const uint8_t* const r = at(recs + 100 * k);
    const uint8_t* const i = at(insts + 160 * k);
    Ahead(i), Ahead(i + 64), Ahead(i + 128);
    const int32_t uses = int32_t(L32(r + 32)), marks = int32_t(L32(r + 40));
    if (uses > 0) [[likely]] {
      const uint32_t where = L32(r + 24), told = L32(r + 28);
      first = std::min(first, std::min(where, told)), last = std::max(last, std::max(where, told) + 4 * uint32_t(uses));
      const uint8_t* const w = at(where);
      const uint8_t* const t = at(told);
      for (int32_t j = 0; j < uses; ++j) {
        const uint32_t v = L32(w + 4 * j);
        const int32_t mark = int32_t(L32(t + 4 * j));
        const uint32_t m = mark < 0 ? v : uint32_t(mark);
        lo = std::min(lo, std::min(v, m)), hi = std::max(hi, std::max(v, m)), odd |= v;
      }
    }
    if (marks > 0) {
      const uint32_t where = L32(r + 36);
      first = std::min(first, where), last = std::max(last, where + 4 * uint32_t(marks));
      const uint8_t* const w = at(where);
      for (int32_t j = 0; j < marks; ++j) lo = std::min(lo, L32(w + 4 * j)), hi = std::max(hi, L32(w + 4 * j));
    }
  }
  const uint32_t to = out + lo, size = hi - lo + 64, states = 160 * n, asset = last - first;
  if (bool(odd & 15u) | Meet(insts, states, list, 44)) [[unlikely]] return false;
  if (bool(asset > 0x1000000u) | Meet(insts, states, first, asset) && PiecesMeet(base, part, recs, n, insts, states)) return false;
  if (lo <= hi) [[likely]] {
    if (bool(hi > 0x1000000u) | bool(to > 0u - size) | Meet(to, size, insts, states) | Meet(to, size, list, 44)) [[unlikely]] return false;
    if (bool(asset > 0x1000000u) | Meet(to, size, first, asset) && PiecesMeet(base, part, recs, n, to, size)) return false;
    if (front && (Meet(to, size, front + lo, size) | Meet(insts, states, front + lo, size) | bool(front + lo > 0u - size))) [[unlikely]] return false;
  }
  if (g_verify) [[unlikely]] {
    if (t_verify == kVerifyOriginal) return false;
    if (t_verify == kVerifyEach && AllAlone(base, list, insts, n))
      return VerifyCall(ctx, base, 0x8221AD00, sub_8221AD00, [](PPCContext& c, uint8_t* b) __attribute__((cold)) { ::banjo::hot::Fast f; return Native(c, b, f); }, {{insts, states}, {to, lo <= hi ? size : 0}}, false);
  }
  if (!s.Note(insts, states)) [[unlikely]] return true;
  if (lo <= hi && !s.Note(to, size)) [[unlikely]] return true;
  ctx.fpscr.disableFlushMode();
  for (int32_t k = 0; k < count; ++k) {
    const uint32_t rec = recs + 100u * uint32_t(k), inst = insts + 160u * uint32_t(k);
    const uint8_t* const r = at(rec);
    const uint8_t* const i = at(inst);
    f4 m0, m1, m2, m3;  // the matrix turned over: its columns
    const uint32_t function = L32(i + 96);
    f4 offset;
    if (bool(function == 0) | bool(function == n_8221AF80::kUsual) && n_8221AF80::Step(base, l, at(part), r, inst, dt, offset)) [[likely]] {
      m0 = PutLast<0>(simde_mm_setr_ps(1.0f, 0.0f, 0.0f, 0.0f), offset), m1 = PutLast<1>(simde_mm_setr_ps(0.0f, 1.0f, 0.0f, 0.0f), offset);
      m2 = PutLast<2>(simde_mm_setr_ps(0.0f, 0.0f, 1.0f, 0.0f), offset), m3 = simde_mm_setr_ps(0.0f, 0.0f, 0.0f, 1.0f);
    } else {
      if (s.Open()) return true;  // (a call out of the copy: the guard's comparison ends here)
      const uint64_t r1 = ctx.r1.u64;
      ctx.r1.u64 = uint32_t(r1 - 224);
      ctx.r3.u64 = rec, ctx.r4.u64 = list, ctx.r5.u64 = inst, ctx.r7.u64 = L32(i + 92);
      ctx.f1.f64 = double(dt);
      REX_CALL_INDIRECT_FUNC(function ? function : n_8221AF80::kUsual);
      ctx.r1.u64 = r1;
      ctx.fpscr.disableFlushMode();
      part = L32(l), count = int32_t(L32(at(part + 8))), recs = L32(at(part + 12)), insts = L32(l + 12), out = L32(l + 8), front = L32(l + 4);  // (as the original, which reads them anew)
      m0 = Ld(i), m1 = Ld(i + 16), m2 = Ld(i + 32), m3 = Ld(i + 48);
      Transpose(m0, m1, m2, m3);
    }
    const uint8_t* const p = at(part);
    const float all = LF(p + 4);
    const bool own = L32(p) == 0;  // the record's scale counts
    const f4 pair = Four2(Ld2(r + 68), Ld2(r + 68)), scale = simde_mm_unpacklo_ps(pair, pair);
    const auto scaled = [&](f4 a, f4 b, f4& x, f4& y) __attribute__((always_inline)) {  // the first two of rows 0 and 1
      f4 v = LowLow(a, b);
      if (own) v = Mul(scale, v);
      v = Mul(simde_mm_set1_ps(all), v);
      x = LowHigh(v, a), y = HighHigh(v, b);
    };
    const int32_t uses = int32_t(L32(r + 32)), marks = int32_t(L32(r + 40));
    const uint8_t* const where = at(L32(r + 24));
    const uint8_t* const told = at(L32(r + 28));
    f4 x0, x1;
    if (!front) scaled(m0, m1, x0, x1);
    for (int32_t j = 0; j < uses; ++j) {
      const uint32_t place = L32(where + 4 * j), o = out + place;
      f4 x2 = m2, x3 = m3;
      if (front) {
        const uint8_t* const f = at(front + place);
        f4 b0 = Ld(f), b1 = Ld(f + 16), b2 = Ld(f + 32), b3 = Ld(f + 48);
        Transpose(b0, b1, b2, b3);
        ctx.fpscr.enableFlushMode();
        const auto row = [&](f4 m) __attribute__((always_inline)) {
          return Add(Add(MulK<0>(b0, m), MulK<1>(b1, m)), Add(MulK<2>(b2, m), MulK<3>(b3, m)));
        };
        const f4 y0 = row(m0), y1 = row(m1);
        x2 = row(m2), x3 = row(m3);
        ctx.fpscr.disableFlushMode();
        scaled(y0, y1, x0, x1);
      }
      uint8_t* const q = at(o);
      St(q, x0), St(q + 16, x1), St(q + 32, x2), St(q + 48, x3);
      ::banjo::hot::Card(base, o, 64);
      const uint32_t mark = L32(told + 4 * j);
      if (int32_t(mark) >= 0) {
        *at(out + mark) = 1;
        ::banjo::hot::Card(base, out + mark, 1);
      }
    }
    if (marks > 0) {
      const uint8_t* const w = at(L32(r + 36));
      const uint8_t frame = i[107];
      for (int32_t j = 0; j < marks; ++j) {
        const uint32_t a = out + L32(w + 4 * j);
        *at(a) = frame;
        ::banjo::hot::Card(base, a, 1);
      }
    }
  }
  return true;
}
}  // namespace n_8221AD00

// ---- sub_8221AC00: the bone matrices for the shader ---------------------------------------------------------------------------------------
// r3 a posed model (+4 its skeleton, +260 a holder that gets the address at +40, +264 its matrices, +268 how many, +286 bit 0: done already), r4 where
// the shader reads them. Each matrix M becomes the transpose of M with row 3 less (bind x M's rows 0 to 2); the bind positions are at the skeleton's
// +8, 12 bytes into each 52.
// Different here: one pass. The original copied the matrices, went over them for row 3 and once more to turn them; and row 3 is worked out from the
// rows as they are, where the original turned them first for its dot products.
// Cycles: 1080 against 4304 for the copy (25 %), whole calls of 20 to 59 matrices; about 21 against 100 a matrix.
// Refused: places that lie over one another, addresses off 16 bytes, no matrices, more bones than matrices.
namespace n_8221AC00 {

constexpr int kAb = 4352;

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  using namespace nb;
  if (!On(OwnId(0x8221AC00)) || Off(kAb)) [[unlikely]] return false;
  const uint32_t obj = ctx.r3.u32, out = ctx.r4.u32;
  const auto at = [base](uint32_t a) { return ::banjo::hot::Raw(base, a); };
  uint8_t* const o = at(obj);
  if (o[287] & 1) return false;  // (done: the original has nothing to do either)
  const uint32_t skeleton = L32(o + 4), holder = L32(o + 260) + 40, from = L32(o + 264), count = L16(o + 268);
  const uint32_t bones = L16(at(skeleton + 46)), binds = L32(at(skeleton + 8)) + 12;
  const uint32_t bytes = count * 64, all_binds = bones * 52 + 4;
  if (bool(count == 0) | bool(bones > count) | bool(out & 15u) | bool(out > 0u - bytes) | bool(from > 0u - bytes)) [[unlikely]] return false;
  if (Meet(out, bytes, from, bytes) | Meet(out, bytes, obj, 288) | Meet(out, bytes, skeleton, 48) | Meet(out, bytes, binds, all_binds) | Meet(out, bytes, holder, 4) |
      Meet(holder, 4, obj, 288) | Meet(holder, 4, skeleton, 48) | Meet(holder, 4, binds, all_binds) | Meet(obj, 288, skeleton, 48) | Meet(obj, 288, binds, all_binds) |
      Meet(obj, 288, from, bytes) | Meet(skeleton, 48, binds, all_binds) | bool(::banjo::hot::PhysOff(out) != ::banjo::hot::PhysOff(out + bytes - 1))) [[unlikely]]
    return false;
  if (g_verify) [[unlikely]] {
    if (t_verify == kVerifyOriginal) return false;
    if (t_verify == kVerifyEach)
      return VerifyCall(ctx, base, 0x8221AC00, sub_8221AC00, [](PPCContext& c, uint8_t* b) __attribute__((cold)) { ::banjo::hot::Fast f; return Native(c, b, f); },
                        {{out, bytes}, {obj + 284, 4}, {holder, 4}, {skeleton + 16, 4}}, false);
  }
  if (!s.Note(out, bytes) || !s.Note(obj + 286, 2) || !s.Note(holder, 4) || !s.Note(skeleton + 16, 4)) [[unlikely]] return true;
  ctx.fpscr.enableFlushMode();
  const f4 xyz = simde_mm_castsi128_ps(simde_mm_setr_epi32(-1, -1, -1, 0)), zero = simde_mm_setzero_ps();
  const uint8_t* m = at(from);
  const uint8_t* bind = at(binds);
  uint8_t* to = at(out);
  for (uint32_t k = 0; k < count; ++k, m += 64, to += 64, bind += 52) {
    Ahead(m + 320);
    f4 r0 = LdAsIs(m), r1 = LdAsIs(m + 16), r2 = LdAsIs(m + 32), r3 = LdAsIs(m + 48);
    if (k < bones) [[likely]] {
      const f4 p = Ld(bind);
      // (x + y) + (z + 0): the original's order and its fourth product
      const f4 moved = Add(Add(MulK<0>(Swapped(r0), p), MulK<1>(Swapped(r1), p)), Add(MulK<2>(Swapped(r2), p), zero));
      r3 = Swapped(Sub(Swapped(r3), simde_mm_and_ps(moved, xyz)));
    }
    Transpose(r0, r1, r2, r3);
    StAsIs(to, r0), StAsIs(to + 16, r1), StAsIs(to + 32, r2), StAsIs(to + 48, r3);
  }
  o[287] |= 1;
  S32(at(holder), out), S32(at(skeleton + 16), out);
  ::banjo::hot::Card(base, out, bytes), ::banjo::hot::Card(base, obj + 286, 2), ::banjo::hot::Card(base, holder, 4), ::banjo::hot::Card(base, skeleton + 16, 4);
  return true;
}
}  // namespace n_8221AC00

}  // namespace banjo::hand
