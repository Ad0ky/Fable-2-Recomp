#!/usr/bin/env python3
"""banjo_gpu3_cover_bare (A/B 4345) and banjo_gpu3_depth_clear_alone (A/B 4346): a resolve left in a target's image is not copied out before a
pass that draws over all of the target, nor before a clear of the depth beside it. The program's own code (render/draw.cpp: the fast path's test
of a target that holds a resolve, CoverTakeFastLocked, CoverTakeLocked, the shaders' part of the proof, the clear's question, the whole hand-over
as handover_share_test.py takes it) against plain memory: random passes that cover their target or do not, whatever the proof says of those that
do, clears, resolves and reads. Every texture must show what its resolve saw, every target what was drawn into it over what it held. A draw must not
go on with what it read of its targets before they changed. And a frame as the game's (the icons, the blur's chain) copies nothing out.
  python tools/tests/cover_bare_test.py [--mutants]"""
import sys

import handover_share_test as share
from handover_share_test import between, function, read


def once(text, old, new):
    if text.count(old) != 1:
        sys.exit('cover_bare_test: %d times: %s' % (text.count(old), old[:90]))
    return text.replace(old, new)


def mock():
    m = once(share.MOCK, 'struct DrawCall {}; struct ShaderRecord { uint64_t hash = 0; }; struct VertexDeclarationRecord {}; struct FloatConstants {}; '
             'struct Targets { HostSurface *colors[4] = {}; };',
             'struct DrawCall { u32 primitive = 4, count = 3; bool shape = true, covers = true; int says = 0; };  // (what it draws; what the proof says of it)\n'
             'struct PositionProgram { bool bare = false; };\n'
             'constexpr u32 kShaderFlagPixelKill = 1, kShaderFlagPixelDepth = 2; struct ShaderCacheEntry { u32 shaderFlags = 0; };\n'
             'struct ShaderRecord { uint64_t hash = 0; std::shared_ptr<const PositionProgram> position; bool export_only = false; const ShaderCacheEntry *entry = nullptr; };\n'
             'struct VertexDeclarationRecord {}; struct FloatConstants {}; struct ReplayConstants {}; struct MadeGeometry {};\n'
             'struct Targets { HostSurface *colors[4] = {}; uint32_t color_count = 1, width = 0, height = 0; HostSurface *depth = nullptr; };')
    m = once(m, 'static bool DepthHandOverOn() { return true; }',
             'static bool TtAbOn(int) { return true; } static bool DmcColorHandOverReadonlyOn() { return false; } static bool DepthHandOverOn() { return true; }')
    m = once(m, 'namespace rex { template <class F> bool LatchedFlag(std::atomic<int8_t> &, F) { return false; } }',
             'namespace rex { template <class F> bool LatchedFlag(std::atomic<int8_t> &, F f) { return f(); } }')
    return m + r'''
static bool SsasrPingPongOn() { return false; } static bool Pgr3PostHandOverOn() { return false; } static bool CoverProofOn() { return true; }
static bool FLAGS_renut_handover_cover_diag = false, FLAGS_tt_cover_refused_fast = true;
struct CoverAsk { bool depth = false; const FloatConstants *pixel = nullptr; };
static bool DepthReplaces(u32) { return false; } static bool CoverDepthAsked(const HostSurface &, const DrawCall &, const ShaderRecord &, const ShaderRecord *) { return false; }  // port 2276: not here
static bool g_wiped = false, g_wipes = true; static bool EdramWipedAny(const Targets &) { return g_wiped; }  // port 2270: a clear through another view that waits
static int CoverShapeOf(const DrawCall &c) { return c.shape ? 0 : -1; } enum class CoverShape { A }; static int CoverCorners(CoverShape) { return 0; }
static FloatConstants DrawFloatConstants(const u8 *, const ReplayConstants *, bool) { return {}; }
enum { kFastHandedTarget }; static int g_misses = 0; static int FastMiss(int) { ++g_misses; return 0; }
'''


