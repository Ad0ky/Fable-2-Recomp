// From banjo-nx's app/src/cpu/hot/nb_natives_scene.h (30 December 2026). Reference code, not built: see natives/README.md.
// banjo-nx (2026-12-29): hand-written natives for the game's own hot functions on the main thread: an animation's key poses, a skeleton's
// matrices, an object's shadows, its ball for the cameras and for the scene's list. Written from what each function computes, not from its
// instructions: the comment in front of each says what it does, what is done differently, and the cycles of both by llvm-mca (Cortex-A57, first
// cache). Their addresses are in own_natives.h, their keys renut_hand_natives (all) and renut_hand_off (a list), their lines in hand.txt, their
// in-run A/B numbers 4400 and up. tools/tests/nb_natives_scene_test.py runs each against the recompiled original on made-up calls, bit for bit.
//
// f4 holds four floats in the guest's order (lane k = the guest's word k). Only which of two NaNs is left may differ from the original.
// The words an original leaves in its own dead stack frame are not written.
#pragma once

#include <atomic>
#include <bit>
#include <type_traits>

namespace banjo::hand {
namespace nb_scene {

// The place of a native in own_natives.h's list, whatever order a merge gave it.
consteval uint32_t OwnId(uint32_t address) {
  for (uint32_t k = 0; k < kOwnAddresses.size(); ++k)
    if (kOwnAddresses[k] == address) return kBaseNatives + k;
  throw "not in own_natives.h";
}

// How often each native is called and how often it leaves a call to the copy, for the 10 s line (TellNatives, banjo_hot_guest.cpp). A plain add: two
// threads in the same moment may lose one. The draw threads' count only what they leave, so that they do not pull at one cache line.
inline constexpr uint32_t kTold[] = {0x82A02D00, 0x8220A6A8, 0x8221A8A0, 0x8221A668, 0x82219B88, 0x82219FD8, 0x8237F2E8, 0x82378B10, 0x82373F70, 0x82382CC0, 0x823813D8};
inline constexpr uint32_t kToldCount = sizeof(kTold) / 4;
struct alignas(64) Told {
  std::atomic<uint32_t> calls[kToldCount], left[kToldCount];
};
inline constinit Told g_told{};
consteval uint32_t ToldId(uint32_t address) {
  for (uint32_t k = 0; k < kToldCount; ++k)
    if (kTold[k] == address) return k;
  throw "not in kTold";
}
template <uint32_t kAddress, class S>
[[gnu::always_inline]] inline void Called(const S&) {
  if constexpr (std::is_same_v<S, ::banjo::hot::Fast>) {
    std::atomic<uint32_t>& n = g_told.calls[ToldId(kAddress)];
    n.store(n.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
  }
}
template <uint32_t kAddress, class S>
[[gnu::always_inline]] inline bool Left(const S&) {  // (what a native returns then)
  if constexpr (std::is_same_v<S, ::banjo::hot::Fast>) {
    std::atomic<uint32_t>& n = g_told.left[ToldId(kAddress)];
    n.store(n.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
  }
  return false;
}

// A native's in-run A/B: its off half runs the machine copy.
[[gnu::always_inline]] inline bool Off([[maybe_unused]] int target) {
#if defined(SSASR_NO_AB)
  return false;
#else
  return ::banjo::renut_gpu::g_ab_off_plain == target;
#endif
}

using f4 = simde__m128;
using i4 = simde__m128i;

#define NB_INLINE [[gnu::always_inline]] inline
#define NB_SHUF(v, a, b, c, d) __builtin_shufflevector((v), (v), a, b, c, d)

NB_INLINE uint8_t* At(uint8_t* base, uint32_t ea) { return ::banjo::hot::Raw(base, ea); }
NB_INLINE uint32_t L32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}
NB_INLINE uint32_t L16(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return __builtin_bswap16(v);
}
NB_INLINE void S32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}
// [a, a + n) and [b, b + m) have a byte in common (guest addresses, neither wraps; n, m >= 1).
NB_INLINE bool Meet(uint32_t a, uint32_t n, uint32_t b, uint32_t m) { return bool(a - b < m) | bool(b - a < n); }

#if defined(__aarch64__)
NB_INLINE f4 Of(float32x4_t v) { return simde__m128_from_neon_f32(v); }
NB_INLINE float32x4_t To(f4 v) { return simde__m128_to_neon_f32(v); }
NB_INLINE f4 Swap(f4 v) { return Of(vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_f32(To(v))))); }
NB_INLINE f4 LdRaw(const uint8_t* p) { return Of(vreinterpretq_f32_u8(vld1q_u8(p))); }
NB_INLINE void StRaw(uint8_t* p, f4 v) { vst1q_u8(p, vreinterpretq_u8_f32(To(v))); }
template <int K>
NB_INLINE f4 MulK(f4 a, f4 v) { return Of(vmulq_laneq_f32(To(a), To(v), K)); }  // a * v.K
NB_INLINE f4 Sel(f4 mask, f4 a, f4 b) { return Of(vbslq_f32(vreinterpretq_u32_f32(To(mask)), To(a), To(b))); }
NB_INLINE void Prefetch(const uint8_t* p) { __builtin_prefetch(p, 0, 3); }
// The low halves of a and b. By name: GCC writes ZIP1 .2D, three operations on the A57 where TRN1 .2D is one, and joins shuffles to a TBL (three too).
NB_INLINE f4 Lows(f4 a, f4 b) {
  float32x4_t r;
  __asm__("trn1 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(To(a)), "w"(To(b)));
  return Of(r);
}
NB_INLINE f4 Yzwx(f4 v) { return Of(vextq_f32(To(v), To(v), 1)); }
NB_INLINE f4 Yxxy(f4 v) { return Lows(Of(vrev64q_f32(To(v))), v); }
NB_INLINE f4 Zzyz(f4 v) { return Lows(Of(vdupq_laneq_f32(To(v), 2)), Yzwx(v)); }
NB_INLINE f4 Yzxy(f4 v) { return Lows(Yzwx(v), v); }
template <int I, int J, int K, int L>
NB_INLINE f4 Pick(f4 p, f4 q, f4 r, f4 s) {
  return Of(vcopyq_laneq_f32(vcopyq_laneq_f32(vcopyq_laneq_f32(vdupq_laneq_f32(To(p), I), 1, To(q), J), 2, To(r), K), 3, To(s), L));
}
#else
NB_INLINE f4 Swap(f4 v) {
  return simde_mm_castsi128_ps(
      simde_mm_shuffle_epi8(simde_mm_castps_si128(v), simde_mm_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3)));
}
NB_INLINE f4 LdRaw(const uint8_t* p) { return simde_mm_loadu_ps(reinterpret_cast<const float*>(p)); }
NB_INLINE void StRaw(uint8_t* p, f4 v) { simde_mm_storeu_ps(reinterpret_cast<float*>(p), v); }
template <int K>
NB_INLINE f4 MulK(f4 a, f4 v) { return simde_mm_mul_ps(a, simde_mm_shuffle_ps(v, v, K * 0x55)); }
NB_INLINE f4 Sel(f4 mask, f4 a, f4 b) { return simde_mm_or_ps(simde_mm_and_ps(mask, a), simde_mm_andnot_ps(mask, b)); }
NB_INLINE void Prefetch(const uint8_t*) {}
NB_INLINE f4 Yzwx(f4 v) { return NB_SHUF(v, 1, 2, 3, 0); }
NB_INLINE f4 Yxxy(f4 v) { return NB_SHUF(v, 1, 0, 0, 1); }
NB_INLINE f4 Zzyz(f4 v) { return NB_SHUF(v, 2, 2, 1, 2); }
NB_INLINE f4 Yzxy(f4 v) { return NB_SHUF(v, 1, 2, 0, 1); }
template <int I, int J, int K, int L>
NB_INLINE f4 Pick(f4 p, f4 q, f4 r, f4 s) { return simde_mm_setr_ps(p[I], q[J], r[K], s[L]); }
#endif
// The compiler takes a value as it is here: a loop stays one loop, a multiply by a lane stays one.
#define NB_KEEP_R(x) __asm__("" : "+r"(x))
#if defined(__aarch64__)
#define NB_KEEP_V(x) __asm__("" : "+w"(x))
#else
#define NB_KEEP_V(x) __asm__("" : "+x"(x))
#endif
NB_INLINE f4 Ld(const uint8_t* p) { return Swap(LdRaw(p)); }
NB_INLINE void St(uint8_t* p, f4 v) { StRaw(p, Swap(v)); }
NB_INLINE f4 Add(f4 a, f4 b) { return simde_mm_add_ps(a, b); }
NB_INLINE f4 Sub(f4 a, f4 b) { return simde_mm_sub_ps(a, b); }
NB_INLINE f4 Mul(f4 a, f4 b) { return simde_mm_mul_ps(a, b); }

