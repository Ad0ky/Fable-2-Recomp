// From pgr3-nx's app/src/cpu/hot/pgr3_hand_cull.h (30 December 2026). Reference code, not built: see natives/README.md.
// pgr3-nx perf slice 6 (2026-12-29): the scan of sub_82233B40's native (the scene's frustum cull, pgr3_hand_main.h), in a
// file of its own so that the standalone check runs this very code (tools/natives_check/pgr3_cull_check.cpp, against the
// machine copy's own statements). Included inside `namespace banjo::hand::n_82233B40`; no #include lines. It needs
// <arm_neon.h> (or simde's), pgr3::Prefetch and ::banjo::hot::Raw.
//
// What it computes: for 48-byte entries (centre c at +0, half extents e at +16, guest words, the vectors at their addresses
// rounded down to 16 as lvx128 reads them), whether some plane rejects the entry: for plane i = (a, b, c, d),
// d_i = (cw*d + cz*c) + (cy*b + cx*a) and r_i = (+0 + ez*(-|c|)) + (ey*(-|b|) + ex*(-|a|)), rejected when r_i > d_i (the
// copy's simde_mm_dp_ps on the A57: the products, the masked lane +0, then (l0 + l1) + (l2 + l3), and its vcmpgtfp); in
// the second list also when (cw*s3 + cz*s2) + (cy*s1 + cx*s0) > ew, s = v114 (its 7th test).
// What is done differently: four entries side by side, an entry a lane (their components transposed once), so a plane's
// test is seven multiplies, five adds and a compare for four entries; the copy (and the 2026-12-02 native, a plane a lane)
// ran planes 4 and 5 in a vector of four with two lanes wasted and reduced across vectors. No lane is wasted, the 13 plane
// vectors stay in registers through a scan, one branch tests four entries, and planes 4 and 5 (and the 7th test) are
// skipped for four entries that planes 0 to 3 have rejected already.
// Exactness: every product has the copy's operands (multiplication commutes exactly) and every sum the copy's order. The +0
// of r is left out: it can only turn a -0 product into +0, which changes the sum's sign of zero at most, and r > d sees
// neither the sign of a zero nor a NaN's payload, so each test decides as the copy's. An entry is rejected when any of
// its tests says so, which does not depend on their order: skipping tests for entries already rejected changes nothing.
// The flush mode is the copy's (the caller sets it as the copy does; the same operations on the same values flush alike).

