#!/usr/bin/env python3
"""banjo_gpu4_alpha_from_texel (A/B 4424): the resolve that the frame's last composite reads is not copied out of the target the composite draws
over. The program's own code (render/draw.cpp: the fast path's test, the question, the take, the giving back, the opened colour mask with the pipeline's
and the key's reuse around it, the draw's end and what the next draw is told, the verify; the hand-over as handover_share_test.py takes it) against plain
memory whose pictures have a colour and an alpha: random composites with every way of not being the one that is meant, whose mask, fetch, coordinates, cover,
shader text and targets differ, some dropped behind the take, among draws, clears, resolves and reads. Every texture must show what its resolve
saw, every target the composite's colour over its own alpha. A frame like the game's copies nothing out. And tools/deko3d_glsl_opt.py's pass: the listed
shader's text alone is changed, and the program finds the mark it leaves.
  python tools/tests/alpha_texel_test.py [--mutants [--from N]]"""
import os
import sys

import cover_bare_test as bare
import handover_share_test as share
from cover_bare_test import once
from handover_share_test import between, function, read

sys.path.insert(0, os.path.join(share.ROOT, 'tools'))
import deko3d_glsl_opt as opt  # noqa: E402


def mock(verify, draw):
    m = bare.mock() + 'static bool g_trim_on = true; namespace banjo::renut_gpu { static bool OutputTrimOn() { return g_trim_on; } }\n'
    m = once(m, 'enum { kCopyExchanged, kCopyTexture, kCopyRefusals = 8 };', between(draw, 'enum CopyRefusal : int {', 'bool UnseenFormat('))
    m = once(m, 'bool words_wanted = false,', 'u32 view_x_source = 0; bool view_swap_red_blue = false; plume::RenderFormat host_format = plume::RenderFormat::A; bool words_wanted = false,')
    m = once(m, 'struct GuestDevice { struct Dev { struct { u32 DepthControl = 0; } m_ControlPacket; } d; const Dev &dev() const { return d; } };',
             'struct GuestDevice { struct Dev { struct { u32 DepthControl = 0, BlendControl0 = 0x00010001u; } m_ControlPacket; struct { u32 ColorMask = 15; } m_ValuesPacket; } d; const Dev &dev() const { return d; }\n'
             '  u32 slots[32] = {}; u32 U32(u32 at) const { return slots[(at - 1000) / 4]; } };')
    m = once(m, 'struct ShaderRecord { uint64_t hash = 0;', 'struct ShaderRecord { std::shared_ptr<const PositionProgram> texcoord0; int copies_fetch = -1; bool exports = false; uint64_t hash = 0;')
    m = once(m, 'struct DrawCall { u32 primitive = 4,', 'struct DrawCall { bool tessellation = false; u32 primitive = 4,')
    m = once(m, 'struct Bound { plume::RenderFramebuffer *framebuffer = nullptr; };', 'static plume::RenderFramebuffer g_framebuffer; struct Bound { plume::RenderFramebuffer *framebuffer = &g_framebuffer; };')
    m = once(m, 'struct Stats { plume::RenderCommandList list, *command_list = &list;',
             'struct Device { std::unique_ptr<plume::RenderBuffer> createBuffer(const plume::RenderBufferDesc &d) { return std::make_unique<plume::RenderBuffer>(d.size); } };\n'
             'struct Stats { Device dev, *device = &dev; u32 frame = 0; plume::RenderCommandList list, *command_list = &list;')
    m = once(m, 'static Stats &State() { static Stats s; return s; }', 'static Stats &State() { static Stats s; return s; } using VideoState = Stats;')
    # what the target's image is used for is kept apart by its layout
    m = once(m, 'static void TransitionDepthImageLocked(DepthImage &, plume::RenderTextureLayout) {} static void TransitionSurfaceLocked(HostSurface *, plume::RenderTextureLayout) {}',
             'static void TransitionDepthImageLocked(DepthImage &i, plume::RenderTextureLayout l) { i.layout = l; } static void TransitionSurfaceLocked(HostSurface *s, plume::RenderTextureLayout l) { s->layout = l; }')
    return m + 'static bool g_verify = %s;\n' % ('true' if verify else 'false')


def prelude(text):
    text = once(text, 'enum class RenderFormat { UNKNOWN, A, B, R8G8B8A8_UNORM = A };', 'enum class RenderFormat { UNKNOWN, A, B, C, R8G8B8A8_UNORM = A, B8G8R8A8_UNORM = C };')
    text = once(text, 'struct RenderTextureCopyLocation { static RenderTexture *Subresource(RenderTexture *t) { return t; } };', r'''
struct RenderRange { uint64_t begin, end; RenderRange(uint64_t a, uint64_t b) : begin(a), end(b) {} };
enum class RenderBufferFlag { HOST_CACHED };
struct RenderBufferDesc { uint64_t size; static RenderBufferDesc ReadbackBuffer(uint64_t n, RenderBufferFlag) { return {n}; } };
struct RenderBuffer { std::vector<uint8_t> bytes; bool mapped = false; RenderBuffer(uint64_t n) : bytes(n) {} void *map(int, const RenderRange *r) { CHECK(r->end <= bytes.size() && !mapped, "read past its end"); mapped = true; return bytes.data(); } void unmap() { mapped = false; } };
struct Footprint { RenderBuffer *buffer; uint32_t width, height, row; };
struct RenderTextureCopyLocation {
  static RenderTexture *Subresource(RenderTexture *t) { return t; }
  static Footprint PlacedFootprint(RenderBuffer *b, RenderFormat, uint32_t w, uint32_t h, uint32_t, uint32_t row) { return {b, w, h, row}; }
};
''')
    return once(text, 'struct RenderCommandList {\n', r'''struct RenderCommandList {
  void copyTextureRegion(const Footprint &to, const RenderTexture *from) {
    CHECK(to.width == from->width && to.height == 64 && to.row >= to.width && to.buffer->bytes.size() >= size_t(to.row) * to.height * 4, "the verify copies another size");
    for (uint32_t y = 0; y < to.height; ++y) for (uint32_t x = 0; x < to.width; ++x) { uint8_t *p = &to.buffer->bytes[(size_t(y) * to.row + x) * 4]; p[0] = uint8_t(rand()); p[3] = uint8_t(from->content >> (x % 4 * 8)); }
  }
''')


