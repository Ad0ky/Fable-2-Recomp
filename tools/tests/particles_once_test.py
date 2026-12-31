#!/usr/bin/env python3
"""banjo_gpu2_particles_once (A/B 4330): the particles drawn once over all tiles give the picture the per-tile draws gave.

The program's own code: gpu/d3d/particles_once.h, the part of d3d/hooks/draw.cpp that asks the device and decides, SetPredication's body
(d3d_native_setters.h) and the viewport and scissor of a draw (render/draw.cpp PredicatedTile, ComputeViewportSlow, ScaleRect). Around it a
model of the loop at the end of the game's sub_821F9DC8 (c194, SetPredication, two draws a tile) and of what a pixel gets: the draws that
reach it, in order, and for a shader that reads its place, that place + c194 as floats, in its own pixel and in the three beside it (2x2).

1. The game's own case (two tiles, 1280 x 384 and 1280 x 336, at 540, 720 and other lines): the second copies are left out.
2. Any tiles, scales, viewports, shaders, recorded runs, the A/B switched between two draws: whatever is left out, every pixel gets the same.
   Every reason to draw per tile comes up.
3. The device is left as the per-tile way leaves it; the _verify key looks at every copy left out, and notices a word the game changed.
4. The same broken on purpose is noticed.
5. The listed pixel shaders' text (RENUT_GLSL_DIR or out/deko3d_shaders/glsl_opt; skipped without): neither gl_FragCoord nor c194, or both in
   the one form.

    python tools/tests/particles_once_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'

CPP = r'''
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <random>
#include <string>
#include <vector>
#include "renut_engine/gpu/d3d/d3d.h"
#define PLUME_DEKO3D 1
#include "renut_engine/gpu/render/render_scale.h"
#include "renut_engine/gpu/render/only_tile_rule.h"
#include "renut_engine/gpu/render/tile_rules.h"
#include "particles_once.h"
int g_fail = 0;
bool g_quiet = false;
void Check(bool ok, const char *what) { if (!ok && g_fail++ < 5 && !g_quiet) std::printf("WRONG %s\n", what); }

namespace fmt { template <class... A> std::string format(const char *f, A...) { return f; } }
#define RGPU_INFO(...) ((void)0)
#define RGPU_WARN(...) ((void)0)
#define REXCVAR_GET(name) (g_key_##name)
#define REXCVAR_DEFINE_BOOL(name, ...) static_assert(true); struct Unused_##name { static Unused_##name lifecycle(int); }; static_assert(true)
int g_key_katamari_diag_tiles = 0;
bool g_key_banjo_renut_tile_screen_viewports = true, g_key_renut_tile_window_coords = true;
bool g_key_banjo_gpu2_particles_once = true, g_key_banjo_gpu2_particles_once_verify = true;
namespace banjo::renut_gpu { int g_ab_off_plain = 0; bool ActiveNow() { return true; } bool HalfPixelOffsetOn() { return true; } bool ReverseDepthRemapOn() { return false; } }
bool IsDeko3DSw() { return true; }
namespace plume {
struct RenderViewport { float x = 0, y = 0, width = 0, height = 0, minDepth = 0, maxDepth = 1; RenderViewport() = default;
  RenderViewport(float a, float b, float c, float d, float e, float f) : x(a), y(b), width(c), height(d), minDepth(e), maxDepth(f) {} };
struct RenderRect { int32_t left = 0, top = 0, right = 0, bottom = 0; RenderRect() = default; RenderRect(int32_t a, int32_t b, int32_t c, int32_t d) : left(a), top(b), right(c), bottom(d) {} };
}

// The guest's memory: the device, the tiling block, a surface's header, shaders.
constexpr uint32_t kDevice = 0x1000, kSurface = 0x9000, kShaders = 0xA000;
alignas(64) uint8_t g_guest[0x10000];
alignas(64) uint8_t g_tiling[0x200];
using u8 = uint8_t; using u32 = uint32_t; using u64 = uint64_t; using i32 = int32_t;
using be_u32 = rex::be_u32; 
u32 Load(const u8 *p) { u32 v; std::memcpy(&v, p, 4); return __builtin_bswap32(v); }
void Store(u8 *p, u32 v) { v = __builtin_bswap32(v); std::memcpy(p, &v, 4); }
void StoreF(u8 *p, float v) { Store(p, std::bit_cast<u32>(v)); }
u32 LoadU32(u32 va) {
  if (va == 0x82E19AC8) return kDevice;
  if (va >= 0x82E0BC90 && va < 0x82E0BC90 + sizeof(g_tiling)) return Load(g_tiling + (va - 0x82E0BC90));
  Check(false, "an address the game does not have");
  return 0;
}
template <class T> T *GuestPtr(u32 va) { return va ? reinterpret_cast<T *>(g_guest + va) : nullptr; }
bool g_recording = false;

namespace renut::gpu {
namespace native {
namespace off {
@OFFSETS@
}
struct Device {
  u32 va = 0; u8 *bytes = nullptr;
  explicit operator bool() const { return bytes; }
  u32 W(u32 o) const { return Load(bytes + o); }
  u8 B(u32 o) const { return bytes[o]; }
  void SetW(u32 o, u32 v) const { Store(bytes + o, v); }
  void SetB(u32 o, u8 v) const { bytes[o] = v; }
  template <size_t n> void SetWords(u32 o, const u32 (&v)[n]) const { for (size_t i = 0; i < n; ++i) SetW(o + u32(i) * 4, v[i]); }
};
Device DeviceAt(u32 va) { return {va, g_guest + va}; }
void TilePredicatedFlag(Device d) { d.SetB(off::Flags, d.B(off::Flags) | 1); }
@PREDICATION@
void SetPredication(Device d, u32 mask) { PredicationBody(d, mask); }
}
bool IsRecordingCommandBuffer(u32) { return g_recording; }
enum class RecordKind : u32 { PixelShader };
struct ShaderRecord { u64 hash; };
struct ShaderCacheEntry { u64 hash; };
ShaderRecord g_record;
ShaderCacheEntry g_entry;
bool g_in_place = false;
ShaderRecord *ShaderRecordAt(u32, RecordKind) { return g_in_place ? nullptr : &g_record; }
bool InPlaceShaderEntry(u32, RecordKind, const ShaderCacheEntry **e) { *e = &g_entry; return true; }
RenderScale ResolutionScale() { return RenderScale{4}; }

struct ClearRect { i32 x1, y1, x2, y2; };
std::vector<ClearRect> g_tiles;
u32 g_replay_predication = ~0u;
struct GuestDevice { const u8 *bytes; const d3d::Device &dev() const { return *reinterpret_cast<const d3d::Device *>(bytes); } u32 U32(u32 o) const { return Load(bytes + o); } };
struct Targets { u32 width = 0, height = 0, guest_width = 0, guest_height = 0; RenderScale scale; };
@STATE@
@SCALERECT@
@TILE@
@SLOW@
}  // namespace renut::gpu
using namespace renut::gpu;
@HOOK@

// What the game's draws come to: a draw's part, viewport state and constant.
struct Drawn { int part; ViewportState v; float row; };
std::vector<Drawn> g_drawn;
struct Recorded { int part; std::vector<u8> device; };
std::vector<Recorded> g_run;
u32 g_guest_w, g_guest_h, g_target_w, g_target_h;
void HostDraw(int part, const u8 *device) {
  Targets t; t.guest_width = g_guest_w, t.guest_height = g_guest_h, t.width = g_target_w, t.height = g_target_h, t.scale = RenderScale{4};
  float row; const u32 w = Load(device + 9124); row = std::bit_cast<float>(w);
  g_drawn.push_back({part, ComputeViewportSlow(GuestDevice{device}, t), row});
}
void DrawVertices(int part) {  // the hook of sub_821FB880
  if (g_recording) g_run.push_back({part, {g_guest + kDevice, g_guest + kDevice + d3d::kDeviceSnapshotSize}});
  else HostDraw(part, g_guest + kDevice);
}
int g_flip_at = -1, g_calls = 0, g_touch_at = -1;  // the A/B switched, or a word changed, before the n-th question
bool Hook(u32 part) {
  if (g_calls == g_flip_at) banjo::renut_gpu::g_ab_off_plain ^= 4330;
  if (g_calls == g_touch_at) Store(g_guest + kDevice + d3d::kDeviceOffsetTextures + 8, 0x1234567);
  ++g_calls;
  return renut::gpu::ParticlesOnce(part);
}
u32 GameTilesNow() {  // sub_821F99C0, branch by branch
  const u32 r10 = Load(g_tiling + 184), r11 = Load(g_tiling + 236);
  if (r10 == 3 || r10 == 4) { if (r11 == 1) return r10 != 0 ? 2 : 4; return r11 == 2 ? 4 : 1; }
  if (r10 == 2) { if (r11 == 1) return 2; return r11 == 2 ? 4 : 1; }
  return r11 == 1 || r11 == 2 ? 2 : 1;
}
void GameLoop(bool first, bool second, bool hooks) {  // the end of sub_821F9DC8
  u8 *const d = g_guest + kDevice;
  const native::Device device = native::DeviceAt(kDevice);
  for (u32 i = 0; int(i) < int(GameTilesNow()); ++i) {
    StoreF(d + 9120, 0), StoreF(d + 9124, float(i32(Load(g_tiling + 40 + 16 * i)))), StoreF(d + 9128, 0), StoreF(d + 9132, 0);
    native::SetPredication(device, 3u << (2 * i));
    if (first && !(hooks && Hook(0))) DrawVertices(0);
    if (second && !(hooks && Hook(1))) DrawVertices(1);
  }
  native::SetPredication(device, 0);
}
void Play() {  // a recorded run replayed once per tile
  if (!g_recording) return;
  for (size_t i = 0; i < std::max<size_t>(g_tiles.size(), 1); ++i) {
    g_replay_predication = 3u << (2 * i);
    for (const Recorded &r : g_run)
      if (Load(r.device.data() + d3d::kDeviceOffsetPredication) & g_replay_predication) HostDraw(r.part, r.device.data());
  }
  g_replay_predication = ~0u;
}
struct Pixel { std::vector<std::pair<int, std::vector<float>>> got; bool operator==(const Pixel &) const = default; };
Pixel At(const std::vector<Drawn> &draws, int x, int y, int reads) {
  Pixel p;
  const float scale = RenderScale{4}.Factor();
  for (const Drawn &d : draws) {
    if (x < d.v.scissor.left || x >= d.v.scissor.right || y < d.v.scissor.top || y >= d.v.scissor.bottom) continue;
    std::vector<float> values;
    if (reads)
      for (int q = 0; q < 4; ++q) {  // the pixel's 2x2
        const float fx = float((x & ~1) + (q & 1)) + 0.5f, fy = float((y & ~1) + (q >> 1)) + 0.5f;
        const float px = ((fx / scale) - 0.5f) - d.v.pixel_origin[0], py = ((fy / scale) - 0.5f) - d.v.pixel_origin[1];
        if (reads == 2) values.push_back(px), values.push_back(py);  // (a shader that uses its place in the tile itself)
        values.push_back(std::fabs(px) + 0.0f), values.push_back(std::fabs(py) + d.row);
      }
    const float view[6] = {d.v.viewport.x, d.v.viewport.y, d.v.viewport.width, d.v.viewport.height, d.v.viewport.minDepth, d.v.viewport.maxDepth};
    values.insert(values.end(), view, view + 6);
    values.push_back(d.v.guest_size[0]), values.push_back(d.v.guest_size[1]);
    p.got.push_back({d.part, values});
  }
  return p;
}

struct Case {
  std::vector<ClearRect> tiles; u32 lines; u32 guest_w, guest_h; float view_w, view_h; u32 vte = 0x3F; u64 hash; int reads;
  u32 kind = 1, samples = 1; bool recording = false, first = true, second = true, rows_off = false; int flip = -1; bool in_place = false; u32 mode = 0; bool tiling = true, off_first = false;
};
void Set(const Case &c) {
  std::memset(g_guest, 0, sizeof(g_guest)), std::memset(g_tiling, 0, sizeof(g_tiling));
  u8 *const d = g_guest + kDevice;
  auto &dev = *reinterpret_cast<d3d::Device *>(d);
  const u32 num = c.lines, den = 720, g = [](u32 a, u32 b) { while (b) { const u32 t = a % b; a = b, b = t; } return a; }(num, den);
  RenderScale::SetRatio(4, num / g, den / g);
  Store(d + native::off::TileCount, u32(c.tiles.size()));
  g_target_w = c.guest_w, g_target_h = c.guest_h;
  for (size_t i = 0; i < c.tiles.size(); ++i) {
    const i32 r[4] = {c.tiles[i].x1, c.tiles[i].y1, c.tiles[i].x2, c.tiles[i].y2};
    if (i < 15) for (int k = 0; k < 4; ++k) Store(d + native::off::TileRects + u32(i) * 16 + k * 4, u32(r[k]));
    if (i < 9) Store(g_tiling + 40 + 16 * i, u32(c.tiles[i].y1 + (c.rows_off && i ? 8 : 0)));
    if (c.tiling) g_target_w = std::max(g_target_w, u32(r[2])), g_target_h = std::max(g_target_h, u32(r[3]));
  }
  g_tiles = c.tiling ? c.tiles : std::vector<ClearRect>{};
  d[native::off::Flags] = c.tiling ? 0x20 : 0;
  Store(g_tiling + 184, c.kind), Store(g_tiling + 236, c.samples);
  Store(d + native::off::RenderTargets, kSurface);
  Store(g_guest + kSurface + 36, (c.guest_w - 1) << 18 | (c.guest_h - 1) << 3);
  Check(d3d::SurfaceWidth(Load(g_guest + kSurface + 36)) == c.guest_w && d3d::SurfaceHeight(Load(g_guest + kSurface + 36)) == c.guest_h, "the model's surface header");
  g_guest_w = c.guest_w, g_guest_h = c.guest_h;
  dev.m_ControlPacket.VteControl = c.vte, dev.m_ControlPacket.ModeControl = c.mode;
  dev.m_ValuesPacket.VportXScale = c.view_w / 2, dev.m_ValuesPacket.VportXOffset = c.view_w / 2;
  dev.m_ValuesPacket.VportYScale = -c.view_h / 2, dev.m_ValuesPacket.VportYOffset = c.view_h / 2;
  dev.m_ValuesPacket.VportZScale = 1.0f, dev.m_ValuesPacket.VportZOffset = 0.0f;
  dev.m_WindowPacket.WindowScissorTL = 0u, dev.m_WindowPacket.WindowScissorBR = c.guest_h << 16 | c.guest_w;
  Store(d + d3d::kDeviceOffsetPixelShader, kShaders);
  g_record.hash = g_entry.hash = c.hash, g_in_place = c.in_place, g_recording = c.recording;
  g_calls = 0, g_flip_at = c.flip, banjo::renut_gpu::g_ab_off_plain = c.off_first ? 4330 : 0;
  g_drawn.clear(), g_run.clear();
  native::SetPredication(native::DeviceAt(kDevice), 0);
}
struct Result { size_t draws; bool same; };
Result Run(const Case &c) {
  Set(c), GameLoop(c.first, c.second, false), Play();
  const std::vector<Drawn> apart = g_drawn;
  const std::vector<u8> left(g_guest, g_guest + sizeof(g_guest));
  Set(c), GameLoop(c.first, c.second, true), Play();
  const std::vector<Drawn> once = g_drawn;
  banjo::renut_gpu::g_ab_off_plain = 0;
  Check(!std::memcmp(left.data(), g_guest, left.size()), "the device is left as the per-tile way leaves it");
  bool same = true;
  // Pixels on both sides of every edge there is, and some between.
  std::vector<int> xs{0, 1, 5}, ys{0, 1, 7};
  for (const std::vector<Drawn> *v : {&apart, &once})
    for (const Drawn &d : *v)
      for (int k = -3; k < 3; ++k) xs.push_back(d.v.scissor.left + k), xs.push_back(d.v.scissor.right + k), ys.push_back(d.v.scissor.top + k), ys.push_back(d.v.scissor.bottom + k);
  const int w = int(RenderScale{4}.Size(g_target_w)), h = int(RenderScale{4}.Size(g_target_h));
  for (int k = 1; k < 8; ++k) xs.push_back(w * k / 8), ys.push_back(h * k / 8);
  for (std::vector<int> *v : {&xs, &ys}) std::sort(v->begin(), v->end()), v->erase(std::unique(v->begin(), v->end()), v->end());
  for (int y : ys)
    for (int x : xs)
      if (x >= 0 && y >= 0 && x < w && y < h && !(At(apart, x, y, c.reads) == At(once, x, y, c.reads))) same = false;
  return {once.size(), same};
}

int main(int, char **) {
  std::mt19937 r(4330);
  const std::vector<ClearRect> game{{0, 0, 1280, 384}, {0, 384, 1280, 720}};
  struct S { u64 hash; int reads; };
  std::vector<S> shaders;
  static constexpr u64 kReads[] = {0x1F0C645547B69DA0, 0x259A13A4BD596E4D, 0x266DFE5A3729A920, 0x2D06D48B239EB5AC, 0x9C2332CDFFD1E258,
                                   0xB15CD74F00505880, 0xBB9AD95927F2F08D, 0xC9E0B166326A86C7, 0xFBCBA717256780B2};  // (from their text)
  for (const auto &s : particles_once::kPixelShaders) shaders.push_back({s.hash, std::count(std::begin(kReads), std::end(kReads), s.hash) != 0});
  for (size_t i = 1; i < std::size(particles_once::kPixelShaders); ++i)
    Check(particles_once::kPixelShaders[i - 1].hash < particles_once::kPixelShaders[i].hash, "the list goes up");
  // 1. The game's own case.
  int left_out = 0, cases = 0;
  for (const S &s : shaders)
    for (u32 lines : {540u, 720u, 480u, 600u, 660u, 450u})
      for (int parts = 1; parts < 4; ++parts) {
        const Case c{.tiles = game, .lines = lines, .guest_w = 1280, .guest_h = 384, .view_w = 1280, .view_h = 720, .hash = s.hash, .reads = s.reads,
                     .first = (parts & 1) != 0, .second = (parts & 2) != 0, .in_place = r() % 2 == 0};
        const Result got = Run(c);
        Check(got.same, "the game's case: the same picture");
        const bool fits = !s.reads || 384 * lines % 1440 == 0;
        Check(got.draws == size_t(parts == 3 ? 2 : 1) * (fits ? 1 : 2), "the game's case: the second copies are left out where the rows fit");
        ++cases, left_out += fits;
      }
  Check(left_out > cases / 2, "most of them fit");
  // 2. Any case.
  int taken = 0, apart = 0, flipped = 0;
  const int times = g_quiet ? 5000 : 12000;
  for (int n = 0; n < times; ++n) {
    Case c{.tiles = {}, .lines = 0, .guest_w = 1280, .guest_h = 384, .view_w = 1280, .view_h = 720, .hash = 0, .reads = 0};
    static constexpr u32 kLines[] = {540, 720, 1080, 900, 480, 504, 648, 576, 361};
    c.lines = kLines[r() % 9];
    const S &s = shaders[r() % shaders.size()];
    c.hash = s.hash, c.reads = s.reads;
    if (r() % 10 == 0) c.hash ^= 1 + r() % 1000, c.reads = 2;
    const int shape = r() % 7;
    if (shape < 2) c.tiles = game;
    else if (shape == 2) { const i32 y = 32 * i32(1 + r() % 21); c.tiles = {{0, 0, 1280, y}, {0, y, 1280, 720}}, c.guest_h = u32(std::max(y, 720 - y)); }
    else if (shape == 3) { const i32 y = i32(1 + r() % 718); c.tiles = {{0, 0, 1280, y}, {0, y, 1280, 720}}, c.guest_h = u32(std::max(y, 720 - y)); }
    else if (shape == 4) c.tiles = {{0, 0, 640, 384}, {640, 0, 1280, 384}, {0, 384, 640, 720}, {640, 384, 1280, 720}}, c.guest_w = 640, c.kind = 2, c.samples = 2;
    else if (shape == 5) c.tiles = {{0, 0, 1280, 192}, {0, 192, 1280, 384}, {0, 384, 1280, 576}, {0, 576, 1280, 720}}, c.guest_h = 192, c.kind = 3 + r() % 2, c.samples = 2;
    else { const i32 y = 32 * i32(1 + r() % 21), gap = i32(r() % 65) - 32; c.tiles = {{0, 0, 1280, y}, {0, std::max(0, y + gap), 1280, 720}}, c.guest_h = u32(std::max(y, 720 - y)); }
    if (r() % 6 == 0) c.kind = r() % 5, c.samples = r() % 3;
    if (r() % 6 == 0) c.view_w = float(16 + r() % 1280), c.view_h = float(16 + r() % 720);
    if (r() % 24 == 0) c.vte = r() % 64;
    c.recording = r() % 10 == 0, c.first = r() % 6 != 0, c.second = r() % 6 != 0, c.rows_off = r() % 16 == 0, c.in_place = r() % 3 == 0;
    if (r() % 5 == 0) c.flip = r() % 5, c.off_first = r() % 2;
    if (r() % 30 == 0) c.tiling = false;
    const Result got = Run(c);
    const size_t all = size_t(GameTilesNow()) * (c.first + c.second) * (c.recording ? std::max<size_t>(g_tiles.size(), 1) : 1);
    Check(got.same, "any case: the same picture");
    Check(got.draws <= all, "no draw more");
    (got.draws < all ? taken : apart)++, flipped += got.draws < all && c.flip >= 0;
  }
  Check(taken > times / 8 && apart > times / 8 && flipped > times / 100, "both ways come up");
  for (u32 i = 1; i < particles_once::kFirstPart; ++i) Check(g_particles_why[i].load() > u32(times) / 1000, "every reason comes up");
  // 3. The verify key.
  Check(g_particles_looked.load() == g_particles_left.load() && g_particles_left.load() > u32(times) / 8 && g_particles_differ.load() == 0, "the key looks at every copy left out");
  const u32 looked = g_particles_looked.load();
  const Case c{.tiles = game, .lines = 540, .guest_w = 1280, .guest_h = 384, .view_w = 1280, .view_h = 720, .hash = shaders[1].hash, .reads = 1};
  Set(c), g_touch_at = 2, GameLoop(true, true, true), g_touch_at = -1;
  Check(g_particles_differ.load() == 2 && g_particles_looked.load() == looked + 2, "the key notices a word the game changed");
  if (!g_quiet) std::printf("%d cases with copies left out, %d without; %u copies looked at\n", taken, apart, looked);
  std::puts(g_fail ? "FAILED" : "ALL OK");
  return g_fail != 0;
}
'''


def cut(text, start, end, more=''):
    assert text.count(start) == 1, (start, text.count(start))
    i = text.index(start)
    return text[i:text.index(end, i)] + more


def read(path):
    return open(path, encoding='utf-8').read().replace('\r\n', '\n')


PLACE = re.compile(r'abs\(vec4\(\(\(\(gl_FragCoord\.xy / vec2\([^\n;]*?\)\) - vec2\(0\.5\)\) - vec2\([^\n;]*?\) \* vec2\(dk_sel\(gl_FrontFacing, 1\.0, '
                   r'\(-1\.0\)\), 1\.0\), DK_IN_in_var_POINTCOORD\)\) \+ g_UboPixel\.v\[194u\]\.xyzw;')


def shader_form(text):
    """False: reads neither its place nor c194; True: both in the one form; None: anything else."""
    main = text
    fragcoord, row = main.count('gl_FragCoord'), len(re.findall(r'g_UboPixel\.v\[194u\]', main))
    if re.search(r'g_UboPixel\.v\[(?!\d+u\])', main) or 'DK_IN_in_var_POINTCOORD' not in main:
        return None
    if not fragcoord and not row:
        return False
    return True if fragcoord == 1 and row == 1 and PLACE.search(main) else None


def shaders(rule):
    folder = os.environ.get('RENUT_GLSL_DIR') or ROOT + '/out/deko3d_shaders/glsl_opt'
    listed = [(h, p == 'true') for h, p in re.findall(r'\{0x([0-9A-F]{16})ull, (true|false)\}', rule)]
    assert len(listed) == 19, len(listed)
    looked = wrong = 0
    for h, place in listed:
        path = f'{folder}/ps_{h}.glsl'
        if not os.path.exists(path):
            continue
        text = read(path)
        looked += 1
        if shader_form(text) is not place:
            wrong += 1
            print(f'WRONG ps_{h} is not as listed')
        elif place and (shader_form(text.replace('g_UboPixel.v[194u].xyzw', 'g_UboPixel.v[194u].yxzw')) is not None or
                        shader_form(text + '\nfloat x = gl_FragCoord.y;') is not None):
            wrong += 1
            print(f'WRONG ps_{h}: another use of the place is not noticed')
        elif not place and shader_form(text + '\nfloat x = gl_FragCoord.y;') is not None:
            wrong += 1
            print(f'WRONG ps_{h}: a use of the place is not noticed')
    for h in ('5DFD59A19552C1F0', '1F81473E0BED2AF5', 'EF1990A414F89807', 'BBBFC82A960F5D3B'):  # the particles' vertex shaders
        path = f'{folder}/vs_{h}.glsl'
        if os.path.exists(path):
            looked += 1
            if re.search(r'v\[84u\]\.[xy]', read(path)):
                wrong += 1
                print(f'WRONG vs_{h} reads the tile\'s corner')
    print(f'{looked} shader texts read' if looked else 'no shader texts here: the list is not checked (RENUT_GLSL_DIR)')
    return wrong == 0


def main():
    rule = read(GPU + 'd3d/particles_once.h')
    ok = shaders(rule)
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++')
    if not cxx:
        print('SKIP: no host C++ compiler')
        return 0 if ok else 1
    draw, hooks = read(GPU + 'render/draw.cpp'), read(GPU + 'd3d/hooks/draw.cpp')
    if 'dword_82E19AC8' not in hooks:  # fable2-nx (2026-12-31): Nuts & Bolts' own hook (its addresses and shaders); the rule alone is here
        print('SKIP: this port does not have the hook')
        return 0 if ok else 1
    native, setters = read(GPU + 'd3d/d3d_native.h'), read(GPU + 'd3d/d3d_native_setters.h')
    names = ('TilePredication', 'RunPredication', 'Flags', 'RenderTargets', 'DepthStencil', 'Predication', 'RunPredicationState', 'PredicationSet', 'TileCount',
             'TileRects')
    offsets = '\n'.join(re.search(rf'^constexpr u32 {n} = 0x[0-9A-F]+;', native, re.M).group(0) for n in names)
    tile = cut(draw, 'bool PredicatedTile(const GuestDevice &device, ClearRect &rect) {', '\nViewportState ComputeViewportSlow(')
    tile = tile.replace('PredicatedTileLog(device, u32(tile));', ';')
    hook = cut(hooks, 'namespace {\n// dword_82E19AC8: N&B\'s D3DDevice; dword_82E0BC90', 'std::string renut::gpu::ParticlesOnceReport()')
    pieces = {
        'OFFSETS': offsets,
        'PREDICATION': cut(setters, 'template <class D>\n[[gnu::always_inline]] inline void PredicationBody(D d, u32 mask) {', '\n}\n', '\n}\n'),
        'STATE': cut(draw, 'struct ViewportState {', '\n};\n', '\n};\n'),
        'SCALERECT': cut(draw, 'plume::RenderRect ScaleRect(const plume::RenderRect &rect, RenderScale scale) {', '\n}\n', '\n}\n'),
        'TILE': tile,
        'SLOW': cut(draw, 'ViewportState ComputeViewportSlow(const GuestDevice &device, const Targets &t) {', '\n}\n', '\n}\n'),
        'HOOK': hook,
    }

    def run(name, change_rule=(), change_hook=()):
        r, h = rule, hook
        for a, b in change_rule:
            assert r.count(a) == 1, (name, a, r.count(a))
            r = r.replace(a, b)
        for a, b in change_hook:
            assert h.count(a) == 1, (name, a, h.count(a))
            h = h.replace(a, b)
        text = CPP
        for k, v in {**pieces, 'HOOK': h}.items():
            text = text.replace(f'@{k}@', v)
        if name:
            text = text.replace('bool g_quiet = false;', 'bool g_quiet = true;')
        work = tempfile.mkdtemp(prefix='particles_once_')
        try:
            open(work + '/particles_once.h', 'w', encoding='utf-8').write(r)
            open(work + '/test.cpp', 'w', encoding='utf-8').write(text)
            exe = work + '/test.exe'
            made = subprocess.run([cxx, '-std=c++2b', '-O1', '-w', '-I' + work, '-I' + ROOT + '/app/src', '-I' + ROOT + '/sdk/include', work + '/test.cpp', '-o', exe,
                                   *(['-static'] if os.name == 'nt' else [])], capture_output=True, text=True)
            if made.returncode:
                return name, None, made.stderr[:3000]
            ran = subprocess.run([exe], capture_output=True, text=True, timeout=200)
            return name, ran.returncode, ran.stdout
        finally:
            shutil.rmtree(work, ignore_errors=True)

    _, code, out = run('')
    print(out, end='')
    if code != 0:
        print('FAILED' if code else 'WRONG does not compile')
        return 1
    faults = [
        ('the host rows are not looked at', [('row % (2 * uint64_t(a.denominator)) != 0', 'false')], ()),
        ('odd host rows are taken', [('row % (2 * uint64_t(a.denominator)) != 0', 'row % a.denominator != 0')], ()),
        ('scales above 1 are taken', [('a.numerator > a.denominator', 'false')], ()),
        ('the game\'s rows are not compared', [('r.y1 != a.game_rows[i]', 'false')], ()),
        ('tiles beside each other are taken', [('r.x1 != 0 || ', '')], ()),
        ('the tiles\' own viewport is taken', [('return kViewport;', ';')], ()),
        ('tiles with gaps are taken', [('return area == int64_t(width) * height;', 'return true;')], ()),
        ('a loop with another number of turns is taken', [('if (a.game_tiles != a.count)', 'if (false)')], ()),
        ('a shader not on the list is taken', [('    return kShader;', '    return kOnce;')], ()),
        ('a recorded run is taken', [('if (a.recording)', 'if (false)')], ()),
        ('the second part goes without the first', [('const bool may = part == 0 || !p.apart;', 'const bool may = true;')], ()),
        ('a part not taken is left out', [('return p.taken[part] ? Step::kLeave : Step::kDraw;', 'return Step::kLeave;')], ()),
        ('nothing is left out', [('return p.taken[part] ? Step::kLeave : Step::kDraw;', 'return Step::kDraw;')], ()),
        ('a shader that reads its place is listed as one that does not', [('{0x259A13A4BD596E4Dull, true}', '{0x259A13A4BD596E4Dull, false}')], ()),
        ('the predication is left at the first tile', (), [('native::SetPredication(d, all);', ';')]),
        ('the key compares nothing', (), [('if (std::memcmp(a + at, b + at, 4) != 0)', 'if (false)')]),
        ('the key compares the predication too', (), [('at == native::off::TilePredication || at == d3d::kDeviceOffsetPredication || ', '')]),
    ]
    with ThreadPoolExecutor(4) as pool:
        for name, code, out in pool.map(lambda f: run(*f), faults):
            if code != 1:
                ok = False
                print(f'WRONG not noticed: {name}' if code == 0 else f'WRONG {name}: {out[:600]}')
    print(f'{len(faults)} faults planted')
    print('ALL OK' if ok else 'FAILED')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
