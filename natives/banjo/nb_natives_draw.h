// From banjo-nx's app/src/cpu/hot/nb_natives_draw.h (30 December 2026). Reference code, not built: see natives/README.md.
// banjo-nx (2026-12-29): hand-written natives for the two job threads that make a frame's draws (sub_823ADD80): a camera's list of what it sees and
// what lies in which of the four shadow boxes. Written from what each function computes; the comment in front of each says what is done differently
// and the cycles of both by llvm-mca (Cortex-A57, first cache). The console's samples say more than half of these functions' time is waiting for
// memory, so each reads ahead what the next items need. Addresses: own_natives.h; keys: renut_hand_natives, renut_hand_off; lines: hand.txt;
// in-run A/B numbers 4406 and up. tools/tests/nb_natives_draw_test.py runs each against the recompiled original, bit for bit.
//
// What they work on: a part (96 bytes: +0 its model, +8 its first mesh, +12 how many, +16 its ball's centre, +32 the ball's radius, +84 and +88 flags,
// one word a camera slot, +80 a second number), a list of entries (28 bytes: the part, four words "in box k", a sort key of half precision, the grid cell),
// and the scene view: +96 four boxes of six planes (272 bytes a box), +1188 three grids of cells, a cell four words (box k: 0 outside, 2 inside, else both).
#pragma once

namespace banjo::hand {
namespace nb_draw {
using namespace nb_scene;

constexpr uint32_t kSwitches = 0x82D990A4;  // +4 the test against what hides (sub_82382EA8), +12 the test for size, +16 its least size
constexpr uint32_t kNoCell = 0x82D993C0;    // the cell of what fits into none
constexpr float kPercent = 100.0f;          // (0x82000AD8, a constant of the image)

// Does the game test against what hides? Then its own code runs (no sample of it in the console's profiles).
NB_INLINE bool Hides(uint8_t* base, const uint8_t* view) { return L32(view + 23732) && L32(At(base, kSwitches + 4)); }

struct Grid {
  f4 origin, inverse, size, slack, top;  // top: the last cell's numbers (x, y, z, 0)
  uint32_t wide, deep;
  const uint8_t* cells;
};
NB_INLINE Grid GridAt(uint8_t* base, const uint8_t* view, uint32_t k) {
  const uint32_t at = L32(view + 1188 + 4 * k);
  const uint8_t* const g = At(base, at);
  Grid r;
  r.origin = Ld(At(base, at & ~15u));
  r.inverse = Ld(At(base, (at + 48) & ~15u));
  r.size = Ld(g + 32);
  r.slack = Splat(LF(g + 64));
  r.wide = L32(g + 68), r.deep = L32(g + 72);
  r.top = simde_mm_setr_ps(float(int32_t(r.wide - 1)), float(int32_t(r.deep - 1)), float(int32_t(L32(g + 76) - 1)), 0.0f);
  r.cells = At(base, L32(g + 80));
  return r;
}

struct Place {
  uint32_t id;           // grid, x, y, z: a byte each; ~0: none
  const uint8_t* cell;
};
// sub_823816E0: the first of the three grids whose cell around `centre` (a little larger than the cell) has the whole box centre +- half in it.
NB_INLINE bool PlaceIn(PPCContext& __restrict ctx, const Grid& g, uint32_t k, f4 centre, f4 low, f4 high, Place& place) {
  ctx.fpscr.enableFlushMode();
  f4 v = simde_mm_round_ps(Mul(Sub(centre, g.origin), g.inverse), SIMDE_MM_FROUND_TO_NEG_INF | SIMDE_MM_FROUND_NO_EXC);
  v = rex::ppc::VMaxFp(rex::ppc::VMinFp(v, g.top), simde_mm_setzero_ps());
  NB_STAY(v);
  ctx.fpscr.disableFlushMode();
#if defined(__aarch64__)
  const float32x4_t from = vfmaq_f32(To(g.origin), vsubq_f32(To(v), To(g.slack)), To(g.size));
  const float32x4_t to = vfmaq_f32(To(g.origin), vaddq_f32(vaddq_f32(To(v), vdupq_n_f32(1.0f)), To(g.slack)), To(g.size));
  const uint32x4_t out = vorrq_u32(vorrq_u32(vcgtq_f32(from, To(low)), vcgtq_f32(To(low), to)), vorrq_u32(vcgtq_f32(from, To(high)), vcgtq_f32(To(high), to)));
  if (vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(out)), 0) << 16) return false;
  const int32x4_t cell = vcvtq_s32_f32(To(v));
  const uint64_t xy = uint64_t(vgetq_lane_s64(vreinterpretq_s64_s32(cell), 0));
  const uint32_t x = uint32_t(xy), y = uint32_t(xy >> 32), z = uint32_t(vgetq_lane_s32(cell, 2));
#else
  for (uint32_t j = 0; j < 3; ++j) {
    const float from = float(REX_FMADDS_KNOWN(v[j] - g.slack[j], g.size[j], g.origin[j])), to = float(REX_FMADDS_KNOWN((v[j] + 1.0f) + g.slack[j], g.size[j], g.origin[j]));
    if (low[j] < from || low[j] > to || high[j] < from || high[j] > to) return false;
  }
  const uint32_t x = uint32_t(int32_t(v[0])), y = uint32_t(int32_t(v[1])), z = uint32_t(int32_t(v[2]));
#endif
  place.id = k << 24 | (x & 0xFF) << 16 | (y & 0xFF) << 8 | (z & 0xFF);
  place.cell = g.cells + size_t((((z & 0xFF) * g.deep + (y & 0xFF)) * g.wide + (x & 0xFF)) * 16);
  return true;
}

// The four boxes' planes, turned so that one vector has the same number of all four boxes.
struct Boxes {
  f4 plane[6][4];
};
NB_INLINE void Turn(f4& a, f4& b, f4& c, f4& d) {
  const f4 p = simde_mm_unpacklo_ps(a, b), q = simde_mm_unpackhi_ps(a, b), r = simde_mm_unpacklo_ps(c, d), t = simde_mm_unpackhi_ps(c, d);
  a = simde_mm_movelh_ps(p, r), b = simde_mm_movehl_ps(r, p), c = simde_mm_movelh_ps(q, t), d = simde_mm_movehl_ps(t, q);
}
NB_INLINE void BoxesOf(uint8_t* base, uint32_t view, Boxes& boxes) {
  const uint8_t* p = At(base, (view + 96) & ~15u);
  for (uint32_t k = 0; k < 6; ++k, p += 16) {
    f4 row[4] = {Ld(p), Ld(p + 272), Ld(p + 544), Ld(p + 816)};
    Turn(row[0], row[1], row[2], row[3]);
    for (uint32_t j = 0; j < 4; ++j) boxes.plane[k][j] = row[j];
  }
}
// Per box: is the ball further out than its radius from one of the box's planes? (all ones: yes) With the original's sums in their order.
NB_INLINE f4 Out(const Boxes& boxes, f4 centre, f4 radius) {
  f4 out = simde_mm_setzero_ps();
  for (uint32_t k = 0; k < 6; ++k) {
    const f4* const p = boxes.plane[k];
    const f4 far = Add(Add(MulK<0>(p[0], centre), MulK<1>(p[1], centre)), Add(MulK<2>(p[2], centre), p[3]));
    out = simde_mm_or_ps(out, simde_mm_cmpgt_ps(far, radius));
  }
  return out;
}
// The four words "in box k" as they stand in memory: 0 where the cell is outside, 1 where it is inside or `out` says no.
NB_INLINE i4 Inside(const uint8_t* cell, f4 out) {
  const i4 state = simde_mm_loadu_si128(reinterpret_cast<const i4*>(cell));
  const i4 whole = simde_mm_cmpeq_epi32(state, simde_mm_set1_epi32(0x02000000)), none = simde_mm_cmpeq_epi32(state, simde_mm_setzero_si128());
  const i4 no = simde_mm_or_si128(none, simde_mm_andnot_si128(whole, simde_mm_castps_si128(out)));
  return simde_mm_andnot_si128(no, simde_mm_set1_epi32(0x01000000));
}
// The square of a vector's length, three numbers, the original's order.
NB_INLINE float Length2(f4 v) {
  const f4 sq = Mul(v, v);
  return Sum3(sq);
}

// Four sort keys: |eye - centre|^2 as half floats, big-endian, each to its entry.
NB_INLINE void KeysTo(uint8_t* const* entries, const f4* away) {
#if defined(__aarch64__)
  const uint32x4_t xyz = vreinterpretq_u32_u64(vcombine_u64(vdup_n_u64(~0ull), vdup_n_u64(0xFFFFFFFFull)));
  const auto square = [&](int k) { return vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(vmulq_f32(To(away[k]), To(away[k]))), xyz)); };
  const float32x4_t far = vpaddq_f32(vpaddq_f32(square(0), square(1)), vpaddq_f32(square(2), square(3)));
  const uint8x8_t keys = vrev16_u8(vreinterpret_u8_u16(rex::ppc::PackHalf(vreinterpretq_u32_f32(far))));
  const uint64_t all = vget_lane_u64(vreinterpret_u64_u8(keys), 0);
  for (uint32_t k = 0; k < 4; ++k) {
    const uint16_t key = uint16_t(all >> (16 * k));
    std::memcpy(entries[k] + 20, &key, 2);
  }