// The four rows of l * p, l one row (x, y, z, w) at a time: (p0 * x + p1 * y) + (p2 * z + p3 * w), which is the original's four dot products of the row
// with p's columns, with the same roundings in the same order, and without turning p around.
NB_INLINE f4 Row(f4 a, f4 b, f4 c, f4 d) { return Add(Add(a, b), Add(c, d)); }

}  // namespace nb_scene

// sub_82A02D00(model r3, flags r4 = 1): a skeleton's local poses (quaternion, translation, scale) to matrices, each times its parent's.
// THE IDEA: the original builds the bone's matrix row by row with nine shuffles, turns the parent's matrix around (eight more) and makes
// sixteen dot products (48 pairwise adds). Here the nine products of the quaternion stay in three vectors, each scaled as a whole, and the
// parent's rows are multiplied by their lanes: 15 multiplies and 12 adds a bone, no turned matrix. Bytes are turned by one rev32 a vector (the
// copy: rev64 and ext, or tbl). The header's words are read once instead of once a bone.
// The clearing of the output's lines in front stays: it takes them into the cache without reading them, and bones left out show zeros.
// 57 cycles a bone, the copy 133 (43 %).
// Not taken over (the copy runs): flags other than 1 (its only caller, sub_822235A0, passes 1), vectors not on 16 bytes, an output on the
// header itself.
namespace n_82A02D00 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using namespace nb_scene;
  if (!On(nb_scene::OwnId(0x82A02D00)) || Off(4400)) [[unlikely]] return false;
  nb_scene::Called<0x82A02D00>(s);
  if (ctx.r4.u32 != 1) [[unlikely]] return nb_scene::Left<0x82A02D00>(s);
  const uint32_t model = ctx.r3.u32;
  const uint8_t* const h = At(base, model);
  const uint32_t count = L16(h + 46), out = L32(h + 16), pose = L32(h + 128), local = L32(h + 20);
  if (((out | pose | local) & 15) != 0 || Meet(out, count * 64 + 1, model, 144) || (local && Meet(local, count * 64 + 1, model, 144)))
      [[unlikely]] return nb_scene::Left<0x82A02D00>(s);
  const uint8_t* const root = At(base, L32(h) & ~15u);
  const f4 r0 = Ld(root), r1 = Ld(root + 16), r2 = Ld(root + 32), r3 = Ld(root + 48);
  const uint8_t* rec = At(base, L32(h + 8));
  const uint8_t* q = At(base, pose);
  Prefetch(q);
  Prefetch(q + 64);
  Prefetch(q + 128);
  Prefetch(rec);
  Prefetch(rec + 64);
  Prefetch(rec + 128);
  uint8_t* const o0 = At(base, out);
  {
    const uint32_t first = (out + 127) & ~127u;
    for (int32_t left = int32_t(out + count * 64 - first); left >= 128; left -= 128) {
      const uint32_t ea = out + count * 64 - uint32_t(left);
      if (!s.Note(ea, 128)) return true;
      REX_DCBZ128(ea);
    }
  }
  if (count != 0) [[likely]] {
    ctx.fpscr.enableFlushMode();
    const uint8_t* skip = L32(h + 24) ? At(base, L32(h + 24)) : nullptr;
    const uint8_t* moved = L32(h + 140) ? nullptr : At(base, L32(h + 136));  // a byte a bone: it has a pose; without the list: the first `poses`
    uint32_t poses = L16(h + 40);
    const uint8_t* unscale = L32(h + 12) ? At(base, L32(h + 12)) : nullptr;  // a bit a bone: the parent's scale is taken out
    const uint8_t* const bit = At(base, 0x82D7BF80u);                                // 80 40 20 10 08 04 02 01
    const f4 zero = simde_mm_setzero_ps(), one = simde_mm_set1_ps(1.0f);
    uint32_t own = local;  // (0: the bones' own matrices are not asked for)
    uint8_t* o = o0;
    for (uint32_t i = 0; i < count; ++i, q += 48, o += 64, rec += 52) {
      NB_KEEP_R(skip);
      NB_KEEP_R(moved);
      NB_KEEP_R(poses);
      NB_KEEP_R(unscale);
      NB_KEEP_R(own);
      if (skip && skip[i]) [[unlikely]] continue;
      Prefetch(q + 256);
      Prefetch(rec + 256);
      const f4 offset = Ld(rec);
      f4 d, a, b, w, t;  // the bone's rows: (d.x, a.z, b.y, w.x), (b.z, d.y, a.x, w.y), (a.y, b.x, d.z, w.z), (t.x, t.y, t.z, 1)
      if (moved ? moved[i] != 0 : i < poses) [[likely]] {
        const f4 r = Ld(q), move = Ld(q + 16), scale = Ld(q + 32);
        const f4 rr = Add(r, r), sq = Mul(r, rr);
        const f4 u = Mul(Yxxy(r), Zzyz(rr)), v = MulK<3>(rr, r);  // y * 2z, x * 2z, x * 2y; w * 2x, w * 2y, w * 2z
        d = Sub(Sub(one, Yxxy(sq)), Zzyz(sq));                    // 1 - yy - zz, 1 - xx - zz, 1 - xx - yy
        a = Add(u, v);
        b = Sub(u, v);
        f4 sd = scale, sa = Yzxy(scale), sb = Yzwx(sa), sw = scale;  // each element's own row's scale
        uint32_t up;
        if (unscale && (unscale[i >> 3] & bit[i & 7]) && (up = L16(rec + 40)) != 0xFFFF && (moved ? moved[up] != 0 : up < poses)) {
          alignas(16) static constexpr uint32_t kW[4] = {0, 0, 0, ~0u};
          const f4 whole = Ld(At(base, pose + up * 48 + 32));
          const f4 inv = REX_VREFP(Sel(simde_mm_load_ps(reinterpret_cast<const float*>(kW)), one, whole));
          const f4 inv_yzx = Yzxy(inv);
          sd = Mul(scale, inv);
          sa = Mul(sa, Yzwx(inv_yzx));
          sb = Mul(sb, inv_yzx);
          sw = MulK<3>(scale, inv);
        }
        d = Mul(d, sd);
        a = Mul(a, sa);
        b = Mul(b, sb);
        w = Mul(zero, sw);
        t = Add(offset, move);
      } else {
        d = one;
        a = b = w = zero;
        t = offset;
      }
      NB_KEEP_V(d);
      NB_KEEP_V(a);
      NB_KEEP_V(b);
      NB_KEEP_V(w);
      if (own) [[unlikely]] {
        const uint32_t ea = local + i * 64;
        if (!s.Note(ea, 64)) return true;
        uint8_t* const l = At(base, ea);
        St(l, Pick<0, 2, 1, 0>(d, a, b, w));
        St(l + 16, Pick<2, 1, 0, 1>(b, d, a, w));
        St(l + 32, Pick<1, 0, 2, 2>(a, b, d, w));
        St(l + 48, Pick<0, 1, 2, 0>(t, t, t, one));
      }
      f4 p0 = r0, p1 = r1, p2 = r2, p3 = r3;
      const uint32_t up = L16(rec + 40);
      if (up != 0xFFFF) [[likely]] {
        const uint8_t* const p = o0 + size_t(up) * 64;
        p0 = Ld(p), p1 = Ld(p + 16), p2 = Ld(p + 32), p3 = Ld(p + 48);
      }
      if (!s.Note(out + i * 64, 64)) return true;
      const f4 m0 = Row(MulK<0>(p0, d), MulK<2>(p1, a), MulK<1>(p2, b), MulK<0>(p3, w));
      const f4 m1 = Row(MulK<2>(p0, b), MulK<1>(p1, d), MulK<0>(p2, a), MulK<1>(p3, w));
      const f4 m2 = Row(MulK<1>(p0, a), MulK<0>(p1, b), MulK<2>(p2, d), MulK<2>(p3, w));
      const f4 m3 = Row(MulK<0>(p0, t), MulK<1>(p1, t), MulK<2>(p2, t), p3);  // p3 * 1
      St(o, m0);
      St(o + 16, m1);
      St(o + 32, m2);
      St(o + 48, m3);
    }
    if (local) ::banjo::hot::Card(base, local, count * 64);
    ::banjo::hot::Card(base, out, count * 64);
  }
  return true;
}
}  // namespace n_82A02D00

