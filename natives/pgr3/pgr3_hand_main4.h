// From pgr3-nx's app/src/cpu/hot/pgr3_hand_main4.h (30 December 2026). Reference code, not built: see natives/README.md.
// pgr3-nx perf slice 7 (2026-12-29): hand-written natives of the Main XThread's hottest game functions in the mode without the
// render thread (renut_direct), written anew from what each function computes under the base's natives guide of 27 December
// (docs/hand-and-machine-optimising-guide.md, section 3: at most 80 % of the machine copy's cycles, no restatement of the
// original's steps, the plan before the code). The rules of this tree: pgr3_hand_common.h. Included inside `namespace
// banjo::hand` at the end of banjo_hand_natives.h, after pgr3_hand_main.h (its pgr3wm helpers); no #include lines. hand.txt
// has their lines with the evidence. Each one's in-run A/B target turns it off alone (banjo_renut_ab_target, 3700-3749):
// the copy runs in the off half.
//
// The vector code is NEON. A build for another processor (the PC) declines every call (the copy runs) unless it defines
// PGR3_S7_NEON with simde's NEON names (the standalone test of these natives does: p3check/reports/slice7.md says how).
#pragma once

#if defined(__aarch64__) || defined(PGR3_S7_NEON)
#define PGR3_S7_HAS_NEON 1
#else
#define PGR3_S7_HAS_NEON 0
#endif
// The standalone test on the PC names a file of #defines from the NEON names used here to simde's (and one that undoes them
// at the end of this file): the generated code's own PC stand-ins for a few of those names stay as they are elsewhere.
#if defined(PGR3_S7_NEON_ALIASES)
#include PGR3_S7_NEON_ALIASES
#endif

namespace s7 {

#if PGR3_S7_HAS_NEON
// Four big-endian floats at a host pointer: lane k = guest word k (one byte reversal a word, no lane reversal).
[[gnu::always_inline]] inline float32x4_t Ld4(const uint8_t* p) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p))); }
// The recompiler's vminfp / vmaxfp (rex::ppc::VMinFp / VMaxFp, SSE's minps / maxps): a < b ? a : b and a > b ? a : b, so a
// NaN in either operand and the sign of a zero come out as there.
[[gnu::always_inline]] inline float32x4_t Min(float32x4_t a, float32x4_t b) { return vbslq_f32(vcltq_f32(a, b), a, b); }
[[gnu::always_inline]] inline float32x4_t Max(float32x4_t a, float32x4_t b) { return vbslq_f32(vcgtq_f32(a, b), a, b); }
// Lane k of the result: some lane of mask k is set (four masks of four lanes, three pairwise maxima).
[[gnu::always_inline]] inline uint32x4_t AnyOf4(uint32x4_t m0, uint32x4_t m1, uint32x4_t m2, uint32x4_t m3) {
  return vpmaxq_u32(vpmaxq_u32(m0, m1), vpmaxq_u32(m2, m3));
}
// The first lane of a 4-lane mask that is clear (0 to 3; 4: none).
[[gnu::always_inline]] inline uint32_t FirstClear(uint32x4_t any) {
  const uint64_t clear = vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(vceqzq_u32(any))), 0);
  return clear == 0 ? 4u : uint32_t(__builtin_ctzll(clear)) >> 4;
}
#endif

}  // namespace s7

