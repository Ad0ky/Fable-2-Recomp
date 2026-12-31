#!/usr/bin/env python3
"""banjo_gpu4_ui_depth_corners (A/B 4421): behind the 3D image's upscale the depth target at the display's resolution is filled only where the
corners of the draws that test it lie. The renderer's own code (render/draw.cpp: the parts and their fill, the box of a draw, the begin in
DropSmallerDepth, the end at the Swap, a whole clear; render/drawn_box_rule.h, draw_cover_rule.h, depth_restore_rule.h) over a small
model of the two depth targets, beside a second target that is filled whole at once, as before: random frames of draws (lists, strips, fans and
quads through a matrix or in window coordinates, corners behind the eye, stencil tests, long draws, vertices in the draw's own memory or in a
buffer the game may still write after the draw was recorded), clears, reads and resolves of the target. Each draw is rasterized, its corners off
by as much as the GPU's roundings, and must pass at the same pixels in both; whoever reads the target must find the same in it.
  python tools/tests/ui_depth_corners_test.py [--mutants [--from N] [--to M]]"""
import sys

import handover_share_test as h

WORLD = r'''
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <vector>
#include "renut_engine/gpu/render/draw_cover_rule.h"
#include "renut_engine/gpu/render/drawn_box_rule.h"
#include "renut_engine/gpu/render/depth_restore_rule.h"
#include "xenos_words.h"
using u8 = uint8_t; using u32 = uint32_t; using namespace renut::gpu;
static int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { if (++failures <= 6) { std::printf("line %d: %s: ", __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)
#define RGPU_INFO(...) ((void)0)
#define RGPU_WARN(...) ((void)0)
#define REXCVAR_GET(x) (g_key_##x)
static bool g_key_banjo_gpu4_ui_depth_corners_verify = true;
namespace banjo::renut_gpu { static int g_ab_off_plain = 0; }
namespace plume {
struct RenderRect { int32_t left = 0, top = 0, right = 0, bottom = 0; RenderRect() = default; RenderRect(int32_t l, int32_t t, int32_t r, int32_t b) : left(l), top(t), right(r), bottom(b) {} };
struct RenderViewport { float x = 0, y = 0, width = 0, height = 0; };
enum class RenderTextureLayout { UNKNOWN, SHADER_READ, DEPTH_WRITE };
}
struct Scale { u32 num = 1; u32 Size(u32 v) const { return v * num / 4; } };
constexpr int kW = 96, kH = 56, kSw = 72, kSh = 42;  // the display's target; the scene's (three quarters)
struct Pixel { float depth; int stencil; bool operator==(const Pixel &) const = default; };
struct HostSurface {
  u32 width = kW, height = kH; Scale scale{4}; int texture = 1; uint64_t generation = 1, writes = 0; int restore_held = 0;
  std::vector<Pixel> px;
};
static HostSurface g_scene, g_ui, g_plain;  // g_plain: the target filled whole at once
static std::mt19937 rng(4421);
static uint64_t g_frame = 1, g_filled = 0, g_stencil_clears = 0;
static bool Chance(int n) { return rng() % n == 0; }
static float U(float a, float b) { return a + (b - a) * float(rng() % 65536) / 65536.0f; }
static bool LogLimited(u32 &n, u32 most) { return n++ < most; }
static uint64_t TextureFrameLocked() { return g_frame; }
static void DepthRestoreHeldEndLocked(HostSurface *s, bool) { s->restore_held = 0; }
static bool IsDeko3DSw() { return true; }
static void SteadyOffLocked() {}
static float SceneAt(int x, int y) { return g_scene.px[size_t(std::min(int((y + 0.5f) / kH * kSh), kSh - 1)) * kSw + std::min(int((x + 0.5f) / kW * kSw), kSw - 1)].depth; }
static void Fill(HostSurface &s, plume::RenderRect r) {
  CHECK(r.left >= 0 && r.top >= 0 && r.right <= kW && r.bottom <= kH && r.left < r.right && r.top < r.bottom, "a scissor outside the target");
  for (int y = r.top; y < r.bottom; ++y) for (int x = r.left; x < r.right; ++x) s.px[y * kW + x].depth = SceneAt(x, y);
}
static void ClearStencil(HostSurface &s) { for (auto &p : s.px) p.stencil = 0; }
HostSurface *UiDepthPassLocked(HostSurface *depth, bool begin, const plume::RenderRect *rects, uint32_t n, bool clear_stencil) {
  CHECK(depth == &g_scene, "another target");
  if (clear_stencil) ClearStencil(g_ui), ++g_stencil_clears;
  for (u32 i = 0; i < n; ++i) { Fill(g_ui, rects[i]); g_filled += uint64_t(rects[i].right - rects[i].left) * (rects[i].bottom - rects[i].top); }
  if (n || !begin) ++g_ui.writes;
  return &g_ui;
}
HostSurface *UiDepthAfterCompositeLocked(HostSurface *) { ClearStencil(g_ui); Fill(g_ui, {0, 0, kW, kH}); return &g_ui; }
struct { const void *framebuffer, *pipeline; bool layout, viewport_set; uint64_t viewport_serial; } g_bound;
constexpr u32 kTriangleList = 4, kTriangleFan = 5, kTriangleStrip = 6, kQuadList = 13;
struct GuestDevice {}; struct VertexDeclarationRecord {}; struct Targets {};
struct DrawCall { u32 primitive = kQuadList, count = 4; bool tessellation = false, indexed = false; const u8 *up_vertices = nullptr, *up_indices = nullptr; };
struct ShaderRecord { std::shared_ptr<const PositionProgram> position; bool export_only = false; uint64_t hash = 0; };
struct ViewportState { plume::RenderViewport viewport; plume::RenderRect scissor; float guest_size[2] = {1, 1}; bool screen_space = false; float screen_scale[2] = {1, 1}, screen_offset[2] = {0, 0}; };
static ViewportState g_viewport;
static ViewportState ComputeViewport(const GuestDevice &, const Targets &) { return g_viewport; }
struct FloatConstants { u8 bytes[256 * 16]; const u8 *Register(u32 r) const { return bytes + r * 16; } };
static void PutBe(u8 *p, float f) { const u32 w = std::bit_cast<u32>(f); for (int i = 0; i < 4; ++i) p[i] = u8(w >> (24 - 8 * i)); }
static bool SsasrUiDepthPartialOn() { return false; }
bool UiDepthCornersOn() { return banjo::renut_gpu::g_ab_off_plain != 4421; }
struct StreamSource { const u8 *data = nullptr; u32 stride = 0, endian = 0, vertex_count = 0; bool held = false; };  // (said in the log, no more)
static StreamSource GetStreamSource(const GuestDevice &, const DrawCall &, const ShaderRecord &, const u32 *, u32) { return {}; }
// The draw's vertices as they lie in memory when it is recorded: four floats each.
static u8 *g_vertices; static bool g_vertices_own, g_vertices_known;
static bool CoverIndicesLocked(const GuestDevice &, const DrawCall &, u32 count, int64_t *index) { for (u32 i = 0; i < count; ++i) index[i] = i; return true; }
static bool CoverElementLocked(const GuestDevice &, const DrawCall &, const ShaderRecord &, const VertexDeclarationRecord &, const u32 *, int64_t index, u32 usage,
                               u32 usage_index, float out[4], bool &own, std::pair<const u8 *, u32> *place = nullptr) {
  if (usage || usage_index || !g_vertices_known) return false;
  const u8 *at = g_vertices + index * 16; own = own && g_vertices_own;
  if (place) *place = {at, 16};
  for (int k = 0; k < 4; ++k) out[k] = std::bit_cast<float>(cover::Be32(at + 4 * k));
  return true;
}
'''