#else
  for (uint32_t k = 0; k < 4; ++k) {
    const uint16_t key = __builtin_bswap16(rex::ppc::FloatBitsToHalf(std::bit_cast<uint32_t>(Length2(away[k]))));
    std::memcpy(entries[k] + 20, &key, 2);
  }
#endif
}

NB_INLINE void PrefetchPart(uint8_t* base, const uint8_t* entry) {
  const uint8_t* const part = At(base, L32(entry));
  Prefetch(part + 16);
  Prefetch(part + 84);
}
}  // namespace nb_draw

// sub_8237F2E8(pass r3): what one camera sees, ready for drawing: each part's grid cell, which of the four boxes it is in, the parts inside parts
// (sub_82378788), the parts' constants (sub_8237F7F0), the keys, the sort.
// THE IDEA: the original goes over the list once for the cells (sub_823816E0) and three times for the boxes (sub_82378650, one time for each of three
// boxes' flags, though sub_82379490 in it answers for all four boxes each time: twice for nothing). Here one walk does both, a ball is tested against
// the planes of all four boxes at once without a branch, the planes turned once a list. The parts, 96 bytes each somewhere in a large pool, are fetched
// ahead: 34 of the function's 91 samples on the console waited for them. The keys are made four at a time.
// About 450 cycles an entry, the original with sub_82378650 and sub_82379490 1250 (36 %), the sort (the same in both) counted in, no waiting counted.
// Not taken over: the test against what hides (sub_82382EA8, never seen on the console): then sub_82378650 runs as before.
namespace n_8237F2E8 {
using namespace nb_draw;

// All cells and answers of a list. kBoxes false: the cells only. Returns the flags of all parts for this camera slot, or-ed.
template <bool kBoxes>
NB_INLINE uint32_t Walk(PPCContext& __restrict ctx, uint8_t* base, uint32_t view, uint32_t slot, uint32_t entries, uint32_t count) {
  const uint8_t* const v = At(base, view);
  const Grid grids[3] = {GridAt(base, v, 0), GridAt(base, v, 1), GridAt(base, v, 2)};
  const uint8_t* const switches = At(base, kSwitches);
  const bool sizes = L32(switches + 12) != 0;
  const float least = LF(switches + 16);
  const f4 eye = Ld(At(base, (view + 64) & ~15u));
  Boxes boxes;
  if constexpr (kBoxes) BoxesOf(base, view, boxes);
  uint32_t any = 0;
  uint8_t* e = At(base, entries);
  for (uint32_t left = count; left; --left, e += 28) {
    if (left > 4) [[likely]] PrefetchPart(base, e + 4 * 28);
    const uint32_t at = L32(e);
    const uint8_t* const part = At(base, at);
    const f4 centre = Ld(At(base, (at + 16) & ~15u));
    const float radius = LF(part + 32);
    f4 half = Splat(radius * 2.0f);
    NB_STAY(half);
    ctx.fpscr.enableFlushMode();
    half = Mul(half, Splat(0.5f));
    f4 low = Sub(centre, half), high = Add(centre, half);
    NB_STAY(low);
    NB_STAY(high);
    Place place{~0u, At(base, kNoCell)};
    if (!PlaceIn(ctx, grids[0], 0, centre, low, high, place) && !PlaceIn(ctx, grids[1], 1, centre, low, high, place)) PlaceIn(ctx, grids[2], 2, centre, low, high, place);
    S32(e + 24, place.id);
    const uint32_t flags = L32(part + 84 + 4 * slot);
    any |= flags;
    if constexpr (kBoxes) {
      if (flags & 0x402) [[unlikely]] {  // never, or always; the last box's word stays
        const uint32_t yes = flags & 0x400 ? 0 : 1;
        S32(e + 4, yes), S32(e + 8, yes), S32(e + 12, flags & 0x100000 ? 0 : yes);
        continue;
      }
      ctx.fpscr.enableFlushMode();
      f4 out = Out(boxes, centre, Splat(radius));
      f4 away = Sub(eye, centre);
      float length = Length2(away);
      NB_STAY(out);
      NB_STAY(length);
      ctx.fpscr.disableFlushMode();
      i4 in = Inside(place.cell, out);
      // The third box leaves out what is small from there, unless one of the part's two flags says to keep it.
      const bool small = ((radius / length) * radius) * kPercent < least;
      const bool leave = bool(flags & 0x100000) | (small & sizes & !((L32(part + 84) | L32(part + 88)) & 0x400000));
#if defined(__aarch64__)
      uint8x16_t bytes = vreinterpretq_u8_s64(simde__m128i_to_neon_i64(in));
      vst1q_u8(e + 4, bytes);
      if (leave) S32(e + 12, 0);
#else
      simde_mm_storeu_si128(reinterpret_cast<i4*>(e + 4), in);
      if (leave) S32(e + 12, 0);
#endif
    }
  }
  ctx.fpscr.disableFlushMode();
  if (count) ::banjo::hot::Card(base, entries, count * 28);
  return any;
}

template <class C, class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(nb_scene::OwnId(0x8237F2E8)) || Off(4406)) [[unlikely]] return false;
  const uint32_t self = ctx.r3.u32, frame = ctx.r1.u32 - 256;
  const uint8_t* const p = At(base, self);
  ctx.r1.u64 = frame;
  C::sub_8237F5C8(ctx, base, s);
  if (s.Stopped()) return true;
  ctx.r3.u64 = L32(p + 40) + 4, ctx.r4.u64 = L32(p + 48), ctx.r5.u64 = L32(p + 80);
  C::sub_8237A6E0(ctx, base, s);
  if (s.Stopped()) return true;

  const uint32_t view = L32(p + 80);
  uint32_t slot = L32(p + 52), list = L32(p + 44);
  uint32_t count = L32(At(base, list + 8 + 4 * slot)), entries = L32(At(base, list + 16 + 4 * slot));
  if (int32_t(count) < 0) count = 0;
  uint32_t any = ~0u;
  if (!Hides(base, At(base, view))) [[likely]] any = Walk<true>(ctx, base, view, slot, entries, count);
  else {
    Walk<false>(ctx, base, view, slot, entries, count);
    for (uint32_t k = 0; k < 3; ++k) {
      ctx.r3.u64 = list, ctx.r4.u64 = slot, ctx.r5.u64 = view, ctx.r6.u64 = k;
      C::sub_82378650(ctx, base, s);
      if (s.Stopped()) return true;
    }
  }
  // Parts with parts of their own: each adds entries behind the list's end.
  if (any & 0x24000) {
    for (uint32_t i = 0; i < count; ++i) {
      if (i + 6 < count) PrefetchPart(base, At(base, entries + (i + 6) * 28));
      if (!(L32(At(base, L32(At(base, entries + i * 28)) + 84 + 4 * slot)) & 0x24000)) continue;
      const uint32_t camera = L32(p + 40), at = camera + slot * 512;
      std::memmove(At(base, frame + 88), At(base, at + 104), 24);
      S32(At(base, frame + 116), i);
      S32(At(base, frame + 124), L32(At(base, camera + 3656)));
      ::banjo::hot::Card(base, frame + 88, 40);
      const auto two = [&](uint32_t from) { return uint64_t(L32(At(base, at + from))) << 32 | L32(At(base, at + from + 4)); };
      ctx.r3.u64 = list, ctx.r4.u64 = L32(p + 80), ctx.r5.u64 = slot;
      ctx.r6.u64 = two(64), ctx.r7.u64 = two(72), ctx.r8.u64 = two(80), ctx.r9.u64 = two(88), ctx.r10.u64 = two(96);
      C::sub_82378788(ctx, base, s);
      if (s.Stopped()) return true;
      slot = L32(p + 52), list = L32(p + 44), entries = L32(At(base, list + 16 + 4 * slot));
    }
  }
  // sub_8237F7F0 goes through the parts that are seen, one after the other: part, its model, the model's mesh (20 of its 37 samples on the console wait for
  // the last two). They are asked for here, many at a time. (A native of it would have been no faster than its copy: 95 % of the cycles.)
  {
    constexpr uint32_t kAhead = 12;
    const uint32_t n = L32(At(base, list + 8 + 4 * slot));
    const uint8_t* e = At(base, entries);
    const auto seen = [](const uint8_t* p) {
      uint64_t a, b;
      std::memcpy(&a, p + 4, 8), std::memcpy(&b, p + 12, 8);
      return (a | b) != 0;
    };
    const auto model = [&](const uint8_t* p) { return At(base, L32(At(base, L32(p)))); };
    if (int32_t(n) > 0 && !Off(4409)) {
      for (uint32_t i = 0; i < n && i < kAhead; ++i)
        if (seen(e + i * 28)) Prefetch(model(e + i * 28));
      for (uint32_t i = 0; i < n; ++i, e += 28) {
        if (i + kAhead < n && seen(e + kAhead * 28)) Prefetch(model(e + kAhead * 28));
        if (seen(e)) Prefetch(At(base, L32(model(e) + 8) + 28));
      }
    }
  }
  ctx.r3.u64 = self;
  C::sub_8237F7F0(ctx, base, s);
  if (s.Stopped()) return true;

  slot = L32(p + 52), list = L32(p + 44);
  const uint32_t camera = L32(p + 40);
  count = L32(At(base, list + 8 + 4 * slot)), entries = L32(At(base, list + 16 + 4 * slot));
  if (int32_t(count) > 0) {
    ctx.fpscr.enableFlushMode();
    const f4 eye = Ld(At(base, (camera + slot * 512 + 48) & ~15u));
    uint8_t* e = At(base, entries);
    for (uint32_t i = 0; i < count; i += 4, e += 4 * 28) {
      uint8_t* to[4];
      f4 away[4];
      for (uint32_t k = 0; k < 4; ++k) {
        to[k] = i + k < count ? e + 28 * k : to[0];  // (the last ones: the first again)
        if (i + k + 8 < count) Prefetch(At(base, L32(e + 28 * (k + 8)) + 16));
        away[k] = Sub(eye, Ld(At(base, (L32(to[k]) + 16) & ~15u)));
      }
      KeysTo(to, away);
    }
    ctx.fpscr.disableFlushMode();
    ::banjo::hot::Card(base, entries, count * 28);
  }
  ctx.r3.u64 = entries, ctx.r4.u64 = L32(At(base, list + 24 + 4 * slot)), ctx.r5.u64 = count;
  C::sub_82379748(ctx, base, s);
  if (s.Stopped()) return true;
  ctx.r3.u64 = L32(p + 84), ctx.r4.u64 = L32(p + 44), ctx.r5.u64 = L32(p + 40), ctx.r6.u64 = L32(p + 52);
  C::sub_82378018(ctx, base, s);
  if (s.Stopped()) return true;
  ctx.r1.u64 = frame + 256;
  ctx.r3.u64 = 1;
  return true;
}
}  // namespace n_8237F2E8