// ---------------------------------------------------------------------------------------------------------------------
// sub_821629E8 - a collision mesh's triangles and two lists of its edges, against a box round a body: the ones that touch it
// go on the body's contact lists. Main XThread, under sub_82164408 (the cells of the track's grid that the box covers), in
// the copy of sub_8217ACA0 (a car's step). 352 PowerPC instructions; its callees sub_8216E928, sub_8215A6E8 and sub_821606F0
// stay the game's (their copies).
//
// The plan (guide 3.2):
// 1. What it computes. r3 = the mesh M: +8 triangles, +12 and +16 the two edge lists' lengths, +24 the triangles (16 bytes:
//    three words of eight flag bits and a 24-bit vertex number, one more word), then the edges (12 bytes: two such words and
//    one more), first list then second. The vertices: 16 bytes each, *(0x82551FC4) + 16 n. r4 = the body: P at +8448, Q at
//    +8464 (16 bytes each), f1 = r: the box is P -+ (Q + (r, r + 1, r, 0)), lo = v124 and hi = v125. r6 = the lists L: three
//    counts at +0, +4, +8, then triangles at word 3, edges at word 1003 and 2003. r8 = whether a triangle already on L is
//    looked for (sub_8215A6E8), r9 & 1 = no triangles. A triangle whose box (vminfp / vmaxfp of its corners) meets the query
//    box in x, y and z (no lane of (min > hi) | (lo > max), as the original's two vcmpgtfp, vsel, two vmsum4fp, a sum and a
//    compare with 0 say) gets its normal ((c - b) x (a - b) in the original's lane order and rounding: a vmulfp and a fused
//    vnmsubfp), and if sub_8216E928 (the box against the triangle's plane and edges) says 0 it goes on L. An edge whose ends'
//    x and z lie on the box's side (four compares with NaN passing: list 1 a.z <= hi.z, b.z >= lo.z, a.x <= hi.x, b.x >= lo.x;
//    list 2 the same with b.x <= hi.x, a.x >= lo.x) goes on L if sub_821606F0 says 0. The frame words the callees read: r1+96
//    = (P.x, P.y - 1, P.z, P.w), r1+128 = Q + R, r1+208 the triangle (three vertex addresses, its normal at +224, a 0 byte at
//    +240). Nothing else of the frame is read after the return.
// 2. Real calls: no recording exists for PGR3 (the guide's bench is not set up here); the standalone test makes meshes of
//    1 to 70 triangles and edges, boxes that meet 0 to all of them, NaN, infinities, -0 and denormal corners and bounds.
// 3. Where its time goes (console, c2094p_g8 d1/d2/rt1/rt2 pooled, the copy of sub_8217ACA0, 70 samples): 34 on the
//    triangles that are dismissed (a vertex gather, the two vminfp / vmaxfp chains, the vsel / two vmsum4fp (fmul + two faddp
//    each) / vaddfp, an fcmp and the count reloaded: a chain of some 50 instructions a triangle), 19 on the ones that meet
//    the box (sub_8216E928 inlined, the list), none on the edges.
// 4. What is different: four triangles are dismissed by one test, their four masks folded by three pairwise maxima instead
//    of two dot products and a sum each, and the box's w lanes made unable to separate (lo.w = -inf, hi.w = +inf) instead of
//    masked; the edges likewise four at a time.
// 5. Independent: every triangle's test reads only the mesh, the vertices and the box; the callees write only their frames
//    and the append writes L. After a call the next four are tested anew (L could in principle overlap the mesh) and the
//    counts and the vertex table are read again, as the original does after every one.
// 6. Cycles (llvm-mca, Cortex-A57, the Switch build's flags): a dismissed triangle 13.3 cycles (four a pass: 101 instructions,
//    53.3 cycles) against the machine copy's 38.2 (56 instructions; 35.5 in the profiled build): 35 %. A triangle that meets
//    the box costs about what the copy's does (the exact test once more, then the same callee). Weighted by the samples
//    (34 dismissed, 19 meeting): about 62 % of the copy. The edges, four a pass: 11.3 cycles an edge.
// 7. Refuses: nothing. (A PC build without NEON declines every call.)
// 8. Exactness: the min / max are the recompiler's (SSE semantics, same operand order), the compares are vcgtq like vcmpgtfp
//    (the flush mode is on for all code in the Switch build, the same for both). The edge compares are made in single
//    precision on four lanes: the original's are in doubles of its lfs loads, which in the one flush mode read a denormal as
//    a zero (REX_LOAD_D_F64ANY) as the four lanes do, and the bounds are VMX results (never denormal).
// Registers: r1 as the original leaves it; r14-r31, f14-f31, v14-v127 untouched (the original restores them). The volatile
// registers are not reproduced: the one caller (sub_82164408) writes r3-r12 before it reads them and reads no float or
// vector register after the call, and its own caller (sub_8217ACA0) sets r3, r5, f1, f4-f11 before its next call.
// ---------------------------------------------------------------------------------------------------------------------
namespace n_821629E8 {

inline constexpr uint32_t kVertices = 0x82551FC4u;
inline constexpr int kAb = 3700;                    // banjo_renut_tuning.cpp AbName

#if PGR3_S7_HAS_NEON
struct Query {
  uint8_t* base;
  uint32_t vertices;
  float32x4_t lo, hi;  // the box, its w lanes -inf and +inf
};

// The address the original's lvx128 reads a corner from: (table + 16 n) & ~15, n the word's low 24 bits.
[[gnu::always_inline]] inline uint32_t Corner(uint32_t vertices, uint32_t word) { return (vertices + ((word & 0xFFFFFFu) << 4)) & ~15u; }

// All-ones lanes where the triangle at rec and the box are apart (vcmpgtfp (min > hi) | (lo > max)).
[[gnu::always_inline]] inline uint32x4_t Apart(const Query& q, uint32_t rec) {
  const uint32_t w0 = pgr3::LdW(q.base, rec), w1 = pgr3::LdW(q.base, rec + 4u), w2 = pgr3::LdW(q.base, rec + 8u);
  const float32x4_t a = s7::Ld4(::banjo::hot::Raw(q.base, Corner(q.vertices, w0)));
  const float32x4_t b = s7::Ld4(::banjo::hot::Raw(q.base, Corner(q.vertices, w1)));
  const float32x4_t c = s7::Ld4(::banjo::hot::Raw(q.base, Corner(q.vertices, w2)));
  // vminfp v11,v12,v0 / vminfp v12,v11,v13 and the vmaxfp pair: (word 0, word 1), then word 2.
  const float32x4_t lo3 = s7::Min(s7::Min(a, b), c), hi3 = s7::Max(s7::Max(a, b), c);
  return vorrq_u32(vcgtq_f32(lo3, q.hi), vcgtq_f32(q.lo, hi3));
}

// Four triangles (records at r, host memory; the vertex table at vt = the host's (table & ~15)): lane k all-ones when
// triangle k is apart from the box FOR CERTAIN. The corners' boxes come from fminq / fmaxq, one instruction each (the
// original's minps / maxps form takes two: a compare and a select). They agree wherever a lane has no NaN; where a corner is
// a NaN they give a NaN, which separates nothing, while the original's may still separate the triangle by its other corners:
// such a lane says "maybe", and Apart() decides it. The four masks are folded by three pairwise maxima, the w lanes cannot
// separate (lo.w = -inf, hi.w = +inf), and one test dismisses all four.
[[gnu::always_inline]] inline uint32x4_t SurelyApart4(const uint8_t* r, const uint8_t* vt, float32x4_t lo, float32x4_t hi) {
  auto one = [&](const uint8_t* rec) {
    uint32_t w[3];
    std::memcpy(w, rec, 12);
    const float32x4_t a = s7::Ld4(vt + ((__builtin_bswap32(w[0]) & 0xFFFFFFu) << 4));
    const float32x4_t b = s7::Ld4(vt + ((__builtin_bswap32(w[1]) & 0xFFFFFFu) << 4));
    const float32x4_t c = s7::Ld4(vt + ((__builtin_bswap32(w[2]) & 0xFFFFFFu) << 4));
    const float32x4_t lo3 = vminq_f32(vminq_f32(a, b), c), hi3 = vmaxq_f32(vmaxq_f32(a, b), c);
    return vorrq_u32(vcgtq_f32(lo3, hi), vcgtq_f32(lo, hi3));
  };
  return s7::AnyOf4(one(r), one(r + 16), one(r + 32), one(r + 48));
}
#endif

// The triangle at rec met the box: its normal, sub_8216E928, and the list. false: the guard's logged run stopped.
template <class C, class S>
[[gnu::noinline]] inline bool Touch(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t sp, uint32_t vertices, uint32_t rec,
                                    uint32_t list, bool look) {
  const uint32_t w0 = pgr3::LdW(base, rec) & 0xFFFFFFu, w1 = pgr3::LdW(base, rec + 4u) & 0xFFFFFFu, w2 = pgr3::LdW(base, rec + 8u) & 0xFFFFFFu;
  const uint32_t a0 = vertices + (w0 << 4), a1 = vertices + (w1 << 4), a2 = vertices + (w2 << 4);
  // The normal as the original computes it, in the recompiler's vector layout and operations: e1 = c - b, e0 = a - b,
  // e0.yzx * e1.zxy - e0.zxy * e1.yzx (vpermwi 135 / 99, vmulfp128, vnmsubfp: one rounding for the product and the difference).
  const simde__m128i ra = REX_BSWAP128(simde_mm_load_si128((const simde__m128i*)REX_RAW_ADDR(a0 & ~15u)));
  const simde__m128i rb = REX_BSWAP128(simde_mm_load_si128((const simde__m128i*)REX_RAW_ADDR(a1 & ~15u)));
  const simde__m128i rc = REX_BSWAP128(simde_mm_load_si128((const simde__m128i*)REX_RAW_ADDR(a2 & ~15u)));
  const simde__m128 e1 = simde_mm_sub_ps(simde_mm_castsi128_ps(rc), simde_mm_castsi128_ps(rb));
  const simde__m128 e0 = simde_mm_sub_ps(simde_mm_castsi128_ps(ra), simde_mm_castsi128_ps(rb));
  const simde__m128 p = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(e1), 0x78));
  const simde__m128 q = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(e1), 0x9C));
  const simde__m128 r = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(e0), 0x9C));
  const simde__m128 t = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(e0), 0x78));
  const simde__m128 n = REX_VNMSUBFP(t, q, simde_mm_mul_ps(r, p));
  // The triangle for sub_8216E928 at r1+208: its corners' addresses, the normal at +224 (16 guest bytes), a 0 byte at +240.
  {
    alignas(16) uint8_t g[16];
    simde_mm_store_si128((simde__m128i*)g, REX_BSWAP128(simde_mm_castps_si128(n)));
    if (!pgr3wm::WBytes(s, base, sp + 224u, g, 16)) [[unlikely]] return false;
  }
  if (!pgr3wm::W32(s, base, sp + 208u, a0)) [[unlikely]] return false;
  if (!pgr3wm::W32(s, base, sp + 212u, a1)) [[unlikely]] return false;
  if (!pgr3wm::W32(s, base, sp + 216u, a2)) [[unlikely]] return false;
  if (!s.Note(sp + 240u, 1)) [[unlikely]] return false;
  *::banjo::hot::Raw(base, sp + 240u) = 0;
  ctx.r1.u32 = sp;
  ctx.r3.u64 = sp + 208u;
  ctx.r4.u64 = sp + 96u;
  ctx.r5.u64 = sp + 128u;
  C::sub_8216E928(ctx, base, s);
  if (s.Stopped()) return false;
  if ((ctx.r3.u32 & 0xFFu) != 0) return true;
  if (look) {
    ctx.r3.u64 = list;
    ctx.r4.u64 = rec;
    C::sub_8215A6E8(ctx, base, s);
    if (s.Stopped()) return false;
    if ((ctx.r3.u32 & 0xFFu) != 0) return true;
  }
  const uint32_t count = pgr3::LdW(base, list);
  if (!pgr3wm::W32C(s, base, list + ((count + 3u) << 2), rec)) [[unlikely]] return false;
  return pgr3wm::W32C(s, base, list, pgr3::LdW(base, list) + 1u);
}