// sub_8220A6A8(clip r3, sampler r4, keys r5, which r6): the (up to) two key poses of an animation clip that a frame lies between, kept unpacked in
// a cache of two slots. One that is not there goes into the slot not used for longest: sub_829FCE48 or sub_82245B20 (by the clip: bases of 4 or
// of 2 bytes) unpacks it, bone by bone. A bone has a
// rotation (x, y, z; w = sqrt(1 - x*x - y*y - z*z)) and, by two bits, a translation and a scale. Each has a byte that says which of its three
// numbers are there and which of those are the same in every key (left as they stand in the slot). A number is a field of 0 to 32 bits from a
// stream of words, lowest bit first, plus a base, as a float, times the part's scale.
// THE IDEA: the original holds 128 bits of the stream in a vector and shifts, masks and adds each number there (whole-vector shifts by
// octets and by bits, some 40 instructions a number in the copy, each waiting for the last), a branch or two a number. Here a field is a 64-bit load
// at its word, a shift and a mask in general registers, all three at once without a branch: missing ones have width 0, and a table of eight
// patterns puts fields and bases into their lanes. A part with nothing in the stream is one test.
// 67 cycles a bone, the copy 223 (30 %), with bases of 2 bytes 57 and 183 (31 %), on bones with a third to all of their numbers in the stream.
// Widths over 32 are no widths (the game's own two unpackers, sub_829FCE48 and the plain loop in here, differ on them).
// Not taken over (the copy runs): what the plain loops in here and in sub_829FBF00 unpack (the cache's mode is not 1), slots not on 16 bytes.
namespace nb_scene {
struct alignas(64) Pattern {  // by three bits, x the highest
  uint8_t fields[16];         // the n-th field of those there to its lane, the others 0
  uint8_t bases[16];          // the n-th big-endian word likewise
  uint32_t mask[4];
  uint32_t widths;            // the bytes of a word that are widths
  uint32_t n;
};
consteval std::array<Pattern, 8> Patterns() {
  std::array<Pattern, 8> all{};
  for (uint32_t p = 0; p < 8; ++p) {
    uint32_t n = 0;
    for (uint32_t k = 0; k < 4; ++k) {
      const bool there = k < 3 && ((p >> (2 - k)) & 1);
      for (uint32_t b = 0; b < 4; ++b) {
        all[p].fields[4 * k + b] = there ? uint8_t(4 * n + b) : 0xFF;
        all[p].bases[4 * k + b] = there ? uint8_t(4 * n + 3 - b) : 0xFF;
      }
      all[p].mask[k] = there ? ~0u : 0;
      n += there;
    }
    all[p].widths = (1u << (8 * n)) - 1;
    all[p].n = n;
  }
  return all;
}
inline constexpr std::array<Pattern, 8> kPatterns = Patterns();
// The n-th big-endian halfword to the upper half of its lane.
consteval std::array<std::array<uint8_t, 16>, 8> Halves() {
  std::array<std::array<uint8_t, 16>, 8> all{};
  for (uint32_t p = 0; p < 8; ++p)
    for (uint32_t b = 0; b < 16; ++b) {
      const uint8_t word = Patterns()[p].bases[b];
      all[p][b] = word == 0xFF || b % 4 < 2 ? 0xFF : uint8_t(word / 4 * 2 + 3 - b % 4);
    }
  return all;
}
alignas(64) inline constexpr std::array<std::array<uint8_t, 16>, 8> kHalves = Halves();

#if defined(__aarch64__)
NB_INLINE uint8x16_t Table(const uint8_t* p, const uint8_t* lanes) { return vqtbl1q_u8(vld1q_u8(p), vld1q_u8(lanes)); }
// fields + bases (of kBytes, signed; saturating) as floats
template <uint32_t kBytes>
NB_INLINE f4 Sums(uint32_t a, uint32_t b, uint32_t c, const Pattern& written, const Pattern& there, const uint8_t* bases) {
  const uint64x2_t f = vsetq_lane_u64(c, vreinterpretq_u64_u8(vreinterpretq_u8_u64(vdupq_n_u64(a | uint64_t(b) << 32))), 1);
  const int32x4_t v = vreinterpretq_s32_u8(vqtbl1q_u8(vreinterpretq_u8_u64(f), vld1q_u8(written.fields)));
  int32x4_t w;
  if constexpr (kBytes == 4) w = vreinterpretq_s32_u8(Table(bases, there.bases));
  else w = vshrq_n_s32(vreinterpretq_s32_u8(Table(bases, kHalves[size_t(&there - kPatterns.data())].data())), 16);
  return Of(vcvtq_f32_s32(vqaddq_s32(v, w)));
}
// x*x + y*y + z*z of the squares
NB_INLINE float Sum3(f4 sq) { return vgetq_lane_f32(To(sq), 2) + vpadds_f32(vget_low_f32(To(sq))); }
NB_INLINE f4 PutW(f4 v, f4 w) { return Of(vcopyq_laneq_f32(To(v), 3, To(w), 0)); }
NB_INLINE f4 Positive(f4 t, f4 v) { return Of(vreinterpretq_f32_u32(vandq_u32(vcgtq_f32(To(t), vdupq_n_f32(0.0f)), vreinterpretq_u32_f32(To(v))))); }
NB_INLINE uint64_t Words(const uint8_t* p) {  // two words, the first one lowest
  uint64_t v;
  std::memcpy(&v, p, 8);
  __asm__("rev32 %0, %0" : "+r"(v));
  return v;
}
#else
template <uint32_t kBytes>
NB_INLINE f4 Sums(uint32_t a, uint32_t b, uint32_t c, const Pattern& written, const Pattern& there, const uint8_t* bases) {
  const i4 v = simde_mm_shuffle_epi8(simde_mm_setr_epi32(int(a), int(b), int(c), 0), simde_mm_loadu_si128(reinterpret_cast<const i4*>(written.fields)));
  const uint8_t* const lanes = kBytes == 4 ? there.bases : kHalves[size_t(&there - kPatterns.data())].data();
  i4 w = simde_mm_shuffle_epi8(simde_mm_loadu_si128(reinterpret_cast<const i4*>(bases)), simde_mm_loadu_si128(reinterpret_cast<const i4*>(lanes)));
  if (kBytes == 2) w = simde_mm_srai_epi32(w, 16);
  const i4 sum = simde_mm_add_epi32(v, w), over = simde_mm_srai_epi32(simde_mm_and_si128(simde_mm_xor_si128(v, sum), simde_mm_xor_si128(w, sum)), 31);
  const i4 most = simde_mm_xor_si128(simde_mm_srai_epi32(v, 31), simde_mm_set1_epi32(0x7FFFFFFF));
  return simde_mm_cvtepi32_ps(simde_mm_or_si128(simde_mm_and_si128(over, most), simde_mm_andnot_si128(over, sum)));
}
NB_INLINE float Sum3(f4 sq) { return sq[2] + (sq[1] + sq[0]); }
NB_INLINE f4 PutW(f4 v, f4 w) { return simde_mm_setr_ps(v[0], v[1], v[2], w[0]); }
NB_INLINE f4 Positive(f4 t, f4 v) { return simde_mm_and_ps(simde_mm_cmpgt_ps(t, simde_mm_setzero_ps()), v); }
NB_INLINE uint64_t Words(const uint8_t* p) { return uint64_t(L32(p + 4)) << 32 | L32(p); }
#endif
}  // namespace nb_scene