// sub_82378B10(list r3, view r4, holder r5, slot r6, a matrix's rows in r7-r10 and on the stack, n behind them): the parts inside a part. Walks the
// holder's tree of nodes (sub_82378BC0): a node with nodes under it that is near enough hands on to them; else it becomes a part of the scene's pool
// with a matrix and an entry in the camera's list, if its cell shows in one of the boxes and it is not too small; then come the nodes of its model.
// THE IDEA: the console's samples: 60 of sub_82378BC0's 148 wait for a node's first line. The arrays of nodes say which come next, so those are fetched
// four ahead. The part is written once (the original clears it, fills it through its helper, then writes over half of it), the entry's four words
// once; the boxes' planes are turned once a call, on first use, and tested without a branch (sub_823792D8: 1.0 ms of its own); a node's 64 bytes of
// arguments are not copied for each step of the walk.
// 213 cycles for each part made, the original 560 (38 %), no waiting counted.
// Not taken over (the copy runs): the test against what hides, a view, scene or node not on 16 bytes.
namespace n_82378B10 {
using namespace nb_draw;

template <class S>
struct Tree {
  PPCContext& ctx;
  uint8_t* base;
  S& s;
  uint32_t view, scene, list, slot, n;
  uint8_t* pools;
  bool sizes, turned;
  float least;
  f4 row[4], eye;
  Boxes boxes;
};

template <class S>
NB_INLINE void Plane4(Tree<S>& t) {
  if (!t.turned) [[unlikely]] BoxesOf(t.base, t.view, t.boxes), t.turned = true;
}

// The cell of a node, by its number: found anew when it has none or moves.
template <class S>
NB_INLINE uint32_t Find(Tree<S>& t, f4 low, f4 high) {
  PPCContext& __restrict ctx = t.ctx;
  const uint8_t* const v = At(t.base, t.view);
  ctx.fpscr.enableFlushMode();
  const f4 half = Mul(Sub(high, low), Splat(0.5f)), centre = Mul(Add(low, high), Splat(0.5f));
  f4 from = Sub(centre, half), to = Add(centre, half);
  NB_STAY(from);
  NB_STAY(to);
  Place place{~0u, nullptr};
  for (uint32_t k = 0; k < 3; ++k)
    if (PlaceIn(ctx, GridAt(t.base, v, k), k, centre, from, to, place)) break;
  return place.id;
}
template <class S>
NB_INLINE const uint8_t* CellAt(const Tree<S>& t, uint32_t id) {
  if (id == ~0u) return At(t.base, kNoCell);
  const uint8_t* const g = At(t.base, L32(At(t.base, t.view + 1188 + 4 * (id >> 24))));
  return At(t.base, L32(g + 80) + (((id & 0xFF) * L32(g + 72) + ((id >> 8) & 0xFF)) * L32(g + 68) + ((id >> 16) & 0xFF)) * 16);
}

// One part, its entry with it. `number`: of the model's pieces (~0: all), `matrix`: its place.
template <class S>
NB_INLINE bool Emit(Tree<S>& t, uint32_t w0, uint32_t w4, uint32_t count, uint32_t matrix, uint32_t number, uint32_t flags, f4 centre, float radius, uint32_t id, const uint8_t* cell) {
  PPCContext& __restrict ctx = t.ctx;
  uint8_t* const base = t.base;
  const uint32_t parts = L32(t.pools), part = t.scene + parts * 96;
  uint8_t* const held = At(base, t.list + 8 + 4 * t.slot);
  const uint32_t entries = L32(held), entry = L32(held + 8) + entries * 28;
  if (!t.s.Note(t.scene + 0x140000, 8) || !t.s.Note(part, 96) || !t.s.Note(t.list + 8 + 4 * t.slot, 4) || !t.s.Note(entry, 28)) return false;
  S32(t.pools, parts + 1);
  S32(held, entries + 1);
  uint8_t* const p = At(base, part);
  uint8_t* const e = At(base, entry);
  Prefetch(p + 128);
  const f4 zero = simde_mm_setzero_ps();
  StRaw(p + 32, zero), StRaw(p + 64, zero);
  S32(p, w0), S32(p + 4, w4), S32(p + 8, matrix), S32(p + 12, count);
  St(p + 16, centre);
  S32(p + 32, std::bit_cast<uint32_t>(radius));
  StRaw(p + 48, simde_mm_castsi128_ps(simde_mm_set1_epi32(0x0000803F)));  // four times 1.0
  S32(p + 80, number), S32(p + 84, flags), S32(p + 88, flags), S32(p + 92, 0);
  Plane4(t);
  ctx.fpscr.enableFlushMode();
  const f4 out = Out(t.boxes, centre, Splat(radius));
  S32(e, part);
  simde_mm_storeu_si128(reinterpret_cast<i4*>(e + 4), Inside(cell, out));
  e[20] = e[21] = 0;
  S32(e + 24, id);
  return true;
}

template <class S>
bool Walk(Tree<S>& t, uint32_t array, uint32_t count);

template <class S>
NB_INLINE bool Visit(Tree<S>& t, uint32_t at) {
  PPCContext& __restrict ctx = t.ctx;
  uint8_t* const base = t.base;
  uint8_t* const node = At(base, at);
  const uint32_t flags = L32(node + 32), first = L32(node + 24);
  if (flags & 0x18000000) return true;
  ctx.fpscr.enableFlushMode();
  const f4 where = Ld(node + 48);
  if (first) {
    f4 seen = Through(t.row[0], t.row[1], t.row[2], t.row[3], where);
    NB_STAY(seen);
    if (std::fabs(seen[2]) < LF(node + 64)) return Walk(t, first, uint32_t((int32_t(L32(node + 28) - first) >> 2) + 1));
  }
  const uint8_t* const own = node + 16 * t.n;
  const f4 centre = Ld(own + 80);
  const float radius = LF(node + 112 + 4 * t.n);
  uint32_t id = L32(node + 36);
  if (id == ~0u || (flags & 0x80000000)) {
    id = Find(t, Ld(own + 128), Ld(own + 160));
    if (!t.s.Note(at + 36, 4)) return false;
    S32(node + 36, id);
    ::banjo::hot::Card(base, at + 36, 4);
  }
  const uint8_t* const cell = CellAt(t, id);
  uint64_t two[2];
  std::memcpy(two, cell, 16);
  bool shows = (two[0] | (two[1] >> 32)) != 0;
  if (!shows && uint32_t(two[1])) {  // only the third box, which leaves out what is small from there
    shows = true;
    if (t.sizes) {
      ctx.fpscr.enableFlushMode();
      float length = Length2(Sub(t.eye, centre));
      NB_STAY(length);
      ctx.fpscr.disableFlushMode();
      shows = !(((radius / length) * radius) * kPercent < t.least);
    }
  }
  const uint32_t model = L32(node);
  if (shows) {
    const uint32_t from = L32(node + 4), count = uint32_t((int32_t(L32(node + 8) - from) >> 6) + 1), dim = flags & 0x04000000 ? 0x100 : 0;
    const uint32_t matrices = L32(t.pools + 4);
    const uint32_t matrix = t.scene + ((matrices + (flags & 0x20000000 ? 0 : 1) + 12288) << 6);
    if (!t.s.Note(t.scene + 0x140000, 8) || !t.s.Note(matrix, 64)) return false;
    uint8_t* const m = At(base, matrix);  // 1 with the node's place
    Prefetch(m + 128);
    alignas(16) static constexpr uint32_t kOne[3][4] = {{0x803F, 0, 0, 0}, {0, 0x803F, 0, 0}, {0, 0, 0x803F, 0}};
    for (uint32_t k = 0; k < 3; ++k) StRaw(m + 16 * k, simde_mm_load_ps(reinterpret_cast<const float*>(kOne[k])));
    StRaw(m + 48, LdRaw(node + 48));
    S32(m + 60, 0x3F800000);
    if (!(flags & 0x20000000)) [[likely]] {
      S32(t.pools + 4, matrices + 2);  // (the part's own, which the original leaves unused, and this)
      if (!Emit(t, model, from, count, matrix, ~0u, 0x4000 | dim, centre, radius, id, cell)) return false;
    } else {  // its pieces, each a part of its own
      S32(t.pools + 4, matrices + 1);
      const uint32_t held = L32(At(base, model + 328));
      const uint32_t pieces = held ? L32(At(base, held)) : 0;
      for (uint32_t k = 0; int32_t(k) < int32_t(pieces); ++k) {
        const uint32_t piece = L32(At(base, held + 4)) + 64 * k;
        uint8_t* const q = At(base, piece);
        Prefetch(q + 128);
        uint32_t place = L32(q + 52);
        if (place == ~0u) {
          place = Find(t, Ld(q), Ld(q + 16));
          if (!t.s.Note(piece + 52, 4)) return false;
          S32(q + 52, place);
          ::banjo::hot::Card(base, piece + 52, 4);
        }
        if (!t.s.Note(t.scene + 0x140000, 8)) return false;
        S32(t.pools + 4, L32(t.pools + 4) + 1);
        if (!Emit(t, model, from, count, matrix, L32(q + 56), 0x14000 | dim, Ld(q + 32), LF(q + 48), place, cell)) return false;  // (the node's cell)
      }
    }
  }
  if (flags & 0x40000000) return Walk(t, L32(At(base, model + 120)), L32(At(base, model + 124)));
  return true;
}

// false: the guard's run ended.
template <class S>
[[gnu::noinline]] bool Walk(Tree<S>& t, uint32_t array, uint32_t count) {
  const uint8_t* a = At(t.base, array);
  const auto ahead = [&](uint32_t k) {
    const uint8_t* const node = At(t.base, L32(a + 4 * k));
    Prefetch(node + 32);
    Prefetch(node + 80);
    Prefetch(node + 116);
  };
  if (int32_t(count) <= 0) return true;
  for (uint32_t k = 1; k < 4 && k < count; ++k) ahead(k);
  for (; count; --count, a += 4) {
    if (count > 4) ahead(4);
    if (!Visit(t, L32(a))) return false;
  }
  return true;
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(nb_scene::OwnId(0x82378B10)) || Off(4407)) [[unlikely]] return false;
  const uint32_t holder = ctx.r5.u32, view = ctx.r4.u32, list = ctx.r3.u32, count = L32(At(base, holder + 40));
  if (int32_t(count) <= 0) return true;
  const uint8_t* const v = At(base, view);
  const uint32_t scene = L32(At(base, list));
  if (Hides(base, v) || ((view | scene) & 15)) [[unlikely]] return nb_scene::Left<0x82378B10>(s);
  const uint8_t* const stack = At(base, ctx.r1.u32 + 80);
  Tree<S> t{ctx, base, s, view, scene, list, ctx.r6.u32, L32(stack + 36), At(base, scene + 0x140000), L32(At(base, kSwitches + 12)) != 0, false, LF(At(base, kSwitches + 16))};
  const auto pair = [](uint64_t a, uint64_t b) { return simde_mm_castsi128_ps(simde_mm_set_epi64x(int64_t(std::rotl(b, 32)), int64_t(std::rotl(a, 32)))); };
  t.row[0] = pair(ctx.r7.u64, ctx.r8.u64), t.row[1] = pair(ctx.r9.u64, ctx.r10.u64), t.row[2] = Ld(stack), t.row[3] = Ld(stack + 16);
  t.eye = Ld(v + 64);
  const uint8_t* const held = At(base, list + 8 + 4 * t.slot);
  const uint32_t parts = L32(t.pools), matrices = L32(t.pools + 4), entries = L32(held);
  const bool whole = Walk(t, L32(At(base, holder + 36)), count);
  ctx.fpscr.disableFlushMode();
  if (!whole) return true;
  if (const uint32_t now = L32(t.pools); now != parts) {
    ::banjo::hot::Card(base, scene + parts * 96, (now - parts) * 96);
    ::banjo::hot::Card(base, list + 8 + 4 * t.slot, 4);
    ::banjo::hot::Card(base, L32(held + 8) + entries * 28, (L32(held) - entries) * 28);
  }
  if (const uint32_t now = L32(t.pools + 4); now != matrices) {
    ::banjo::hot::Card(base, scene + ((matrices + 12288) << 6), (now - matrices) * 64);
    ::banjo::hot::Card(base, scene + 0x140000, 8);
  }
  return true;
}
}  // namespace n_82378B10