def fast(draw):
    """FastDrawLocked's test of a target that holds a resolve, between a stand-in for what the draw read of its targets and one for the draw."""
    text = between(draw, '  if (!unhanded && targets.color_count && targets.colors[0] && targets.colors[0]->handed) [[unlikely]] {\n',
                   '  if (Fw(fw, kFwCopyDraws) && device_ps && (device_ps->copies_fetch >= 0 ||')
    return r'''
static int g_entries = 0; static uint64_t g_made_epoch = 0;
template <bool kUsual>
[[gnu::noinline]] int FastDrawLocked(const u8 *device_state, const DrawCall &call, const ReplayConstants *replay, const MadeGeometry *made, uint64_t fw_word, uint64_t ft_word) {
  ++g_entries;
  const uint64_t read_at = g_surface_epoch;  // (the targets, and what hangs on them)
  if (made) CHECK(read_at == g_made_epoch, "a steady draw is asked for though a target changed");
  const GuestDevice device; const Targets targets = g_now.targets; const ShaderRecord *const vs = &g_now.vs, *const device_ps = &g_now.ps;
  const VertexDeclarationRecord *const declaration = nullptr; const u32 *const shader_strides = nullptr; const bool unhanded = false;
''' + text + r'''
  DrawnOutLocked(targets);
  CHECK(read_at == g_surface_epoch, "the draw goes on with what it read of the targets before one changed");
  return 1;
}
'''


NOW = r'''
static struct { Targets targets; ShaderRecord vs, ps; } g_now;
static int g_asked = 0;
static bool AlphaTexelPass(const ShaderRecord *) { return false; }  // (alpha_texel_test.py)
int DrawCoversTargetLocked(const GuestDevice &, const DrawCall &call, const ShaderRecord &vs, const ShaderRecord *ps, const VertexDeclarationRecord *, const u32 *, const Targets &,
                           const FloatConstants &, CoverVertex *, void *, const CoverAsk &) { ++g_asked; return CoverRefusedByShaders(vs, ps) ? 7 : call.says; }
static void DrawnOutLocked(const Targets &t) { for (u32 i = 0; i < t.color_count; ++i) if (t.colors[i]->handed) DepthHandOverBeforeBindLocked(t.colors[i], nullptr, 0); }
'''


def code(draw, surfaces, header):
    dead = ('RestoreExchangeLocked',)
    more = [between(draw, 'REXCVAR_DEFINE_BOOL(banjo_gpu3_cover_bare,', 'inline int CoverShapeOf('),
            function(draw, '[[gnu::noinline]] bool CoverRefusedFast(').replace('++g_cover_refused_fast;', ''), NOW,
            between(draw, 'uint64_t g_cover_answers[11]', '// Port 1545 (renut_covered_clears)').replace('std::max(v[i].p[0].err, v[i].p[1].err)', '0').replace(
                'v[i].p[0].v, v[i].p[1].v, v[i].p[2].v, v[i].p[3].v,', ''),
            between(draw, 'u32 g_cover_fast[2] = {};', 'bool SteadyVerifyArmed();  // below').replace(
                between(draw, 'bool CoverTakeLocked(const GuestDevice &device, const DrawCall &call, const ShaderRecord &vs, const ShaderRecord *ps,\n', '[[gnu::noinline]] bool CoverTakeFastLocked('), ''),
            fast(draw), between(draw, 'REXCVAR_DEFINE_BOOL(banjo_gpu3_depth_clear_alone,', '// Port 1621: a clear as nearly every one is,')]
    text = share.code(draw, surfaces, header, main=share.MAIN[:share.MAIN.index('int main() {')] + MAIN, more=more)
    return once(text, 'uint64_t g_cover_answers[11]', 'static u32 g_cover_fast[2]; uint64_t g_cover_answers[11]').replace('u32 g_cover_fast[2] = {};', '')