MAIN = r'''
static uint64_t g_pixels = 0, g_tested = 0;
// The pixels of a draw whose corners are 'v' (x, y, z, w): the ones whose centre is a sum of the corners with no negative part, so what lies
// behind the eye is left out as the GPU clips it.
template <typename F> static void Raster(const std::vector<std::array<double, 4>> &v, u32 primitive, F &&f) {
  const auto triangle = [&](int a, int b, int c) {
    const double m[3][3] = {{v[a][0], v[b][0], v[c][0]}, {v[a][1], v[b][1], v[c][1]}, {v[a][3], v[b][3], v[c][3]}};
    const double det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    if (!(std::fabs(det) > 1e-9)) return;
    const auto part = [&](int k, int row) { const int i = (k + 1) % 3, j = (k + 2) % 3, r = (row + 1) % 3, q = (row + 2) % 3; return m[r][i] * m[q][j] - m[r][j] * m[q][i]; };
    const double c0[3] = {part(0, 0), part(0, 1), part(0, 2)}, c1[3] = {part(1, 0), part(1, 1), part(1, 2)}, c2[3] = {part(2, 0), part(2, 1), part(2, 2)};
    const ViewportState &vp = g_viewport;
    for (int y = std::max(0, vp.scissor.top); y < std::min(kH, vp.scissor.bottom); ++y)
      for (int x = std::max(0, vp.scissor.left); x < std::min(kW, vp.scissor.right); ++x) {
        double p[3] = {0, 0, 1};
        if (vp.screen_space) {
          p[0] = ((x + 0.5 - vp.viewport.x) * vp.guest_size[0] / vp.viewport.width - vp.screen_offset[0]) / vp.screen_scale[0];
          p[1] = ((y + 0.5 - vp.viewport.y) * vp.guest_size[1] / vp.viewport.height - vp.screen_offset[1]) / vp.screen_scale[1];
        } else {
          p[0] = (x + 0.5 - vp.viewport.x) / (0.5 * vp.viewport.width) - 1; p[1] = 1 - (y + 0.5 - vp.viewport.y) / (0.5 * vp.viewport.height);
        }
        const double l[3] = {(c0[0] * p[0] + c0[1] * p[1] + c0[2]) / det, (c1[0] * p[0] + c1[1] * p[1] + c1[2]) / det, (c2[0] * p[0] + c2[1] * p[1] + c2[2]) / det};
        if (l[0] >= 0 && l[1] >= 0 && l[2] >= 0) f(x, y, float(l[0] * v[a][2] + l[1] * v[b][2] + l[2] * v[c][2]));
      }
  };
  const int n = int(v.size());
  if (primitive == kTriangleList) for (int i = 0; i + 2 < n; i += 3) triangle(i, i + 1, i + 2);
  if (primitive == kTriangleStrip) for (int i = 0; i + 2 < n; ++i) triangle(i, i + 1, i + 2);
  if (primitive == kTriangleFan) for (int i = 1; i + 1 < n; ++i) triangle(0, i, i + 1);
  if (primitive == kQuadList) for (int i = 0; i + 3 < n; i += 4) triangle(i, i + 1, i + 2), triangle(i, i + 2, i + 3);
}
static bool Draw(HostSurface &s, u32 dc, int reference, int x, int y, float z) {
  Pixel &p = s.px[y * kW + x];
  if ((dc & 1u) && p.stencil != reference) return false;
  if (dc & 2u) {
    const u32 f = (dc >> 4) & 7u;
    if (!((z < p.depth && (f & 1u)) || (z == p.depth && (f & 2u)) || (z > p.depth && (f & 4u)))) return false;
    if (dc & 4u) p.depth = z;
  }
  if (dc & 1u) p.stencil = p.stencil + 1;
  return true;
}
static void Begin(HostSurface *d) {
@BEGIN@
    return;
  }
}
static void Watched(u32 flags, bool whole) {
  struct { HostSurface *depth; } targets{&g_ui};
@CLEAR@
}
static void Bind() {  // (BindTargets: a bind other than a draw's whose part is filled)
  if (g_uip.active && !g_uip.draw_ok) UiDepthCompleteLocked();
  g_uip.draw_ok = false;
}
static void Same(const char *what) { for (int i = 0; i < kW * kH; ++i) if (!(g_ui.px[i] == g_plain.px[i])) { CHECK(false, "%s: another depth or stencil at %d, %d", what, i % kW, i / kW); return; } }
static std::shared_ptr<const PositionProgram> Matrix() {
  std::vector<Code> rows{{Fetch(0, kFetchXyzw), true, 0, 0}};
  for (u32 i = 0; i < 4; ++i) rows.push_back({Alu(cover::kDp4, 62, 1u << i, Src{0}, Src{4 + i, false}, {0}, true), false});
  return ScanPositionProgram(Container(rows).data());
}
struct Buffer { alignas(4) u8 at[12 * 16]; std::vector<std::array<uint32_t, 48>> seen; };
int main() {
  for (HostSurface *s : {&g_ui, &g_plain}) s->px.assign(kW * kH, {NAN, 77});
  g_scene.width = kW; g_scene.height = kH; g_scene.scale.num = 3; g_scene.px.assign(kSw * kSh, {0, 0});
  const ShaderRecord by_matrix{Matrix(), false, 11}, exports{Matrix(), true, 12}, unknown{nullptr, false, 13};
  CHECK(by_matrix.position, "no program");
  static Buffer buffers[6]; static FloatConstants constants;
  for (Buffer &b : buffers) for (int i = 0; i < 48; ++i) PutBe(b.at + 4 * i, 0.5f);
  uint64_t frames = 0, small = 0, frame_filled = 0, partial_frames = 0, changed = 0;
  for (int f = 0; f < 12000; ++f, ++g_frame) {
    banjo::renut_gpu::g_ab_off_plain = Chance(12) ? 4421 : 0;
    const float base = U(0.1f, 0.9f); for (Pixel &p : g_scene.px) p.depth = base + U(-0.1f, 0.1f);
    ++g_scene.writes; ++frames; frame_filled = g_filled; bool lost = false;
    for (HostSurface *s : {&g_ui, &g_plain}) for (int i = 0; i < 40; ++i) s->px[rng() % (kW * kH)] = {U(0, 1), int(rng() % 9)};  // (whatever the frame before left)
    Begin(&g_scene); ClearStencil(g_plain); Fill(g_plain, {0, 0, kW, kH});
    const bool calm = Chance(2); const int works = 1 + int(rng() % 7), parts_before = int(g_uip.boxes[kUiBoxKnown]);
    std::vector<Buffer *> written;
    for (int n = 0; n < works; ++n) {
      const int kind = int(rng() % (calm ? 200 : 40));
      if (n && kind == 0) { UiDepthBeforeTransitionLocked(&g_ui, plume::RenderTextureLayout::DEPTH_WRITE); UiDepthBeforeTransitionLocked(&g_ui, plume::RenderTextureLayout::SHADER_READ); Same("a read"); continue; }
      if (n && kind < 4) {  // a clear of all of it or of a part
        const bool whole = kind != 1; const u32 flags = 0x10u * (1 + rng() % 3); const int value = int(rng() % 5); const float z = U(0, 1);
        Watched(flags, whole); if (!whole || !(flags & 0x10u) || g_uip.active) Bind();
        const int x1 = whole ? kW : int(rng() % kW), y1 = whole ? kH : int(rng() % kH);
        for (HostSurface *s : {&g_ui, &g_plain}) for (int y = 0; y < y1; ++y) for (int x = 0; x < x1; ++x) { if (flags & 0x10u) s->px[y * kW + x].depth = z; if (flags & 0x20u) s->px[y * kW + x].stencil = value; }
        continue;
      }
      DrawCall call; const u32 kinds[] = {kTriangleList, kTriangleStrip, kTriangleFan, kQuadList, kQuadList, kQuadList, 8u};
      call.primitive = kinds[rng() % (Chance(20) ? 7 : 6)]; call.count = call.primitive == kTriangleList ? 3 * (1 + rng() % 3) : call.primitive == kQuadList ? 4 * (1 + rng() % 2) : 3 + rng() % 5;
      if (calm) call.count = call.primitive == kTriangleList ? 6 : 4, call.primitive = call.primitive == 8u ? kQuadList : call.primitive; else if (Chance(30)) call.count = 12; call.tessellation = !calm && Chance(60);
      const ShaderRecord &vs = calm ? by_matrix : Chance(40) ? unknown : Chance(40) ? exports : by_matrix; g_vertices_known = calm || !Chance(40);
      const u32 dc = (!calm && Chance(12) ? 1u : 0u) | (Chance(8) ? 0u : 2u) | (Chance(3) ? 4u : 0u) | (rng() % 8) << 4; const int reference = Chance(2) ? 0 : int(rng() % 5);
      ViewportState &vp = g_viewport; vp = {}; vp.viewport = Chance(3) ? plume::RenderViewport{U(-20, 50), U(-20, 30), U(8, 120), U(8, 80)} : plume::RenderViewport{0, 0, kW, kH};
      vp.scissor = Chance(3) ? plume::RenderRect(int(rng() % 40), int(rng() % 20), 40 + int(rng() % 70), 20 + int(rng() % 50)) : plume::RenderRect(0, 0, kW, kH);
      vp.screen_space = Chance(4); if (vp.screen_space) { vp.guest_size[0] = U(60, 1300); vp.guest_size[1] = U(40, 720); for (int k = 0; k < 2; ++k) vp.screen_scale[k] = U(0.5f, 2), vp.screen_offset[k] = U(-1, 1); }
      // the matrix: rows c4..c7, a view with its perspective, or window coordinates as they are
      float m[4][4] = {{U(0.4f, 2), U(-.3f, .3f), 0, U(-.5f, .5f)}, {U(-.3f, .3f), U(0.4f, 2), 0, U(-.5f, .5f)}, {0, 0, 1, 0}, {0, 0, Chance(3) ? U(0.2f, 1.5f) : 0.0f, 1}};
      if (vp.screen_space) for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) m[r][c] = r == c;
      for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) PutBe(constants.bytes + (4 + r) * 16 + 4 * c, m[r][c]);
      // the vertices: its own, the same ones as before in a buffer, or new ones in a buffer (which the game may still write)
      u8 own[12 * 16]; const bool mine = Chance(calm ? 1 : 3); Buffer &b = buffers[rng() % 6]; const bool fresh = mine || Chance(4);
      if (fresh) {
        u8 *to = mine ? own : b.at; const float cx = U(-1, 1), cy = U(-1, 1), size = Chance(4) ? U(0.5f, 4) : U(0.02f, 0.4f), back = Chance(calm ? 60 : 8) ? U(-3, 0) : U(0, 0.8f);
        for (int i = !mine && Chance(2); i < 12; ++i) {  // (its first vertex as it was, too)
          float v[4] = {cx + U(-size, size), cy + U(-size, size), back + U(0, 0.2f), 1};
          if (vp.screen_space) v[0] = (v[0] + 1) / 2 * vp.guest_size[0], v[1] = (v[1] + 1) / 2 * vp.guest_size[1], v[2] = U(0, 1);
          for (int k = 0; k < 4; ++k) PutBe(to + 16 * i + 4 * k, v[k]);
        }
      }
      g_vertices = mine ? own : b.at; g_vertices_own = mine; call.up_vertices = mine ? own : nullptr;
      const Targets targets; const GuestDevice device; const VertexDeclarationRecord declaration;
      const uint64_t known = g_uip.boxes[kUiBoxKnown], filled = g_filled;
      if (g_uip.active) UiDepthBeforeDrawLocked(dc, vp.viewport, vp.scissor, {device, call, vs, &declaration, nullptr, targets, constants});
      Bind();
      const bool boxed = g_uip.boxes[kUiBoxKnown] != known; small += boxed && g_filled - filled < kW * kH / 4;
      // The game writes the buffer again before the GPU is kicked: only where these vertices were not there in an earlier frame (the rule's ground).
      std::array<uint32_t, 48> now; std::memcpy(now.data(), g_vertices, sizeof(now));
      if (!mine) {
        const bool before = std::find(b.seen.begin(), b.seen.end(), now) != b.seen.end();
        if (!before && Chance(2)) { for (int i = 0; i < 12; ++i) PutBe(b.at + 16 * i, U(-2, 2)); ++changed; std::memcpy(now.data(), b.at, sizeof(now)); }
        written.push_back(&b);
      }
      if (vs.position && !vs.export_only && !call.tessellation) {
        std::vector<std::array<double, 4>> v;
        for (u32 i = 0; i < call.count; ++i) {
          float in[4]; for (int k = 0; k < 4; ++k) in[k] = std::bit_cast<float>(cover::Be32((mine ? own : b.at) + 16 * i + 4 * k));
          std::array<double, 4> o{}; for (int r = 0; r < 4; ++r) for (int k = 0; k < 4; ++k) o[r] += double(m[r][k]) * in[k];
          const double step = 1.0 / 256, sx = vp.screen_space ? vp.guest_size[0] / vp.viewport.width / vp.screen_scale[0] : 2 / vp.viewport.width, sy = vp.screen_space ? vp.guest_size[1] / vp.viewport.height / vp.screen_scale[1] : 2 / vp.viewport.height;
          o[0] += U(-1, 1) * step * sx * o[3]; o[1] += U(-1, 1) * step * sy * o[3]; v.push_back(o);
        }
        Raster(v, call.primitive, [&](int x, int y, float z) {
          const bool a = Draw(g_ui, dc, reference, x, y, z), c = Draw(g_plain, dc, reference, x, y, z); ++g_pixels; g_tested += DrawUsesDepth(dc);
          if (a != c) lost = true;
          CHECK(a == c, "frame %d, draw %d: pixel %d, %d %s", f, n, x, y, a ? "drawn" : "left out");
        });
      } else if (DrawUsesDepth(dc)) Same("a draw nobody knows");
    }
    CHECK(g_uip.boxes[kUiBoxKnown] - parts_before <= kUiBoxPartsMost, "too many parts");
    if (g_uip.active && !lost) { ++partial_frames; const plume::RenderRect c = g_uip.covered; for (int y = c.top; y < c.bottom; ++y) for (int x = c.left; x < c.right; ++x) CHECK(g_ui.px[y * kW + x].depth == g_plain.px[y * kW + x].depth, "a filled pixel is another"); }
    if (!g_uip.active && !lost) Same("all of it filled");
    const uint64_t again = g_uip.read_again, differ = g_uip.read_differ, held = g_ui_depth_reads.size(); uint64_t other = 0;
    for (const UiDepthRead &r : g_ui_depth_reads) other += std::memcmp(r.at, r.was, r.bytes) != 0;
    UiDepthSwapLocked();
    CHECK(!g_uip.active && !g_uip.stencil_due && g_ui_depth_reads.empty(), "still under way behind the Swap");
    CHECK(g_uip.read_again - again == held && g_uip.read_differ - differ == other, "the look at the Swap missed something");
    for (Buffer *b : written) { std::array<uint32_t, 48> now; std::memcpy(now.data(), b->at, sizeof(now)); if (std::find(b->seen.begin(), b->seen.end(), now) == b->seen.end()) { b->seen.push_back(now); if (b->seen.size() > 8) b->seen.erase(b->seen.begin()); } }
  }
  {  // the same vertices of a buffer twice in the frame they came in: not known either time; from the next frame on they are
    banjo::renut_gpu::g_ab_off_plain = 0; Begin(&g_scene); g_viewport = {}; g_viewport.viewport = {0, 0, kW, kH}; g_viewport.scissor = {0, 0, kW, kH};
    for (int i = 0; i < 4; ++i) for (int k = 0; k < 4; ++k) { PutBe(buffers[0].at + 16 * i + 4 * k, k == 3 ? 1.0f : 0.123f * (i + 1) * (k + 1)); PutBe(constants.bytes + (4 + i) * 16 + 4 * k, i == k); }
    g_vertices = buffers[0].at; g_vertices_own = false; g_vertices_known = true; const DrawCall call; const Targets targets; const GuestDevice device; const VertexDeclarationRecord declaration;
    const UiDepthDraw draw{device, call, by_matrix, &declaration, nullptr, targets, constants}; DrawnBox box;
    CHECK(UiDepthBoxLocked(0x62, draw, box) == kUiBoxNew && UiDepthBoxLocked(0x62, draw, box) == kUiBoxNew, "known in the frame they came in");
    ++g_frame; CHECK(UiDepthBoxLocked(0x62, draw, box) == kUiBoxKnown, "not known a frame later"); UiDepthSwapLocked();
  }
  const uint64_t *w = g_uip.boxes;
  std::printf("%llu frames, %llu ended with parts of the target filled; %llu draws in boxes (%llu of them filled less than a quarter); all filled for: stencil %llu, parts %llu, shape %llu, shader %llu, vertices %llu, eye %llu, new %llu\n",
              (unsigned long long)frames, (unsigned long long)partial_frames, (unsigned long long)w[0], (unsigned long long)small, (unsigned long long)w[1], (unsigned long long)w[2], (unsigned long long)w[3], (unsigned long long)w[4], (unsigned long long)w[5], (unsigned long long)w[6], (unsigned long long)w[7]);
  std::printf("%llu pixels drawn, %llu of them tested; %llu buffers written again after their draw; %llu vertices read again, %llu differ; %d wrong\n", (unsigned long long)g_pixels, (unsigned long long)g_tested, (unsigned long long)changed, (unsigned long long)g_uip.read_again, (unsigned long long)g_uip.read_differ, failures);
  for (int i = 0; i < kUiBoxWhyCount; ++i) CHECK(w[i] > 60, "reason %d seldom", i);
  CHECK(partial_frames > frames / 20 && small > 1500 && g_uip.lost == 0 && g_uip.read_differ > 0, "too little looked at");
  return failures != 0;
}
'''