// sub_82373F70(state r3, material r4, pass r5, matrices r6, how many r7, r8, r9, flags r10, alpha f1, colour v1; flags 1, 2, 4: alpha is given, 8: a
// further piece of the same draw, 16): everything the device needs to know of one drawn mesh before its meshes' own bindings (sub_82376128) and the draw.
// THE IDEA: half of the original's 259 samples wait for memory, one line after the other: the material's four, then its effect's, its two owners'. They
// are asked for together here, at the start. The shader constants went through three calls and a compare by bytes each (sub_82376ED8, sub_82333758, a
// memcpy, sub_821FE230), each with a read and a write of the device's word of changed groups (35 samples on those reads alone); here a constant is
// compared in one go with the state's copy of it, and the changed groups of the pixel and of the vertex constants are written once each, before the first
// call that may draw. The same words get the same values and the same groups are marked. Render states and textures go through the game's functions
// as before (their hooks tell the recording what changed).
// 302 cycles a mesh, the original 583 (52 %), no waiting counted and without sub_82375928 (the pass's render states), which both have.
namespace n_82373F70 {
using namespace nb_draw;

// The changed-groups bits of `count` constants from `reg` on (a bit for four): as the game's code shifts them.
NB_INLINE uint64_t Groups(uint32_t reg, uint32_t count) {
  const uint32_t first = reg >> 2, more = ((reg + count - 1) >> 2) - first;
  const uint64_t run = uint64_t(INT64_MIN >> (more & 64 ? 63 : more & 63));
  return first & 64 ? 0 : run >> (first & 63);
}

struct Sink {
  uint8_t* base;
  uint32_t state, device;
  uint8_t *st, *dv;
  uint64_t vertex = 0, pixel = 0;
};
NB_INLINE bool Same16(const uint8_t* a, const uint8_t* b) {
  uint64_t x[2], y[2];
  std::memcpy(x, a, 16), std::memcpy(y, b, 16);
  return ((x[0] ^ y[0]) | (x[1] ^ y[1])) == 0;
}
// kCount pixel constants from a place in memory, where they differ from the state's copy.
template <uint32_t kReg, uint32_t kCount>
NB_INLINE void Pixel(Sink& to, const uint8_t* from) {
  uint8_t* const copy = to.st + (kReg + 2309) * 16;
  bool same = Same16(copy, from);
  if constexpr (kCount == 2) same = bool(same & Same16(copy + 16, from + 16));
  if (same) return;
  for (uint32_t k = 0; k < kCount * 16; k += 16) {
    const f4 v = LdRaw(from + k);
    StRaw(copy + k, v);
    StRaw(to.dv + (kReg + 376) * 16 + k, v);
  }
  ::banjo::hot::Card(to.base, to.state + (kReg + 2309) * 16, kCount * 16);
  ::banjo::hot::Card(to.base, to.device + (kReg + 376) * 16, kCount * 16);
  to.pixel |= Groups(kReg, kCount);
}
NB_INLINE bool SameV(f4 a, f4 b) {
#if defined(__aarch64__)
  const uint64x2_t x = vreinterpretq_u64_u8(veorq_u8(vreinterpretq_u8_f32(To(a)), vreinterpretq_u8_f32(To(b))));
  return (vgetq_lane_u64(x, 0) | vgetq_lane_u64(x, 1)) == 0;
#else
  return std::memcmp(&a, &b, 16) == 0;
#endif
}
// One constant from its raw bytes.
template <uint32_t kReg>
NB_INLINE void PixelV(Sink& to, f4 raw) {
  uint8_t* const copy = to.st + (kReg + 2309) * 16;
  if (SameV(LdRaw(copy), raw)) return;
  StRaw(copy, raw);
  StRaw(to.dv + (kReg + 376) * 16, raw);
  ::banjo::hot::Card(to.base, to.state + (kReg + 2309) * 16, 16);
  ::banjo::hot::Card(to.base, to.device + (kReg + 376) * 16, 16);
  to.pixel |= Groups(kReg, 1);
}
template <uint32_t kReg>
NB_INLINE void VertexV(Sink& to, f4 raw) {
  uint8_t* const copy = to.st + (kReg + 2053) * 16;
  if (SameV(LdRaw(copy), raw)) return;
  StRaw(copy, raw);
  StRaw(to.dv + (kReg + 120) * 16, raw);
  ::banjo::hot::Card(to.base, to.state + (kReg + 2053) * 16, 16);
  ::banjo::hot::Card(to.base, to.device + (kReg + 120) * 16, 16);
  to.vertex |= Groups(kReg, 1);
}
NB_INLINE void Vertex(Sink& to, uint32_t reg, const f4* raw, uint32_t count) {
  const uint32_t at = (((reg + 120) << 4) + to.device) & ~15u;
  uint8_t* const d = At(to.base, at);
  for (uint32_t k = 0; k < count; ++k) StRaw(d + 16 * k, raw[k]);
  ::banjo::hot::Card(to.base, at, count * 16);
  to.vertex |= Groups(reg, count);
}
NB_INLINE f4 Words(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {  // four words as they stand in memory
#if defined(__aarch64__)
  return Of(vreinterpretq_f32_u64(vcombine_u64(vcreate_u64(a | uint64_t(b) << 32), vcreate_u64(c | uint64_t(d) << 32))));
#else
  return simde_mm_castsi128_ps(simde_mm_setr_epi32(int(a), int(b), int(c), int(d)));
#endif
}
NB_INLINE uint32_t Raw32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}

template <class C, class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(nb_scene::OwnId(0x82373F70)) || Off(4408)) [[unlikely]] return false;
  const uint32_t state = ctx.r3.u32, object = ctx.r4.u32, pass = ctx.r5.u32, flags = ctx.r10.u32;
  uint8_t* const st = At(base, state);
  const uint8_t* const o = At(base, object);
  Prefetch(o);
  Prefetch(o + 112);
  Prefetch(o + 432);
  Prefetch(o + 464);
  Prefetch(At(base, ctx.r6.u32));
  const uint32_t effect = L32(o + 24);
  if (!effect) return true;
  const uint8_t* const m = At(base, effect);
  const uint8_t* const owner = At(base, L32(o));
  const uint8_t* const skin = At(base, L32(o + 4));
  Prefetch(m + 128);
  Prefetch(m);
  Prefetch(owner + 144);
  Prefetch(owner + 212);
  Prefetch(skin + 72);
  if (L32(o + 28) & 0x40000000) Prefetch(o + 320), Prefetch(o + 384);  // (its own light)
  if (L32(m + 128) != 7) return true;
  uint32_t there = 0;
  switch (pass) {  // the effect has something for this pass
    case 1: there = Raw32(m + 44) | Raw32(m + 52); break;
    case 4: there = Raw32(m + 4) | Raw32(m + 12); break;
    case 8: there = Raw32(m + 20) | Raw32(m + 28) | Raw32(m + 36); break;
    case 16: there = Raw32(m + 60); break;
    case 64: there = Raw32(m + 4); break;
    case 128: there = Raw32(m + 20) | Raw32(m + 28); break;
    default: break;
  }
  if (!there) return true;
  const uint32_t device = L32(st);
  if (((state | device) & 15) || L32(owner + 216) == 50) [[unlikely]] return nb_scene::Left<0x82373F70>(s);  // (50: the pass's own constant, sub_82375928, which comes later here)
  if (s.Open()) return true;  // (the guard cannot repeat a call with calls)

  const uint64_t sp = ctx.r1.u64;
  const uint32_t frame = uint32_t(sp) - 176;
  uint8_t* const dv = At(base, device);
  Prefetch(dv);
  const uint32_t count = ctx.r7.u32, each = L32(m + 132);
  const f4 colour = OfGuest(ctx.v1);
  StRaw(At(base, (uint32_t(sp) + 80) & ~15u), Swap(colour));  // (where the original leaves it)
  double alpha = ctx.f1.f64;
  Sink to{base, state, device, st, dv};

  // The matrices (sub_82375F98): several in one draw turned around, else as they are.
  S32(st + 44, ~0u), S32(st + 48, ctx.r8.u32), S32(st + 52, ctx.r9.u32);
  const int32_t rounds = int32_t(rex::ppc::divw(int32_t(count), int32_t(each)));
  S32(st + 56, int32_t(each) > 1), S32(st + 60, count), S32(st + 64, each), S32(st + 68, uint32_t(rounds)), S32(st + 72, count - uint32_t(rounds) * each);
  const uint8_t* from = At(base, ctx.r6.u32 & ~15u);
  uint8_t* into = st + 80;
  if (int32_t(each) > 1) {
    for (int32_t k = int32_t(count); k > 0; --k, from += 64, into += 64) {
      f4 a = LdRaw(from), b = LdRaw(from + 16), c = LdRaw(from + 32), d = LdRaw(from + 48);
      Turn(a, b, c, d);
      StRaw(into, a), StRaw(into + 16, b), StRaw(into + 32, c), StRaw(into + 48, d);
    }
    const float n = float(double(int64_t(int32_t(each))));
    VertexV<132>(to, Swap(simde_mm_setr_ps(1.0f / n, n * -1.0f, 0.0f, 3.0f)));
  } else {
    for (int32_t k = int32_t(count); k > 0; --k, from += 64, into += 64) {
      const f4 a = LdRaw(from), b = LdRaw(from + 16), c = LdRaw(from + 32), d = LdRaw(from + 48);
      StRaw(into, a), StRaw(into + 16, b), StRaw(into + 32, c), StRaw(into + 48, d);
    }
  }
  ::banjo::hot::Card(base, state + 44, 36 + (int32_t(count) > 0 ? count * 64 : 0));

  const auto done = [&] {  // the changed groups, before anything that draws
    const auto mark = [&](uint32_t at, uint64_t bits) {
      if (!bits) return;
      uint64_t v;
      std::memcpy(&v, dv + at, 8);
      v |= __builtin_bswap64(bits);
      std::memcpy(dv + at, &v, 8);
      ::banjo::hot::Card(base, device + at, 8);
    };
    mark(0, to.vertex), mark(8, to.pixel);
  };
  const uint32_t own = flags & 1;
  if (!(flags & 8)) [[likely]] {
    const uint32_t kinds = L32(o + 28);
    const uint8_t* const extra = At(base, L32(skin + 72));
    const bool has_extra = L32(skin + 72) != 0;
    if (has_extra) Prefetch(extra + 56);
    if (!(flags & 4)) alpha = LF(o + 432);
    const uint32_t fades = uint32_t(int32_t(kinds << 2) >> 31) | (flags & 2);
    if (int32_t(each) > 1) {  // sub_82375768: the world matrix and its product with the view's, both turned around
      S32(st + 44, 0);
      const uint8_t* const w = At(base, 0x82E1BC10u);
      const uint8_t* const v = st + 0x10000 - 23072;
      ctx.fpscr.enableFlushMode();
      const f4 p0 = Ld(v), p1 = Ld(v + 16), p2 = Ld(v + 32), p3 = Ld(v + 48);
      f4 l[4] = {Ld(w), Ld(w + 16), Ld(w + 32), Ld(w + 48)}, r[4];
      for (uint32_t k = 0; k < 4; ++k) r[k] = Row(MulK<0>(p0, l[k]), MulK<1>(p1, l[k]), MulK<2>(p2, l[k]), MulK<3>(p3, l[k]));
      Turn(l[0], l[1], l[2], l[3]);
      Turn(r[0], r[1], r[2], r[3]);
      for (uint32_t k = 0; k < 4; ++k) {
        l[k] = Swap(l[k]), r[k] = Swap(r[k]);
        NB_STAY(r[k]);
      }
      ctx.fpscr.disableFlushMode();
      Vertex(to, 120, l, 4);
      Vertex(to, L32(owner + 144), r, 4);
    }

    const float level = LF(o + 436), half = level * 0.5f;
    PixelV<69>(to, Swap(simde_mm_setr_ps(level, 1.0f - level, half, 1.0f - half)));
    PixelV<45>(to, Swap(colour));
    if (kinds & 0x08000000) Pixel<42, 1>(to, o + 48), Pixel<56, 1>(to, o + 96);
    Pixel<28, 1>(to, o + 112);
    if (pass != 1 && pass != 128) {
      const uint8_t *a, *b, *c, *d;
      if (L32(st + 42820)) a = st + 0x10000 - 22624, b = a + 32, c = a + 64, d = a + 96;
      else {
        a = kinds & 0x40000000 ? o + 320 : At(base, 0x82E0AF40u + 208);
        b = a + 32, c = a + 64, d = a + 96;
      }
      Pixel<35, 2>(to, a), Pixel<37, 2>(to, b), Pixel<39, 2>(to, c), Pixel<41, 1>(to, d);
      PixelV<49>(to, Words(Raw32(a), Raw32(b), Raw32(c), 0));
    }
    VertexV<34>(to, LdRaw(st + 0x10000 - 22480));

    // The effect's clock (sub_82BC6B88, sub_82BC6C08, sub_82BC6C98 with "all" for its number).
    uint8_t* const e = st + 0x10000 - 23472;
    const uint32_t frames = L32(o + 444);
    const uint32_t passed = std::bit_cast<uint32_t>(1.0f - LF(e + 40)), w12 = Raw32(e + 12), w44 = Raw32(e + 44);
    const f4 rates = LdRaw(e + 24);
    S32(e, 0), S32(e + 4, frames), S32(e + 8, 255), S32(e + 48, 0);
    StRaw(e + 64, rates);
    std::memcpy(e + 80, &w12, 4), S32(e + 84, passed), std::memcpy(e + 92, &w44, 4);
    ::banjo::hot::Card(base, state + 0x10000 - 23472, 96);
    if (const uint32_t reg = L32(owner + 212); reg != 65535) {
      const f4 three[3] = {Words(0, Raw32(e + 52), Raw32(e + 56), Raw32(e + 60)), rates, Words(w12, __builtin_bswap32(passed), Raw32(e + 88), w44)};
      Vertex(to, reg, three, 3);
    }
    if (const uint32_t reg = L32(owner + 216); reg != 65535) {
      const float left = -float(REX_FMADDS_KNOWN(double(float(double(int64_t(int32_t(frames))))), 0.0625, -1.0));
      const uint32_t at = ((reg + 376) << 4) + device;
      StRaw(At(base, at), Swap(simde_mm_setr_ps(left, 1.0f, -0.03125f, 0.0f)));
      ::banjo::hot::Card(base, at, 16);
      to.pixel |= Groups(reg, 1);
    }
    done();

    // Three switches where they change; the rest goes through the game's functions: the pass's render states, the textures.
    ctx.r1.u64 = frame;
    const auto turn = [&](uint32_t at, uint32_t number, uint32_t value) {
      if (L32(st + at) == value) [[likely]] return;
      S32(st + at, value);
      ::banjo::hot::Card(base, state + at, 4);
      ctx.r3.u64 = device, ctx.r4.u64 = number, ctx.r5.u64 = state + at, ctx.r6.u64 = 1;
      C::sub_82237208(ctx, base, s);  // (SetPixelShaderConstantB: the renderer's hook has to hear of it)
    };
    turn(41044, 1, (fades || alpha > 0.0) && !(own && pass == 8));
    turn(41056, 4, L32(o + 448));
    turn(41052, 3, uint32_t(int32_t(kinds << 5) >> 31));
    if (pass == 4 || pass == 8 || pass == 64) {
      ctx.r3.u64 = state, ctx.r4.u64 = pass, ctx.r5.u64 = own, ctx.r7.u64 = fades, ctx.r8.u64 = colour[3] < 1.0f, ctx.f1.f64 = alpha;
      C::sub_82375928(ctx, base, s);
    }
    if (has_extra && L32(extra + 56)) {
      ctx.r3.u64 = device, ctx.r4.u64 = 10, ctx.r5.u64 = L32(extra + 56), ctx.r6.u64 = 0;
      C::sub_82637138(ctx, base, s);
    }
    const auto texture = [&](uint32_t sampler, uint32_t what, uint64_t group) {
      ctx.r3.u64 = device, ctx.r4.u64 = sampler, ctx.r5.u64 = what, ctx.r6.u64 = group;
      C::sub_821FE558(ctx, base, s);
    };
    if (const uint32_t t = L32(o + 452)) texture(11, t, 0x100000);
    if (const uint32_t t = L32(o + 456)) texture(11, t, 0x100000);
    if (const uint32_t t = L32(o + 460)) texture(10, t, 0x200000);
    if (L32(o + 448)) texture(9, L32(o + 464), 0x400000);
  } else {
    done();
    ctx.r1.u64 = frame;
  }
  ctx.r3.u64 = state, ctx.r4.u64 = object, ctx.r5.u64 = pass, ctx.r6.u64 = flags & 16, ctx.r7.u64 = own;
  C::sub_82376128(ctx, base, s);
  ctx.r1.u64 = sp;
  return true;
}
}  // namespace n_82373F70