#if defined(__aarch64__) && !defined(PGR3_CULL_PORTABLE)
// The low (high) 64 bits of a and b: GCC writes vtrn1q_f64 as ZIP1, the same shuffle at three times the cost on the A57
// (Table Tennis' lows2 / highs2, natives/tabletennis/fast/tt_simd.h).
[[gnu::always_inline]] inline float32x4_t Lows2(float32x4_t a, float32x4_t b) {
  float32x4_t r;
  __asm__("trn1 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(a), "w"(b));
  return r;
}
[[gnu::always_inline]] inline float32x4_t Highs2(float32x4_t a, float32x4_t b) {
  float32x4_t r;
  __asm__("trn2 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(a), "w"(b));
  return r;
}
#else
[[gnu::always_inline]] inline float32x4_t Lows2(float32x4_t a, float32x4_t b) {
  return vreinterpretq_f32_f64(vtrn1q_f64(vreinterpretq_f64_f32(a), vreinterpretq_f64_f32(b)));
}
[[gnu::always_inline]] inline float32x4_t Highs2(float32x4_t a, float32x4_t b) {
  return vreinterpretq_f32_f64(vtrn2q_f64(vreinterpretq_f64_f32(a), vreinterpretq_f64_f32(b)));
}
#endif

// The planes as a scan holds them: plane i's words a, b, c, d in p[i] (host lane k = guest word k), its -|a|, -|b|, -|c|
// in n[i] (the copy's vandc128 / vxor128 with the sign mask; lane 3 unused), and the 7th test's v114 words in s.
struct Cols {
  float32x4_t p[6], n[6], s;
};

// Guest words (big-endian) of one plane, and the same with the sign bit set.
[[gnu::always_inline]] inline void SetPlane(Cols& k, int i, const uint32_t w[4]) {
  const uint32x4_t v = vld1q_u32(w);
  k.p[i] = vreinterpretq_f32_u32(v);
  k.n[i] = vreinterpretq_f32_u32(vorrq_u32(v, vdupq_n_u32(0x80000000u)));
}

// Plane (p, n) against four entries, an entry a lane: all ones where r > d.
[[gnu::always_inline]] inline uint32x4_t PlaneRejects(float32x4_t p, float32x4_t n, float32x4_t cx, float32x4_t cy,
                                                      float32x4_t cz, float32x4_t cw, float32x4_t ex, float32x4_t ey,
                                                      float32x4_t ez) {
  const float32x4_t d = vaddq_f32(vaddq_f32(vmulq_laneq_f32(cw, p, 3), vmulq_laneq_f32(cz, p, 2)),
                                  vaddq_f32(vmulq_laneq_f32(cy, p, 1), vmulq_laneq_f32(cx, p, 0)));
  const float32x4_t r =
      vaddq_f32(vmulq_laneq_f32(ez, n, 2), vaddq_f32(vmulq_laneq_f32(ey, n, 1), vmulq_laneq_f32(ex, n, 0)));
  return vcgtq_f32(r, d);
}

// Four guest vectors (big-endian words) by component: x[j] = word 0 of vector j, and so on.
[[gnu::always_inline]] inline void Transpose(uint8_t* a0, uint8_t* a1, uint8_t* a2, uint8_t* a3, float32x4_t& x,
                                             float32x4_t& y, float32x4_t& z, float32x4_t& w) {
  const float32x4_t v0 = vld1q_f32(reinterpret_cast<const float*>(a0)), v1 = vld1q_f32(reinterpret_cast<const float*>(a1)),
                    v2 = vld1q_f32(reinterpret_cast<const float*>(a2)), v3 = vld1q_f32(reinterpret_cast<const float*>(a3));
  const float32x4_t t0 = vtrn1q_f32(v0, v1), t1 = vtrn2q_f32(v0, v1), t2 = vtrn1q_f32(v2, v3), t3 = vtrn2q_f32(v2, v3);
  // The bytes of each word turned once, after the shuffles (they move whole words).
  const auto be = [](float32x4_t v) { return vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_f32(v))); };
  x = be(Lows2(t0, t2));
  y = be(Lows2(t1, t3));
  z = be(Highs2(t0, t2));
  w = be(Highs2(t1, t3));
}