NOW = r'''
static struct { Targets targets; ShaderRecord vs, ps; } g_now;
static const uint8_t *g_no_container = nullptr;
namespace d3d { constexpr u32 kTextureFetchSlots = 26, kDeviceOffsetTextures = 1000; struct BaseTexture { u32 Format; }; }
constexpr u32 kFormatWord = 5; enum class GpuColorFormat { Fmt8_8_8_8_Gamma = 1 };
static bool g_stored = true;  // the slot's fetch constant reads the texture as it is
struct TextureFetch { u32 dword[6] = {}; u32 swizzle = 0x688; bool IsTexture() const { return true; } int ExpAdjust() const { return 0; } TextureDimension Dimension() const { return TextureDimension::Tex2D; } u32 Swizzle() const { return swizzle; }
  static TextureFetch FromHeader(u32) { return {}; } };
template <class T> struct GuestPtr { u32 va; GuestPtr(u32 v) : va(v) {} T *operator->() const { static T f{}; return &f; } };
static int g_other_fetch = 0;
static TextureFetch DeviceTextureFetch(const GuestDevice::Dev &, u32) { TextureFetch f; if (!g_stored) { if (g_other_fetch == 0) f.swizzle = 0x088; else if (g_other_fetch == 1) f.dword[0] = 0x40; else f.dword[1] = 1; } return f; }
static HostTexture *g_at[13]; static HostTexture *FindHostTextureLocked(u32 va) { return va ? g_at[va - 1] : nullptr; }
static bool StencilKept(u32) { return true; } namespace native { static bool g_occlusion_query_open = false; } static bool EdramCarryOn() { return false; } static bool AsuraViewSync32bppOn() { return false; }
namespace banjo::renut_gpu { static bool EdramInheritOn() { return false; } }
struct Summary { bool exports; }; static Summary DrawSummaryOf(const ShaderRecord &r) { return {r.exports}; }
struct CoverView {}; static bool CoverQuadsOn() { return true; } static bool UnseenFormat(plume::RenderFormat) { return true; }
struct AlphaWritten { float lo = 1, hi = 0; };
#define CoverAsk CoverAskReal
@ASK@
#undef CoverAsk
static int g_asked = 0;
int DrawCoversTargetLocked(const GuestDevice &, const DrawCall &call, const ShaderRecord &vs, const ShaderRecord *ps, const VertexDeclarationRecord *, const u32 *, const Targets &,
                           const FloatConstants &, CoverVertex *, void *, const CoverAsk &) { ++g_asked; return 8; }  // (as CoverTakeLocked asks: the mask leaves out the alpha)
int DrawCoversTargetLocked(const GuestDevice &device, const DrawCall &call, const ShaderRecord &vs, const ShaderRecord *ps, const VertexDeclarationRecord *, const u32 *, const Targets &,
                           const FloatConstants &, CoverVertex *, CoverView *, const CoverAskReal &ask) {
  const auto &dev = device.dev(); const auto &cp = dev.m_ControlPacket; const bool census = ask.census;
  if (CoverRefusedByShaders(vs, ps)) return 7;
  if (@BLEND@
      @MASK@) return 8;
  return call.says;
}
static bool g_exact = true, g_exact_said = true, g_corners_said = true; enum class CoverShapeX {};
static bool CoverCoordinatesLocked(const GuestDevice &, const DrawCall &, const ShaderRecord &, const VertexDeclarationRecord &, const u32 *, const FloatConstants &, bool, CoverValue (*)[4],
                                   const std::shared_ptr<const PositionProgram> &p) { CHECK(p != nullptr, "coordinates without a program"); return g_corners_said; }
static bool CopiesTexelForTexel(CoverShape, const CoverVertex *, const CoverValue (*)[4], const CoverView &) { return g_exact_said; }
static int CoverShapeOf(const DrawCall &c, bool) { return CoverShapeOf(c); }
static constexpr const char *kCopyWhy[kCopyRefusals + 1] = {}; static std::string CopyCornersText(const DrawCall &, const CoverVertex *, const CoverValue (*)[4]) { return {}; }
constexpr u32 kFramesInFlight = 2;
static int InterpolatorRegister(const uint8_t *, u32, u32) { return 0; } static std::shared_ptr<const PositionProgram> ScanPositionProgram(const uint8_t *, u32, bool with = false) { return with ? std::make_shared<PositionProgram>(PositionProgram{true}) : nullptr; }
namespace plume { struct RenderShader { int alpha_texel; }; static int Deko3DShaderAlphaTexel(const RenderShader *s) { return s ? s->alpha_texel : -1; } }
#define PLUME_DEKO3D
static void DrawnOutLocked(const Targets &t) { for (u32 i = 0; i < t.color_count; ++i) if (t.colors[i]->handed) DepthHandOverBeforeBindLocked(t.colors[i], nullptr, 0); }
'''