// sub_82382CC0(depth picture r3, box r4: eight corners of 16 bytes): draws a box that hides things into the small depth picture (192 x 96, cells of 8 x 8
// with their nearest and farthest depth in front; the picture's matrix is at +128, its cells at +208): twelve triangles, cut at w = 1
// (sub_823832E8), brought to pixels (sub_823831B0) and filled, each with its farthest corner's depth (sub_823833C8).
// THE IDEA: the original takes every corner to pixels again for each triangle it is in, 36 times for eight corners, and fills a cell a pixel at a time:
// three compares, three branches. Here the eight corners are brought to pixels once (a cut makes new ones, those alone are done on their own), a
// cell's three edges are asked with one branch, and four pixels are done at once: outside pixels take the depth "farthest", so one unsigned minimum
// leaves them as they are.
// 10,984 cycles a box, the original 45,396 (24 %; four made-up boxes, 22-29 %).
// Not taken over (the copy runs): the first call ever, which works out the picture's scale (its marks are at 0x82E2DD80).
namespace n_82382CC0 {
using namespace nb_draw;

struct Corner {
  int32_t x, y;  // sixteenths of a pixel
  float z;
};
NB_INLINE f4 Madd(f4 a, f4 b, f4 c) {
#if defined(__aarch64__)
  return Of(vfmaq_f32(To(c), To(a), To(b)));
#else
  return REX_VMADDFP(a, b, c);
#endif
}
struct Lens {
  f4 scale, offset;
};
NB_INLINE Corner ToPixel(PPCContext& __restrict ctx, const Lens& lens, f4 v, float over_w) {
  ctx.fpscr.enableFlushMode();
  f4 p = Madd(Mul(v, Splat(over_w)), lens.scale, lens.offset);
  NB_STAY(p);
  ctx.fpscr.disableFlushMode();
  Corner r;
#if defined(__aarch64__)
  const float32x4_t f = vfmaq_n_f32(vdupq_n_f32(0.5f), To(p), 16.0f);
  const int32x4_t i = vbslq_s32(vceqq_f32(f, f), vcvtq_s32_f32(f), vdupq_n_s32(INT32_MIN));  // (no number: as fctiwz)
  vst1_s32(&r.x, vget_low_s32(i));
#else
  r.x = int32_t(rex::ppc::fctiwz(REX_FMADDS_KNOWN(double(p[0]), 16.0, 0.5)));
  r.y = int32_t(rex::ppc::fctiwz(REX_FMADDS_KNOWN(double(p[1]), 16.0, 0.5)));
#endif
  float z = p[2];
  z = z >= 0.0f ? z : 0.0f;
  r.z = z - 256.0f >= 0.0f ? 256.0f : z;
  return r;
}
NB_INLINE float Further(float a, float b) { return a - b >= 0.0f ? a : b; }
NB_INLINE i4 Swap32(i4 v) { return simde_mm_castps_si128(Swap(simde_mm_castsi128_ps(v))); }

// One triangle. False: the guard's run ended.
template <class S>
[[gnu::noinline]] bool Fill(uint8_t* base, S& s, uint32_t cells, const Corner& a, const Corner& b, const Corner& c) {
  const auto first = [](int32_t p, int32_t q, int32_t r, int32_t most) {
    const int32_t v = int32_t(uint32_t(std::min(std::min(p, q), r)) + 15) >> 4;
    return uint32_t(std::min(std::max(v, 0), most)) >> 3;
  };
  const auto last = [](int32_t p, int32_t q, int32_t r, uint32_t most) {
    const int32_t v = int32_t(uint32_t(std::max(std::max(p, q), r)) + 15) >> 4;
    return std::min(uint32_t(std::max(v, 0)) >> 3, most);
  };
  const uint32_t x0 = first(a.x, b.x, c.x, 192), x1 = last(a.x, b.x, c.x, 23), y0 = first(a.y, b.y, c.y, 96), y1 = last(a.y, b.y, c.y, 11);
  if (x0 > x1 || y0 > y1) return true;
  float z = Further(Further(a.z, b.z), c.z);
  z = z >= 0.0f ? z : 0.0f;
  const uint32_t depth = std::bit_cast<uint32_t>(z);

  // An edge: e(x, y) = right * y - down * x + e0; how far a cell's best and worst corner are from its first one.
  struct Edge {
    uint32_t right, down, right16, down16, at, best, worst;  // (right, down: for a cell; ..16: for a pixel)
  } e[3];
  const Corner* const of[4] = {&a, &b, &c, &a};
  for (uint32_t k = 0; k < 3; ++k) {
    const uint32_t px = uint32_t(of[k]->x), py = uint32_t(of[k]->y), right = px - uint32_t(of[k + 1]->x), down = py - uint32_t(of[k + 1]->y);
    const uint32_t r = right << 7, d = down << 7;
    e[k].right = r, e[k].down = d, e[k].right16 = right << 4, e[k].down16 = down << 4;
    e[k].best = (int32_t(right << 4) > 0 ? r : 0) - (int32_t(down << 4) < 0 ? d : 0);
    e[k].worst = r - d - e[k].best;
    e[k].at = down * px - right * py + r * y0 - d * x0;
  }
  const i4 count = simde_mm_setr_epi32(0, 1, 2, 3), full = simde_mm_set1_epi32(int(depth)), full_there = Swap32(full);
  i4 near4[3], far4[3], row[3];  // an edge's values along a row of a cell, and what a row adds
  for (uint32_t k = 0; k < 3; ++k) {
    const uint32_t step = 0u - e[k].down16;
    near4[k] = simde_mm_mullo_epi32(count, simde_mm_set1_epi32(int(step)));
    far4[k] = simde_mm_add_epi32(near4[k], simde_mm_set1_epi32(int(step * 4)));
    row[k] = simde_mm_set1_epi32(int(e[k].right16));
  }
  uint32_t line = cells + (y0 * 24 + x0) * 264;
  for (uint32_t y = y0; y <= y1; ++y, line += 24 * 264) {
    uint32_t e0 = e[0].at, e1 = e[1].at, e2 = e[2].at, cell = line;
    for (uint32_t k = 0; k < 3; ++k) e[k].at += e[k].right;
    for (uint32_t x = x0; x <= x1; ++x, cell += 264, e0 -= e[0].down, e1 -= e[1].down, e2 -= e[2].down) {
      if (int32_t((e0 + e[0].best) | (e1 + e[1].best) | (e2 + e[2].best)) < 0) continue;
      uint8_t* const to = At(base, cell);
      if (L32(to + 4) < depth) continue;
      const uint32_t nearest = L32(to);
      if (int32_t(e0 + e[0].worst) > 0 && int32_t(e1 + e[1].worst) > 0 && int32_t(e2 + e[2].worst) > 0) {  // the whole cell
        if (nearest == depth) continue;
        if (nearest > depth) {
          if (!s.Note(cell, 264)) return false;
          for (uint32_t k = 0; k < 256; k += 32) simde_mm_storeu_si128(reinterpret_cast<i4*>(to + k), full_there), simde_mm_storeu_si128(reinterpret_cast<i4*>(to + k + 16), full_there);
          S32(to + 256, depth), S32(to + 260, depth);
          ::banjo::hot::Card(base, cell, 264);
          continue;
        }
      }
      if (!s.Note(cell, 264)) return false;
      if (nearest > depth) S32(to, depth);
      const i4 s0 = simde_mm_set1_epi32(int(e0)), s1 = simde_mm_set1_epi32(int(e1)), s2 = simde_mm_set1_epi32(int(e2));
      i4 l0 = simde_mm_add_epi32(s0, near4[0]), l1 = simde_mm_add_epi32(s1, near4[1]), l2 = simde_mm_add_epi32(s2, near4[2]);
      i4 h0 = simde_mm_add_epi32(s0, far4[0]), h1 = simde_mm_add_epi32(s1, far4[1]), h2 = simde_mm_add_epi32(s2, far4[2]);
      for (uint8_t* p = to + 8; p != to + 264; p += 32) {
        const i4 ol = simde_mm_srai_epi32(simde_mm_or_si128(simde_mm_or_si128(l0, l1), l2), 31), oh = simde_mm_srai_epi32(simde_mm_or_si128(simde_mm_or_si128(h0, h1), h2), 31);
        i4* const q = reinterpret_cast<i4*>(p);
        const i4 u = Swap32(simde_mm_loadu_si128(q)), v = Swap32(simde_mm_loadu_si128(q + 1));
        simde_mm_storeu_si128(q, Swap32(simde_mm_min_epu32(u, simde_mm_or_si128(full, ol))));
        simde_mm_storeu_si128(q + 1, Swap32(simde_mm_min_epu32(v, simde_mm_or_si128(full, oh))));
        l0 = simde_mm_add_epi32(l0, row[0]), l1 = simde_mm_add_epi32(l1, row[1]), l2 = simde_mm_add_epi32(l2, row[2]);
        h0 = simde_mm_add_epi32(h0, row[0]), h1 = simde_mm_add_epi32(h1, row[1]), h2 = simde_mm_add_epi32(h2, row[2]);
      }
      ::banjo::hot::Card(base, cell, 264);
    }
  }
  return true;
}

inline constexpr uint8_t kTriangles[12][3] = {{0, 1, 2}, {2, 1, 4}, {1, 5, 4}, {4, 5, 7}, {5, 3, 7}, {7, 3, 6}, {3, 0, 6}, {6, 0, 2}, {2, 4, 6}, {6, 4, 7}, {1, 0, 5}, {5, 0, 3}};

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(nb_scene::OwnId(0x82382CC0)) || Off(4410)) [[unlikely]] return false;
  if ((L32(At(base, 0x82E2DD80)) & 3) != 3) [[unlikely]] return nb_scene::Left<0x82382CC0>(s);
  const uint8_t* const self = At(base, ctx.r3.u32);
  const uint8_t* const box = At(base, ctx.r4.u32 & ~15u);
  const Lens lens{Ld(At(base, 0x82E2DD70)), Ld(At(base, 0x82E2DD60))};
  const uint32_t cells = L32(self + 208);
  f4 at[8];
  ctx.fpscr.enableFlushMode();
  {
    const f4 r0 = Ld(self + 128), r1 = Ld(self + 144), r2 = Ld(self + 160), r3 = Ld(self + 176);
    for (uint32_t k = 0; k < 8; ++k) {
      at[k] = Through(r0, r1, r2, r3, Ld(box + 16 * k));
      NB_STAY(at[k]);
    }
  }
  ctx.fpscr.disableFlushMode();
  Corner corner[8];
  uint32_t behind = 0;