MUTANTS = [
    ('rule', 'std::floor(lo[k] - std::fabs(lo[k]) * 1e-5) - 2.0', 'std::floor(lo[k]) + 2.0'),
    ('rule', 'std::ceil(hi[k] + std::fabs(hi[k]) * 1e-5) + 2.0', 'std::ceil(hi[k]) - 2.0'),
    ('rule', '  if (!(w0 > 0.0))\n    return false;\n', ''),
    ('rule', '-0.5 * view.height : 0.5 * view.width', '0.5 * view.height : 0.5 * view.width'),
    ('rule', 'hi[k] = std::max({hi[k], at + unit * q0, at + unit * q1});', 'hi[k] = std::max({hi[k], at + unit * q0 * 0.9});'),
    ('rule', 'double(k ? view.y : view.x) + double(view.offset[k])', 'double(k ? view.y : 0) + double(view.offset[k])'),
    ('draw', 'g_uip.stencil_due = corners;', 'g_uip.stencil_due = false;'),
    ('draw', 'UiDepthPassLocked(sc, false, strips, n, whole && u.stencil_due)', 'UiDepthPassLocked(sc, false, strips, n, false)'),
    ('draw', '    if (g_uip.stencil_due && !(flags & 0x20u)) {', '    if (false) {'),
    ('draw', '  if (depth_control & 1u)\n    return kUiBoxStencil;\n', ''),
    ('draw', '    if (!found) {\n      *slot = {inputs, frame, frame};\n      return kUiBoxNew;\n    }', '    if (!found) {\n      *slot = {inputs, frame, frame};\n      return kUiBoxKnown;\n    }'),
    ('draw', '    if (found->first == frame)\n      return kUiBoxNew;\n', ''),
    ('draw', '    }\n    UiDepthCompleteLocked();\n    return;\n  }\n  ++u.parts;', '    }\n    return;\n  }\n  ++u.parts;'),
    ('draw', '  if (g_uip.parts >= kUiBoxPartsMost)\n    return kUiBoxParts;\n', ''),
    ('draw', '    inputs = (inputs ^ v[i].inputs) * 0x9E3779B97F4A7C15ull;\n  }\n  const ViewportState', '    inputs = v[0].inputs;\n  }\n  const ViewportState'),
    ('draw', '  g_uip.active = g_uip.stencil_due = false;\n  if (g_ui_depth_reads.empty())', '  if (g_ui_depth_reads.empty())'),
    ('draw', '      strips[n++] = plume::RenderRect(c.right, c.top, b.right, c.bottom);\n', '      ;\n'),
    ('draw', '    if (DrawUsesDepth(depth_control))\n      UiDepthByCornersLocked', '    if (depth_control & 4u)\n      UiDepthByCornersLocked'),
    ('draw', '  if (g_uip.active && surface == g_uip.ui && layout != plume::RenderTextureLayout::DEPTH_WRITE) [[unlikely]]\n', '  if (false)\n'),
]