// The first entry in [i, n) of the list at guest address `list` that no test rejects, or n (n <= i: i). Reads only: the
// caller reads the list's address again after every guest call, as the copy reloads it for every entry, so an entry read
// here before a call is read again after it. Past the list's end the last entry stands in (read again): nothing beyond
// the list is read. kEarly: planes 4 and 5 (and the 7th test) skipped for four entries
// planes 0 to 3 have rejected (in-run A/B 3602 turns that off). Not inlined: the plane vectors are loaded once a scan.
template <bool kSeventh, bool kEarly>
[[gnu::noinline]] int32_t FirstVisible(const Cols& cols, uint8_t* base, uint32_t list, int32_t i, int32_t n) {
  const Cols k = cols;
  for (; i < n; i += 4) {
    const uint32_t left = uint32_t(n - i);
    const uint32_t o0 = list + 48u * uint32_t(i);
    const uint32_t o1 = left > 1u ? o0 + 48u : o0, o2 = left > 2u ? o0 + 96u : o1, o3 = left > 3u ? o0 + 144u : o2;
    pgr3::Prefetch(base, o0 + 512u), pgr3::Prefetch(base, o0 + 576u), pgr3::Prefetch(base, o0 + 640u);
    float32x4_t cx, cy, cz, cw, ex, ey, ez, ew;
    Transpose(::banjo::hot::Raw(base, o0 & ~15u), ::banjo::hot::Raw(base, o1 & ~15u), ::banjo::hot::Raw(base, o2 & ~15u),
              ::banjo::hot::Raw(base, o3 & ~15u), cx, cy, cz, cw);
    Transpose(::banjo::hot::Raw(base, (o0 + 16u) & ~15u), ::banjo::hot::Raw(base, (o1 + 16u) & ~15u),
              ::banjo::hot::Raw(base, (o2 + 16u) & ~15u), ::banjo::hot::Raw(base, (o3 + 16u) & ~15u), ex, ey, ez, ew);
    // Lanes past the list's end hold the last entry again: when it is visible, its own lane comes first.
    uint32x4_t m = vorrq_u32(PlaneRejects(k.p[0], k.n[0], cx, cy, cz, cw, ex, ey, ez),
                             PlaneRejects(k.p[1], k.n[1], cx, cy, cz, cw, ex, ey, ez));
    m = vorrq_u32(m, vorrq_u32(PlaneRejects(k.p[2], k.n[2], cx, cy, cz, cw, ex, ey, ez),
                               PlaneRejects(k.p[3], k.n[3], cx, cy, cz, cw, ex, ey, ez)));
    if (!kEarly || vminvq_u32(m) == 0u) {
      m = vorrq_u32(m, vorrq_u32(PlaneRejects(k.p[4], k.n[4], cx, cy, cz, cw, ex, ey, ez),
                                 PlaneRejects(k.p[5], k.n[5], cx, cy, cz, cw, ex, ey, ez)));
      if constexpr (kSeventh) {
        const float32x4_t s = vaddq_f32(vaddq_f32(vmulq_laneq_f32(cw, k.s, 3), vmulq_laneq_f32(cz, k.s, 2)),
                                        vaddq_f32(vmulq_laneq_f32(cy, k.s, 1), vmulq_laneq_f32(cx, k.s, 0)));
        m = vorrq_u32(m, vcgtq_f32(s, ew));
      }
    }
    // 16 bits an entry, all ones where it is rejected.
    const uint64_t rejected = vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(m)), 0);
    if (rejected != ~uint64_t(0)) return i + int32_t(uint32_t(__builtin_ctzll(~rejected)) >> 4);
  }
  return n;
}

// ---------------------------------------------------------------------------------------------------------------------
// pgr3-nx round 2 (2026-12-30): whole groups of entries dismissed by one test (the natives guide's pattern 4, "dismiss
// many items with one test"), for both culls (sub_82233B40's native and sub_82233480's, pgr3_hand_main5.h).
//
// The lists are a sector's objects, and most of them lie behind or beside the camera. FirstVisible tests every entry
// against every plane (19 to 28 cycles an entry by llvm-mca). The group test first reads the kGroup entries' boxes once,
// keeping per component the least and the greatest centre word and the least and the greatest extent word (four min /
// max an entry), and asks each plane whether it rejects every box of the group at once.
//
// Why that is the copy's answer for every entry. For one entry and plane p, the copy rejects when r > d, r and d its float
// sums of d = p.c (four products) and r = -(|p.x| e.x + |p.y| e.y + |p.z| e.z). In real numbers that is
// G = sum_k p_k c_k + sum_{k<3} |p_k| e_k < 0. Over the group, U = sum_k max(p_k cmin_k, p_k cmax_k) + sum_{k<3} |p_k|
// emax_k is at least every entry's G. The copy's d and r differ from the real sums by at most three roundings each,
// relative to their terms (3 * 2^-24 * M, M = sum_k |p_k| cabs_k + sum_{k<3} |p_k| eabs_k with cabs, eabs the greatest
// magnitudes in the group), plus flushed underflows (2^-126 each, under 2^-120 together). U and M here are computed in
// single precision (fused products, under 2^-20 * M of rounding). So when U + M * 2^-18 < -2^-100 for some plane, every
// entry of the group has r > d in the copy's arithmetic for that plane: each one is rejected, as the copy finds (an entry
// is rejected when any plane says so; the order of the tests does not matter). The 7th test is not asked here (it can
// only reject more): entries of a group that is not dismissed go through FirstVisible as before.
// NaN and infinity: FMIN / FMAX return a NaN when either operand is one, so a NaN word makes U a NaN; an infinite word
// makes M infinite (or a NaN). Either way U + M * 2^-18 < -2^-100 is false and the group goes to FirstVisible. The same
// for a plane with such a word. Denormals: the Switch build flushes them in vector code, here and in the copy alike.
// Reads only, and only the group's own entries (the scan never reads past the list's end).
//
// Cost (llvm-mca, A57, compiled with the Switch build's flags, -ffp-contract=off among them): the test of a 16-entry group
// 189 instructions, 140.8 cycles (8.8 an entry: every 128-bit float operation is two micro-ops there, and an entry needs
// its byte reversal and four min / max), against FirstVisible's 72.5 cycles for four entries that planes 0 to 3 reject
// (18.1 an entry; 99.4 with all six planes). A dismissed group saves about 9 cycles an entry, one that is not dismissed
// costs 8.8 more: it pays when more than about half the entries lie in dismissed groups. Off by default until the game's
// lists show that (pgr3_cull_groups); pgr3_cull_stats counts the groups tested and dismissed (the log line "[pgr3 cull]"),
// and in-run A/B 3801 turns it off in its off half when the key is on.

