#!/usr/bin/env python3
# banjo-nx (2026-12-30): banjo_renut_short_state (A/B 4163, render/short_draw.inl): a replayed draw in front of which words of the state were set takes
# the short form too. The program's own text of both forms, compiled for this machine: one world draws all draws by the long form's code, the other by the
# short form's where it may; behind every draw the kept state, the shared block's words and what the pipeline and the spec answers are asked by must
# be the same. Then the same with one line of the short form broken at a time: each must be noticed.
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'
bad = []


def check(ok, what):
    print('%-118s %s' % (what[:700], 'ok' if ok else 'WRONG'))
    if not ok:
        bad.append(what)


def read(name):
    return open(GPU + name, encoding='utf-8').read().replace('\r\n', '\n')


def plain(text):
    return re.sub(r'//[^\n]*', '', text)


def between(text, start, end, more=0):
    i = text.index(start)
    return text[i:text.index(end, i) + more]


draw, short, header = read('render/draw.cpp'), read('render/short_draw.inl'), read('d3d/d3d.h')
long_form = plain(between(draw, 'template <bool kUsual>\n[[gnu::noinline]] int FastDrawLocked(', '\n}\n', 3))
short_form = plain(between(short, '[[gnu::noinline]] int ShortDrawLocked(', '\n}\n', 3))
make = plain(between(short, '[[gnu::noinline]] void ShortMakeLocked(', '\n}\n', 3))

# 1. What the short draw does with the answers, by its text.
check('case 4163:' in read('banjo_renut_tuning.cpp') and re.search(r'\{4160, 416[3-9]\}', read('ab_kept.h')) and 'g_ab_off_plain != 4163' in short,
      'A/B 4163 has its name and changes no kept answer')
check(re.search(r'REXCVAR_DEFINE_BOOL\(banjo_renut_short_state, true,', short), 'the switch is on by default')
check('g_short.states = ShortStatesOn();' in draw, 'and asked once a replay')
state_code = plain(between(short, '[[gnu::noinline]] u32 ShortStateLocked(', '\n}\n', 3))
check(not re.search(r'cmd\b|SetViewport\(|setPipeline|SetPipeline|PushShared|f\.rs\b[^\[;]* = |f\.rs_epoch = |memcpy\(f\.', state_code),
      'the state is looked at without a word recorded or kept: the draw may still be given up')
places = [short_form.index(x) for x in ('ShortStateLocked(', 'DrawsWithoutPixelShader(', 'WholeGeometryLocked(', 'RefillRecordedTexturesLocked(',
                                        'plume::RenderCommandList *const cmd = s.command_list;', 'ShortStateTake(', 'ShortBoolsLocked(', 'PushSharedDirty()',
                                        'SpecNamed(', 'SetDrawDepthBias(')]
check(places == sorted(places), 'asked in front of the geometry, taken behind the last look, before the block is pushed')
check('if (entries_changed || (news & kNewState) || misc != f.key_misc' in short_form, 'another state asks for its pipeline')
check('if (kWords || !entries_changed || misc != ' in short_form, '... at the place of its own number')
check(re.search(r'const bool named = entries_changed && g_spec_state\.on;\s*if \(named\)\s*pipeline_at = g_spec_order\.LastPipeline\(\);\s*else if \(kWords ', short_form) and
      'if (!entries_changed || !g_spec_state.on) {' in short_form, '... or guessed by the name, with other shaders only (banjo_renut_named_answers)')
check('if (entries_changed || (news & kNewMask) || f.spec_held_dims != ' in short_form, 'another colour mask asks for its spec answers')
check('other_key = kWords;' in short_form and
      re.search(r'if \(other_key\) \{\s*if \([^{]*\|\| unsettled \|\| kWords\) \[\[unlikely\]\]\s*SetDrawDepthBias\([^;]*;\s*'
                r'if \(f\.blend_used\) \[\[unlikely\]\]\s*ShortBlend\(', short_form), 'the depth bias and the blend constant are looked at, whose words are among them')
check('if (shaders_new || (kWords && entries_changed))\n    g_fetch_3d_mask = ' in short_form, 'the slots read through tfetch3D of a draw whose pixel shader came or went')
# (These draws are 4 of 100: the usual ones pay for them with no question of their own.)
# Without them the function is what it was: every question of theirs is a constant there, and 'news' stays 0.
usual = short_form
for was, now in ((r'if constexpr \(kWords\) \{.*?\n  \} else if ', 'if '), (r'if constexpr \(kWords\)\s*[^;]*;\s*', ''), (r'kWords \? state\.rs_epoch : ', ''),
                 (r'!kWords && ', ''), (r'\(kWords && entries_changed\)', 'false'), (r'kWords \|\| ', ''), (r' \|\| kWords\b', ''), (r'other_key = kWords', 'other_key = false'),
                 (r'\(news & \w+\)', 'false')):
    usual, many = re.subn(was, now, usual, flags=re.S)
    check(many > 0, 'the text of the usual draw: ' + was)