#if defined(__aarch64__)
  for (uint32_t k = 0; k < 8; k += 4) {
    const float32x4_t w = vuzp2q_f32(vuzp2q_f32(To(at[k]), To(at[k + 1])), vuzp2q_f32(To(at[k + 2]), To(at[k + 3])));
    const float32x4_t over = vdivq_f32(vdupq_n_f32(1.0f), w);
    const uint16x4_t less = vmovn_u32(vcltq_f32(w, vdupq_n_f32(1.0f)));
    behind |= uint32_t(vaddv_u16(vand_u16(less, vcreate_u16(0x0008000400020001ull)))) << k;
    corner[k] = ToPixel(ctx, lens, at[k], vgetq_lane_f32(over, 0)), corner[k + 1] = ToPixel(ctx, lens, at[k + 1], vgetq_lane_f32(over, 1));
    corner[k + 2] = ToPixel(ctx, lens, at[k + 2], vgetq_lane_f32(over, 2)), corner[k + 3] = ToPixel(ctx, lens, at[k + 3], vgetq_lane_f32(over, 3));
  }
#else
  for (uint32_t k = 0; k < 8; ++k) {
    const float w = at[k][3];
    if (w < 1.0f) behind |= 1u << k;
    corner[k] = ToPixel(ctx, lens, at[k], 1.0f / w);
  }