// The six planes by lane for the group test: [0] planes 0-3, [1] planes 4, 5, 4, 5; a, b, c, d their components and
// ma, mb, mc, md the components' magnitudes.
struct GroupPlanes {
  float32x4_t a[2], b[2], c[2], d[2], ma[2], mb[2], mc[2], md[2];
};

[[gnu::always_inline]] inline GroupPlanes MakeGroupPlanes(const Cols& k) {
  GroupPlanes g;
  for (int h = 0; h < 2; ++h) {
    const float32x4_t p0 = k.p[h ? 4 : 0], p1 = k.p[h ? 5 : 1], p2 = k.p[h ? 4 : 2], p3 = k.p[h ? 5 : 3];
    const float32x4_t t0 = vtrn1q_f32(p0, p1), t1 = vtrn2q_f32(p0, p1), t2 = vtrn1q_f32(p2, p3), t3 = vtrn2q_f32(p2, p3);
    g.a[h] = Lows2(t0, t2), g.b[h] = Lows2(t1, t3), g.c[h] = Highs2(t0, t2), g.d[h] = Highs2(t1, t3);
    g.ma[h] = vabsq_f32(g.a[h]), g.mb[h] = vabsq_f32(g.b[h]), g.mc[h] = vabsq_f32(g.c[h]), g.md[h] = vabsq_f32(g.d[h]);
  }
  return g;
}