# The full path between the cover proof and the next draw: the program's own lines, and what is drawn between them.
INNER = r'''
struct PipelineKey { u32 color_mask = 0, output_trim = 0, fetch_pad = 0, reserved = 0, point_sprite = 0; u32 sasrt_words[2] = {}; };
namespace plume { struct RenderPipeline { u32 color_mask, output_trim; }; }
static plume::RenderPipeline g_pipelines[2][16]; static u64 g_lookups = 0;
static plume::RenderPipeline *GetPipelineLocked(const PipelineKey &k, int) { ++g_lookups; const int trimmed = k.output_trim != 0; auto &p = g_pipelines[trimmed][k.color_mask]; p = {k.color_mask, k.output_trim}; return &p; }
static u64 PipelineLookupsLocked() { return g_lookups; } static u64 PrebuildEpochLocked() { return 1; } template <size_t n> static bool SameBytes(const void *a, const void *b) { return std::memcmp(a, b, n) == 0; }
static void CountReuse(int, bool) {}
static struct { u64 seq = 0; } hint;
static struct { PipelineKey key; u64 seq = 0; } reuse;
static PipelineKey g_kept_key; static plume::RenderPipeline *g_kept_pipeline = nullptr; static bool g_kept_usable = false;
static void StoreFastStateLocked(const Targets &, const PipelineKey &key, plume::RenderPipeline *pipeline, bool usable) { g_kept_key = key; g_kept_pipeline = pipeline; g_kept_usable = usable; }
static bool g_drop = false, g_same_state = false; static int g_wholes = 0, g_reused = 0;
static void (*g_draw)(const plume::RenderPipeline &) = nullptr;
bool DrawStateLockedInner(const u8 *device_state, const DrawCall &call, const ReplayConstants *replay) {
  ++g_wholes; ++hint.seq;
  const GuestDevice &device = *reinterpret_cast<const GuestDevice *>(device_state); const Targets &targets = g_now.targets; const ShaderRecord *vs = &g_now.vs, *ps = &g_now.ps;
  static const VertexDeclarationRecord d; const VertexDeclarationRecord *declaration = &d; const u32 *shader_strides = nullptr;
  extern plume::RenderShader g_host; const plume::RenderShader *host_ps = &g_host;
  CoverTakeLocked(device, call, *vs, ps, declaration, shader_strides, targets, {}, {});
@TAKE@
  DrawnOutLocked(targets);
  static u32 state_before = 99; const bool same_state = std::exchange(state_before, device.dev().m_ValuesPacket.ColorMask) == device.dev().m_ValuesPacket.ColorMask;
  const bool reused = g_same_state && same_state && reuse.seq + 1 == hint.seq, reuse_on = true, reuse_verify = false; g_reused += reused;
  PipelineKey key; if (reused) key = reuse.key; else key.color_mask = device.dev().m_ValuesPacket.ColorMask, key.output_trim = g_trim_on ? ~key.color_mask & 0xFu : 0u;
  CHECK(key.color_mask == device.dev().m_ValuesPacket.ColorMask, "a key kept from a draw that wrote more than the game asked for");
  reuse.seq = hint.seq; if (!reused) reuse.key = key;
@MASKED@
  const int host_vs = 0;
@PIPELINE@
  CHECK(pipeline->color_mask == key.color_mask && pipeline->output_trim == key.output_trim, "a pipeline of another key");
  if (g_drop) return false;
  g_draw(*pipeline);
@DRAWN@
  CHECK(targets.colors[0]->layout != plume::RenderTextureLayout::COPY_SOURCE || !g_bound.framebuffer, "the target is a copy's source and the pass goes on");
  const bool fast_usable = true;
  StoreFastStateLocked(targets, @STORED@, fast_usable);
  CHECK(g_kept_key.color_mask == device.dev().m_ValuesPacket.ColorMask && (!g_kept_pipeline || g_kept_pipeline->color_mask == g_kept_key.color_mask), "the next draw is told of a pipeline that writes more than the game asked for");
  return true;
}
@WHOLE@
'''