// An edge passed the box test: sub_821606F0, and the list (the count at list + 4 * which, the entries from word 1003 or 2003).
template <class C, class S>
[[gnu::noinline]] inline bool Edge(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t sp, uint32_t rec, uint32_t list, uint32_t which) {
  ctx.r1.u32 = sp;
  ctx.r3.u64 = rec;
  ctx.r4.u64 = sp + 96u;
  ctx.r5.u64 = sp + 128u;
  C::sub_821606F0(ctx, base, s);
  if (s.Stopped()) return false;
  if ((ctx.r3.u32 & 0xFFu) != 0) return true;
  const uint32_t at = list + 4u * which;
  const uint32_t count = pgr3::LdW(base, at);
  if (!pgr3wm::W32C(s, base, list + ((count + 1000u * which + 3u) << 2), rec)) [[unlikely]] return false;
  return pgr3wm::W32C(s, base, at, pgr3::LdW(base, at) + 1u);
}

// The edge lists' box: hi.z, lo.z, hi.x, lo.x as the original loads them into f31, f29, f30, f28.
struct Bounds {
  float hz, lz, hx, lx;
};
// One edge as the original compares it: the ends' words loaded as its lfs are (REX_LOAD_D_F64ANY: in the Switch build's one
// flush mode a denormal reads as a zero, as the four-lane compares see it), then compared. second: the second list's x tests
// (b.x against hi.x, a.x against lo.x).
[[gnu::always_inline]] inline bool EdgeMeets(uint8_t* base, const Bounds& k, uint32_t a, uint32_t b, bool second) {
  const double az = REX_LOAD_D_F64ANY(a, 8), bz = REX_LOAD_D_F64ANY(b, 8);
  const double ax = REX_LOAD_D_F64ANY(a, 0), bx = REX_LOAD_D_F64ANY(b, 0);
  if (double(k.hz) < az || double(k.lz) > bz) return false;
  return second ? !(double(k.hx) < bx || double(k.lx) > ax) : !(double(k.hx) < ax || double(k.lx) > bx);
}

// One edge list: n edges of 12 bytes from rec(j) (the mesh's counts are read again for each, as the original's address does).
template <class C, class S>
[[gnu::always_inline]] inline bool EdgeList(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t sp, uint32_t mesh, uint32_t list,
                                            const Bounds& k, uint32_t which) {
  const uint32_t len_at = mesh + (which == 1u ? 12u : 16u);
  uint32_t vertices = pgr3::LdW(base, kVertices);
  // The address of edge j: mesh + 24 + 16 * triangles (+ 12 * the first list's length for the second) + 12 j.
  auto first = [&]() {
    uint32_t at = mesh + 24u + (pgr3::LdW(base, mesh + 8u) << 4);
    if (which == 2u) at += 12u * pgr3::LdW(base, mesh + 12u);
    return at;
  };
  uint32_t start = first();
  int32_t n = int32_t(pgr3::LdW(base, len_at));
  int32_t j = 0;
  auto end = [&](uint32_t w) { return vertices + ((w << 4) & 0x0FFFFFF0u); };
#if PGR3_S7_HAS_NEON
  {
    const float32x4_t hz = vdupq_n_f32(k.hz), lz = vdupq_n_f32(k.lz), hx = vdupq_n_f32(k.hx), lx = vdupq_n_f32(k.lx);
    while (j + 4 <= n) {
      // Four edges: their ends' z and x gathered a lane each, byte-reversed once, four compares and one test for all four.
      uint32x4_t az = vdupq_n_u32(0), bz = az, ax = az, bx = az;
      uint32_t ea[4], eb[4];
      for (int e = 0; e < 4; ++e) {
        const uint32_t rec = start + 12u * uint32_t(j + e);
        ea[e] = end(pgr3::LdW(base, rec)), eb[e] = end(pgr3::LdW(base, rec + 4u));
      }
#define PGR3_S7_GATHER(e)                                                                         \
  az = vld1q_lane_u32((const uint32_t*)::banjo::hot::Raw(base, ea[e] + 8u), az, e);              \
  bz = vld1q_lane_u32((const uint32_t*)::banjo::hot::Raw(base, eb[e] + 8u), bz, e);              \
  ax = vld1q_lane_u32((const uint32_t*)::banjo::hot::Raw(base, ea[e]), ax, e);                   \
  bx = vld1q_lane_u32((const uint32_t*)::banjo::hot::Raw(base, eb[e]), bx, e);
      PGR3_S7_GATHER(0) PGR3_S7_GATHER(1) PGR3_S7_GATHER(2) PGR3_S7_GATHER(3)
#undef PGR3_S7_GATHER
      const float32x4_t fz = vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u32(az)));
      const float32x4_t gz = vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u32(bz)));
      const float32x4_t fx = vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u32(ax)));
      const float32x4_t gx = vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u32(bx)));
      const float32x4_t upper = which == 1u ? fx : gx, lower = which == 1u ? gx : fx;
      const uint32x4_t out = vorrq_u32(vorrq_u32(vcltq_f32(hz, fz), vcgtq_f32(lz, gz)), vorrq_u32(vcltq_f32(hx, upper), vcgtq_f32(lx, lower)));
      if (vminvq_u32(out) != 0) [[likely]] {
        j += 4;
        continue;
      }
      j += int32_t(s7::FirstClear(out));
      if (!Edge<C>(ctx, base, s, sp, start + 12u * uint32_t(j), list, which)) [[unlikely]] return false;
      ++j;
      vertices = pgr3::LdW(base, kVertices);
      start = first();
      n = int32_t(pgr3::LdW(base, len_at));
    }
  }