def run(draw, rule):
    begin = h.between(draw, '      const bool corners = UiDepthCornersOn(), partial', '        static const bool uid_diag = REXCVAR_GET(ssasr_diag_ui_depth_rect);')
    clear = h.function(draw, '[[gnu::cold, gnu::noinline]] static void ClearWatchedLocked(')
    clear = clear[clear.index('  if (g_uip.active && targets.depth == g_uip.ui && (flags & 0x10u) && whole) {'):clear.rindex('}')]
    parts = [WORLD, h.between(draw, 'enum UiBoxWhy {', 'bool SsasrUiDepthPartialOn() {'),
             h.between(draw, 'void UiDepthEnsureLocked(plume::RenderRect want) {', '// surfaces.cpp: a surface retired.').replace('struct FloatConstants;\n', ''),
             h.between(draw, 'struct UiDepthRead {', '// Port 1978: the alpha of a pass that asks'),
             MAIN.replace('@BEGIN@', begin).replace('@CLEAR@', clear)]
    header = h.read('draw_cover_rule.h')
    words = open(h.os.path.join(h.ROOT, 'tools', 'tests', 'xenos_words.h'), encoding='utf-8').read()
    source = '\n'.join(parts).replace('"renut_engine/gpu/render/', '"')
    return h.program(source, {'draw_cover_rule.h': header, 'drawn_box_rule.h': rule.replace('"renut_engine/gpu/render/', '"'),
                              'depth_restore_rule.h': h.read('depth_restore_rule.h'), 'xenos_words.h': words})