MAIN = r'''
plume::RenderShader g_host{4};
static const ShaderCacheEntry g_plain{0};
static const std::shared_ptr<const PositionProgram> g_bare = std::make_shared<PositionProgram>(PositionProgram{true});
static uint64_t g_takes = 0, g_wrong_said = 0, g_dropped = 0, g_dropped_behind = 0;
static uint64_t alpha(uint64_t v) { return v & 0xFFFFFFFFull; } static uint64_t colour(uint64_t v) { return v & ~0xFFFFFFFFull; }
struct Composites;
static Composites *g_world = nullptr;
struct Way { u32 mask = 7; int slot = -1; bool stored = true, exact = true, covers = true, text = true, blended = false, other = false, query = false, patches = false; };
struct Composites : World {
  GuestDevice device; int into = 0; Way way; uint64_t drawn = 0;
  Composites() { for (int k = 0; k < 12; ++k) g_at[k] = &t[k]; g_world = this; }
  // What the composite puts into target 'into': 'mask' of its own picture; its alpha is the texel's where the pipeline says the game leaves it out
  // and the shader has the pass, and else a number of its own.
  static uint64_t over(const Composites &w, uint64_t had, uint64_t texel, u32 mask, bool trimmed) {
    uint64_t out = colour(w.drawn) | (trimmed && w.way.text ? (w.way.stored && w.way.exact ? alpha(texel) : 0xBADBADull) : trimmed ? 0u : 0x1234567u);
    if (w.way.blended) out = colour(out ^ had) | alpha(out);
    const uint64_t after = ((mask & 7u) == 7u ? colour(out) : colour(had)) | (mask & 8u ? alpha(out) : alpha(had));
    return w.way.covers ? after : after * 1000003 ^ had;
  }
  static void record(const plume::RenderPipeline &p) {
    Composites &w = *g_world; HostSurface &x = w.s[w.into];
    CHECK(x.handed == 0, "a draw into an image that a texture shows"); written(x);
    const uint64_t texel = w.way.slot >= 0 ? w.sees(w.way.slot) : 0; x.layout = plume::RenderTextureLayout::UNKNOWN; g_bound.framebuffer = &g_framebuffer;
    CHECK(w.way.slot < 0 || (w.t[w.way.slot].held_current ? w.t[w.way.slot].held->texture : w.t[w.way.slot].texture).get() != x.texture.get(), "a draw reads the image it writes");
    x.texture->content = over(w, x.texture->content, texel, p.color_mask, (p.output_trim & 8u) != 0);
    ++x.writes;
  }
  void composite(int i, const Way &how, bool drop, int says) {
    into = i; way = how; drawn = next++ << 32; g_draw = record; g_drop = drop; g_host.alpha_texel = how.text ? 4 : -1;
    g_now.targets = {}; g_now.targets.colors[0] = &s[i]; g_now.vs.position = g_bare; g_now.vs.entry = g_now.ps.entry = &g_plain; g_now.ps.hash = how.other ? 5 : kAlphaTexelPixel;
    device.d.m_ValuesPacket.ColorMask = how.mask; device.d.m_ControlPacket.BlendControl0 = how.blended ? 0x00060006u : 0x00010001u; device.slots[4] = how.slot >= 0 ? how.slot + 1 : 0;
    g_stored = how.stored; g_other_fetch = int(drawn >> 32) % 3; g_exact = how.exact;
    DrawCall call; call.primitive = 13; call.count = 4; call.tessellation = how.patches; native::g_occlusion_query_open = how.query; call.covers = how.covers; call.says = says;
    const uint64_t had = is[i], texel = how.slot >= 0 && !lost[how.slot] ? it[how.slot] : 0, takes = g_alpha_texel_counts.of[0], generation = s[i].generation;
    if (!FastDrawLocked<true>(reinterpret_cast<const u8 *>(&device), call, nullptr, nullptr, 0, 0))
      DrawWholeLocked(reinterpret_cast<const u8 *>(&device), call, nullptr);
    else { g_same_state = false; if (!drop) record({how.mask, ~how.mask & 0xFu}); }  // (the fast path: the game's own mask)
    const bool took = g_alpha_texel_counts.of[0] != takes; g_takes += took;
    CHECK(!took || drop || s[i].generation != generation, "counted as taken, and the target has the image it had"); CHECK(!g_alpha_texel_open.texture, "a take left open");
    if (drop) { ++g_dropped; g_dropped_behind += took; is[i] = had; } else is[i] = over(*this, had, texel, how.mask, !(how.mask & 8u));  // (what the game asked for)
    if (took) CHECK(how.mask == 7 && how.stored && how.covers && how.text && !how.blended && !how.other && !how.query && !how.patches && how.slot >= 0, "a composite of another kind was taken");
  }
};
static uint64_t copied_out(bool on, int extra) {  // the game's frame: the scene drawn, resolved whole, the small targets, the composite over it, the interface
  banjo::renut_gpu::g_ab_off_plain = on ? 0 : 4424; Composites w; g_poor = false; int from = 0, images = 0; const uint64_t takes = g_alpha_texel_counts.of[0];
  for (int f = 0; f < 300; ++f, ++g_frame) {
    if (f == 100) from = g_drawn, images = g_images;
    const u32 slot = State().frame = u32(f % 2); AlphaTexelReadDoneLocked(slot);
    w.draw(0); w.resolve(0, 0); w.whole(1); w.resolve(1, 1);
    g_exact_said = g_corners_said = true; Way way; way.slot = 0; w.composite(0, way, false, 0); w.check("the composite"); w.draw(0); w.check("the interface");
  }
  CHECK(!on || g_images == images, "%d images made in steady frames", g_images - images);
  CHECK(g_alpha_texel_counts.of[0] - takes == (on ? 300u : 0u), "%d composites taken", int(g_alpha_texel_counts.of[0] - takes));
  return uint64_t(g_drawn - from);
}
int main() {
  FLAGS_banjo_gpu4_alpha_from_texel_verify = g_verify;
  AlphaTexelNoteVertex(kAlphaTexelVertex + 1, nullptr); CHECK(!g_alpha_texel_uv, "another shader's coordinates"); AlphaTexelNoteVertex(kAlphaTexelVertex, nullptr); CHECK(g_alpha_texel_uv != nullptr, "no coordinates");
  std::mt19937 rng(4424); uint64_t off = 0, asked_wrong = 0;
  for (int run = 0; run < (g_verify ? 60 : 4000); ++run) {
    Composites w; g_poor = run % 4 == 1; banjo::renut_gpu::g_ab_off_plain = 0; g_trim_on = run % 9 != 2; reuse.seq = 0;
    for (int n = 0; n < 200; ++n) {
      const int i = int(rng() % 4), k = int(rng() % 12), op = int(rng() % 16); const char *what = "a composite";
      if (rng() % 40 == 0) { static const int half[3] = {0, 0, 4424}; banjo::renut_gpu::g_ab_off_plain = half[rng() % 3]; }
      if (rng() % 30 == 0) g_frame += rng() % 900;
      if (rng() % 8 == 0) { State().frame ^= 1; AlphaTexelReadDoneLocked(State().frame); }
      g_whole = rng() % 2; g_stencil = rng() % 4 != 0; g_quiet = false;
      const uint64_t takes = g_alpha_texel_counts.of[0];
      if (op < 7) {
        const int target = i == 2 ? 0 : i; Way way; way.slot = k;
        if (const HostTexture *last = rng() % 5 ? LastHandedLocked(&w.s[target]) : nullptr) way.slot = int(last - w.t);  // (mostly the one that is meant)
        if (rng() % 3 == 0) switch (rng() % 11) {
          case 0: way.mask = 15; break; case 1: way.mask = rng() % 2 ? 8 : 0; break; case 2: way.stored = false; break; case 3: way.exact = false; break; case 4: way.covers = false; break;
          case 5: way.text = false; break; case 6: way.blended = true; break; case 7: way.other = true; break; case 8: way.slot = -1; break;
          case 9: way.query = true; break; case 10: way.patches = true; break; }
        const bool drop = rng() % 10 == 0; g_same_state = rng() % 3 == 0;
        g_exact_said = way.exact && rng() % 16; g_corners_said = rng() % 32 != 0;
        w.composite(target, way, drop, way.covers && rng() % 16 ? 0 : int(1 + rng() % 5));
      } else if (op < 8) w.whole(i), what = "a whole clear";
      else if (op < 9) w.draw(i), what = "a draw";
      else if (op < 14) w.resolve(i, k), what = "a resolve";
      else if (op < 15) w.unseen(i), what = "a write nobody told of";
      else w.forget(k), what = "a texture made anew";
      if (banjo::renut_gpu::g_ab_off_plain == 4424) off += g_alpha_texel_counts.of[0] - takes;
      w.check(what);
    }
    for (u32 slot = 0; slot < 2; ++slot) AlphaTexelReadDoneLocked(slot);
  }
  const AlphaTexelCounts c = g_alpha_texel_counts; const uint64_t least = g_verify ? 1 : 100;
  CHECK(off == 0, "%llu taken in the half without it", (unsigned long long)off);
  CHECK(c.of[0] > 20 * least && c.of[1] > least && c.of[2] > least && c.of[3] > least && c.of[4] > least && c.of[5] > least && c.of[6] > least && c.of[7] > least && c.of[9] > least && g_dropped_behind > least && c.given_back == g_dropped_behind && g_reused > 10 * least,
        "answers hardly met: %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu, %llu dropped behind a take, %llu given back, %d keys kept", (unsigned long long)c.of[0], (unsigned long long)c.of[1], (unsigned long long)c.of[2], (unsigned long long)c.of[3],
        (unsigned long long)c.of[4], (unsigned long long)c.of[5], (unsigned long long)c.of[6], (unsigned long long)c.of[7], (unsigned long long)c.of[8], (unsigned long long)c.of[9], (unsigned long long)c.of[10], (unsigned long long)g_dropped_behind, (unsigned long long)c.given_back, g_reused);
  const uint64_t before = copied_out(false, 0), now = copied_out(true, 0);
  CHECK(before == 200 && now == 0, "%llu and %llu resolves copied out in 200 frames", (unsigned long long)before, (unsigned long long)now);
  for (u32 slot = 0; slot < 2; ++slot) AlphaTexelReadDoneLocked(slot);
  if (g_verify) {
    AlphaTexelCounts &v = g_alpha_texel_counts;
    CHECK(v.pictures > 100 && v.pixels >= v.pictures * 64 * 64 && v.differ == 0 && v.least < v.most, "the verify: %llu pictures, %llu pixels, %llu differ, alpha %u to %u", (unsigned long long)v.pictures, (unsigned long long)v.pixels, (unsigned long long)v.differ, v.least, v.most);
    // It must notice an alpha that is not the texel's (here: coordinates that are said to be right and are not).
    Composites w; banjo::renut_gpu::g_ab_off_plain = 0; w.draw(0); w.resolve(0, 0); g_exact_said = g_corners_said = true; Way way; way.slot = 0; way.exact = false; w.composite(0, way, false, 0); AlphaTexelReadDoneLocked(State().frame);
    CHECK(v.differ > 1000, "a wrong alpha is not noticed");
  }
  while (!g_put_aside.empty()) DropAsideLocked();
  CHECK(plume::RenderTexture::live == 0, "%d images left", plume::RenderTexture::live);
  std::printf("%llu composites, %llu of them into another image (%llu dropped behind it and given back); in a frame like the game's %llu resolves copied out before, %llu now; verify: %llu pictures, %llu pixels; %d wrong\n",
              (unsigned long long)(c.of[0] + c.of[1] + c.of[2] + c.of[3] + c.of[4] + c.of[5] + c.of[6] + c.of[7] + c.of[8] + c.of[9] + c.of[10]), (unsigned long long)c.of[0], (unsigned long long)c.given_back,
              (unsigned long long)before / 200, (unsigned long long)now / 200, (unsigned long long)g_alpha_texel_counts.pictures, (unsigned long long)g_alpha_texel_counts.pixels, failures);
  return failures != 0;
}
'''