namespace n_8220A6A8 {
using namespace nb_scene;

struct Streams {
  const uint8_t* bits;    // on a word
  uint64_t at;            // bits taken of it
  const uint8_t* bases;
  const uint8_t* widths;
};
NB_INLINE uint32_t Field(const Streams& in, uint64_t at, uint32_t width) {
  return uint32_t((Words(in.bits + ((at >> 3) & ~uint64_t(3))) >> (at & 31)) & ~(~uint64_t(0) << width));
}
// One part of a bone: its new numbers times `scale` in the lanes of `written`.
template <uint32_t kBytes>
NB_INLINE f4 Part(Streams& in, const Pattern& written, const Pattern& there, f4 scale) {
  uint32_t widths;
  std::memcpy(&widths, in.widths, 4);
  widths &= written.widths;
  const uint32_t w0 = widths & 0xFF, w1 = (widths >> 8) & 0xFF, w2 = widths >> 16;
  const uint64_t a0 = in.at, a1 = a0 + w0, a2 = a1 + w1;
  in.at = a2 + w2;
  in.widths += written.n;
  return Mul(Sums<kBytes>(Field(in, a0, w0), Field(in, a1, w1), Field(in, a2, w2), written, there, in.bases), scale);
}

// sub_829FCE48 (bases of 4 bytes) and sub_82245B20 (2 bytes). false: the guard's run ended.
template <uint32_t kBytes, class S>
[[gnu::always_inline]] inline bool Unpack(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t clip, uint32_t sampler, uint32_t src, uint32_t dst) {
  const uint8_t* const h = At(base, clip);
  uint8_t* const k = At(base, sampler);
  const uint8_t* const scales = At(base, L32(h + 4));
  const f4 turn = Ld(scales), move = Ld(scales + 12), size = Ld(scales + 24);
  uint32_t tenth_scale = L32(scales + 36);
  if (!(tenth_scale & 0x7F800000)) tenth_scale &= 0x80000000;  // (the original reads it with denormals off, also on the PC)
  constexpr uint32_t kBasesWord = kBytes == 4 ? 28 : 24;
  const uint32_t bases0 = L32(k + kBasesWord), widths0 = L32(k + 32), bones = L16(k + 56);
  const uint8_t* flags = At(base, L32(k + 20));
  Streams in{At(base, src & ~3u), (src & 3) * 8, At(base, bases0), At(base, widths0)};
  const uint8_t* const bases_at = in.bases;
  const uint8_t* const widths_at = in.widths;
  Prefetch(in.bits);
  Prefetch(in.bits + 64);
  Prefetch(in.widths);
  Prefetch(in.widths + 64);
  Prefetch(flags);
  Prefetch(flags + 64);
  Prefetch(in.bases);
  Prefetch(in.bases + 64);
  const Pattern* patterns = kPatterns.data();
  uint32_t tenth = L16(h + 30) == 10;
  uint8_t* d = At(base, dst);
  for (uint32_t i = 0; i < bones; ++i, d += 48) {
    NB_KEEP_R(patterns);
    NB_KEEP_R(tenth);
    if ((i & 3) == 0) {
      Prefetch(in.bits + (in.at >> 3) + 128);
      Prefetch(in.widths + 128);
    }
    Prefetch(in.bases + 128);
    Prefetch(d + 192);
    ctx.fpscr.enableFlushMode();
    const uint32_t first = *flags++;
    {
      const Pattern& there = patterns[first >> 5];
      const uint32_t w = (first >> 5) & ~(first >> 2);
      f4 v = Ld(d);
      if (w) {
        const Pattern& written = patterns[w];
        v = Sel(LdRaw(reinterpret_cast<const uint8_t*>(written.mask)), Part<kBytes>(in, written, there, turn), v);
      }
      in.bases += there.n * kBytes;
      const f4 left = simde_mm_set1_ps(1.0f - Sum3(Mul(v, v)));
      if (!s.Note(dst + i * 48, 16)) return false;
      St(d, PutW(v, Positive(left, Mul(REX_VRSQRTEFP(left), left))));  // (what is not above 0: 0)
    }
    for (uint32_t part = 1; part < 3; ++part) {
      if (!(first & (part == 1 ? 2 : 1))) continue;
      const uint32_t f = *flags++;
      const Pattern& there = patterns[f >> 5];
      const uint32_t w = (f >> 5) & ~(f >> 2);
      if (w) {
        const Pattern& written = patterns[w];
        const f4 v = Swap(Part<kBytes>(in, written, there, part == 1 ? move : size));
        if (!s.Note(dst + i * 48 + part * 16, 16)) return false;
        StRaw(d + part * 16, Sel(LdRaw(reinterpret_cast<const uint8_t*>(written.mask)), v, LdRaw(d + part * 16)));
      }
      in.bases += there.n * kBytes;
    }
    if (tenth) {
      const uint32_t f = *flags++;
      if (f & 0x80) {
        if (!(f & 0x10)) {
          const uint32_t width = *in.widths++;
          const uint32_t sum = Field(in, in.at, width) + (kBytes == 4 ? L32(in.bases) : uint32_t(int32_t(int16_t(L16(in.bases)))));
          in.at += width;
          ctx.fpscr.disableFlushMode();
          if (!s.Note(dst + i * 48 + 44, 4)) return false;
          S32(d + 44, std::bit_cast<uint32_t>(float(sum) * std::bit_cast<float>(tenth_scale)));
        }
        in.bases += kBytes;
      }
    }
  }
  ::banjo::hot::Card(base, dst, bones * 48);
  if (!s.Note(sampler + 24, 12)) return false;
  S32(k + kBasesWord, bases0 + uint32_t(in.bases - bases_at));
  S32(k + 32, widths0 + uint32_t(in.widths - widths_at));
  return true;
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(nb_scene::OwnId(0x8220A6A8)) || Off(4401)) [[unlikely]] return false;
  nb_scene::Called<0x8220A6A8>(s);
  const uint32_t clip = ctx.r3.u32, sampler = ctx.r4.u32, which = ctx.r6.u32;
  const uint8_t* const h = At(base, clip);
  const uint8_t* const keys = At(base, ctx.r5.u32);
  uint8_t* const k = At(base, sampler);
  const uint32_t cache = L32(k + 84);
  uint8_t* const c = At(base, cache);
  const uint32_t slots = L32(c), stride = L32(c + 4), map = L32(c + 8), data = L32(h + 16);
  if (L32(c + 44) != 1 || ((slots | stride) & 15) != 0) [[unlikely]] return nb_scene::Left<0x8220A6A8>(s);
  Prefetch(At(base, L32(c + 36)));
  Prefetch(At(base, slots));
  Prefetch(At(base, slots + stride));
  if (!s.Note(cache + 12, 16)) return true;
  for (uint32_t n = 0; n < 2; ++n)
    if (const uint32_t age = L32(c + 20 + 4 * n)) S32(c + 20 + 4 * n, age - 1);
  for (uint32_t n = 0; n < 2; ++n) {
    if (!(which & (2u << n))) continue;
    const uint32_t slot = At(base, map + L32(keys + 4 + 4 * n))[0];
    if (slot == 255) continue;
    if (!s.Note(cache + 20 + 4 * slot, 4)) return true;
    S32(c + 20 + 4 * slot, 2);
  }
  for (uint32_t n = 0; n < 2; ++n) {
    if (!(which & (2u << n))) continue;
    const uint32_t key = L32(keys + 4 + 4 * n);
    if (At(base, map + key)[0] != 255) [[likely]] continue;
    const uint32_t src = data + L16(h + 24) + L16(h + 26) + L16(h + 28) * key;
    Prefetch(At(base, src));
    Prefetch(At(base, src + 64));
    const uint32_t age0 = L32(c + 20), age1 = L32(c + 24);
    const uint32_t slot = age1 < (age0 < 2 ? age0 : 2) ? 1 : 0;
    const uint32_t dst = slots + slot * stride;
    const uint32_t held = L32(c + 12 + 4 * slot);
    if (held != ~0u) {
      if (!s.Note(map + held, 1)) return true;
      At(base, map + held)[0] = 255;
      ::banjo::hot::Card(base, map + held, 1);
    }
    if (!s.Note(map + key, 1) || !s.Note(sampler + 20, 16)) return true;
    S32(c + 12 + 4 * slot, key);
    At(base, map + key)[0] = uint8_t(slot);
    ::banjo::hot::Card(base, map + key, 1);
    S32(c + 20 + 4 * slot, 2);
    S32(k + 20, L32(h + 12));
    S32(k + 24, data);
    S32(k + 28, data);
    S32(k + 32, L32(c + 36));
    if (data != 0 && !(h[38] ? Unpack<4>(ctx, base, s, clip, sampler, src, dst) : Unpack<2>(ctx, base, s, clip, sampler, src, dst))) return true;
    ::banjo::hot::Card(base, sampler + 20, 16);
  }
  ::banjo::hot::Card(base, cache + 12, 16);
  return true;
}
}  // namespace n_8220A6A8