#endif
  if (behind == 255) return true;
  for (const uint8_t* t = kTriangles[0]; t != kTriangles[0] + 36; t += 3) {
    if (!(behind & (1u << t[0] | 1u << t[1] | 1u << t[2]))) [[likely]] {
      if (!Fill(base, s, cells, corner[t[0]], corner[t[2]], corner[t[1]])) return true;
      continue;
    }
    Corner cut[4];
    uint32_t n = 0;
    for (uint32_t k = 0; k < 3; ++k) {
      const uint32_t p = t[k], q = t[k == 2 ? 0 : k + 1];
      const bool from = !(behind >> p & 1), to = !(behind >> q & 1);
      if (from != to) {
        const float w = at[p][3], share = (w - 1.0f) / (w - at[q][3]);
        ctx.fpscr.enableFlushMode();
        f4 v = Madd(Sub(at[q], at[p]), Splat(share), at[p]);
        NB_STAY(v);
        ctx.fpscr.disableFlushMode();
        cut[n++] = ToPixel(ctx, lens, v, 1.0f / v[3]);
      }
      if (to) cut[n++] = corner[q];
    }
    for (uint32_t k = 2; k < n; ++k)
      if (!Fill(base, s, cells, cut[k], cut[k - 1], cut[0])) return true;
  }
  return true;
}
}  // namespace n_82382CC0