def code(draw, surfaces, header):
    def statement(start, end):
        return between(draw, start, end) + end
    ask = between(draw, 'struct CoverAsk {', 'KeptCorners g_kept_corners;')
    lines = [line.strip() for line in between(draw, 'int DrawCoversTargetLocked(', '    return 8;\n').split('\n')]
    blend = [line for line in lines if 'BlendControl0' in line]
    mask = [line for line in lines if 'ColorMask' in line]
    if len(blend) != 1 or len(mask) != 1:
        sys.exit('alpha_texel_test: the cover proof has another form')
    now = NOW.replace('@ASK@', ask).replace('@BLEND@', blend[0]).replace('@MASK@', mask[0][:mask[0].rindex(' ||')])
    whole = function(draw, '[[gnu::always_inline]] inline bool DrawWholeLocked(').replace('[[gnu::always_inline]] ', '')
    inner = (INNER.replace('@TAKE@', statement('  const bool alpha_texel = targets.color_count == 1', 'DrawFloatConstants(device_state, replay, false));\n'))
             .replace('@MASKED@', statement('  if (alpha_texel) [[unlikely]]\n    key.color_mask |= ', 'the game leaves the alpha out\n'))
             .replace('@PIPELINE@', statement('  struct PipelineReuse {\n', '    preuse.point_sprite = key.point_sprite;\n  }\n').replace('{host_vs, host_ps, &declaration->layout}', '0').replace(
                 'uint32_t sasrt_words[sizeof(PipelineKey::sasrt_words) / 4] = {};', 'uint32_t sasrt_words[2] = {};'))
             .replace('@DRAWN@', statement('  if (alpha_texel) [[unlikely]] {  // banjo-nx (banjo_gpu4_alpha_from_texel)\n', '\n  }\n'))
             .replace('@STORED@', between(draw, 'key, alpha_texel ? ', ', texture_mask, nullptr, sc.alpha_test_func,\n').replace('nullptr', 'static_cast<plume::RenderPipeline *>(nullptr)'))
             .replace('@WHOLE@', whole).replace('u64', 'uint64_t'))
    test = function(draw, 'int CopyExchangeTestLocked(').replace('int CopyExchangeTestLocked(', 'int AlphaCopyTestLocked(').replace(', const AlphaTexelAsk *alpha = nullptr)', ', const AlphaTexelAsk *alpha)')
    test = once(test, 'CoverAsk ask{census, quads};', 'CoverAskReal ask{census, quads};')
    declared = between(draw, 'struct AlphaTexelOpen {', '// Port 1179 (mf2_nx, MasaGratoR, 2026-12-26: mf2_depth_handover_keep')
    keys = between(draw, 'REXCVAR_DEFINE_BOOL(banjo_gpu4_alpha_from_texel,', 'std::string AlphaTexelReport() {').replace('[[gnu::always_inline]] ', '')
    more = [between(draw, 'REXCVAR_DEFINE_BOOL(banjo_gpu3_cover_bare,', 'inline int CoverShapeOf('),
            function(draw, '[[gnu::noinline]] bool CoverRefusedFast(').replace('++g_cover_refused_fast;', ''), now, declared, keys,
            between(draw, 'uint64_t g_cover_answers[11]', '// Port 1545 (renut_covered_clears)').replace('std::max(v[i].p[0].err, v[i].p[1].err)', '0').replace(
                'v[i].p[0].v, v[i].p[1].v, v[i].p[2].v, v[i].p[3].v,', ''),
            between(draw, 'u32 g_cover_fast[2] = {};', 'bool SteadyVerifyArmed();  // below').replace(
                between(draw, 'bool CoverTakeLocked(const GuestDevice &device, const DrawCall &call, const ShaderRecord &vs, const ShaderRecord *ps,\n', '[[gnu::noinline]] bool CoverTakeFastLocked('), ''),
            bare.fast(draw).replace('const GuestDevice device; ', 'const GuestDevice &device = *reinterpret_cast<const GuestDevice *>(device_state); '),
            between(draw, 'struct AlphaTexelAsk {', 'int CopyExchangeTestLocked('), test,
            function(draw, '[[gnu::noinline]] bool AlphaTexelTakeLocked(').replace('CopyExchangeTestLocked(', 'AlphaCopyTestLocked('),
            function(draw, '[[gnu::noinline]] void AlphaTexelDrawnLocked('), function(draw, '[[gnu::cold, gnu::noinline]] void AlphaTexelBackLocked('), inner]
    text = prelude(share.code(draw, surfaces, header, main=share.MAIN[:share.MAIN.index('int main() {')] + MAIN, more=more))
    return once(text, 'uint64_t g_cover_answers[11]', 'static u32 g_cover_fast[2]; uint64_t g_cover_answers[11]').replace('u32 g_cover_fast[2] = {};', '')


