// From pgr3-nx's app/src/cpu/hot/pgr3_hand_main5.h (30 December 2026). Reference code, not built: see natives/README.md.
// pgr3-nx round 2 (2026-12-30): hand-written natives of the Main XThread's game code in the mode without the render thread
// (renut_direct), under the base's natives guide (docs/hand-and-machine-optimising-guide.md, section 3: at most 80 % of the
// machine copy's cycles, aim for half; no restatement of the original's steps; the plan before the code). The rules of this
// tree: pgr3_hand_common.h. Included inside `namespace banjo::hand` at the end of banjo_hand_natives.h, after
// pgr3_hand_main.h (pgr3wm, n_82233B40's scan) and pgr3_hand_main4.h (PGR3_S7_HAS_NEON); no #include lines. hand.txt has the
// lines with the evidence. In-run A/B targets 3800-3899 (banjo_renut_tuning.cpp's AbName).
//
// The vector code is NEON. A build for another processor (the PC) declines every call (the copy runs) unless it defines
// PGR3_S7_NEON with simde's NEON names, as the standalone test does (tools/r2_native_test).
#pragma once

#if defined(PGR3_S7_NEON_ALIASES)
#include PGR3_S7_NEON_ALIASES
#endif

// ---------------------------------------------------------------------------------------------------------------------
// sub_82233480 - the scene's frustum cull, its second form (Main XThread). r3 = the scene. 1756 bytes: 432 instructions.
// Its caller sub_8224D840 runs either this one or sub_82233B40 (by its r4 byte); both walk the sector's lists of boxes.
//
// The plan (the guide's eight answers):
// 1. What it computes. The camera's view-angle word (+360 of the view at 0x8254550C) is held to at most the float at
//    0x82513260 while the planes are built: when larger, it is stored there, sub_82157EF8 (the view's derived state) runs,
//    sub_82157558 writes the six planes to r1+144..r1+239 (from the matrix at 0x82545610), and the old value is stored
//    back and sub_82157EF8 runs again. Then three lists of 48-byte entries of the sector record R = scene + 56 * (word at
//    scene + 36908) + 36796 (centre at +0, half extents at +16, a pointer at +32; vectors read at their addresses rounded
//    down to 16): an entry is rejected when for some plane p, r > d with d = vmsum4fp(p, centre) and
//    r = vmsum3fp(-|p|, extents) (the scan's exact form: pgr3_hand_cull.h).
//    List 1 [*(R+4), *(R+8)), the six planes: a visible entry's pointer P goes to sub_822499D0 (r3 = scene, r4 = P,
//    r5 = P + 12, r6 = P + 28 when the halfword at P+38 is not negative, else 0, r7 = the halfword at *(P+44), r8 = the
//    halfword at P+38). Lists 2 and 3 have a 7th test, centre . v114 > the extents' w, with v114 = (m12, m28, m44, m60) of
//    the matrix times 1024 / (float(the view's word +8) * the float at 0x825455D0 * the float at 0x8278C460).
//    List 2 [*(R+20), *(R+24)), only when its count is not 0, the byte at 0x82784854 is set and the word at 0x82784700
//    is not 1 (otherwise the function ends there, list 3 too): plane 4 is all zeros if the view word was held (it can
//    reject nothing then). A visible entry's pointer O goes to sub_82233180 (r3 = scene + 1688, r4 = r1 + 104), which
//    appends the pair at r1+104: the key (the halfword at O+76) << 16 plus the low 16 bits of fctidz(centre . v113),
//    v113 = (m8, m24, m40, m56) of the view matrix at 0x82545550 (the depth), and O.
//    List 3 [*(R+36), *(R+40)), the six planes (plane 4 as built) and the 7th test: a visible entry's pointer O goes to
//    sub_82246730 (r3 = scene, r4 = the doubleword at O+64, r5 = O).
// 2. Real calls: once a frame or so (sub_8224D840), lists of hundreds to thousands of entries, most of them rejected. No
//    recordings (the guide's bench is not set up for PGR3): the standalone test (tools/r2_native_test) runs random lists
//    against the recompiled function.
// 3. Where the time goes: its own code, the three loops' plane tests (console, c_int_ab1-4, 250-350 s: 33 of its 35
//    Main XThread samples in the loops' 0xC00 bytes; 0.17 ms a frame).
// 4. What is different: the lists are scanned four entries side by side with the planes held in registers (n_82233B40's
//    FirstVisible: one plane is seven multiplies, five adds and a compare for four entries, one branch decides four), and
//    groups of 16 entries are first bounded and dismissed whole when a plane rejects every box of the group (the group
//    test, pgr3_hand_cull.h). The copy tests an entry at a time: twelve dot products with their reductions and blends.
// 5. Independent: the entries' tests (each reads only its own box); the order of the calls for visible entries is kept,
//    and the scan reads the list's address again after every call, as the copy does at every entry.
// 6. Cycles (llvm-mca, A57, a rejected entry): the copy 74.8 (list 1), 85.8 (list 2), 78.4 (list 3), from the measured
//    build's ELF (out/prof/swint.elf); the scan 18.1 when planes 0 to 3 reject (72.5 for four entries), 24.9 with all six
//    planes (99.4 for four), compiled with the Switch build's flags: 24 to 29 % of the copy. With the group test (off by
//    default), an entry of a dismissed group 8.8.
// 7. Refuses: nothing (any input runs; a stop of the guard's logged form ends it at that store).
// 8. Exactness: the scan's (pgr3_hand_cull.h); plane 4 held at zero is given as +0 words (the copy's v115 / v112 then), so
//    the copy's own products are formed; the scalar part with the generated code's macros in the copy's order (the
//    view word times 0x825455D0's float first, then 0x8278C460's: the reverse of sub_82233B40's); the depth dot in the
//    copy's sum order ((w + z) + (y + x)) and fctidz by rex::ppc::fctidz from the float as SingleToDoublePure widens it;
//    v113's words as the copy's stfs / lvlx pass them (QuietSingleBits).
//    Guest bytes written as the copy writes them: the back chain (REX_CHAIN_STORE), the scene at r1+612 (the caller's
//    frame), the view word at +360 (carded) where the copy writes it, the pair at r1+104 / r1+108 before each call of
//    sub_82233180. Not written: the copy's dead frame (its saves of r23-r31, f31 and v112-v127, and its scratch words at
//    r1+96..r1+128): no callee reads them. Registers as the copy leaves them: r1 and every non-volatile one (the native
//    does not touch them; the callees keep them by the ABI); the volatile ones at the return are not read by the one
//    caller (sub_8224D840 writes each before reading it). Not reproduced: the working values the copy keeps in
//    r23-r31, f31 and v112-v127 while it calls: a callee that saves those registers stores the caller's values instead,
//    in its own dead frame.
// ---------------------------------------------------------------------------------------------------------------------
namespace n_82233480 {

inline constexpr uint32_t kView = 0x8254550Cu;
inline constexpr uint32_t kHeld = 0x82510000u;
inline constexpr uint32_t kMatrix = 0x82545610u;   // r27 = 0x82540000 + 22032: sub_82157558's r4, v114's columns
inline constexpr uint32_t kDepth = 0x82545550u;    // r31 = 0x82540000 + 21840: v113's words
inline constexpr uint32_t kScale1 = 0x825455D0u;   // r29 = 0x82540000 + 21968
inline constexpr uint32_t kScale2 = 0x8278C460u;
inline constexpr uint32_t kFlag = 0x82784854u;
inline constexpr uint32_t kMode = 0x82784700u;
inline constexpr int kAbCopy = 3800;               // in-run A/B: the native declines, the copy runs

#if PGR3_S7_HAS_NEON
// The planes' words as sub_82157558 left them at r1+144..r1+239.
[[gnu::always_inline]] inline n_82233B40::Cols Planes(const uint32_t (&w)[6][4], bool zero4, const uint32_t* s7) {
  n_82233B40::Cols k;
  for (int i = 0; i < 6; ++i) n_82233B40::SetPlane(k, i, w[i]);
  if (zero4) k.p[4] = k.n[4] = vdupq_n_f32(0.0f);  // vor128 v115,v121,v121 / vor128 v112,v121,v121
  k.s = s7 ? vreinterpretq_f32_u32(vld1q_u32(s7)) : vdupq_n_f32(0.0f);
  return k;
}
#endif

template <class C, class S>
inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
#if PGR3_S7_HAS_NEON
  using namespace n_82233B40;
  using pgr3::LdB;
  using pgr3::LdH;
  using pgr3::LdW;
  if (!On(kN82233480)) [[unlikely]] return false;
  const int ab = ::banjo::renut_gpu::g_ab_off_plain;
  if (ab == kAbCopy) [[unlikely]] return false;
  const int mode = CullMode();
  const bool grouped = (mode & kCullGroups) != 0 && ab != kAbNoGroups;
  CullStat* const st = (mode & kCullStats) != 0 ? g_cull_stat + 2 : nullptr;
  const uint64_t scene = ctx.r3.u64;  // r23
  const uint32_t sp0 = ctx.r1.u32;
  const uint32_t sp1 = sp0 - 592u;    // stwu r1,-592(r1)
  s.Hand(kN82233480, 1);