// true: some plane rejects every one of the kGroup entries from guest address o0 (48 bytes apart; the vectors at their
// addresses rounded down to 16, as lvx128 reads them).
template <int kGroup>
[[gnu::always_inline]] inline bool GroupOut(const GroupPlanes& g, uint8_t* base, uint32_t o0) {
  static_assert(kGroup >= 2 && kGroup % 2 == 0);
  // (o0 + 48 j) & ~15 = (o0 & ~15) + 48 j, and the extents' (o0 + 16 + 48 j) & ~15 lie 16 further: one rounded address
  // for the group, the rest at fixed offsets from it.
  const uint8_t* const p = ::banjo::hot::Raw(base, o0 & ~15u);
  const auto ld = [&](uint32_t off) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p + off))); };
  // Two running bounds each (even and odd entries) so that no chain of min / max is longer than half the group.
  float32x4_t c0 = ld(0), c1 = ld(48u), e0 = ld(16u), e1 = ld(64u);
  float32x4_t cmin0 = c0, cmax0 = c0, cmin1 = c1, cmax1 = c1, emin0 = e0, emax0 = e0, emin1 = e1, emax1 = e1;
  for (int j = 2; j < kGroup; j += 2) {
    const uint32_t o = 48u * uint32_t(j);
    const float32x4_t ca = ld(o), cb = ld(o + 48u), ea = ld(o + 16u), eb = ld(o + 64u);
    cmin0 = vminq_f32(cmin0, ca), cmax0 = vmaxq_f32(cmax0, ca), emin0 = vminq_f32(emin0, ea), emax0 = vmaxq_f32(emax0, ea);
    cmin1 = vminq_f32(cmin1, cb), cmax1 = vmaxq_f32(cmax1, cb), emin1 = vminq_f32(emin1, eb), emax1 = vmaxq_f32(emax1, eb);
  }
  const float32x4_t cmin = vminq_f32(cmin0, cmin1), cmax = vmaxq_f32(cmax0, cmax1);
  const float32x4_t emin = vminq_f32(emin0, emin1), emax = vmaxq_f32(emax0, emax1);
  const float32x4_t cabs = vmaxq_f32(vabsq_f32(cmin), vabsq_f32(cmax)), eabs = vmaxq_f32(vabsq_f32(emin), vabsq_f32(emax));
  uint32x4_t out = vdupq_n_u32(0);
  for (int h = 0; h < 2; ++h) {
    float32x4_t u = vmaxq_f32(vmulq_laneq_f32(g.a[h], cmin, 0), vmulq_laneq_f32(g.a[h], cmax, 0));
    u = vaddq_f32(u, vmaxq_f32(vmulq_laneq_f32(g.b[h], cmin, 1), vmulq_laneq_f32(g.b[h], cmax, 1)));
    u = vaddq_f32(u, vmaxq_f32(vmulq_laneq_f32(g.c[h], cmin, 2), vmulq_laneq_f32(g.c[h], cmax, 2)));
    u = vaddq_f32(u, vmaxq_f32(vmulq_laneq_f32(g.d[h], cmin, 3), vmulq_laneq_f32(g.d[h], cmax, 3)));
    u = vfmaq_laneq_f32(u, g.ma[h], emax, 0);
    u = vfmaq_laneq_f32(u, g.mb[h], emax, 1);
    u = vfmaq_laneq_f32(u, g.mc[h], emax, 2);
    float32x4_t m = vmulq_laneq_f32(g.ma[h], cabs, 0);
    m = vfmaq_laneq_f32(m, g.mb[h], cabs, 1);
    m = vfmaq_laneq_f32(m, g.mc[h], cabs, 2);
    m = vfmaq_laneq_f32(m, g.md[h], cabs, 3);
    m = vfmaq_laneq_f32(m, g.ma[h], eabs, 0);
    m = vfmaq_laneq_f32(m, g.mb[h], eabs, 1);
    m = vfmaq_laneq_f32(m, g.mc[h], eabs, 2);
    out = vorrq_u32(out, vcltq_f32(vfmaq_f32(u, m, vdupq_n_f32(0x1p-18f)), vdupq_n_f32(-0x1p-100f)));
  }
  return vmaxvq_u32(out) != 0u;
}

// What pgr3_cull_stats counts, a row a list: the entries in the lists, the groups tested and dismissed, the visible
// entries (the callees called).
struct CullStat {
  uint64_t entries, groups, out, visible;
};

// FirstVisible with the group test in front: groups start at multiples of kGroup in the list, so a scan that resumes
// after a visible entry finishes that group entry by entry and tests the next ones whole. A group is tested only when
// all its entries lie in [i, n): the tail of the list goes entry by entry. The same answer as FirstVisible (above).
template <bool kSeventh, bool kEarly, int kGroup = 16>
[[gnu::noinline]] int32_t FirstVisibleGrouped(const Cols& cols, const GroupPlanes& g, uint8_t* base, uint32_t list,
                                              int32_t i, int32_t n, CullStat* st) {
  while (i < n) {
    if (i % kGroup == 0 && n - i >= kGroup) {
      const bool out = GroupOut<kGroup>(g, base, list + 48u * uint32_t(i));
      if (st) ++st->groups, st->out += out;
      if (out) {
        i += kGroup;
        continue;
      }
    }
    const int32_t end = n - i > kGroup - i % kGroup ? i + (kGroup - i % kGroup) : n;
    const int32_t j = FirstVisible<kSeventh, kEarly>(cols, base, list, i, end);
    if (j < end) return j;
    i = end;
  }
  return n;
}