MUTANTS = [  # (of draw.cpp)
    ('    key.color_mask |= 8u;  // banjo-nx', '    key.color_mask |= 0u;  // banjo-nx'),
    ('  if (reused && !alpha_texel && preuse.pipeline', '  if (reused && preuse.pipeline'),
    ('  if (reuse_on && !alpha_texel) {', '  if (reuse_on) {'),
    ('    key.color_mask &= ~8u;  // the game', '    // the game'),
    ('key, alpha_texel ? nullptr : pipeline, texture_mask', 'key, alpha_texel ? pipeline : pipeline, texture_mask'),
    ('  if (g_alpha_texel_open.texture) [[unlikely]]\n    AlphaTexelBackLocked();\n', ''),
    ('    RestoreImageLocked(*open.texture, *open.target);\n  else\n', '    ;\n  else\n'),
    ('!= (ask.alpha_apart ? 7u : 0xFu)) ||', '!= 0xFu && !ask.alpha_apart) ||'),
    ('(alpha ? d != alpha->left : !census && d->handed_from)', '(!alpha && !census && d->handed_from)'),
    ('    if (!left || c.handed != 1 || !AsLeftLocked(*left, &c) ||', '    if (!left || !AsLeftLocked(*left, &c) ||'),
    [('c.handed != 1 || !AsLeftLocked(*left, &c) ||', 'c.handed != 1 ||'), ('    if (c.generation == generation || c.handed || !d->held_current)\n', '    if (false)\n')],  # (either alone does)
    ('  return CopiesTexelForTexel(CoverShape(CoverShapeOf(call, quads)), v, uv, view) ? kCopyExchanged : kCopyTexels;', '  return kCopyExchanged;'),
    ('    if (source != i)\n      return kCopyFetch;\n  }\n  const u32 dc', '  }\n  const u32 dc'),
    ('  if (slot >= 0 && g_alpha_texel_uv_read', '  if (g_alpha_texel_uv_read'),
    ('ps->hash == kAlphaTexelPixel && AlphaTexelOn()', 'AlphaTexelOn()'),
    ('  return on && banjo::renut_gpu::g_ab_off_plain != 4424 && banjo::renut_gpu::OutputTrimOn();', '  return on && banjo::renut_gpu::OutputTrimOn();'),
    ('  return on && banjo::renut_gpu::g_ab_off_plain != 4424 && banjo::renut_gpu::OutputTrimOn();', '  return on && banjo::renut_gpu::g_ab_off_plain != 4424;'),
    ('    DepthHandOverBeforeBindLocked(&c, &whole, 1u);  // as before any draw over all of it\n    if (c.generation', '    DepthHandOverBeforeBindLocked(&c, &whole, 0u);\n    if (c.generation'),
    ('    if (c.generation == generation || c.handed || !d->held_current)\n', '    if (false)\n'),
    ('  g_bound.framebuffer = nullptr;  // (a copy ends the pass)\n}\n[[gnu::cold, gnu::noinline]] void AlphaTexelBackLocked', '}\n[[gnu::cold, gnu::noinline]] void AlphaTexelBackLocked'),
    ('    if (AlphaTexelPass(device_ps))  // banjo-nx (2026-12-30, banjo_gpu4_alpha_from_texel): its pipeline is one of its own\n      return FastMiss(kFastHandedTarget);\n', ''),
]