#endif
  for (; j < n; ++j) {
    const uint32_t rec = start + 12u * uint32_t(j);
    if (!EdgeMeets(base, k, end(pgr3::LdW(base, rec)), end(pgr3::LdW(base, rec + 4u)), which == 2u)) continue;
    if (!Edge<C>(ctx, base, s, sp, rec, list, which)) [[unlikely]] return false;
    vertices = pgr3::LdW(base, kVertices);
    start = first();
    n = int32_t(pgr3::LdW(base, len_at));
  }
  return true;
}

template <class C, class S>
inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(kN821629E8)) [[unlikely]] return false;
#if !PGR3_S7_HAS_NEON
  return false;
#else
  if (::banjo::renut_gpu::g_ab_off_plain == kAb) [[unlikely]] return false;
  s.Hand(kN821629E8, 1);
  const uint32_t mesh = ctx.r3.u32, body = ctx.r4.u32, list = ctx.r6.u32;
  const bool look = (ctx.r8.u32 & 0xFFu) != 0, no_triangles = (ctx.r9.u32 & 1u) != 0;
  const uint32_t sp0 = ctx.r1.u32, sp = sp0 - 448u;  // stwu r1,-448(r1)

  // The box. R = (r, r + 1, r, 0) as the original stores and reloads it (stfs: single rounding of f1; fadds), Q + R and the
  // box lo = P - (Q + R), hi = P + (Q + R) with vaddfp / vsubfp; v127 = (1, 1, 1, 0) and its 0.0 are the constants at
  // 0x8200084C / 0x82000850.
  const uint32_t one_bits = REX_RO_CFG_U32(0x8200084C, 0x3F800000u, REX_LOAD_D_U32(0x82000000u, 2124));
  const uint32_t zero_bits = REX_RO_CFG_U32(0x82000850, 0x0u, REX_LOAD_D_U32(0x82000000u, 2128));
  // The sum the original compares with 0 counts the set lanes only while these are 1.0 and 0.0 (read-only image words).
  if (one_bits != 0x3F800000u || zero_bits != 0u) [[unlikely]] return false;
  const double one = rex::ppc::SingleToDoublePure(one_bits);
  const float r = rex::ppc::DoubleToSingleAnyMode(ctx.f1.f64);
  const float r1 = float(REX_FADDS_L(ctx.f1.f64, one));
  const float32x4_t rv = {r, r1, r, std::bit_cast<float>(rex::ppc::QuietSingleBits(zero_bits))};
  const uint8_t* const body_p = ::banjo::hot::Raw(base, body + 8448u);
  const float32x4_t P = s7::Ld4(::banjo::hot::Raw(base, (body + 8448u) & ~15u));
  const float32x4_t Qv = s7::Ld4(::banjo::hot::Raw(base, body + 8464u));           // ld / std to r1+80, lvx128 back
  const float32x4_t ext = vaddq_f32(Qv, rv);
  const float32x4_t P2 = s7::Ld4(body_p);  // the doublewords at +8448 through r1+80 (unaligned ld)
  Query q;
  q.base = base;
  q.lo = vsubq_f32(P, ext);
  q.hi = vaddq_f32(P2, ext);

  // The frame words the callees read: r1+96 = (P.x, P.y - 1, P.z, P.w), r1+128 = Q + R; the back chain.
  {
    bool chained = true;
    REX_CHAIN_STORE(chained = pgr3wm::W32(s, base, sp, sp0));
    if (!chained) [[unlikely]] return true;
    const uint32_t py = pgr3::LdW(base, body + 8452u);
    const float py1 = rex::ppc::DoubleToSingleAnyMode(REX_FSUBS_KNOWN(rex::ppc::SingleToDoublePure(py), one));
    alignas(16) uint8_t g[32];
    std::memcpy(g, body_p, 16);
    const uint32_t py1b = __builtin_bswap32(std::bit_cast<uint32_t>(py1));
    std::memcpy(g + 4, &py1b, 4);
    vst1q_u8(g + 16, vrev32q_u8(vreinterpretq_u8_f32(ext)));
    if (!pgr3wm::WBytes(s, base, sp + 96u, g, 16)) [[unlikely]] return true;
    if (!pgr3wm::WBytes(s, base, sp + 128u, g + 16, 16)) [[unlikely]] return true;
  }
  const Bounds k{vgetq_lane_f32(q.hi, 2), vgetq_lane_f32(q.lo, 2), vgetq_lane_f32(q.hi, 0), vgetq_lane_f32(q.lo, 0)};
  const float inf = std::bit_cast<float>(0x7F800000u);
  q.lo = vsetq_lane_f32(-inf, q.lo, 3);
  q.hi = vsetq_lane_f32(inf, q.hi, 3);

  // The triangles, four a test. The fast test reads the records and the corners through host pointers (base + guest address,
  // offsets added on the host): the same bytes as the original's 32-bit addresses wherever no group of records and no corner
  // offset (at most 0x0FFFFFF0) reaches 0xE0000000 (the PC's physical-memory window; a wrap past 4 GB beyond it). Elsewhere
  // (never in play: the mesh and the table are heap blocks) each triangle takes the original's own arithmetic in Apart().
  if (!no_triangles) {
    const uint32_t first = mesh + 24u;
    // The last triangle a group of four may start at: four left, and the records and the corners below 0xE0000000.
    const int64_t below = first + 64u <= 0xE0000000u ? (int64_t(0xE0000000u) - 64 - first) / 16 : -1;
    int32_t n, last;
    const uint8_t* vt;
    auto read = [&]() {  // what the original reads again after a triangle that met the box: the table and the count
      q.vertices = pgr3::LdW(base, kVertices);
      n = int32_t(pgr3::LdW(base, mesh + 8u));
      const uint32_t table = q.vertices & ~15u;
      vt = ::banjo::hot::Raw(base, table);
      last = uint64_t(table) + 0x10000000u <= 0xE0000000u ? int32_t(std::min<int64_t>(int64_t(n) - 4, below)) : -1;
    };
    read();
    int32_t i = 0;
    while (i < n) {
      if (i <= last) [[likely]] {
        const uint8_t* const r = ::banjo::hot::Raw(base, first + 16u * uint32_t(i));
        __builtin_prefetch(r + 256);
        const uint32x4_t sure = SurelyApart4(r, vt, q.lo, q.hi);
        if (vminvq_u32(sure) != 0) [[likely]] {
          i += 4;
          continue;
        }
        i += int32_t(s7::FirstClear(sure));  // the ones before it are apart
      }
      const uint32_t at = first + 16u * uint32_t(i);
      if (vmaxvq_u32(Apart(q, at)) != 0) {
        ++i;
        continue;
      }
      if (!Touch<C>(ctx, base, s, sp, q.vertices, at, list, look)) [[unlikely]] return true;
      ++i;
      read();
    }
  }

  // The edges.
  if (!EdgeList<C>(ctx, base, s, sp, mesh, list, k, 1u)) [[unlikely]] return true;
  if (!EdgeList<C>(ctx, base, s, sp, mesh, list, k, 2u)) [[unlikely]] return true;
  ctx.r1.u32 = sp0;
  return true;