  bool chained = true;
  REX_CHAIN_STORE(chained = pgr3wm::W32(s, base, sp1, sp0));  // the back chain, unless the build elides it
  if (!chained) [[unlikely]] return true;
  if (!pgr3wm::W32(s, base, sp0 + 20u, uint32_t(scene))) [[unlikely]] return true;
  ctx.r1.u32 = sp1;

  // The view angle held while the planes are made.
  PPCCRRegister cr6{};
  PPCRegister held, angle;
  held.f64 = REX_LOAD_D_F64ANY(kHeld, 12896);
  const uint32_t view = LdW(base, kView);
  angle.f64 = REX_LOAD_D_F64ANY(view, 360);
  REX_COMPARE_SINGLES(cr6, angle.f64, held.f64);
  const bool zero4 = cr6.gt;
  if (zero4) {
    if (!s.Note(view + 360u, 4)) [[unlikely]] return true;
    REX_STORE_D_F32ANY_C(view, 360, held.f64);
    ctx.r3.u64 = view;
    C::sub_82157EF8(ctx, base, s);
    if (s.Stopped()) return true;
  }
  ctx.r1.u32 = sp1;
  ctx.r3.u64 = sp1 + 144u;
  ctx.r4.s64 = int64_t(int32_t(kMatrix));
  C::sub_82157558(ctx, base, s);
  if (s.Stopped()) return true;
  held.f64 = REX_LOAD_D_F64ANY(kHeld, 12896);
  REX_COMPARE_SINGLES(cr6, angle.f64, held.f64);
  if (cr6.gt) {
    const uint32_t v = LdW(base, kView);
    if (!s.Note(v + 360u, 4)) [[unlikely]] return true;
    REX_STORE_D_F32ANY_C(v, 360, angle.f64);
    ctx.r1.u32 = sp1;
    ctx.r3.u64 = v;
    C::sub_82157EF8(ctx, base, s);
    if (s.Stopped()) return true;
  }
  uint32_t w[6][4];
  for (uint32_t k = 0; k < 6; ++k) {
    const uint32_t ea = (sp1 + 144u + 16u * k) & ~15u;
    for (uint32_t j = 0; j < 4; ++j) w[k][j] = LdW(base, ea + 4u * j);
  }
  const uint32_t idx = LdW(base, uint32_t(scene) + 36908u);
  const uint32_t rec = uint32_t(uint64_t(idx) * 56u + scene + 36796u);