check(not re.search(r'\bkWords\b|\bnews\b(?! = 0;)|\bstate\.', usual) and usual.count('ShortDrawLocked<true>(') == 1 and short_form.count('return ShortDrawLocked<true>(device_state, call, replay, way, made);') == 1,
      'the usual draw asks for none of it')
check('if (kWords || (fields & (kFieldShaders | kFieldDecl))) {\n    f.vs = vs;' in short_form, 'the depth-only answer and the textures of it are kept')
check('} else if (fields & kPass) [[unlikely]] {\n    if ((fields & kPass) == kFieldViewPackets && m.states)\n      return ShortDrawLocked<true>(' in short_form, "nothing else of a pass's fields with them")
# Every word of those packets that the long form or what it calls for the state reads: known here.
packets = sorted(set(re.findall(r'm_(?:Control|Values|Program|Window)Packet\.(\w+)', long_form)))
check(packets == ['AlphaRef', 'ColorControl', 'ColorMask', 'DepthControl', 'StencilRefMask'], 'the words of the packets the long form reads itself: ' + ', '.join(packets))

# 2. Both forms over the same draws.
PROGRAM = r'''
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <vector>
#include <array>
#include <cstddef>
using u32 = uint32_t; using u8 = uint8_t; using be_u32 = uint32_t; using be_f32 = float;
#define REXCVAR_GET(x) x
constexpr bool verify = false, steady_on = false, kUsual = true;
constexpr int ab = 0;
namespace d3d {
@PACKETS@
struct Constants { be_u32 VertexShaderB[4], PixelShaderB[4], VertexShaderI[16]; };
struct Device { Constants m_Constants; WindowPacket m_WindowPacket; ValuesPacket m_ValuesPacket; ControlPacket m_ControlPacket; };
}
struct GuestDevice {
  const d3d::Device *d;
  explicit GuestDevice(const u8 *p) : d(reinterpret_cast<const d3d::Device *>(p)) {}
  explicit GuestDevice(const d3d::Device *p) : d(p) {}
  const d3d::Device &dev() const { return *d; }
};
namespace plume { enum class RenderSampleCount { COUNT_1, COUNT_2 }; }
struct HostSurface { plume::RenderSampleCount samples; };
struct Scale { float Factor() const { return 1; } };
struct Targets { HostSurface *colors[4]; HostSurface *depth; u32 color_count; bool depth_dropped, depth_kept_smaller, depth_larger; Scale scale; u32 id; };
enum : u32 { kFieldBools = 1, kFieldViewPackets = 2, kFieldDest = 4, kField29C0 = 8, kFieldPredication = 16, kFieldShaders = 32, kFieldDecl = 64 };
enum { kFwDropUnusedDepth, kFwHandOverSampled, kFwSpecWrittenTargets, kFwBoolSpec, kFwRsKeyWords, kFwClipPlaneKept,
       kFtClipPlaneSkip, kFtClipDisable, kFtViewportNumber, kFtStencilExact, kFtLoopConstants, kFwShadowCensus };
bool Fw(uint64_t w, int i) { return w >> i & 1; }
bool Ft(uint64_t w, int i) { return w >> i & 1; }
template <size_t N> bool SameBytes(const void *a, const void *b) { return !std::memcmp(a, b, N); }
namespace banjo::renut_gpu {
bool AlphaToMaskTestOn() { return true; }
bool DepthOnlyOn() { return true; }
bool UserClipPlaneOn() { return true; }
}
struct ShaderCacheEntry { int n; };
enum : u32 { kShaderFlagPixelKill = 1, kShaderFlagPixelDepth = 2, kCaseExports = 1 };
struct GroupSummary { u32 shader_flags, fast_case; };
struct ShaderRecord { const ShaderCacheEntry *entry; GroupSummary draw_summary; u32 bools[8]; bool has_bools; uint64_t hash; };
const GroupSummary &DrawSummaryOf(const ShaderRecord &r) { return r.draw_summary; }
const u32 *BoolSpecMaskAny(const ShaderRecord *r) { return r->has_bools ? r->bools : nullptr; }
struct ViewportState { float at[6]; u32 window; u32 screen_space; float screen_scale[2], screen_offset[2], depth_remap[2], guest_size[2], pixel_origin[2]; };
struct SharedConstants {
  u32 booleans[8]; u32 alpha_test_func; float alpha_threshold; float user_clip_planes[1][4];
  u32 screen_space; float screen_scale[2], screen_offset[2], depth_remap[2], viewport_size[2], pixel_origin[2], resolution_scale, pad_1352[2];
};
template <class T> void SetShared(SharedConstants &, T &field, const T &value) { std::memcpy(&field, &value, sizeof(T)); }
void SetLoopConstantsOn(SharedConstants &, const d3d::Device &) {}
constexpr u32 InternalHeightsWord() { return 0; }
template <class... A> void Quiet(const A &...) {}
#define FdlVerifyBools Quiet
#define FdlVerifyViewportMade Quiet
#define FdlVerifyViewport Quiet
#define FdlVerifyStateSig Quiet
#define FdlVerifyClipPlane Quiet
#define ShadowCensusNote Quiet
struct KeyHot { u32 depth_control, stencil_ref_mask; };
struct FastState {
  Targets targets; ViewportState viewport; uint64_t viewport_made, vp_serial; size_t viewport_tiles; u32 viewport_predication;
  u32 rs[20], rs_masked_bools[8], rs_sig[8]; uint64_t rs_epoch; bool rs_valid, rs_sig_valid, rs_bool_spec, bools_read, depth_only;
  u32 alpha_test_func, spec_held_mask; const ShaderRecord *vs, *ps; uint64_t clip_kept_seq; KeyHot kp_hot;
};
@WHY@
struct ShortState { bool depth_writes, depth_readonly, writes_colour, alpha_to_mask, masked_bools; u32 states_taken, states_same, state_words[8], shaders; };
struct World { FastState f; SharedConstants sc; ShortState m; bool readonly; u32 held_mask; const void *held_vs, *held_ps; };
World g_worlds[2], *w = g_worlds;
#define g_draw_sc w->sc
#define g_short w->m
#define g_handover_depth_readonly w->readonly
struct Tiles { size_t size() const { return 0; } } g_tiles;
constexpr u32 FieldsOfRange(size_t, u32) { return kFieldBools; }
u32 g_replay_predication = 0, g_clip_kept = 0;
struct { u32 viewport_kept, viewport_made; } g_fast_parts;
struct Packet { u32 booleans[8]; u32 alpha_test_func; float alpha_threshold; bool depth_only; u32 rs[20]; uint64_t rs_epoch; ViewportState viewport; u32 viewport_tile; u32 viewport_predication; };
inline u32 DrawTile(const GuestDevice &) { return 0; }  // port 2516: the one tile's rect a draw is cut to; no tiles here
int AbOfKept() { return 0; }
uint64_t g_rs_next_id = 0;
// (A number for a content; one that was forgotten has another the next time, as the program's table.)
std::map<std::array<u32, 28>, uint64_t> g_numbers;
uint64_t g_number = 0;
uint64_t RenderStateIdLocked(const u32 (&rs)[20], const u32 (&sig)[8]) {
  std::array<u32, 28> k;
  std::memcpy(k.data(), rs, 80), std::memcpy(k.data() + 20, sig, 32);
  uint64_t &n = g_numbers[k];
  return n ? n : n = ++g_number;
}
bool RenderStateSig(const Targets &t, u32 (&sig)[8]) { std::memset(sig, 0, 32), sig[0] = t.id; return true; }
// The viewport's memo: one place; the number of a content that came again may be another.
struct { std::array<uint64_t, 1> made; u32 last; } g_viewport_memo{};
std::map<std::array<u32, 11>, uint64_t> g_viewports;
uint64_t g_viewport_number = 0;
ViewportState g_viewport;
const ViewportState &ComputeViewport(const GuestDevice &device, const Targets &t) {
  const d3d::Device &dev = device.dev();
  std::array<u32, 11> k{};
  std::memcpy(k.data(), &dev.m_ValuesPacket.VportXScale, 24), std::memcpy(k.data() + 6, &dev.m_WindowPacket, 12);
  k[9] = dev.m_ControlPacket.ModeControl, k[10] = t.id;
  uint64_t &n = g_viewports[k];
  if (!n) n = ++g_viewport_number;
  g_viewport_memo.made[0] = n;
  g_viewport = {};
  std::memcpy(g_viewport.at, k.data(), 24);
  g_viewport.window = k[9] & 0x10000 ? k[6] : 0;
  g_viewport.screen_space = k[0] & 1, g_viewport.screen_scale[0] = float(k[1]), g_viewport.pixel_origin[1] = float(k[2] + t.id);
  return g_viewport;
}
bool g_draw_sc_clip_plane_of[2];
#define g_draw_sc_clip_plane g_draw_sc_clip_plane_of[w - g_worlds]
void SetUserClipPlane(SharedConstants &sc, const d3d::Device &dev, uint64_t, bool) {
  const u32 c = dev.m_ControlPacket.ClipControl;
  const float x = (c & 0x3F) && !(c & 0x10000) ? float(c & 0x3F) : 0.f;
  for (float &p : sc.user_clip_planes[0]) p = x;
}
@ALPHA@
@STENCIL@
@RS@
@DEPTH_ONLY@
@NUMBER@
@BOOLS@
@LOOK@
@TAKE@
constexpr u32 kLeftBase = 1000;
u32 ShortLeft(u32 why) { return kLeftBase + why; }

void Make(uint64_t fw, const d3d::Device &dev) {  // (ShortMakeLocked's, behind a draw of the long form)
  FastState &f = w->f; ShortState &m = w->m; const Targets &t = f.targets;
@MAKE@
}
// The key's depth words, as MakeKey takes them from the words that the number names.
void Key(FastState &f) {
  const bool words = f.targets.depth || f.targets.depth_dropped;
  f.kp_hot = {words ? f.rs[5] : 0u, words ? f.rs[6] : 0u};
}
struct Seq { uint64_t seq; };
void Long(const GuestDevice &device, u32 fields, uint64_t fw, uint64_t ft, ShaderRecord *vs, ShaderRecord *device_ps, uint64_t seq) {
  FastState &f = w->f; SharedConstants &sc = w->sc; const d3d::Device &dev = device.dev();
  const Targets &targets = f.targets;
  const bool targets_changed = false, pk_targets = false, entries_changed = vs != f.vs || device_ps != f.ps;
  const Packet *const pk = nullptr; const Seq chain{seq}; const int call = 0; const uint64_t ft_word = ft;
  if (f.depth_only != f.depth_only) return;
  {
@L_READONLY@
  }
@L_DEPTH_ONLY@
@L_CLIP@
@L_ALPHA@
@L_VIEWPORT@
@L_RS@
@L_MASK@
  // (StoreFastStateLocked's, the key's and the spec answers')
  f.depth_only = depth_only, f.alpha_test_func = alpha_test_func, f.spec_held_mask = sk_mask, f.vs = vs, f.ps = device_ps;
  Key(f);
  w->held_mask = sk_mask, w->held_vs = vs, w->held_ps = ps;
}
struct Taken { u32 why; bool other; };
template <bool kWords>
Taken Short(const GuestDevice &device, u32 fields, uint64_t fw, uint64_t ft, ShaderRecord *vs, ShaderRecord *device_ps, uint64_t seq) {
  FastState &f = w->f; ShortState &m = w->m; SharedConstants &sc = w->sc; const d3d::Device &dev = device.dev();
  const ShaderCacheEntry *const device_ps_entry = device_ps ? device_ps->entry : nullptr;
  const u8 *const device_state = reinterpret_cast<const u8 *>(device.d);
  if (!kWords && (fields & kFieldViewPackets)) return Short<true>(device, fields, fw, ft, vs, device_ps, seq);
  bool entries_changed = vs != f.vs || device_ps != f.ps; const bool shaders_new = entries_changed;
  const auto draw = [&]() -> u32 {
    u32 news = 0;
    ShortNewState state;
@S_STATE@
@S_LOOK@
    g_handover_depth_readonly = m.depth_readonly;
@S_TAKE@
    if (entries_changed || (news & kNewMask)) w->held_mask = f.spec_held_mask, w->held_vs = vs, w->held_ps = ps;
    f.clip_kept_seq = seq;
    f.vs = vs, f.ps = device_ps;
    if (kWords || (fields & (kFieldShaders | kFieldDecl))) f.depth_only = depth_only;
    (void)ps_entry;
    return kShWhyCount + (news & kNewState ? 1u : 0u);
  };
  const u32 why = draw();
  return {why, why > kShWhyCount};
}
bool Differ(const char *what, uint64_t a, uint64_t b, u32 n) {
  if (a == b) return false;
  printf("WRONG draw %u: %s %llX and %llX\n", n, what, (unsigned long long)a, (unsigned long long)b);
  return true;
}
int main() {
  std::mt19937 r(4163);
  uint64_t drawn = 0, given = 0, whys[kShWhyCount + 1] = {}, others = 0, same = 0, flips = 0, kinds[8] = {}, renumbered = 0;
  ShaderCacheEntry entries[12];
  HostSurface one{plume::RenderSampleCount::COUNT_1}, two{plume::RenderSampleCount::COUNT_2};
  u32 n = 0;
  for (u32 run = 0; run < 6000; ++run) {
    ShaderRecord shaders[12];
    for (u32 i = 0; i < 12; ++i) {
      shaders[i] = {&entries[i], {r() % 4 ? 0u : u32(r() % 3), r() % 8 ? 0u : 1u}, {}, r() % 3 == 0, i};
      for (u32 &b : shaders[i].bools) b = r() % 2 ? 1u << r() % 4 : 0;
    }
    uint64_t fw = r(), ft = r();
    for (int on : {kFwRsKeyWords, kFwClipPlaneKept}) fw |= 1ull << on;
    fw &= ~(1ull << kFwShadowCensus);
    ft |= 1ull << kFtStencilExact;
    if (r() % 4) fw &= ~(1ull << kFwDropUnusedDepth);
    d3d::Device dev{};
    World &a = g_worlds[0], &b = g_worlds[1];
    a = {};
    Targets &t = a.f.targets;
    t.id = 1 + r() % 3, t.color_count = r() % 4 ? 1 + r() % 2 : 0;
    HostSurface *const s = r() % 3 ? &one : &two;
    for (u32 i = 0; i < t.color_count; ++i) t.colors[i] = s;
    t.depth = r() % 5 ? s : nullptr;
    if (r() % 16 == 0) (r() % 3 == 0 ? t.depth_dropped : r() % 2 ? t.depth_kept_smaller : t.depth_larger) = true;
    if (t.depth_dropped) t.depth = nullptr;
    for (u32 &x : dev.m_Constants.VertexShaderB) x = r() % 2 ? __builtin_bswap32(r() & 0xF) : 0;
    d3d::ControlPacket &c = dev.m_ControlPacket;
    d3d::ValuesPacket &v = dev.m_ValuesPacket;
    const float refs[] = {0.f, 0.25f, 0.5f, 0.75f, -0.f};
    const auto change = [&](u32 what) {
      switch (what) {
        case 0: c.BlendControl0 = r() % 3; break;
        case 1: (&c.BlendControl1)[r() % 3] = r() % 2; break;
        case 2: v.ColorMask = r() % 3 ? (r() % 2 ? 0xFu : 0xFFu) | (r() % 4 ? 0u : 0x10000u) : r() % 2 ? 0u : 0xF0u; break;
        case 3: c.DepthControl = (r() % 4 ? 2u : 0u) | (r() % 2 ? 4u : 0u) | (r() % 3 ? 0u : 1u) | (r() % 2 ? 0x700u : 0x300u) | (r() % 3 ? 0u : 1u << 11); break;
        case 4: v.StencilRefMask = (r() % 3) | (r() % 2 ? 0xFF0000u : 0u) | (r() % 4 ? 0u : 1u << 24); break;
        case 5: v.StencilRefMaskBF = r() % 3; break;
        case 6: c.ModeControl = r() % 4 | (r() % 4 ? 0u : 0x10000u) | (r() % 2 ? 0x800u : 0u); break;
        case 7: c.ColorControl = (r() % 2 ? 8u : 0u) | r() % 8 | (r() % 3 ? 0u : 16u); break;
        case 8: v.AlphaRef = refs[r() % 5]; break;
        case 9: c.ClipControl = (r() % 3 ? 0u : 0x10000u) | (r() % 3 ? 0u : r() % 4); break;
        case 10: (&v.VportXScale)[r() % 6] = float(r() % 3); break;
        case 11: dev.m_WindowPacket.WindowOffset = r() % 3; break;
        default: v.BlendRed = float(r() % 3); break;
      }
    };
    for (u32 what = 0; what < 13; ++what) change(what);
    ShaderRecord *vs = &shaders[0], *ps = &shaders[6];
    const GuestDevice device{&dev};
    // The first draw is the long form's in both worlds.
    uint64_t seq = 1;
    b = a;
    for (World *x : {&a, &b}) {
      w = x;
      x->f.vs = nullptr;
      Long(device, ~0u, fw, ft, vs, ps, seq);
      Make(fw, dev);
    }
    for (u32 i = 0; i < 60; ++i) {
      ++n, ++seq;
      u32 fields = 0;
      if (r() % 2) {
        fields |= kFieldViewPackets;
        for (u32 k = r() % 3; k; --k) change(r() % 20 ? (r() % 24 ? r() % 10 : 10 + r() % 2) : 12);
      }
      if (r() % 3 == 0) fields |= kFieldShaders, vs = &shaders[r() % 6], ps = r() % 5 ? &shaders[6 + r() % 6] : nullptr;
      // (Now and then the tables have forgotten a content.)
      if (r() % 64 == 0) g_viewports.clear(), ++renumbered;
      w = &a;
      const FastState was = a.f;
      Long(device, fields, fw, ft, vs, ps, seq);
      Make(fw, dev);
      w = &b;
      const Taken taken = Short<false>(device, fields, fw, ft, vs, ps, seq);
      const Targets &bt = b.f.targets;
      const bool depth_rule = bt.depth_dropped || bt.depth_kept_smaller || bt.depth_larger ||
                              (Fw(fw, kFwDropUnusedDepth) && bt.depth && bt.color_count && !(c.DepthControl & 3));
      if (taken.why >= kLeftBase) {
        const u32 why = taken.why - kLeftBase;
        ++given, ++whys[why];
        // Given up for a reason only.
        const bool view = std::memcmp(&a.f.viewport, &was.viewport, sizeof(ViewportState)) != 0;
        if ((why == kShStateDepth && !((fields & kFieldViewPackets) && depth_rule)) || (why == kShStateView && !view) ||
            (why != kShStateDepth && why != kShStateView && why != kShAlphaMask) || (why == kShAlphaMask && (fields & kFieldViewPackets))) {
          printf("WRONG draw %u: given up for nothing (%u)\n", n, why);
          return 1;
        }
        Long(device, fields, fw, ft, vs, ps, seq);
        Make(fw, dev);
      } else {
        ++drawn, others += taken.other, same += (fields & kFieldViewPackets) && !taken.other, flips += a.f.depth_only != was.depth_only;
        if ((fields & kFieldViewPackets) && depth_rule) {
          printf("WRONG draw %u: targets that depend on the state's words\n", n);
          return 1;
        }
        if (!taken.other && a.f.rs_epoch != was.rs_epoch && !(fields & kFieldShaders) && a.f.depth_only == was.depth_only) {
          printf("WRONG draw %u: another state that was not said to be one\n", n);
          return 1;
        }
        Key(b.f);
      }
      for (u32 k = 0; k < 8; ++k) kinds[k] += b.m.state_words[k], b.m.state_words[k] = 0;
      bool wrong = false;
      wrong |= Differ("the render state's number", a.f.rs_epoch, b.f.rs_epoch, n);
      for (u32 k = 0; k < 20; ++k) wrong |= Differ("the render state's words", a.f.rs[k], b.f.rs[k], n);
      for (u32 k = 0; k < 8; ++k) wrong |= Differ("the bools the shaders are made for", a.f.rs_masked_bools[k], b.f.rs_masked_bools[k], n);
      wrong |= Differ("the alpha test", a.f.alpha_test_func, b.f.alpha_test_func, n) || Differ("the block's alpha test", a.sc.alpha_test_func, b.sc.alpha_test_func, n) ||
               Differ("the alpha test's reference", std::bit_cast<u32>(a.sc.alpha_threshold), std::bit_cast<u32>(b.sc.alpha_threshold), n);
      wrong |= Differ("the depth-only answer", a.f.depth_only, b.f.depth_only, n) || Differ("the spec answers' mask", a.f.spec_held_mask, b.f.spec_held_mask, n);
      wrong |= Differ("what the spec answers were asked by", a.held_mask ^ (a.held_vs != b.held_vs) ^ (a.held_ps != b.held_ps) << 1, b.held_mask, n);
      wrong |= Differ("the clip plane", std::bit_cast<u32>(a.sc.user_clip_planes[0][0]), std::bit_cast<u32>(b.sc.user_clip_planes[0][0]), n);
      wrong |= Differ("the viewport", std::memcmp(&a.f.viewport, &b.f.viewport, sizeof(ViewportState)) != 0, 0, n) || Differ("the viewport's number", a.f.viewport_made, b.f.viewport_made, n);
      wrong |= Differ("the block", std::memcmp(&a.sc, &b.sc, sizeof(a.sc)) != 0, 0, n);
      wrong |= Differ("the depth hand-over's answer", a.readonly, b.readonly, n);
      wrong |= Differ("whether depth is written", a.m.depth_writes, b.m.depth_writes, n) || Differ("whether colour is written", a.m.writes_colour, b.m.writes_colour, n) ||
               Differ("alpha to coverage", a.m.alpha_to_mask, b.m.alpha_to_mask, n) || Differ("the bools' mark", a.m.masked_bools, b.m.masked_bools, n) ||
               Differ("the pass's read-only answer", a.m.depth_readonly, b.m.depth_readonly, n);
      const u32 dc = b.f.kp_hot.depth_control;
      wrong |= Differ("the key's depth writes", b.f.targets.depth && ((dc & 6) == 6 || DmcStencilWrites(dc, b.f.kp_hot.stencil_ref_mask, true)), b.m.depth_writes, n);
      if (wrong) return 1;
    }
    g_numbers.clear();
  }
  for (const uint64_t k : kinds)
    if (k < 1000) return puts("WRONG a kind of word is hardly met"), 1;
  if (drawn < given * 2 || others < 20000 || same < 20000 || flips < 500 || whys[kShStateDepth] < 1000 || whys[kShStateView] < 1000 || renumbered < 1000)
    return printf("WRONG the draws are too much alike: %llu drawn, %llu given up, %llu another state, %llu the same, %llu flips, %llu %llu\n", (unsigned long long)drawn,
                  (unsigned long long)given, (unsigned long long)others, (unsigned long long)same, (unsigned long long)flips, (unsigned long long)whys[kShStateDepth],
                  (unsigned long long)whys[kShStateView]), 1;
  printf("%llu short draws leave what the long form leaves (%llu with another state, %llu with words set and none another, %llu whose pixel shader came or "
         "went); %llu given up: %llu targets, %llu viewports, %llu alpha to coverage\n", (unsigned long long)drawn, (unsigned long long)others,
         (unsigned long long)same, (unsigned long long)flips, (unsigned long long)given, (unsigned long long)whys[kShStateDepth],
         (unsigned long long)whys[kShStateView], (unsigned long long)whys[kShAlphaMask]);
}
'''