def text_checks(draw, surfaces):
    """Where the renderer calls it: before the targets are bound on both draw paths, at the Swap behind the redirect's end, before an image is left."""
    bad = []

    def order(name, text, *parts):
        at = -1
        for part in parts:
            at = text.find(part, at + 1)
            if at < 0:
                bad.append('%s: "%s" is missing or too early' % (name, part[:70]))
                return
    order('LatchResolutionScaleLocked', h.function(surfaces, 'void LatchResolutionScaleLocked('), 'NoteUiRedirects();', 'UiDepthPartialAtSwapLocked();')
    order('HandOverResolveLocked', h.function(draw, 'bool HandOverResolveLocked('), 'if (g_uip.active && s == g_uip.ui)', 'UiDepthCompleteLocked();', 'LeaveInTargetLocked(')
    if draw.count('UiDepthBeforeDrawLocked(') != 3:
        bad.append('UiDepthBeforeDrawLocked: %d places, not its own and the two draw paths' % draw.count('UiDepthBeforeDrawLocked('))
    if 'kPwTargetWatch, watch' not in draw or 'REXCVAR_GET(banjo_gpu4_ui_depth_corners) || REXCVAR_GET(ssasr_diag_ui_depth_rect)' not in draw:
        bad.append('kPwTargetWatch does not know the key')
    # The 10 s line comes with every answer: the first console run had refusals alone, and nothing said so.
    order('UiDepthReport', h.function(draw, 'void UiDepthReport('), 'if (std::any_of(std::begin(u.boxes), std::end(u.boxes)', "UI depth at the draws' corners")
    return bad