  // List 1: the six planes; sub_822499D0 for each visible entry.
  if (const uint32_t b1 = LdW(base, rec + 4u); b1 != 0) {
    const int32_t n1 = Div48(LdW(base, rec + 8u) - b1);
    if (n1 > 0) {
      pgr3::Prefetch(base, b1), pgr3::Prefetch(base, b1 + 128u), pgr3::Prefetch(base, b1 + 256u), pgr3::Prefetch(base, b1 + 384u);
      const Cols cols = Planes(w, false, nullptr);
      const GroupPlanes gp = MakeGroupPlanes(cols);
      if (st) st[0].entries += uint32_t(n1);
      for (int32_t i = 0; i < n1; ++i) {
        ctx.fpscr.enableFlushMode();
        i = ScanList<false>(cols, grouped ? &gp : nullptr, true, base, LdW(base, rec + 4u), i, n1, st);
        if (i >= n1) break;
        if (st) ++st[0].visible;
        const uint32_t p = LdW(base, LdW(base, rec + 4u) + 48u * uint32_t(i) + 32u);
        const uint32_t h38 = LdH(base, p + 38u);
        ctx.r1.u32 = sp1;
        ctx.r3.u64 = scene;
        ctx.r4.u64 = p;
        ctx.r5.u64 = uint64_t(p) + 12u;
        ctx.r6.u64 = int32_t(int16_t(h38)) > -1 ? uint64_t(p) + 28u : 0u;
        ctx.r7.u64 = LdH(base, LdW(base, p + 44u));
        ctx.r8.u64 = h38;
        C::sub_822499D0(ctx, base, s);
        if (s.Stopped()) return true;
      }
    }
  }