def function(text, start):
    return plain(between(text, start, '\n}\n', 3))


def pieces():
    # (The memcpy of the bools reads the device's bytes; the packets' own structures, with this machine's words.)
    packets = ''.join(plain(between(header, 'struct %s {' % n, '\n};', 4)) for n in ('WindowPacket', 'ValuesPacket', 'ControlPacket'))
    made = between(make, 'const u32 depth_control = u32(dev.m_ControlPacket.DepthControl);', '++m.begun;') + \
        between(make, 'm.depth_writes = f.targets.depth', 'm.restores = ') + between(make, 'm.writes_colour = ', 'm.layout_hash = ') + \
        between(make, 'm.alpha_to_mask = ', ';', 1)
    clip = between(long_form, 'if (Fw(fw, kFwClipPlaneKept)', 'f.clip_kept_seq = chain.seq;', len('f.clip_kept_seq = chain.seq;'))
    readonly = between(long_form, 'const u32 depth_control = u32(device.dev().m_ControlPacket.DepthControl);', '} else {')
    viewport = between(long_form, 'const bool viewport_inputs = ', '} else if (f.viewport_made == 0') + '}\n'
    return {
        'PACKETS': packets, 'WHY': plain(between(draw, 'enum ShortWhy : u32 {', '};\n', 3)), 'ALPHA': function(draw, 'void AlphaToMaskTestSingleSample('),
        'STENCIL': function(draw, '[[gnu::always_inline]] inline bool DmcStencilWrites(').replace('= DmcStencilExactOn()', '= true'),
        'RS': function(draw, 'inline void FastRenderState('), 'DEPTH_ONLY': function(draw, 'bool DrawsWithoutPixelShader('),
        'NUMBER': function(short, 'uint64_t ShortStateNumber('), 'BOOLS': function(short, '[[gnu::noinline]] void ShortBoolsLocked('),
        'LOOK': plain(between(short, 'enum : u32 { kNewWords = ', '\n};\n', 4)) + state_code, 'TAKE': function(short, '[[gnu::noinline]] void ShortStateTake('),
        'MAKE': made, 'L_READONLY': readonly, 'L_CLIP': clip,
        'L_DEPTH_ONLY': between(long_form, 'bool depth_only = f.depth_only;', 'ShaderRecord *ps = depth_only ? nullptr : device_ps;', 53),
        'L_ALPHA': between(long_form, 'u32 alpha_test_func = f.alpha_test_func;', 'if (steady_on) [[unlikely]]\n    steady_sub[4]'),
        'L_VIEWPORT': viewport, 'L_RS': between(long_form, 'const int ab_off = AbOfKept();', 'if (steady_on) [[unlikely]]\n    steady_sub[9]'),
        'L_MASK': between(long_form, 'const u32 sk_mask = ', ';', 1),
        'S_STATE': between(short_form, 'if constexpr (kWords) {', '} else if (fields & kPass)', 1),
        'S_LOOK': between(short_form, 'const bool depth_only =', 'const uint64_t layout_hash = '),
        'S_TAKE': between(short_form, 'if constexpr (kWords)\n    ShortStateTake(', 'm.base_less += !base;'),
    }