def shader():
    """The pass: on a text of the composite's form, on others, and what plume finds in it."""
    name = '981A6A58F2ABFA42'
    text = ('#version 460\nconst uint g_banjoOutputTrim = 0u;\nlayout(location = 0) out vec4 out_var_SV_Target0;\nvoid main()\n{\n    vec4 _8 = texture(dk_tex_b4, DK_IN_in_var_TEXCOORD0.xy);\n'
            '    float _9 = _8.w * 2.0;\n    out_var_SV_Target0 = mix(_7, vec4(0.0), bvec4((g_banjoOutputTrim & 1u) != 0u, false, false, false));\n    if (g_x)\n    {\n    }\n}\n')
    done = opt.pass_alphatexel(text, name)
    mark = '    // dk-alphatexel 4\n    if (((g_banjoOutputTrim >> 0u) & 8u) != 0u)\n    {\n        out_var_SV_Target0.w = _8.w;\n    }\n'
    ok = done.replace(mark, '') == text and done.index(mark) > done.index('out_var_SV_Target0 = mix(')
    ok &= opt.pass_alphatexel(done, name) == done and opt.pass_alphatexel(text, '0123456789ABCDEF') == text and opt.pass_alphatexel(text, None) == text
    for other in (text.replace('    float _9', '    _8.w = 1.0;\n    float _9'), text.replace('    float _9', '    _8 = vec4(0.0);\n    float _9'), text.replace('dk_tex_b4', 'dk_tex_b3'),
                  text.replace('TEXCOORD0.xy', 'TEXCOORD1.xy'), text.replace('g_banjoOutputTrim = 0u', 'g_other = 0u')):
        ok &= opt.pass_alphatexel(other, name) == other
    ok &= 'alphatexel' in opt.DEFAULT.split(',')
    plume = open(os.path.join(share.ROOT, 'app', 'thirdparty', 'plume', 'plume_deko3d.cpp'), encoding='utf-8').read()
    ok &= plume.count('text.find("// dk-alphatexel ")') == 1 and 'text.c_str() + at + %d,' % len('// dk-alphatexel ') in plume
    print('the shader pass: %s' % ('ok' if ok else 'WRONG'))
    return ok