  // 0x82233728: v114 (the 7th test) and v113 (the depth), as the copy forms them; sub_82252D08 written in (its answer).
  const uint32_t viewword = LdW(base, LdW(base, kView) + 8u);
  ctx.fpscr.disableFlushMode();
  const double scale1 = double(REX_LOAD_D_F32(kScale1, 0));
  const double scale2 = double(REX_LOAD_D_F32(kScale2, 0));
  const double f11 = double(int64_t(int32_t(viewword)));  // extsw, std / lfd, fcfid
  const double f9 = REX_FMULS(double(float(f11)), scale1);  // frsp, fmuls f9,f10,f0
  const double f8 = REX_FMULS(f9, scale2);
  PPCRegister k1024;
  k1024.u32 = REX_RO_U32(0x82010F74, 0x44800000);
  const double q = REX_FDIVS(double(k1024.f32), f8);
  const double f7 = REX_FMULS(q, double(REX_LOAD_D_F32(kMatrix, 60)));
  const double f6 = REX_FMULS(q, double(REX_LOAD_D_F32(kMatrix, 44)));
  const double f5 = REX_FMULS(q, double(REX_LOAD_D_F32(kMatrix, 28)));
  const double f4 = REX_FMULS(q, double(REX_LOAD_D_F32(kMatrix, 12)));
  const uint32_t s7[4] = {pgr3::Word(float(f4)), pgr3::Word(float(f5)), pgr3::Word(float(f6)), pgr3::Word(float(f7))};
  const float dm[4] = {pgr3::Bits(rex::ppc::QuietSingleBits(LdW(base, kDepth + 8u))),
                       pgr3::Bits(rex::ppc::QuietSingleBits(LdW(base, kDepth + 24u))),
                       pgr3::Bits(rex::ppc::QuietSingleBits(LdW(base, kDepth + 40u))),
                       pgr3::Bits(rex::ppc::QuietSingleBits(LdW(base, kDepth + 56u)))};