namespace nb_scene {
// sub_8221A668 where it calls nothing. state + 264: the two bits; word: what says that the object had a shadow last time. 0: declined, 1: done, 2: the guard's run
// ended.
template <class S>
NB_INLINE int NoShadow(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t state, uint32_t word) {
  uint8_t* const h = At(base, state);
  const uint32_t flags = L32(h + 264);
  if (flags & 3) {
    if (((flags & 1) && L32(h + 92)) || ((flags & 2) && L32(h + 172))) [[unlikely]] return 0;
    ctx.fpscr.enableFlushMode();
    const f4 at = LdRaw(At(base, (state + 224) & ~15u));
    for (uint32_t k = 0; k < 2; ++k) {
      const uint32_t camera = L32(At(base, 0x82E182A8 + 4 * k));
      if (!camera) continue;
      const f4 d = Sub(Ld(At(base, (camera + 16) & ~15u)), Swap(at));
      if (!(Sum3(Mul(d, d)) >= 10000.0f)) [[unlikely]] return 0;
    }
  }
  if (!s.Note(state, 40) || !s.Note(word, 4)) return 2;
  uint8_t* const w = At(base, word);
  const uint32_t old = L32(w), now = L32(h), seen = L32(h + 20);
  S32(w, h[16] | h[17] ? old | 32 : old & ~32u);
  S32(h + 4, now);
  std::memset(h + 16, 0, 2);
  S32(h + 24, seen);
  std::memset(h + 36, 0, 2);
  return 1;
}
}  // namespace nb_scene