STAND_IN = r'''
#include <cstdint>
#include <cstdio>
#include <vector>
struct RenderSpecConstant { uint32_t index, value; }; struct SpecDefault { uint32_t id, value; };
static struct { bool genericDropsWide = false; } g_deko3dOptions;
@LISTS@
struct Shader { struct { int8_t alphaTexel = -1; } usage; std::vector<SpecDefault> specDefaults; };
int main() {
  int bad = 0, stands = 0; uint64_t key = 1, *pendingKey = &key;
  const RenderSpecConstant all[] = {{901, 65528}, {903, 8}, {909, 1}, {926, 31}, {950, 32768}, {1403, 1}, {924, 2}, {1007, 1}};
  for (int texel = -1; texel < 5; texel += 5) for (int w = 0; w < 2; ++w) for (uint32_t m = 0; m < 256; ++m) {
    g_deko3dOptions.genericDropsWide = w; Shader one, *shader = &one; one.usage.alphaTexel = int8_t(texel);
    std::vector<RenderSpecConstant> given; for (int i = 0; i < 8; ++i) if (m >> i & 1) given.push_back(all[i]);
    for (const auto &c : all) one.specDefaults.push_back({c.index, 0});
    const RenderSpecConstant *specConstants = given.data(); const uint32_t specConstantsCount = uint32_t(given.size());
@CHOICE@
    for (const bool wide : {false, w != 0}) {
      const std::vector<RenderSpecConstant> kept = keptBy(wide); bool trim = false;
      for (const auto &c : kept) { trim |= c.index == 901; bad += !(texel >= 0 && c.index == 901) && (genericDrops(c.index) || (wide && genericDropsWideOnly(c.index))); }
      bad += trim != (texel >= 0 && (m & 1u)); stands += droppable;
      if (wide == (w != 0)) bad += droppable != (kept.size() != given.size());
    }
  }
  std::printf("the stand-ins: %d looked at, %d wrong\n", stands, bad);
  return bad != 0;
}
'''


def stand_ins(mutants):
    """What draws until a variant is made keeps constant 901 for a shader of the pass, and for no other."""
    plume = open(os.path.join(share.ROOT, 'app', 'thirdparty', 'plume', 'plume_deko3d.cpp'), encoding='utf-8').read()
    tool = open(os.path.join(share.ROOT, 'tools', 'deko3d_variant_cache.py'), encoding='utf-8').read()
    ok = tool.count("kept = {901} if ALPHA_TEXEL in shader[0] else set()") == 1 and tool.count('if k in kept or not generic_drops') == 2 and "ALPHA_TEXEL = '    // dk-alphatexel '" in tool

    def run(p):
        lists = between(p, '    static bool genericDrops(uint32_t id) {', '    void Deko3DSetBackgroundThread(')
        choice = between(p, '        const bool keepsTrim =', '        // Port 1133: this vertex variant takes raw') + between(p, '        auto keptBy = [&]', '        // Port 1133: the generic variant with the plain')
        return share.program(STAND_IN.replace('@LISTS@', lists).replace('@CHOICE@', choice), {})
    status, out = run(plume)
    print(out.strip()); ok &= status == 0
    for a, b in ((' && !(keepsTrim && d.id == 901);', ';'), ('(!genericDrops(id) || (keepsTrim && id == 901))', '!genericDrops(id)'), ('keepsTrim = shader->usage.alphaTexel >= 0;', 'keepsTrim = true;')) if mutants else ():
        seen = run(once(plume, a, b))[0] == 1; ok &= seen
        print('stand-in mutant: %s' % ('seen' if seen else 'NOT SEEN'))
    return ok


def main():
    draw, surfaces, header = read('draw.cpp'), read('surfaces.cpp'), read('surfaces.h')
    if not shader() or not stand_ins('--mutants' in sys.argv):
        sys.exit('alpha_texel_test: failed')
    for verify in (False, True):
        status, out = share.program(code(draw, surfaces, header), {'mock.h': mock(verify, draw)})
        print(out.strip())
        if status:
            sys.exit('alpha_texel_test: failed')
    if '--mutants' in sys.argv:
        unseen, first = 0, int(sys.argv[sys.argv.index('--from') + 1]) if '--from' in sys.argv else 0
        for i, change in list(enumerate(MUTANTS))[first:]:
            text, seen = draw, False
            for a, b in change if isinstance(change, list) else [change]:
                text = once(text, a, b)
            text = code(text, surfaces, header)
            for verify in (False, True):
                status, out = share.program(text, {'mock.h': mock(verify, draw)})
                seen |= status == 1
                if status == 2:
                    break
            print('mutant %d: %s' % (i, 'does not compile: ' + out[:600] if status == 2 else 'seen' if seen else 'NOT SEEN'), flush=True)
            unseen += not seen
        if unseen:
            sys.exit('alpha_texel_test: %d mutants not seen' % unseen)
    print('alpha_texel_test: ok')


if __name__ == '__main__':
    main()