BROKEN = (  # (what, where, the text, the text instead)
    ('targets that a test of depth may drop kept', 'LOOK', '(Fw(fw, kFwDropUnusedDepth) && t.depth && t.color_count && (depth_control & 3u) == 0u)', 'false'),
    ('targets with a dropped depth target kept', 'LOOK', 't.depth_dropped || t.depth_kept_smaller || t.depth_larger ||', ''),
    ('another viewport taken for the same', 'LOOK', 'n.why = kShStateView;\n      return 0;', ';'),
    ("the viewport's new number not taken", 'LOOK', 'f.viewport_made = made;', ';'),
    ('the clip plane not looked at', 'TAKE', 'SetUserClipPlane(sc, dev, vs.hash, Ft(ft, kFtClipPlaneSkip));', ';'),
    ("another word of the state not seen", 'LOOK', '!SameBytes<40>(n.rs, f.rs)', '!SameBytes<32>(n.rs, f.rs)'),
    ('the clip word not seen', 'LOOK', '|| n.rs[18] != f.rs[18]', ''),
    ("the number of the draw before's state", 'LOOK', 'other ? ShortStateNumber(f, n.rs) : f.rs_epoch', 'f.rs_epoch'),
    ("the number with the draw before's words", 'LOOK', 'ShortStateNumber(f, n.rs)', 'ShortStateNumber(f, f.rs)'),
    ('the spec answers without the colour mask', 'LOOK', 'Fw(fw, kFwSpecWrittenTargets) ? n.rs[4] : 0xFFFFu', '0xFFFFu'),
    ('whether depth is written as before', 'LOOK', 'm.depth_writes = ', 'const bool as_before = '),
    ('a stencil write not seen', 'LOOK', '|| DmcStencilWrites(depth_control, n.rs[6], true)', ''),
    ('the hand-over\'s answer as before', 'LOOK', 'm.depth_readonly = ', 'const bool as_before = '),
    ('whether colour is written as before', 'LOOK', 'm.writes_colour = ', 'const bool as_before = '),
    ('alpha to coverage as before', 'LOOK', 'm.alpha_to_mask = ', 'const bool as_before = '),
    ('the new words not kept', 'TAKE', 'std::memcpy(f.rs, n.rs, sizeof(f.rs));', ';'),
    ('the new number not kept', 'TAKE', 'f.rs_epoch = n.rs_epoch;', ';'),
    ('the alpha test without its bit', 'TAKE', '(color_control & 8) ? (color_control & 7) : 7', 'color_control & 7'),
    ("alpha to coverage's test for a draw without a pixel shader", 'TAKE', 'if (ps && first &&', 'if (first &&'),
    ("alpha to coverage's test on samples", 'TAKE', '&& first->samples == plume::RenderSampleCount::COUNT_1', ''),
    ("the alpha test's reference as before", 'TAKE', 'SetShared(sc, sc.alpha_threshold, threshold);', ';'),
    ('the alpha test kept for the key as before', 'TAKE', 'f.alpha_test_func = func;', ';'),
    ('the depth-only answer as before', 'S_LOOK', '!kWords && !entries_changed ? f.depth_only :', '!entries_changed ? f.depth_only :'),
    ('a pixel shader that comes or goes not said to', 'S_LOOK', 'entries_changed |= depth_only != f.depth_only;', ';'),
    ("alpha to coverage's rule asked of a draw whose test is made anew", 'S_LOOK', '!kWords && m.alpha_to_mask', 'm.alpha_to_mask'),
    ('the spec answers not asked by another mask', 'LOOK', '| (n.spec_mask != f.spec_held_mask ? u32(kNewMask) : 0u)', ''),
    ("the mask kept as the draw before's", 'TAKE', 'f.spec_held_mask = n.spec_mask;', ';'),
    ('another state not said to be one', 'LOOK', '| (other ? u32(kNewState) : 0u)', ''),
    ('the bools of a pixel shader that went kept', 'S_TAKE', 'if (vm || pm || m.masked_bools)', 'if (vm || pm)'),
    ('the depth words in the number without a depth target', 'NUMBER', 'key_rs[5] = key_rs[6] = key_rs[7] = 0;', ';'),
)