// sub_823813D8(view r3, box k r4, camera's planes r5): takes a box of six planes into the view and marks in each of its three grids which cells are in it:
// 2 wholly, 1 partly, nothing outside (sub_82382290, which halves the grid in x and z again and again, and sub_82381778, a piece against the planes).
// THE IDEA: the original asks the planes one after the other with four products and a sum each, for the near and the far corner, and turns the piece's six
// numbers into floats through memory; a piece one cell wide or deep is asked twice, for the same cells both times. Here four planes are asked at once,
// what y adds (the grid is never cut in y) is worked out once a grid, and nothing is asked twice.
// 4,155 cycles a call (three grids), the original 22,788 (18 %; six made-up cameras).
// Not taken over (the copy runs): the image's masks or the game's fixed vectors not as they always are; an empty grid.
namespace n_823813D8 {
using namespace nb_draw;

struct Field {
  uint8_t* base;
  uint32_t cells, wide, deep, k;
  f4 origin, size, more;  // for x0, x1, z0, z1: the grid's corner, a cell's size, what is added around
  f4 a[2], c[2], d[2], by_near[2], by_far[2];
};
NB_INLINE f4 Pick(f4 mask, f4 yes, f4 no) { return Sel(mask, yes, no); }

// 0: outside, 1: partly, 2: inside.
NB_INLINE uint32_t Ask(const Field& f, int32_t x0, int32_t x1, int32_t z0, int32_t z1) {
  const f4 at = Add(n_82382CC0::Madd(f.size, simde_mm_cvtepi32_ps(simde_mm_setr_epi32(x0, x1, z0, z1)), f.origin), f.more);
  const f4 xl = NB_SHUF(at, 0, 0, 0, 0), xh = NB_SHUF(at, 1, 1, 1, 1), zl = NB_SHUF(at, 2, 2, 2, 2), zh = NB_SHUF(at, 3, 3, 3, 3);
  const f4 zero = simde_mm_setzero_ps();
  f4 out[2], cut[2];
  for (uint32_t h = 0; h < 2; ++h) {
    const f4 am = simde_mm_cmpgt_ps(f.a[h], zero), cm = simde_mm_cmpgt_ps(f.c[h], zero);
    const f4 near = Add(Add(Mul(f.a[h], Pick(am, xl, xh)), f.by_near[h]), Add(Mul(f.c[h], Pick(cm, zl, zh)), f.d[h]));
    const f4 far = Add(Add(Mul(f.a[h], Pick(am, xh, xl)), f.by_far[h]), Add(Mul(f.c[h], Pick(cm, zh, zl)), f.d[h]));
    out[h] = simde_mm_cmpgt_ps(near, zero), cut[h] = simde_mm_cmpgt_ps(far, zero);
  }
  const auto any = [](f4 p, f4 q) { return simde_mm_movemask_ps(simde_mm_or_ps(p, q)) != 0; };
#if defined(__aarch64__)
  const auto some = [](f4 p, f4 q) { return vmaxvq_u32(vorrq_u32(vreinterpretq_u32_f32(To(p)), vreinterpretq_u32_f32(To(q)))) != 0; };
  return some(out[0], out[1]) ? 0 : some(cut[0], cut[1]) ? 1 : 2;
#else
  return any(out[0], out[1]) ? 0 : any(cut[0], cut[1]) ? 1 : 2;
#endif
}

template <class S>
[[gnu::noinline]] bool Visit(const Field& f, S& s, int32_t x0, int32_t x1, int32_t z0, int32_t z1) {  // false: the guard's run ended
  const uint32_t state = Ask(f, x0, x1, z0, z1);
  if (!state) return true;
  const auto cell = [&](uint32_t z, uint32_t y) { return f.cells + (((z * f.deep + y) * f.wide + uint32_t(x0)) * 4 + f.k) * 4; };
  if (state == 2) {
    const uint32_t bytes = uint32_t(x1 - x0) * 16 - 12;
    for (int32_t z = z0; z < z1; ++z)
      for (uint32_t y = 0; int32_t(y) < int32_t(f.deep); ++y) {
        const uint32_t at = cell(uint32_t(z), y);
        if (!s.Note(at, bytes)) return false;
        for (uint32_t x = 0; x < bytes; x += 16) S32(At(f.base, at + x), 2);
        ::banjo::hot::Card(f.base, at, bytes);
      }
    return true;
  }
  const bool thin = x1 - x0 == 1, flat = z1 - z0 == 1;
  if (thin && flat) {
    const uint32_t at = cell(uint32_t(z0), 0);
    if (!s.Note(at, 4)) return false;
    S32(At(f.base, at), 1);
    ::banjo::hot::Card(f.base, at, 4);
    return true;
  }
  const int32_t x = (x0 + x1) / 2, z = (z0 + z1) / 2;
  if (thin) return Visit(f, s, x0, x1, z0, z) && Visit(f, s, x0, x1, z, z1);
  if (flat) return Visit(f, s, x0, x, z0, z1) && Visit(f, s, x, x1, z0, z1);
  return Visit(f, s, x0, x, z0, z) && Visit(f, s, x, x1, z0, z) && Visit(f, s, x0, x, z, z1) && Visit(f, s, x, x1, z, z1);
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(nb_scene::OwnId(0x823813D8)) || Off(4411)) [[unlikely]] return false;
  const uint32_t view = ctx.r3.u32, k = ctx.r4.u32, own = view + k * 272;
  const uint8_t* const from = At(base, ctx.r5.u32);
  uint64_t image[4];
  std::memcpy(image, At(base, 0x82E1BCA0), 32);
  bool usual = image[0] == ~0ull && image[1] == ~0ull && !(image[2] | image[3]) && ctx.v67.u64[0] == 0xFFFFFFFFu && !(ctx.v67.u64[1] | ctx.v77.u64[0] | ctx.v77.u64[1]) && !(own & 15);
  const uint8_t* const v = At(base, view);
  for (uint32_t g = 0; g < 3; ++g) {
    const uint8_t* const grid = At(base, L32(v + 1188 + 4 * g));
    usual = usual && int32_t(L32(grid + 68)) > 0 && int32_t(L32(grid + 76)) > 0;
  }
  if (!usual) [[unlikely]] return nb_scene::Left<0x823813D8>(s);
  if (!s.Note(own + 96, 264)) return true;
  uint8_t* const o = At(base, own);
  std::memmove(o + 192, from, 168);
  Field f;
  f4 plane[8];
  const f4 sign = simde_mm_castsi128_ps(simde_mm_setr_epi32(0, 0, 0, INT32_MIN));
  for (uint32_t n = 0; n < 6; ++n) {
    plane[n] = simde_mm_xor_ps(Ld(from + 72 + 16 * n), sign);
    St(o + 96 + 16 * n, plane[n]);
  }
  ::banjo::hot::Card(base, own + 96, 264);
  plane[6] = plane[4], plane[7] = plane[5];
  ctx.fpscr.enableFlushMode();
  f4 b[2];
  for (uint32_t h = 0; h < 2; ++h) {
    f4 p0 = plane[4 * h], p1 = plane[4 * h + 1], p2 = plane[4 * h + 2], p3 = plane[4 * h + 3];
    Turn(p0, p1, p2, p3);
    f.a[h] = p0, b[h] = p1, f.c[h] = p2, f.d[h] = p3;
  }
  f.base = base, f.k = k;
  for (uint32_t g = 0; g < 3; ++g) {
    const uint32_t at = L32(v + 1188 + 4 * g);
    const uint8_t* const grid = At(base, at);
    const f4 origin = Ld(At(base, at & ~15u)), size = Ld(At(base, (at + 32) & ~15u)), more = Mul(Ld(grid + 32), Splat(LF(grid + 64)));
    const f4 minus = simde_mm_castsi128_ps(simde_mm_setr_epi32(INT32_MIN, 0, INT32_MIN, 0));
    f.origin = NB_SHUF(origin, 0, 0, 2, 2), f.size = NB_SHUF(size, 0, 0, 2, 2), f.more = simde_mm_xor_ps(NB_SHUF(more, 0, 0, 2, 2), minus);
    f.wide = L32(grid + 68), f.deep = L32(grid + 72), f.cells = L32(grid + 80);
    const f4 y = Add(n_82382CC0::Madd(NB_SHUF(size, 1, 1, 1, 1), simde_mm_setr_ps(0.0f, float(int32_t(f.deep)), 0.0f, 0.0f), NB_SHUF(origin, 1, 1, 1, 1)), simde_mm_xor_ps(NB_SHUF(more, 1, 1, 1, 1), minus));
    const f4 yl = NB_SHUF(y, 0, 0, 0, 0), yh = NB_SHUF(y, 1, 1, 1, 1);
    for (uint32_t h = 0; h < 2; ++h) {
      const f4 m = simde_mm_cmpgt_ps(b[h], simde_mm_setzero_ps());
      f.by_near[h] = Mul(b[h], Pick(m, yl, yh)), f.by_far[h] = Mul(b[h], Pick(m, yh, yl));
    }
    if (!Visit(f, s, 0, int32_t(f.wide), 0, int32_t(L32(grid + 76)))) break;
  }
  ctx.fpscr.disableFlushMode();
  return true;
}
}  // namespace n_823813D8

}  // namespace banjo::hand