MAIN = r'''
static const ShaderCacheEntry g_plain{0}, g_kills{kShaderFlagPixelKill};
static const std::shared_ptr<const PositionProgram> g_bare = std::make_shared<PositionProgram>(PositionProgram{true}), g_tabled = std::make_shared<PositionProgram>(PositionProgram{false});
static int g_full = 0, g_steady_draws = 0;
struct Passes : World {
  // A draw into target i by either way: over all of it, or over a part (then what it held is seen as well).
  void pass(int i, const DrawCall &call, const std::shared_ptr<const PositionProgram> &program, bool kills, bool steady) {
    g_now.targets = {}; g_now.targets.colors[0] = &s[i]; g_now.vs.position = program; g_now.vs.entry = &g_plain; g_now.ps.entry = kills ? &g_kills : &g_plain;
    const MadeGeometry made; g_made_epoch = g_surface_epoch;
    if (!FastDrawLocked<true>(nullptr, call, nullptr, steady ? &made : nullptr, 0, 0)) {  // the full way, as DrawStateLockedInner has it
      ++g_full;
      CoverTakeLocked({}, call, g_now.vs, &g_now.ps, nullptr, nullptr, g_now.targets, {}, {});
      DrawnOutLocked(g_now.targets);
    }
    g_steady_draws += steady;
    CHECK(s[i].handed == 0, "a draw into an image that a texture shows");
    written(s[i]);
    const uint64_t drawn = next++;
    s[i].texture->content = call.covers ? drawn : s[i].texture->content * 1000003 ^ drawn; is[i] = call.covers ? drawn : is[i] * 1000003 ^ drawn; ++s[i].writes;
  }
  // The depth cleared with colour target i beside it (ClearTargets): alone, or with the bind that draws the colour's resolve out.
  bool clear_depth(int i, u32 flags) {
    Targets t; t.colors[0] = &s[i]; t.depth = &s[2]; const plume::RenderRect r(0, 0, 128, 64);
    g_wiped = g_wipes && next % 5 == 0;
    const bool alone = ClearLeavesResolve(t, flags);
    CHECK(!alone || !g_wiped, "a clear through another view waits for the colour target, and it was passed over");
    DepthHandOverBeforeBindLocked(&s[2], &r, flags & 0x30);
    if (!alone && s[i].handed) DepthHandOverBeforeBindLocked(&s[i], &r, 0);
    written(s[2]); ++s[2].writes;
    if (flags & 0x10) is[2] = s[2].texture->content = next++;
    else ++s[2].depth_kept_writes;  // (the stencil alone: a texture of the depth may stay, port 1179)
    return alone;
  }
};
int main() {
  std::mt19937 rng(4345);
  uint64_t bare_off = 0, alone_off = 0;
  for (int run = 0; run < 4000; ++run) {
    Passes w; g_poor = run % 4 == 1;
    for (int n = 0; n < 200; ++n) {
      const int i = int(rng() % 4), k = int(rng() % 12), op = int(rng() % 16); const char *what = "a pass";
      if (rng() % 40 == 0) { static const int off[3] = {0, 4345, 4346}; banjo::renut_gpu::g_ab_off_plain = off[rng() % 3]; }
      if (rng() % 30 == 0) g_frame += rng() % 900;
      g_whole = rng() % 2; g_stencil = rng() % 4 != 0; g_quiet = false;
      const uint64_t bare = g_cover_bare_takes, alone = g_depth_clears_alone;
      if (op < 6) {
        DrawCall call; call.shape = rng() % 4 != 0; call.covers = call.shape && rng() % 3 != 0;
        call.says = call.covers && rng() % 4 ? 0 : int(1 + rng() % 10);  // (it says yes only where that is so)
        const int of = int(rng() % 4);
        w.pass(i == 2 ? 0 : i, call, of == 0 ? nullptr : of == 1 ? g_tabled : g_bare, rng() % 8 == 0 && call.says, rng() % 5 == 0);
      } else if (op < 8) w.whole(i), what = "a whole clear";
      else if (op < 13) w.resolve(i, k), what = "a resolve";
      else if (op < 15) { static const u32 flags[3] = {0x30, 0x10, 0x20}; g_depth_clears_alone += w.clear_depth(i == 2 ? 1 : i, flags[rng() % 3]); what = "a clear of the depth"; }
      else w.forget(k), what = "a texture made anew";
      if (banjo::renut_gpu::g_ab_off_plain == 4345) bare_off += g_cover_bare_takes - bare;
      if (banjo::renut_gpu::g_ab_off_plain == 4346) alone_off += g_depth_clears_alone - alone;
      w.check(what);
    }
  }
  CHECK(bare_off == 0 && alone_off == 0, "in the half without them %llu taken and %llu clears alone", (unsigned long long)bare_off, (unsigned long long)alone_off);
  const unsigned random_fast = g_cover_fast[1], random_asked = g_cover_fast[0]; const int random_full = g_full; const uint64_t random_alone = g_depth_clears_alone;
  CHECK(random_fast > 5000 && random_asked > random_fast + 5000 && random_full > 5000 && g_steady_draws > 10000 && random_alone > 10000, "cases hardly met: %u of %u taken on the fast path, %d the full way, %d steady, %llu clears alone",
        random_fast, random_asked, random_full, g_steady_draws, (unsigned long long)random_alone);
  // The game's own frame: seven icons (resolved, the depth cleared, a background over all, the thing itself), and the blur's chain.
  int out[2], full[2], made[2], twice[2];
  g_wipes = false;
  for (int on = 0; on < 2; ++on) {
    Passes w; g_poor = false; int out0 = 0, full0 = 0, made0 = 0, entries0 = 0;
    for (int f = 0; f < 300; ++f, ++g_frame) {
      if (f == 100) out0 = g_drawn, full0 = g_full, made0 = g_images, entries0 = g_entries;
      DrawCall over, part; part.covers = false; part.shape = false; part.says = 6;
      for (int icon = 0; icon < 7; ++icon) {
        banjo::renut_gpu::g_ab_off_plain = on ? 0 : 4346; w.clear_depth(0, 0x10);
        banjo::renut_gpu::g_ab_off_plain = on ? 0 : 4345; w.pass(0, over, g_bare, false, false); w.pass(0, part, g_bare, false, false);
        w.resolve(0, icon); w.check("an icon");
      }
      for (int step = 0; step < 6; ++step) w.pass(1, over, g_bare, false, false), w.resolve(1, 7 + step % 2), w.check("a step of the chain");
    }
    out[on] = g_drawn - out0, full[on] = g_full - full0, made[on] = g_images - made0, twice[on] = g_entries - entries0 - 200 * 20;
  }
  CHECK(out[0] == 200 * 13 && out[1] == 0, "%d and %d resolves copied out in 200 frames", out[0], out[1]);
  CHECK(full[0] == 0 && full[1] == 0 && made[1] == 0, "%d and %d draws the full way, %d images made", full[0], full[1], made[1]);
  CHECK(twice[0] == 0 && twice[1] == 200 * 13, "%d and %d draws begun again", twice[0], twice[1]);
  while (!g_put_aside.empty()) DropAsideLocked();
  CHECK(plume::RenderTexture::live == 0, "%d images left", plume::RenderTexture::live);
  std::printf("%u of %u passes took the image on the fast path, %d draws went the full way, %llu clears of the depth alone; in a frame like the game's %d resolves copied out before, %d now; %d wrong\n",
              random_fast, random_asked, random_full, (unsigned long long)random_alone, out[0] / 200, out[1] / 200, failures);
  return failures != 0;
}
'''