// sub_8221A8A0(object r3): an object's shadows for the frame (its state is at +896, sub_8221A668 in here): the blobs in its list, one for the vehicle
// under the player, and, by two bits of the state's flags, the two real ones, if the object is within 100 of one of the two cameras or a shadow of
// it is still there to be taken away. Then the state is turned over (this frame's words become the last one's).
// THE IDEA: for an object with none of these, which is what nearly all are, only the turning over is left. The original finds that out at the end: it
// has made the object's box in the world, turned each camera's view direction round (a quaternion, two products, a normalisation) and measured
// the angle, for calls that it does not make. Here the two distances are asked first, and nothing else is worked out.
// 45 cycles a call, the copy 519 (9 %) with one of the two bits set; 26 and 107 (24 %) without.
// Not taken over (the copy runs): whatever calls one of the four functions; a distance that is no number.
namespace n_8221A8A0 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using namespace nb_scene;
  if (!On(nb_scene::OwnId(0x8221A8A0)) || Off(4402)) [[unlikely]] return false;
  nb_scene::Called<0x8221A8A0>(s);
  const uint32_t object = ctx.r3.u32, state = object + 896;
  const uint8_t* const o = At(base, object);
  if (L32(o + 1168) < L32(o + 1172)) [[unlikely]] return nb_scene::Left<0x8221A8A0>(s);
  if (const uint32_t game = L32(At(base, 0x82E181F4))) {
    const uint32_t scene = L32(At(base, game + 4));
    if (const uint32_t rider = scene ? L32(At(base, scene + 5552)) + 464 : 0; scene && rider)
      if (At(base, rider + 1892)[0] != 0 && At(base, rider + 2302)[0] == 0) [[unlikely]] return nb_scene::Left<0x8221A8A0>(s);
  }
  const int done = NoShadow(ctx, base, s, state, state + 264);
  if (done == 1) ::banjo::hot::Card(base, state, 268);
  return done != 0 || nb_scene::Left<0x8221A8A0>(s);
}
}  // namespace n_8221A8A0

// sub_8221A668(state r3, object r4, ..): the same end of it for the shadows of an object's parts, which sub_82349728 asks for one after the other.
// 40 cycles a call, the copy 440 (9 %) with one of the two bits set; 22 and 71 (31 %) without.
namespace n_8221A668 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(nb_scene::OwnId(0x8221A668)) || nb_scene::Off(4405)) [[unlikely]] return false;
  nb_scene::Called<0x8221A668>(s);
  const uint32_t state = ctx.r3.u32, word = ctx.r4.u32 + 1160;
  const int done = nb_scene::NoShadow(ctx, base, s, state, word);
  if (done == 1) {
    ::banjo::hot::Card(base, state, 40);
    ::banjo::hot::Card(base, word, 4);
  }
  return done != 0 || nb_scene::Left<0x8221A668>(s);
}
}  // namespace n_8221A668