#endif
}

}  // namespace n_821629E8


// ---------------------------------------------------------------------------------------------------------------------
// sub_82279B78 - draws a list of instanced meshes: the entries are grouped by their key, and each group is one draw with
// a vertex and a pixel shader constant block of its instances. Main XThread, from sub_8227A3B8, once a list (the game's
// own instanced objects of the track: about a fifth of the frame's draws in the race). 528 PowerPC instructions; its
// callees stay the game's: sub_82278508, sub_82279A70 (the mesh of a key), sub_8226ED68 / sub_8226ED40 (a stream on or
// off), the static switches' constructor and registration (sub_8219A8E0, sub_82478F18) and Direct3D's setters, constant
// blocks, streams and draw (sub_823CA9D8, 823CA578, 823CA208, 823D8E08, 823CDE30, 823CDD90, 823D3F80: the renderer's
// hooks).
//
// The plan (guide 3.2):
// 1. What it computes. r3 = the scene part S (+4 and +8 two counters, +1040 a stream object, +1044 / +1048 two vertex
//    declarations), r4 = the mesh table T, r5 = the entries E (8 bytes: a key, a geometry G), r6 = their number N, r7 = the
//    instance records R (128 bytes; the key's bits 1-12 pick one: +0 three matrix rows, +76 twelve 16-bit floats, +100 a
//    float, +120 an unsigned, +124 flags). From entry i the following ones whose keys agree in bits 12-31 join it (up to
//    G+48 of them, and none when R's flag 0x20000000 is set, the static switch A's byte is set or i is the last). For each
//    group: its mesh M = sub_82279A70(T, key bits 23-30, record); if M: the declaration, vertex and pixel shaders it needs
//    (three cases by M+20 and the flag; set through the setters only when the device cache at 0x82511CAC differs), then
//    vertex constants from register 52, 64 bytes an instance (the matrix rows as they lie, then (float(+120), float(G+56),
//    +100, +100)), pixel constants from register 20, 48 bytes an instance (the twelve halves as floats), the streams, the
//    stream object on or off as the flag changes, and the draw (primitive G+32, start G+52 * (n - 1) + G+60). Before the
//    groups and after them four bit fields of the device's words +16, +24, +56, +64 are set and cleared as the original does.
// 2. Real calls: no recordings exist for PGR3; the standalone test makes lists of 1 to 60 entries in groups of 1 to 8, with
//    random keys, flags, meshes (0 among them), both switches made or not, and stand-ins for the hooks that record each call.
// 3. Where its time goes (console, the window, 64 samples = 0.77 ms a frame): 24 in the vertex-constant loop, 22 of them on
//    the first load of the record (its first cache line: a miss for every instance), 10 in the pixel-constant loop (lvlx /
//    lvrx pairs and the lanes' unpack), 30 in the group's bookkeeping: the frame words it reloads after every call (20 of them
//    hold constant addresses), the three field extracts an entry of the scan, the calls' set-up.
// 4. What is different: the records of a group and of the next entries are asked for while the group is set up (the calls in
//    between hide the misses); an instance's matrix rows are copied as they lie (the original byte-swaps them in and out);
//    the twelve halves are three vector conversions; the cards of a constant block are marked once; the scan compares a key
//    under one mask; the state lives in registers, the frame is never written.
// 5. Independent: the instances of a group (a record read, a block slot written). The groups are ordered by their calls.
// 6. Cycles (llvm-mca, Cortex-A57, the Switch build's flags), an instance: the vertex constants 16.5 cycles (29 instructions)
//    against the copy's 31.7 (63), the pixel constants 20.3 (49) against 60.2 (123): 40 %, and the record's miss (a third of
//    the function's samples) asked for ahead, which the count does not see.
// 7. Refuses, before anything is written: R not on 16 bytes (the original's lvlx of +100 / +120 would then read part of a
//    word), or R reaching 0xE0000000. Neither happens: R is a heap block.
// 8. Exactness: vcfux is UCVTF on the Switch (round to nearest, the vector unit's mode); G+56 goes through a double as the
//    original's fcfid / frsp; the halves as the recompiler's UnpackHalf (no infinity, no NaN, a denormal half is a signed
//    zero); every store at the address the original's stvx gives (aligned down); a card for every page written. The five
//    argument words the original keeps in its caller's frame (r1+20 to r1+52 at the entry) are written as there: they are
//    above the stack pointer and outlive the call. The rest of its frame is dead after the return and is not written.
// Registers: r1 as the original leaves it; r14-r31 untouched (the original restores them). The volatile registers are not
// reproduced: the one caller (sub_8227A3B8) sets r3 and calls sub_822777C8, which reads r3 alone.
// ---------------------------------------------------------------------------------------------------------------------
namespace n_82279B78 {

inline constexpr int kAb = 3701;                     // banjo_renut_tuning.cpp AbName
inline constexpr uint32_t kMode = 0x8278C54Cu;
inline constexpr uint32_t kDevice = 0x8259B328u;
inline constexpr uint32_t kInit = 0x8278CCD8u;       // -13096(r19): bit 0 switch A made, bit 1 switch B
inline constexpr uint32_t kSwitchA = 0x8278CCC8u, kSwitchB = 0x8278CCD0u;  // r17, r18; their byte +4
inline constexpr uint32_t kNameA = 0x820BC5F4u, kNameB = 0x820BC608u;      // r4 of sub_8219A8E0
inline constexpr uint32_t kExitA = 0x824EC908u, kExitB = 0x824EC8F0u;      // r3 of sub_82478F18
inline constexpr uint32_t kCache = 0x82511CACu;      // r26: +8 vertex shader, +16 pixel shader, +20 declaration
inline constexpr uint32_t kPrimitives = 0x820BC42Cu, kStrides = 0x82523468u;  // r16, r15
// The shader holders the original's frame words 124 to 176 point at; their word +8 is the shader.
inline constexpr uint32_t kVsFlagged = 0x8278CD84u, kPsFlagged[2] = {0x8278CF04u, 0x8278CF1Cu};  // [mode == 2]
inline constexpr uint32_t kVsSwitchB = 0x8278CD24u, kVsPlain = 0x8278CD3Cu, kPsPlain[2] = {0x8278CE44u, 0x8278CE5Cu};
inline constexpr uint32_t kVsOther = 0x8278CD9Cu;
inline constexpr uint32_t kPsOther[3][2] = {{0x8278CE74u, 0x8278CE8Cu}, {0x8278CEA4u, 0x8278CEBCu}, {0x8278CED4u, 0x8278CEECu}};
inline constexpr uint32_t kFlag = 0x20000000u;       // record +124: no group, the flagged shaders, the stream object on

// A device word's or the cache's doubleword, read, changed and written back with its card.
template <class S>
[[gnu::always_inline]] inline bool D64(S& s, uint8_t* base, uint32_t a, uint64_t v) {
  if (!s.Note(a, 8)) [[unlikely]] return false;
  const uint64_t b = __builtin_bswap64(v);
  std::memcpy(::banjo::hot::Raw(base, a), &b, 8);
  ::banjo::hot::Card(base, a, 8);
  return true;
}
// The four bit fields of the device's words (r12's rotated masks, as the original builds them).
inline constexpr uint64_t kSet56 = __builtin_rotateleft64(255ull, 43) & 0xFFFFF80000000000ull;
inline constexpr uint64_t kKeep16 = __builtin_rotateleft64(uint64_t(-256), 43);
inline constexpr uint64_t kSet64 = __builtin_rotateleft64(63ull, 53) & 0xFFE0000000000000ull;
inline constexpr uint64_t kKeep24 = __builtin_rotateleft64(uint64_t(-64), 53);

// A setter called only when the cache's word differs (Set: 0 sub_823CA9D8 at +20, 1 sub_823CA578 at +8, 2 sub_823CA208 at +16).
template <int Set, class C, class S>
[[gnu::always_inline]] inline bool Setter(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t sp, uint32_t value) {
  constexpr uint32_t at = kCache + (Set == 0 ? 20u : Set == 1 ? 8u : 16u);
  if (pgr3::LdW(base, at) == value) return true;
  ctx.r1.u32 = sp;
  ctx.r3.u64 = pgr3::LdW(base, kDevice);
  ctx.r4.u64 = value;
  if constexpr (Set == 0) C::sub_823CA9D8(ctx, base, s);
  else if constexpr (Set == 1) C::sub_823CA578(ctx, base, s);
  else C::sub_823CA208(ctx, base, s);
  if (s.Stopped()) return false;
  return pgr3wm::W32C(s, base, at, value);
}

// A static switch made the first time (sub_8219A8E0 builds it, sub_82478F18 registers its end), bit = its bit of kInit.
template <class C, class S>
[[gnu::noinline, gnu::cold]] inline bool Make(PPCContext& __restrict ctx, uint8_t* base, S& s, uint32_t sp, uint32_t flags, uint32_t bit,
                                             uint32_t object, uint32_t name, uint32_t exit) {
  if (!pgr3wm::W32C(s, base, kInit, flags | bit)) [[unlikely]] return false;
  ctx.r1.u32 = sp;
  ctx.r3.u64 = object;
  ctx.r4.u64 = name;
  ctx.r5.u64 = 0;
  C::sub_8219A8E0(ctx, base, s);
  if (s.Stopped()) return false;
  ctx.r3.u64 = exit;
  C::__imp__sub_82478F18(ctx, base, s);  // the original calls the implementation (past any hook)
  return !s.Stopped();
}

// A constant block of n bytes from ea (on 16 bytes) as one host range: where it neither wraps past 4 GB nor reaches across
// 0xE0000000 (the PC's physical window, where a guest address and the host's differ by a page), else null and each 16-byte
// slot is placed by its own address, as the original's stvx are.
[[gnu::always_inline]] inline uint8_t* Block(uint8_t* base, uint32_t ea, uint32_t n) {
  const uint64_t end = uint64_t(ea) + n;
  return end <= 0x100000000ull && (end <= 0xE0000000ull || ea >= 0xE0000000u) ? ::banjo::hot::Raw(base, ea) : nullptr;
}
// One 16-byte slot at guest ea (host at, or null: by ea), guest bytes as they are to be stored.
template <class S>
[[gnu::always_inline]] inline bool Put16(S& s, uint8_t* base, uint8_t* at, uint32_t ea, const uint8_t* bytes) {
  if (!s.Note(ea, 16)) [[unlikely]] return false;
  std::memcpy(at ? at : ::banjo::hot::Raw(base, ea), bytes, 16);
  return true;
}

#if PGR3_S7_HAS_NEON
// The recompiler's UnpackHalf (rex/ppc/half_vec.h) on four native halves: the 360's halves have no infinity and no NaN.
[[gnu::always_inline]] inline uint32x4_t Halves(uint16x4_t h) {
  const uint32x4_t mag = vshll_n_u16(vand_u16(h, vdup_n_u16(0x7FFF)), 13);
  const uint32x4_t sign = vandq_u32(vshll_n_u16(h, 16), vdupq_n_u32(0x80000000u));
  const uint32x4_t normal = vcgeq_u32(mag, vdupq_n_u32(0x00800000u));
  return vorrq_u32(vandq_u32(vaddq_u32(mag, vdupq_n_u32(0x38000000u)), normal), sign);
}
// Big-endian guest words of a native one.
[[gnu::always_inline]] inline uint8x16_t Be(uint32x4_t v) { return vrev32q_u8(vreinterpretq_u8_u32(v)); }
#endif

template <class C, class S>
inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(kN82279B78)) [[unlikely]] return false;
#if !PGR3_S7_HAS_NEON
  return false;