MUTANTS = [
    ('  if (!take || why != 0)\n    return false;\n', '  if (!take)\n    return false;\n'),
    ('        return targets.colors[0]->handed ? FastMiss(kFastHandedTarget) : FastDrawLocked<kUsual>(device_state, call, replay, made, fw_word, ft_word);\n', '        ;\n'),
    ('      if (made || !vs->position || !vs->position->bare)\n', '      if (!vs->position || !vs->position->bare)\n'),
    ('(vs.position->bare && !CoverBareOn()) || ', ''),
    ('  DepthHandOverBeforeBindLocked(c, &whole, 1u);  // as a whole clear of it: the last holder takes the image, others are drawn\n  return true;\n', '  DepthHandOverBeforeBindLocked(c, &whole, 0u);\n  return true;\n'),
    ('  g_cover_bare_takes += vs.position->bare;\n', '  g_cover_bare_takes += vs.position->bare;\n  if (g_cover_bare_takes % 64 == 0) return true;\n'),
    ('  return on && banjo::renut_gpu::g_ab_off_plain != 4346;\n', '  return on;\n'),
    ('(flags & 0x30) && t.depth && t.color_count == 1 && t.colors[0]->handed &&', '(flags & 0x30) && t.depth && t.color_count == 1 && t.colors[0]->handed > 1 &&'),
    (' && !EdramWipedAny(t);', ';'),
]


def main():
    draw, surfaces, header = read('draw.cpp'), read('surfaces.cpp'), read('surfaces.h')
    status, out = share.program(code(draw, surfaces, header), {'mock.h': mock()})
    print(out.strip())
    if status:
        sys.exit('cover_bare_test: failed')
    if '--mutants' in sys.argv:
        unseen = 0
        for i, (a, b) in enumerate(MUTANTS):
            status, out = share.program(code(once(draw, a, b), surfaces, header), {'mock.h': mock()})
            print('mutant %d: %s' % (i, 'does not compile: ' + out[:600] if status == 2 else 'seen' if status else 'NOT SEEN'), flush=True)
            unseen += status in (0, 2)
        if unseen:
            sys.exit('cover_bare_test: %d mutants not seen' % unseen)
    print('cover_bare_test: ok')


if __name__ == '__main__':
    main()