// ---- the ball around an object ----
// sub_82219D80(object, out centre, out radius): where the object's ball is in the world and how large: it hangs on a bone if the object has a pose and its
// model names one (sub_82219C48), then the bone's largest scale counts too; by a bit of the object's flags the point is taken out of the
// bone's own place and turned by the bone first (sub_8229E380).
// THE IDEA: the original turns the bone's matrix around for the lengths of its three axes (six merges), makes a root of each on its own, puts
// them together through memory and takes the largest. Here x, y and z are done side by side in the matrix as it stands, one root for all three.
namespace nb_scene {
// Single numbers' arithmetic stays between the two changes of the PC's flush mode (the Switch has one mode).
#if defined(__aarch64__)
#define NB_STAY(x) ((void)0)
#else
#define NB_STAY(x) __asm__ volatile("" : "+x"(x) : : "memory")
#endif
#if defined(__aarch64__)
template <int K>
NB_INLINE f4 MaddK(f4 a, f4 v, f4 c) { return Of(vfmaq_laneq_f32(To(c), To(a), To(v), K)); }  // a * v.K + c, one rounding
NB_INLINE f4 HalfLess(f4 h, f4 ee) { return Of(vfmsq_f32(vdupq_n_f32(0.5f), To(h), To(ee))); }
NB_INLINE f4 RootOrZero(f4 sq, f4 root) { return Of(vbslq_f32(vceqq_f32(To(sq), vdupq_n_f32(0.0f)), To(sq), To(root))); }
NB_INLINE f4 Splat(float v) { return Of(vdupq_n_f32(v)); }
// Is one of the six planes (a, b, c, d) at p further from the ball than its radius? Four planes at once, the middle two twice.
NB_INLINE bool Beyond(const uint8_t* p, f4 centre, float radius) {
  uint32x4_t out[2];
  for (uint32_t k = 0; k < 2; ++k) {
    const uint32x4x4_t raw = vld4q_u32(reinterpret_cast<const uint32_t*>(p + 32 * k));
    const auto word = [&](int n) { return vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u32(raw.val[n]))); };
    const float32x4_t xy = vaddq_f32(vmulq_laneq_f32(word(0), To(centre), 0), vmulq_laneq_f32(word(1), To(centre), 1));
    out[k] = vcgtq_f32(vaddq_f32(xy, vsubq_f32(vmulq_laneq_f32(word(2), To(centre), 2), word(3))), vdupq_n_f32(radius));
  }
  const uint64x2_t any = vreinterpretq_u64_u32(vorrq_u32(out[0], out[1]));
  return (vgetq_lane_u64(any, 0) | vgetq_lane_u64(any, 1)) != 0;
}
#else
template <int K>
NB_INLINE f4 MaddK(f4 a, f4 v, f4 c) { return REX_VMADDFP(a, simde_mm_shuffle_ps(v, v, K * 0x55), c); }
NB_INLINE f4 HalfLess(f4 h, f4 ee) { return REX_VNMSUBFP(h, ee, simde_mm_set1_ps(0.5f)); }
NB_INLINE f4 RootOrZero(f4 sq, f4 root) { return Sel(simde_mm_cmpeq_ps(sq, simde_mm_setzero_ps()), sq, root); }
NB_INLINE f4 Splat(float v) { return simde_mm_set1_ps(v); }
NB_INLINE bool Beyond(const uint8_t* p, f4 centre, float radius) {
  bool any = false;
  for (uint32_t k = 0; k < 6; ++k) {
    const f4 plane = Ld(p + 16 * k), m = Mul(plane, centre);
    any |= (m[0] + m[1]) + (m[2] - plane[3]) > radius;
  }
  return any;
}
#endif
NB_INLINE f4 OfGuest(const PPCVRegister& v) { return NB_SHUF(LdRaw(v.u8), 3, 2, 1, 0); }
// v's x, y, z through the rows of a matrix.
NB_INLINE f4 Through(f4 r0, f4 r1, f4 r2, f4 r3, f4 v) { return MaddK<0>(r0, v, MaddK<1>(r1, v, MaddK<2>(r2, v, r3))); }
NB_INLINE float LF(const uint8_t* p) { return std::bit_cast<float>(L32(p)); }

NB_INLINE bool Ball(PPCContext& __restrict ctx, uint8_t* base, const uint8_t* o, f4& centre, float& radius) {
  const uint8_t* bone = nullptr;
  if (const uint32_t pose = L32(o + 392)) {
    uint32_t model = L32(o + 2240);
    if (model && (model = L32(At(base, model)))) {
      const uint32_t list = L32(At(base, L32(At(base, model + 16)) + 24)), n = list ? At(base, list)[0] : 255;
      if (n != 255) {
        const uint32_t place = L32(At(base, pose + 264)) + n * 64;
        if (place & 15) [[unlikely]] return false;
        bone = At(base, place);
      }
    }
  }
  const bool turned = L32(o + 484) & 0x00200000;
  f4 point = Ld(o + 656);
  [[maybe_unused]] float size = LF(o + 672), scale = LF(o + 2236), zoom = LF(o + 168), more = LF(o + 736);
  if (!bone) {
    ctx.fpscr.disableFlushMode();
    NB_STAY(scale);
    NB_STAY(size);
    radius = (turned ? (scale * zoom) * size : (size * scale) * zoom) * more;
    NB_STAY(radius);
    ctx.fpscr.enableFlushMode();
  } else {
    const f4 m0 = Ld(bone), m1 = Ld(bone + 16), m2 = Ld(bone + 32);
    ctx.fpscr.enableFlushMode();
    const f4 sq = Add(Add(Mul(m0, m0), Mul(m1, m1)), Mul(m2, m2)), guess = REX_VRSQRTEFP(sq);
    f4 root = RootOrZero(sq, Mul(sq, REX_VMADDFP(guess, HalfLess(Mul(sq, Splat(0.5f)), Mul(guess, guess)), guess)));
    NB_STAY(root);
    ctx.fpscr.disableFlushMode();
    NB_STAY(root);
    NB_STAY(scale);
    const float x = root[0], y = root[1], z = root[2], yz = y - z >= 0.0f ? y : z, largest = x - yz >= 0.0f ? x : yz;
    if (turned) {
      radius = (((largest * scale) * zoom) * size) * more;
      NB_STAY(radius);
      ctx.fpscr.enableFlushMode();
      const f4 at = Through(m0, m1, m2, Ld(bone + 48), OfGuest(ctx.v76));
      point = Add(Through(m0, m1, m2, OfGuest(ctx.v77), Sub(point, at)), at);
    } else {
      radius = (((scale * zoom) * size) * largest) * more;
      NB_STAY(radius);
      ctx.fpscr.enableFlushMode();
      point = Mul(point, Splat(largest));
    }
  }
  centre = Through(Ld(o + 240), Ld(o + 256), Ld(o + 272), Ld(o + 288), point);
  return true;
}
}  // namespace nb_scene