#else
  if (::banjo::renut_gpu::g_ab_off_plain == kAb) [[unlikely]] return false;
  const uint32_t scene = ctx.r3.u32, table = ctx.r4.u32, entries = ctx.r5.u32, count = ctx.r6.u32, records = ctx.r7.u32;
  if (count != 0 && ((records & 15u) != 0 || uint64_t(records) + 0x40000u > 0xE0000000ull)) [[unlikely]] return false;
  s.Hand(kN82279B78, 1);
  const uint32_t sp0 = ctx.r1.u32, sp = sp0 - 368u;  // stwu r1,-368(r1)
  // The arguments in the caller's frame, before the count is
  // looked at: they outlive the call.
  if (!pgr3wm::W32(s, base, sp0 + 20u, scene) || !pgr3wm::W32(s, base, sp0 + 28u, table) || !pgr3wm::W32(s, base, sp0 + 36u, entries) ||
      !pgr3wm::W32(s, base, sp0 + 44u, count) || !pgr3wm::W32(s, base, sp0 + 52u, records)) [[unlikely]]
    return true;
  if (count == 0) return true;  // cmplwi r31,0; beq: nothing more
  {
    bool chained = true;
    REX_CHAIN_STORE(chained = pgr3wm::W32(s, base, sp, sp0));
    if (!chained) [[unlikely]] return true;
  }
  const uint8_t* const rec_host = ::banjo::hot::Raw(base, records);
  const bool mode2 = int32_t(pgr3::LdW(base, kMode)) == 2;  // the frame's byte 80
  ctx.r1.u32 = sp;
  ctx.r3.u64 = table;
  C::sub_82278508(ctx, base, s);
  if (s.Stopped()) return true;
  {
    uint32_t dev = pgr3::LdW(base, kDevice);
    if (!D64(s, base, dev + 56u, pgr3::LdD(base, dev + 56u) | kSet56)) [[unlikely]] return true;
    if (!D64(s, base, dev + 16u, pgr3::LdD(base, dev + 16u) & kKeep16)) [[unlikely]] return true;
    dev = pgr3::LdW(base, kDevice);
    if (!D64(s, base, dev + 64u, pgr3::LdD(base, dev + 64u) | kSet64)) [[unlikely]] return true;
    if (!D64(s, base, dev + 24u, pgr3::LdD(base, dev + 24u) & kKeep24)) [[unlikely]] return true;
  }
  ctx.r1.u32 = sp;
  ctx.r3.u64 = pgr3::LdW(base, scene + 1040u);
  ctx.r4.u64 = 1;
  C::sub_8226ED68(ctx, base, s);
  if (s.Stopped()) return true;
  bool stream_on = true;  // the frame's byte 81

  for (uint32_t first = 0; first < count;) {
    const uint32_t at = entries + 8u * first;
    const uint32_t key = pgr3::LdW(base, at), geo = pgr3::LdW(base, at + 4u);
    const uint32_t rec = records + ((key << 6) & 0x3FF80u);
    uint32_t flags = pgr3::LdW(base, kInit);
    if ((flags & 1u) == 0) [[unlikely]]
      if (!Make<C>(ctx, base, s, sp, flags, 1u, kSwitchA, kNameA, kExitA)) return true;
    // The group: the entries after it whose keys agree in bits 12-31 (the original's three fields), G+48 at most.
    uint32_t n = 1;
    if ((pgr3::LdW(base, rec + 124u) & kFlag) == 0 && pgr3::LdB(base, kSwitchA + 4u) == 0 && first != count - 1u) {
      uint32_t most = pgr3::LdW(base, geo + 48u);
      if (most > count - first) most = count - first;
      const uint32_t end = entries + 8u * (most + first);
      for (uint32_t p = at + 8u; p != end && ((pgr3::LdW(base, p) ^ key) & 0xFFFFF000u) == 0; p += 8u) ++n;
    }
    // Ask for the records the constant loops read (this group's) and the next group's first ones: the calls below take
    // longer than the misses.
    {
      const uint32_t ahead = std::min<uint64_t>(uint64_t(first) + n + 4u, count);
      for (uint32_t k = first + 1u; k < ahead; ++k) {
        const uint8_t* const r = rec_host + ((pgr3::LdW(base, entries + 8u * k) << 6) & 0x3FF80u);
        __builtin_prefetch(r), __builtin_prefetch(r + 64);
      }
      __builtin_prefetch(::banjo::hot::Raw(base, rec));
    }
    ctx.r1.u32 = sp;
    ctx.r3.u64 = table;
    ctx.r4.u64 = (key >> 23) & 0xFFu;
    ctx.r5.u64 = rec;
    C::sub_82279A70(ctx, base, s);
    if (s.Stopped()) return true;
    const uint32_t mesh = ctx.r3.u32;
    if (mesh != 0) {
      // The shaders.
      uint32_t ps = 0;
      bool set_ps = true;
      if ((pgr3::LdW(base, mesh + 20u) & ~1u) == 0) {
        if (!Setter<0, C>(ctx, base, s, sp, pgr3::LdW(base, scene + 1044u))) [[unlikely]] return true;
        if (pgr3::LdW(base, rec + 124u) & kFlag) {
          if (!Setter<1, C>(ctx, base, s, sp, pgr3::LdW(base, kVsFlagged + 8u))) [[unlikely]] return true;
          ps = pgr3::LdW(base, kPsFlagged[mode2] + 8u);
        } else {
          flags = pgr3::LdW(base, kInit);
          if ((flags & 2u) == 0) [[unlikely]]
            if (!Make<C>(ctx, base, s, sp, flags, 2u, kSwitchB, kNameB, kExitB)) return true;
          const bool b = (key >> 31) != 0 && pgr3::LdB(base, kSwitchB + 4u) == 0;
          if (!Setter<1, C>(ctx, base, s, sp, pgr3::LdW(base, (b ? kVsSwitchB : kVsPlain) + 8u))) [[unlikely]] return true;
          const uint32_t counter = scene + (b ? 4u : 8u);
          if (!pgr3wm::W32C(s, base, counter, pgr3::LdW(base, counter) + n)) [[unlikely]] return true;
          ps = pgr3::LdW(base, kPsPlain[mode2] + 8u);
        }
      } else {
        if (!Setter<0, C>(ctx, base, s, sp, pgr3::LdW(base, scene + 1048u))) [[unlikely]] return true;
        if (!Setter<1, C>(ctx, base, s, sp, pgr3::LdW(base, kVsOther + 8u))) [[unlikely]] return true;
        const int32_t type = int32_t(pgr3::LdW(base, mesh + 20u) >> 1);
        if (type >= 1 && type <= 3) ps = pgr3::LdW(base, kPsOther[type - 1][mode2] + 8u);
        else set_ps = false;
      }
      if (set_ps && !Setter<2, C>(ctx, base, s, sp, ps)) [[unlikely]] return true;

      // The vertex constants: 64 bytes an instance from register 52.
      ctx.r1.u32 = sp;
      ctx.r3.u64 = pgr3::LdW(base, kDevice);
      ctx.r4.u64 = 0;
      ctx.r5.u64 = 52;
      ctx.r6.u64 = n << 2;
      C::sub_823D8E08(ctx, base, s);
      if (s.Stopped()) return true;
      const uint32_t vs = ctx.r3.u32 & ~15u;
      uint8_t* const vs_host = Block(base, vs, 64u * n);
      {
        // (float(+120), float(G+56), +100, +100): G+56 as the original's lwz / std / lfd / fcfid / frsp / stfs.
        const double g56 = double(int64_t(uint64_t(pgr3::LdW(base, geo + 56u))));
        const uint32_t count_be = __builtin_bswap32(std::bit_cast<uint32_t>(rex::ppc::DoubleToSingleAnyMode(rex::ppc::RoundToSingleAnyMode(g56))));
        for (uint32_t k = 0; k < n; ++k) {
          const uint8_t* const r = rec_host + ((pgr3::LdW(base, entries + 8u * (first + k)) << 6) & 0x3FF80u);
          const uint32_t slot = vs + 64u * k;
          uint8_t* const h = vs_host ? vs_host + 64u * k : nullptr;
          // The matrix rows: the record's guest bytes are the slot's (the original swaps them in and out again).
          if (!Put16(s, base, h, slot, r) || !Put16(s, base, h ? h + 16 : h, slot + 16u, r + 16) || !Put16(s, base, h ? h + 32 : h, slot + 32u, r + 32))
              [[unlikely]]
            return true;
          uint32_t u, f;
          std::memcpy(&u, r + 120, 4), std::memcpy(&f, r + 100, 4);
          const float uf = vgetq_lane_f32(vcvtq_f32_u32(vdupq_n_u32(__builtin_bswap32(u))), 0);  // vcfux: UCVTF
          const uint32_t w[4] = {__builtin_bswap32(std::bit_cast<uint32_t>(uf)), count_be, f, f};
          if (!Put16(s, base, h ? h + 48 : h, slot + 48u, reinterpret_cast<const uint8_t*>(w))) [[unlikely]] return true;
        }
        ::banjo::hot::Card(base, vs, 64u * n);
      }

      // The pixel constants: 48 bytes an instance from register 20 (24 registers asked for).
      ctx.r1.u32 = sp;
      ctx.r3.u64 = pgr3::LdW(base, kDevice);
      ctx.r4.u64 = 1;
      ctx.r5.u64 = 20;
      ctx.r6.u64 = 24;
      C::sub_823D8E08(ctx, base, s);
      if (s.Stopped()) return true;
      const uint32_t psc = ctx.r3.u32 & ~15u;
      uint8_t* const ps_host = Block(base, psc, 48u * n);
      for (uint32_t k = 0; k < n; ++k) {
        const uint8_t* const r = rec_host + ((pgr3::LdW(base, entries + 8u * (first + k)) << 6) & 0x3FF80u) + 76;
        // Twelve big-endian halves at +76: three groups of four, each four floats.
        const uint16x8_t h01 = vreinterpretq_u16_u8(vrev16q_u8(vld1q_u8(r)));
        const uint16x4_t h2 = vreinterpret_u16_u8(vrev16_u8(vld1_u8(r + 16)));
        alignas(16) uint8_t out[48];
        vst1q_u8(out, Be(Halves(vget_low_u16(h01))));
        vst1q_u8(out + 16, Be(Halves(vget_high_u16(h01))));
        vst1q_u8(out + 32, Be(Halves(h2)));
        const uint32_t slot = psc + 48u * k;
        uint8_t* const h = ps_host ? ps_host + 48u * k : nullptr;
        if (!Put16(s, base, h, slot, out) || !Put16(s, base, h ? h + 16 : h, slot + 16u, out + 16) || !Put16(s, base, h ? h + 32 : h, slot + 32u, out + 32))
            [[unlikely]]
          return true;
      }
      ::banjo::hot::Card(base, psc, 48u * n);

      // The streams, the stream object and the draw.
      ctx.r1.u32 = sp;
      ctx.r3.u64 = pgr3::LdW(base, kDevice);
      ctx.r4.u64 = pgr3::LdW(base, geo + 68u);
      C::sub_823CDE30(ctx, base, s);
      if (s.Stopped()) return true;
      ctx.r1.u32 = sp;
      ctx.r3.u64 = pgr3::LdW(base, kDevice);
      ctx.r4.u64 = 0;
      ctx.r5.u64 = pgr3::LdW(base, geo + 64u);
      ctx.r6.u64 = 0;
      ctx.r7.u64 = pgr3::LdW(base, kStrides + (pgr3::LdW(base, geo + 44u) << 2));
      C::sub_823CDD90(ctx, base, s);
      if (s.Stopped()) return true;
      const bool on = (pgr3::LdW(base, rec + 124u) & kFlag) != 0;
      if (on != stream_on) {
        stream_on = on;
        ctx.r1.u32 = sp;
        ctx.r3.u64 = pgr3::LdW(base, scene + 1040u);
        ctx.r4.u64 = 1;
        if (on) C::sub_8226ED68(ctx, base, s);
        else C::sub_8226ED40(ctx, base, s);
        if (s.Stopped()) return true;
      }
      const uint32_t prim = pgr3::LdW(base, kPrimitives + (pgr3::LdW(base, geo + 32u) << 2));
      const int64_t start = int64_t(int32_t(pgr3::LdW(base, geo + 52u))) * int64_t(int32_t(n - 1u));
      ctx.r1.u32 = sp;
      ctx.r3.u64 = pgr3::LdW(base, kDevice);
      ctx.r4.u64 = prim;
      ctx.r5.u64 = 0;
      ctx.r6.u64 = 0;
      ctx.r7.u64 = uint64_t(start) + pgr3::LdW(base, geo + 60u);
      C::sub_823D3F80(ctx, base, s);
      if (s.Stopped()) return true;
    }
    first += n;
  }
  {
    uint32_t dev = pgr3::LdW(base, kDevice);
    if (!D64(s, base, dev + 16u, pgr3::LdD(base, dev + 16u) | kSet56)) [[unlikely]] return true;
    dev = pgr3::LdW(base, kDevice);
    if (!D64(s, base, dev + 24u, pgr3::LdD(base, dev + 24u) | kSet64)) [[unlikely]] return true;
  }
  ctx.r1.u32 = sp0;
  return true;
#endif
}

}  // namespace n_82279B78

#if defined(PGR3_S7_NEON_ALIASES)
#include PGR3_S7_NEON_UNALIASES
#endif