  // List 2, and the conditions that end the function before list 3.
  const uint32_t b2 = LdW(base, rec + 20u);
  const int32_t n2 = b2 == 0 ? 0 : Div48(LdW(base, rec + 24u) - b2);
  if (n2 == 0 || LdB(base, kFlag) == 0 || int32_t(LdW(base, kMode)) == 1) {
    if (st) CullCounted();
    ctx.r1.u32 = sp0;
    return true;
  }
  if (n2 > 0) {
    const uint32_t b2p = LdW(base, rec + 20u);
    pgr3::Prefetch(base, b2p), pgr3::Prefetch(base, b2p + 128u), pgr3::Prefetch(base, b2p + 256u), pgr3::Prefetch(base, b2p + 384u);
    const Cols cols = Planes(w, zero4, s7);
    const GroupPlanes gp = MakeGroupPlanes(cols);
    if (st) st[1].entries += uint32_t(n2);
    for (int32_t i = 0; i < n2; ++i) {
      ctx.fpscr.enableFlushMode();
      i = ScanList<true>(cols, grouped ? &gp : nullptr, true, base, LdW(base, rec + 20u), i, n2, st ? st + 1 : nullptr);
      if (i >= n2) break;
      if (st) ++st[1].visible;
      const uint32_t entry = LdW(base, rec + 20u) + 48u * uint32_t(i);
      // vmsum4fp128 (centre first): (cw*m3 + cz*m2) + (cy*m1 + cx*m0), its word 0 read back by lfs.
      const uint32_t ec = entry & ~15u;
      const float cx = pgr3::Bits(LdW(base, ec)), cy = pgr3::Bits(LdW(base, ec + 4u)), cz = pgr3::Bits(LdW(base, ec + 8u)),
                  cw = pgr3::Bits(LdW(base, ec + 12u));
      const float pw = cw * dm[3], pz = cz * dm[2], py = cy * dm[1], px = cx * dm[0];
      const float depth = (pw + pz) + (py + px);
      const uint64_t key = (uint64_t(LdH(base, LdW(base, entry + 32u) + 76u)) << 16) +
                           (uint64_t(rex::ppc::fctidz(rex::ppc::SingleToDoublePure(pgr3::Word(depth)))) & 0xFFFFu);
      const uint32_t obj = LdW(base, entry + 32u);
      if (!pgr3wm::W32(s, base, sp1 + 108u, obj)) [[unlikely]] return true;
      if (!pgr3wm::W32(s, base, sp1 + 104u, uint32_t(key))) [[unlikely]] return true;
      ctx.r1.u32 = sp1;
      ctx.r3.u64 = scene + 1688u;
      ctx.r4.u64 = sp1 + 104u;
      C::sub_82233180(ctx, base, s);
      if (s.Stopped()) return true;
    }
  }

  // List 3: the six planes as built and the 7th test; sub_82246730 for each visible entry.
  if (const uint32_t b3 = LdW(base, rec + 36u); b3 != 0) {
    const int32_t n3 = Div48(LdW(base, rec + 40u) - b3);
    if (n3 > 0) {
      const uint32_t b3p = LdW(base, rec + 36u);
      pgr3::Prefetch(base, b3p), pgr3::Prefetch(base, b3p + 128u);
      const Cols cols = Planes(w, false, s7);
      const GroupPlanes gp = MakeGroupPlanes(cols);
      if (st) st[2].entries += uint32_t(n3);
      for (int32_t i = 0; i < n3; ++i) {
        ctx.fpscr.enableFlushMode();
        i = ScanList<true>(cols, grouped ? &gp : nullptr, true, base, LdW(base, rec + 36u), i, n3, st ? st + 2 : nullptr);
        if (i >= n3) break;
        if (st) ++st[2].visible;
        const uint32_t obj = LdW(base, LdW(base, rec + 36u) + 48u * uint32_t(i) + 32u);
        ctx.r1.u32 = sp1;
        ctx.r3.u64 = scene;
        ctx.r4.u64 = pgr3::LdD(base, obj + 64u);
        ctx.r5.u64 = obj;
        C::sub_82246730(ctx, base, s);
        if (s.Stopped()) return true;
      }
    }
  }
  if (st) CullCounted();
  ctx.r1.u32 = sp0;
  return true;
#else
  (void)ctx, (void)base, (void)s;
  return false;
#endif
}

}  // namespace n_82233480

#if defined(PGR3_S7_NEON_ALIASES)
#include PGR3_S7_NEON_UNALIASES
#endif