// sub_82219B88(object r3): which of the two cameras see the object's ball (bits 0 and 1 of its word at +480); a pulse that runs counts down.
// THE IDEA: the ball as above; the planes four at a time as they lie in memory, where the original copies the six to its stack word by word, with d
// turned round, and makes a dot product of each.
// 88 cycles a call with both cameras to ask, the copy 555 (16 %); 200 and 730 (28 %) for a ball on a bone.
// Not taken over (the copy runs): an object whose pulse runs; an object, a bone not on 16 bytes; the two global words of the test not as they always are.
namespace n_82219B88 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using namespace nb_scene;
  if (!On(nb_scene::OwnId(0x82219B88)) || Off(4403)) [[unlikely]] return false;
  nb_scene::Called<0x82219B88>(s);
  const uint32_t object = ctx.r3.u32;
  uint8_t* const o = At(base, object);
  const uint8_t* const start = At(base, 0x82E1BCB0);  // what the test's bits are added to: zeros
  if ((object & 15) != 0 || (L32(o + 524) << 1) != 0 || (L32(start) | L32(start + 4) | L32(start + 8) | L32(start + 12)) != 0 || ctx.v67.u64[0] != 0xFFFFFFFFu ||
      ctx.v67.u64[1] != 0) [[unlikely]] return nb_scene::Left<0x82219B88>(s);
  f4 centre;
  float radius;
  if (!Ball(ctx, base, o, centre, radius)) [[unlikely]] return nb_scene::Left<0x82219B88>(s);
  uint32_t seen = 0;
  for (uint32_t k = 0; k < 2; ++k)
    if (L32(At(base, 0x82E182A8 + 4 * k)) && !Beyond(At(base, 0x82E182B0 + 168 * k + 72), centre, radius)) seen |= 1u << k;
  if (!s.Note(object + 480, 4)) return true;
  S32(o + 480, seen);
  ::banjo::hot::Card(base, object + 480, 4);
  return true;
}
}  // namespace n_82219B88

// sub_82219FD8(object r3, view r4, scene r5): one more object for the scene's list: an entry of 96 bytes and a matrix from the scene's two pools: the object's
// matrix, its ball, its colour (moved towards white), and a word of flags for each of the two views. r3: the entry.
// THE IDEA: the ball as above; the entry is written once instead of cleared first; the words that both views share are read once.
// 83 cycles a call, the copy 165 (50 %); 196 and 335 (59 %) for a ball on a bone.
// Not taken over (the copy runs): an object whose colour pulses (a sine); object, bone, entry or matrix not on 16 bytes.
namespace n_82219FD8 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using namespace nb_scene;
  if (!On(nb_scene::OwnId(0x82219FD8)) || Off(4404)) [[unlikely]] return false;
  nb_scene::Called<0x82219FD8>(s);
  const uint32_t object = ctx.r3.u32, scene = ctx.r5.u32;
  const uint8_t* const o = At(base, object);
  const uint8_t* const view = At(base, ctx.r4.u32);
  uint8_t* const pools = At(base, scene + 0x140000);
  const uint32_t entries = L32(pools), matrices = L32(pools + 4), entry = scene + entries * 96, matrix = scene + ((matrices + 12288) << 6);
  if (((object | scene) & 15) != 0 || (L32(o + 524) << 1) != 0) [[unlikely]] return nb_scene::Left<0x82219FD8>(s);
  uint8_t* const e = At(base, entry);
  uint8_t* const m = At(base, matrix);
  Prefetch(e);
  Prefetch(m);
  f4 centre;
  float radius;
  if (!Ball(ctx, base, o, centre, radius)) [[unlikely]] return nb_scene::Left<0x82219FD8>(s);
  if (!s.Note(scene + 0x140000, 8) || !s.Note(entry, 96) || !s.Note(matrix, 64)) return true;
  S32(pools, entries + 1);
  S32(pools + 4, matrices + 1);
  ::banjo::hot::Card(base, scene + 0x140000, 8);
  const uint8_t* const w = o + 240;
  const f4 w0 = LdRaw(w), w1 = LdRaw(w + 16), w2 = LdRaw(w + 32), w3 = LdRaw(w + 48);
  StRaw(m, w0), StRaw(m + 16, w1), StRaw(m + 32, w2), StRaw(m + 48, w3);
  ::banjo::hot::Card(base, matrix, 64);
  StRaw(e, simde_mm_setzero_ps());
  S32(e, L32(o + 2240)), S32(e + 4, matrix), S32(e + 8, matrix), S32(e + 12, 1);
  St(e + 16, centre);
  StRaw(e + 32, simde_mm_setzero_ps());
  S32(e + 32, std::bit_cast<uint32_t>(radius));
  ctx.fpscr.disableFlushMode();
  const double strength = double(LF(o + 512));
  for (uint32_t k = 0; k < 16; k += 4) {
    const double less = double(LF(o + 496 + k) - 1.0f);
    S32(e + 48 + k, std::bit_cast<uint32_t>(float(REX_FMADDS_KNOWN(less, strength, 1.0))));
  }
  const float far0 = LF(o + 472), far1 = LF(o + 476);
  const uint32_t hidden = L32(o + 448), follows = L32(o + 460);
  uint32_t both = L32(o + 484);
  StRaw(e + 64, simde_mm_setzero_ps());
  S32(e + 80, ~0u);
  for (uint32_t k = 0; k < 8; k += 4) {
    uint32_t flags = both;
    if (hidden != 0 || L32(o + 452 + k) == 0) flags |= 1024;
    if (L32(o + 464 + k)) {
      S32(e + 60, std::bit_cast<uint32_t>(far0 - far1 >= 0.0f ? far1 : far0));
      flags |= 2080;
    }
    if (L32(view + k) == object) flags |= 32768;
    if (follows && L32(At(base, 0x82E182A8 + k)) == follows) flags |= 0x100000;
    S32(e + 84 + k, flags);
  }
  S32(e + 92, 0);
  ::banjo::hot::Card(base, entry, 96);
  ctx.r3.u64 = entry;
  return true;
}
}  // namespace n_82219FD8

}  // namespace banjo::hand