def run(parts):
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not (os.path.exists(cxx) or shutil.which(cxx)):
        print('SKIP part 2: no host C++ compiler')
        sys.exit(len(bad))
    source = PROGRAM
    for name, piece in parts.items():
        source = source.replace('@%s@' % name, piece)
    work = tempfile.mkdtemp(prefix='short_state_')
    try:
        path, exe = work + '/test.cpp', work + '/test.exe'
        with open(path, 'w', encoding='utf-8') as out:
            out.write(source)
        if '-k' in sys.argv:
            shutil.copy(path, 'short_state_program.cpp')
        done = subprocess.run([cxx, '-std=c++20', '-O1', '-w', path, '-o', exe, *(['-static'] if os.name == 'nt' else [])], capture_output=True, text=True)
        if done.returncode:
            return None, done.stderr[:5000]
        done = subprocess.run([exe], capture_output=True, text=True)
        return done.returncode, done.stdout.strip() or 'exit code %d' % done.returncode
    finally:
        shutil.rmtree(work, ignore_errors=True)


parts = pieces()
code, said = run(parts)
if code is None:
    print(said)
check(code == 0, said if code is not None else "the two forms' text compiles")
if code == 0:
    for what, where, text, instead in BROKEN:
        if parts[where].count(text) != 1:
            check(False, 'the text to break is there once: ' + what)
            continue
        code, said = run(dict(parts, **{where: parts[where].replace(text, instead)}))
        check(code == 1 and said.startswith('WRONG draw'), 'noticed: %s (%s)' % (what, said.split('\n')[0][:90]))
print('%d faults' % len(bad) if bad else 'ok')
sys.exit(1 if bad else 0)