def main():
    draw, rule, surfaces = h.read('draw.cpp'), h.read('drawn_box_rule.h'), h.read('surfaces.cpp')
    bad = text_checks(draw, surfaces)
    status, out = run(draw, rule)
    print('\n'.join(bad + [out.strip()]))
    if status or bad:
        sys.exit('ui_depth_corners_test: failed')
    if '--mutants' in sys.argv:
        unseen = 0
        first = int(sys.argv[sys.argv.index('--from') + 1]) if '--from' in sys.argv else 0
        last = int(sys.argv[sys.argv.index('--to') + 1]) if '--to' in sys.argv else len(MUTANTS)
        for i, (where, a, b) in list(enumerate(MUTANTS))[first:last]:
            s = {'draw': draw, 'rule': rule}
            if s[where].count(a) != 1:
                sys.exit('mutant %d: %d places' % (i, s[where].count(a)))
            s[where] = s[where].replace(a, b)
            status, out = run(s['draw'], s['rule'])
            print('mutant %d: %s' % (i, 'does not compile: ' + out[:300] if status == 2 else 'seen' if status else 'NOT SEEN'), flush=True)
            unseen += status in (0, 2)
        if unseen:
            sys.exit('%d mutants not seen' % unseen)
    print('ui_depth_corners_test: ok')


if __name__ == '__main__':
    main()
