#!/usr/bin/env python3
"""banjo_gpu2_water_patches (A/B 4332): the tessellated water drawn without the patches outside the view gives the same picture.

The program's own code: render/patch_cull.h, render/water_patches.inl and the lines of render/draw.cpp that call them (cut out). Around it a
model of vertex shader F09B139EE9188255: its control points by address with their offsets, swizzle and endian, its grid, its five fetched
numbers with what the fetch makes of them (2x - 1, a power of two, the factor), its floats' arithmetic, fused or not, and the clip position.

1. Any water: cameras, meshes, waves, textures' formats and words, first patches, strides. A patch left out has all its vertices past one side
   of the view, whatever its textures hold (all 32 ends of their ranges at every vertex looked at, and values in between); the patches drawn
   are the game's own bytes, in the game's order; the shader reads nothing past the copy; the rest of the draw stands.
2. A camera as the game's over 851 patches: most of them go, and what is kept beyond the visible ones is little.
3. A patch that just touches a side, each of the five, by its corner or only by its waves' highest or lowest: drawn. One clearly past: not.
4. Every reason to leave the draw alone comes up: another form, another fetch, a literal in a register's place, a float texture, one the GPU
   drew, memory written since, an export still on its way, screen space, a query; then nothing of the draw is changed.
5. The _verify key's second draw is the patches left out, all of them. Its counter (plume_deko3d_checked_ring.h and the lines of
   plume_deko3d_commands.cpp around it, against a GPU that is some draws behind): nothing left of them; the first answers come within a few
   draws; a wrong patch planted among them is counted, each time; no place is read before the GPU has written it.
6. The shader's text (RENUT_GLSL_DIR or out/deko3d_shaders/glsl_opt; skipped without) has the arithmetic patch_cull.h rests on.
7. The same broken on purpose is noticed.

    python tools/tests/water_patches_test.py [quick]        (needs a host C++ compiler; skipped without; quick: without 7, half a minute, not four)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RENDER = ROOT + '/app/src/renut_engine/gpu/render/'
PLUME = ROOT + '/app/thirdparty/plume/'

CPP = r'''
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <random>
#include <string>
#include <vector>
#define PLUME_DEKO3D 1
#include "plume_render_interface_types.h"
#include "patch_cull.h"
#include "plume_deko3d_checked_ring.h"
typedef uint8_t u8; typedef uint32_t u32; typedef int32_t i32;
int g_fail = 0;
bool g_quiet = false;
void Check(bool ok, const char *what) { if (!ok && g_fail++ < 6 && !g_quiet) std::printf("WRONG %s\n", what); }

namespace fmt { template <class... A> std::string format(const char *f, A...) { return f; } }
#define REXCVAR_GET(name) (g_key_##name)
bool g_key_banjo_gpu2_water_patches = true, g_key_banjo_gpu2_water_patches_verify = true;
namespace rex { template <class F> bool LatchedFlag(std::atomic<int8_t> &, F &&f) { return f(); } }
namespace banjo::renut_gpu { int g_ab_off_plain = 0; }

// ---- a GPU some draws behind: the reports and draws it was given, done later.
struct GpuWork { uint64_t report = 0, triangles = 0; };
std::vector<GpuWork> g_gpu_work;
size_t g_gpu_done = 0;
uint64_t g_gpu_count = 77, g_gpu_time = 1000;
bool g_gpu_drops = false;  // a list that is never submitted
constexpr uint64_t kReportsAddress = 0x700000000ull;
uint64_t g_reports[1024];
void GpuRun(size_t behind) {
  for (; g_gpu_done + behind < g_gpu_work.size(); ++g_gpu_done) {
    const GpuWork &w = g_gpu_work[g_gpu_done];
    g_gpu_count += w.triangles;
    if (w.report) {
      uint64_t *const to = &g_reports[(w.report - kReportsAddress) / 8];
      to[0] = g_gpu_count, to[1] = ++g_gpu_time;
    }
  }
}
#define DK_MEMBLOCK_ALIGNMENT 0x1000
enum { DkMemBlockFlags_CpuUncached = 1, DkMemBlockFlags_GpuUncached = 2 };
enum DkCounter { DkCounter_ClipperOutputPrimitives };
enum DkPrimitive { DkPrimitive_Triangles };
typedef void *DkMemBlock; typedef int DkCmdBuf; typedef uint64_t DkGpuAddr;
void *dkMemBlockGetCpuAddr(DkMemBlock b) { return b; }
DkGpuAddr dkMemBlockGetGpuAddr(DkMemBlock) { return kReportsAddress; }
void dkCmdBufReportCounter(DkCmdBuf, DkCounter, DkGpuAddr at) { if (!g_gpu_drops) g_gpu_work.push_back({at, 0}); }
void DrawnByTheGpu(uint32_t next, uint32_t indices, uint32_t instances, uint32_t first, int32_t base, uint32_t first_instance);
namespace plume {
struct Deko3DDevice { DkMemBlock makeBlock(uint32_t n, uint32_t flags, const char *) { Check(n <= sizeof(g_reports) && flags == 3, "the reports' memory"); return g_reports; } };
struct Deko3DCommandList {
  enum : uint32_t { kNextNone, kNextDiscarded };
  Deko3DDevice *device;
  DkCmdBuf cmd;
};
TAGS
PLUME
static void drawIndexedOther(Deko3DCommandList *cl, DkPrimitive prim, uint32_t next, uint32_t indexCount, uint32_t instanceCount, uint32_t startIndex, int32_t baseVertex, uint32_t startInstance) {
OTHER
  DrawnByTheGpu(next, indexCount, instanceCount, startIndex, baseVertex, startInstance);
}
}
bool IsDeko3DSw() { return true; }

// The guest's memory, its pages' last write, an export that has not reached it.
constexpr u32 kBytes = 1 << 20;
std::vector<u8> g_memory(kBytes), g_exported;
u32 g_export_at = 0;
uint64_t g_written[kBytes >> 12];
uint64_t g_flush_serial = 1, g_frame = 0;
bool g_unreadable = false;
template <class T> T *GuestPhysicalPtr(u32 at) { return at < kBytes ? &g_memory[at] : nullptr; }
bool PagesClean(const u8 *p, size_t n, uint64_t proven) {
  for (size_t page = (p - g_memory.data()) >> 12; page <= size_t(p - g_memory.data() + n - 1) >> 12; ++page)
    if (g_written[page] >= proven)
      return false;
  return true;
}
size_t GuestReadablePrefix(const u8 *, size_t n, bool) { return g_unreadable ? n - 1 : n; }
uint64_t TextureFrameLocked() { return g_frame; }

struct GuestDevice {
  u32 fetch[96][2] = {};
  u32 VertexFetchWord(u32 i, u32 w) const { return fetch[i][w]; }
};
struct DrawCall { bool tessellation = true; const u8 *up_vertices = nullptr, *up_indices = nullptr; };
struct ShaderLiteral { u32 reg; float value[4]; };
ShaderLiteral g_activeShaderLiterals[8];
struct ShaderCacheEntry { u32 literalOffset = 0, literalCount = 0; };
struct ShaderRecord { uint64_t hash = 0xF09B139EE9188255ull; const ShaderCacheEntry *entry = nullptr; };
struct FloatConstants { u8 bytes[256 * 16]; const u8 *Register(u32 r) const { return bytes + r * 16; } };
struct SharedConstants {
  u32 texture_indices[3][32] = {}, sampler_indices[32] = {}, tessellation[4] = {}, bound_fetch[32][4] = {}, vertex_fetch_slots[96] = {};
  uint64_t vertex_fetch_data = 0;
  u32 vertex_fetch_bytes = 0;
};
template <class T> void SetShared(SharedConstants &, T &field, const T &value) { std::memcpy(&field, &value, sizeof(T)); }
struct Geometry { bool indexed = true, whole = false; u32 index_count = 768, instance_count = 1, first_index = 0; };
struct HostTexture {
  plume::RenderFormat host_format = plume::RenderFormat::R8G8B8A8_UNORM;
  bool render_target = false, held_current = false;
  uint64_t resolves = 0;
  void *handed_from = nullptr;
  int8_t mua2_exp_offset = 0;
};
HostTexture g_texture[32];
bool g_bound[32];
u32 SlotTextureVa(const GuestDevice &, u32 r) { return g_bound[r] ? r + 1 : 0; }
HostTexture *FindHostTextureLocked(u32 va) { return &g_texture[va - 1]; }
struct { const u8 *src = nullptr; } g_cp_fetch;
constexpr u32 kMaxFetchCopyBytes = 32u << 20;
bool FetchFromExportWindow(const GuestDevice &d, const DrawCall &, u32 i, u32 &, uint64_t &) {
  return !g_exported.empty() && (d.VertexFetchWord(i, 0) & ~3u) == g_export_at;
}
struct UploadAllocation {
  struct { uint64_t offset = 0; } ref;
  void *cpu = nullptr;
  uint64_t gpu_address = 0, chunk_size = 0;
  explicit operator bool() const { return cpu != nullptr; }
};
std::vector<u8> g_ring(1 << 20);
constexpr uint64_t kRingAddress = 0x500000000ull;
bool g_ring_full = false;
u32 g_ring_at = 0, g_ring_size = 0;
struct Video {
  static Video UploadsLocked() { return {}; }
  UploadAllocation Allocate(u32 bytes, u32 align) {
    UploadAllocation a;
    if (g_ring_full)
      return a;
    g_ring_at = (g_ring_at + align - 1) / align * align;
    if (g_ring_at + bytes > g_ring.size())
      g_ring_at = 0;
    std::memset(&g_ring[g_ring_at], 0xEE, bytes);
    a.ref.offset = g_ring_at;
    a.cpu = &g_ring[g_ring_at];
    a.gpu_address = kRingAddress + g_ring_at;
    a.chunk_size = g_ring.size();
    g_ring_size = bytes;
    return a;
  }
};
struct { u32 count = 9; bool unusable = false; } g_fetch_record;
bool g_fetch_from_pool = true, g_dump_fetch = false;
namespace native { bool g_occlusion_query_open = false; }
namespace patch_cull = renut::gpu::patch_cull;

#include "water_patches.inl"

struct Water {
  GuestDevice device;
  DrawCall call;
  ShaderRecord vs;
  ShaderCacheEntry entry;
  FloatConstants vs_constants;
  SharedConstants sc;
  Geometry geometry;
  u32 tessellation[4] = {3, 16, 0, 0}, fetch_mask = 0, bound_entries = 7, export_count = 0, water_out = 0;
  struct { bool screen_space = false; } viewport;
  bool copied_whole = false;  // the draw went the way it always went
  UploadAllocation UploadVertexFetchData(const GuestDevice &, const DrawCall &, u32, SharedConstants &) { copied_whole = true; UploadAllocation a; a.cpu = this; return a; }
  void Hook() {
    const ShaderRecord *const vs = &this->vs;
    UploadAllocation fetch_alloc;
HOOK
  }
  uint32_t next = 0;
  SharedConstants gpu;  // the constants the GPU has
  void Issue();
};
struct Commands {
  plume::Deko3DDevice device;
  plume::Deko3DCommandList list{&device, 0};
  uint32_t next = 0;
  void drawIndexedInstanced(u32 indices, u32 instances, u32 first, i32 base, u32 first_instance) {
    plume::drawIndexedOther(&list, DkPrimitive_Triangles, next, indices, instances, first, base, first_instance);
  }
};
Water *g_at_hand = nullptr;
void PushSharedConstants(Commands *, const SharedConstants &sc) { g_at_hand->gpu = sc; }
u32 Pgr3DiagCount(u32 n) { return n; }
u32 Pgr3DrawTag() { return 0; }
void Water::Issue() {
  static Commands commands;
  Commands *const cmd = &commands;
  const bool pushed = true;
  cmd->next = next;
  g_at_hand = this;
  gpu = sc;
ISSUE
CHECK
}

std::mt19937_64 g_rng(4332);
double Rnd(double lo, double hi) { return std::uniform_real_distribution<double>(lo, hi)(g_rng); }
u32 Int(u32 n) { return u32(g_rng() % n); }
void PutFloat(u8 *p, float f, u32 endian) {
  u8 b[4];
  std::memcpy(b, &f, 4);
  if (endian == 2) std::swap(b[0], b[3]), std::swap(b[1], b[2]);
  if (endian == 1) std::swap(b[0], b[1]), std::swap(b[2], b[3]);
  if (endian == 3) std::swap(b[0], b[2]), std::swap(b[1], b[3]);
  std::memcpy(p, b, 4);
}
float GetFloat(const u8 *p, u32 endian) {
  float f;
  std::memcpy(&f, p, 4);
  u8 b[4];
  PutFloat(b, f, endian);
  std::memcpy(&f, b, 4);
  return f;
}
void SetRegister(FloatConstants &c, u32 r, float x, float y, float z, float w) {
  const float v[4] = {x, y, z, w};
  for (u32 i = 0; i < 4; ++i)
    PutFloat(c.bytes + r * 16 + i * 4, v[i], 2);
}

// ---- the shader
bool g_fused = false;
int g_divide = 0;
float MulAdd(float a, float b, float c) { return g_fused ? std::fma(a, b, c) : float(float(a * b) + c); }
float Dot(const float (&p)[4], const float (&c)[4]) {
  return g_fused ? MulAdd(p[3], c[3], MulAdd(p[2], c[2], MulAdd(p[1], c[1], p[0] * c[0]))) : float(float(float(p[0] * c[0]) + float(p[1] * c[1])) + float(p[2] * c[2])) + float(p[3] * c[3]);
}
struct Control { float p[3][4]; };
// The three inputs of a patch as the shader reads them ('from': its buffer; 'end': what it may read of it).
Control ReadControl(const Water &w, const u8 *from, const u8 *end, u32 slot_endian, uint64_t patch) {
  Control c;
  for (u32 i = 0; i < 3; ++i) {
    const u32(&f)[4] = w.sc.bound_fetch[i];
    const u32 type = f[3], endian = (type >> 24) & 1 ? (type >> 22) & 3 : slot_endian;
    const u8 *at = from + patch * f[2] * 4 + f[1] * 4;
    if (at + 16 > end) {
      Check(false, "the shader reads past the copy");
      return {};
    }
    for (u32 k = 0; k < 4; ++k) {
      const u32 s = (type >> (10 + 3 * k)) & 7;
      c.p[i][k] = s < 3 ? GetFloat(at + s * 4, endian) : s == 5 || s == 3 ? 1.0f : 0.0f;
    }
  }
  return c;
}
struct Rows { float x[4], y[4], w[4], level, a, b; };
Rows RowsOf(const Water &w) {
  const auto reg = [&](u32 r, float(&v)[4]) {
    for (u32 i = 0; i < 4; ++i)
      v[i] = GetFloat(w.vs_constants.Register(r) + i * 4, 2);
    if (w.vs.entry)
      for (u32 i = 0; i < w.vs.entry->literalCount; ++i)
        if (g_activeShaderLiterals[w.vs.entry->literalOffset + i].reg == r)
          std::memcpy(v, g_activeShaderLiterals[w.vs.entry->literalOffset + i].value, 16);
  };
  Rows r;
  float t[4];
  reg(0, r.x), reg(1, r.y), reg(3, r.w);
  reg(230, t);
  r.level = t[0];
  reg(253, t);
  r.a = t[2], r.b = t[0];
  return r;
}
// What a fetch gives: 'at' 0 and 1 the ends of what the texture can hold, or anything between.
float Fetch(const Water &w, u32 r, u32 dim, u32 c, double at) {
  using F = plume::RenderFormat;
  const F f = g_texture[r].host_format;
  const bool half = f == F::R16G16B16A16_FLOAT || g_texture[r].render_target;
  const double lo = half ? -9.0 : f == F::R8G8B8A8_SNORM || f == F::R16G16_SNORM || f == F::BC5_SNORM ? -1.0 : 0.0, hi = half ? 9.0 : 1.0;
  float v = float(lo + (hi - lo) * at);
  const u32 word = w.sc.texture_indices[dim][r], sampler = w.sc.sampler_indices[r];
  if (c < 3 && (sampler >> 13 >> c) & 1)
    v = v * 2.0f - 1.0f;
  v = v * std::exp2(float(int(word << 6) >> 26));
  if (const u32 n = (sampler >> 5) & 255; n) {  // (the factor)
    const float g = std::exp2(-float(((n >> 4) & 15) + 1));
    v = v * ((n >> c) & 1 ? 1.0f - g : g);
  }
  return v * std::ldexp(1.0f, g_texture[r].mua2_exp_offset);
}
// Which of the five sides all of the patch's vertices are past (a bit each); -1: one is no number.
int Sides(const Water &w, const Rows &r, const Control &c, u32 segments, bool dense) {
  int past = 31;
  const auto vertex = [&](u32 row, u32 at) {
    // (A GPU divides by a reciprocal: a unit in the last place off, to either side.)
    float over = 1.0f / float(segments);
    over = g_divide == 0 ? over : std::nextafter(over, g_divide == 1 ? 0.0f : 2.0f);
    const float weight[3] = {float(segments - row) * over, float(row - at) * over, float(at) * over};
    float p[4];
    for (u32 k = 0; k < 4; ++k)
      p[k] = g_fused ? MulAdd(c.p[2][k], weight[0], MulAdd(c.p[1][k], weight[1], c.p[0][k] * weight[2]))
                     : float(c.p[2][k] * weight[0]) + (float(c.p[1][k] * weight[1]) + float(c.p[0][k] * weight[2]));
    for (u32 end = 0; end < 34; ++end) {
      const auto at = [&](u32 bit) { return end < 32 ? double((end >> bit) & 1) : Rnd(0, 1); };
      const float h = Fetch(w, 0, 1, 0, at(0)), g = Fetch(w, 9, 0, 1, at(1)), fz = Fetch(w, 4, 0, 2, at(2)), fw = Fetch(w, 4, 0, 3, at(3)), t = Fetch(w, 5, 0, 2, at(4));
      const float a = h * r.a, b = g * r.b, f = fw * fz;
      const float q[4] = {p[0], MulAdd(MulAdd(b - a, f, a), 1.0f - t, p[1]) + r.level, p[2], p[3]};
      float x = Dot(q, r.x), y = Dot(q, r.y);
      const float ww = Dot(q, r.w);
      if (w.viewport.screen_space)
        x *= 0.001f, y *= 0.001f;
      if (!(std::isfinite(x) && std::isfinite(y) && std::isfinite(ww)))
        return false;
      const double X = x, Y = y, W = ww;
      past &= (W + X < 0) | (W - X < 0) << 1 | (W + Y < 0) << 2 | (W - Y < 0) << 3 | (W < 0) << 4;
    }
    return true;
  };
  for (u32 row = 0; row <= segments; ++row)
    for (u32 at = 0; at <= row; ++at)
      if (dense || ((row == 0 || row == segments) && (at == 0 || at == row)) || Int(8) == 0)
        if (!vertex(row, at))
          return -1;
  return past;
}

// ---- a draw
struct Mesh { u32 at = 0, patches = 0, stride = 0, first = 0, endian = 2, offset[3] = {}; bool in_type = false; };
void Bind(Water &w, const Mesh &m, u32 index = 95) {
  w.fetch_mask = 1u << (index - 64);
  w.device.fetch[index][0] = m.at | 3;
  w.device.fetch[index][1] = ((m.first + m.patches) * m.stride) | (m.in_type ? 0 : m.endian);
  for (u32 i = 0; i < 3; ++i) {
    const u32 type = 57u | (0u | 1u << 3 | 2u << 6 | 5u << 9) << 10 | (m.in_type ? 1u << 24 | m.endian << 22 : 0);
    const u32 f[4] = {index, m.offset[i] / 4, m.stride / 4, type};
    std::memcpy(w.sc.bound_fetch[i], f, 16);
  }
  w.geometry.instance_count = m.patches;
  w.tessellation[2] = m.first;
}
u8 *At(const Mesh &m, uint64_t patch, u32 i) { return &g_memory[m.at + (m.first + patch) * m.stride + m.offset[i]]; }
void Put(const Mesh &m, u32 patch, u32 i, double x, double y, double z) {
  PutFloat(At(m, patch, i), float(x), m.endian), PutFloat(At(m, patch, i) + 4, float(y), m.endian), PutFloat(At(m, patch, i) + 8, float(z), m.endian);
}
void Written(const Mesh &m) {
  for (u32 page = m.at >> 12; page <= (m.at + (m.first + m.patches) * m.stride) >> 12; ++page)
    g_written[page] = g_flush_serial;
}
u32 g_mesh_at = 0;
Mesh MakeMesh(u32 patches, double size, double height, u32 kind) {
  Mesh m;
  m.patches = patches;
  m.stride = kind & 1 ? 36 : 36 + 4 * (1 + Int(8));
  m.first = kind & 2 ? Int(40) : 0;
  m.in_type = kind & 4;
  const u32 bytes = (m.first + patches) * m.stride;
  g_mesh_at = (g_mesh_at + 4095) & ~4095u;
  if (g_mesh_at + bytes + 4096 > kBytes)
    g_mesh_at = 0;
  m.at = g_mesh_at + 4 * Int(64);
  g_mesh_at = m.at + bytes;
  const u32 spare = (m.stride - 36) / 4;
  u32 order[3] = {0, 1, 2}, gap = 0;
  std::shuffle(order, order + 3, g_rng);
  for (u32 i = 0; i < 3; ++i) {
    gap += i && spare ? Int(spare - gap + 1) : 0;
    m.offset[order[i]] = i * 12 + gap * 4;
  }
  for (u32 i = 0; i < bytes; ++i)
    g_memory[m.at + i] = u8(g_rng());
  const u32 side = u32(std::ceil(std::sqrt(patches / 2.0)));
  const double cell = size / side;
  for (u32 p = 0; p < patches; ++p) {
    const double x = (p / 2 % side) * cell - size / 2, z = (p / 2 / side) * cell - size / 2;
    for (u32 i = 0; i < 3; ++i) {
      const u32 corner = p & 1 ? 3 - i : i;  // two triangles of a square
      Put(m, p, i, x + (corner & 1) * cell, height + Rnd(-1, 1) * size * 1e-3, z + (corner >> 1) * cell);
    }
  }
  Written(m);
  return m;
}
void Camera(Water &w, double ex, double ey, double ez, double yaw, double pitch, double fov, double aspect) {
  const double cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
  const double right[3] = {cy, 0, -sy}, forward[3] = {sy * cp, sp, cy * cp}, up[3] = {-sy * sp, cp, -cy * sp};
  const double k = 1.0 / std::tan(fov / 2);
  const auto row = [&](u32 r, const double (&d)[3], double s) {
    SetRegister(w.vs_constants, r, float(d[0] * s), float(d[1] * s), float(d[2] * s), float(-(d[0] * ex + d[1] * ey + d[2] * ez) * s));
  };
  row(0, right, k / aspect), row(1, up, k), row(3, forward, 1);
}
void Textures(Water &w, bool plain) {
  using F = plume::RenderFormat;
  const F formats[] = {F::R8G8B8A8_UNORM, F::BC3_UNORM, F::BC1_UNORM, F::R8G8B8A8_SNORM, F::R16G16_SNORM, F::R8_UNORM, F::BC5_SNORM, F::R16_UNORM};
  for (const u32 r : {0u, 4u, 5u, 9u}) {
    g_texture[r] = {};
    g_bound[r] = true;
    g_texture[r].host_format = formats[plain ? 0 : Int(8)];
    const u32 dim = r ? 0 : 1;
    w.sc.texture_indices[0][r] = w.sc.texture_indices[1][r] = Int(1 << 20) | (Int(64) << 26);
    w.sc.texture_indices[dim][r] = Int(1 << 20) | (plain ? 0 : u32(int(Int(6)) - 3) & 63) << 20 | Int(64) << 26;
    w.sc.sampler_indices[r] = (plain ? 0 : Int(2) ? Int(8) << 13 : 0) | (plain ? 0 : Int(3) ? 0 : Int(256) << 5);
  }
}
void Waves(Water &w, float a, float b, float level) {
  SetRegister(w.vs_constants, 253, b, 3e9f, a, 7e9f);
  SetRegister(w.vs_constants, 230, level, 5e9f, 6e9f, 8e9f);
}

uint64_t g_looked = 0, g_out = 0, g_kept = 0, g_left_alone = 0, g_none = 0, g_patches = 0, g_needed = 0;
// One draw through the program's own lines, and the look at what became of it. Returns the patches left out.
u32 Draw(Water &w, const Mesh &m, bool dense = false, std::vector<uint8_t> *drawn = nullptr) {
  ++g_frame;
  ++g_flush_serial;
  std::memcpy(w.sc.tessellation, w.tessellation, 16);
  const SharedConstants was = w.sc;
  const Geometry geometry = w.geometry;
  const u32 first = w.tessellation[2], index = w.sc.bound_fetch[0][0];
  w.water_out = 0;
  w.copied_whole = false;
  g_fetch_record = {};
  g_fetch_from_pool = true;
  w.Hook();
  ++g_looked;
  const Rows rows = RowsOf(w);
  const u8 *guest = g_exported.empty() ? &g_memory[m.at] : g_exported.data();
  const u8 *guest_end = g_exported.empty() ? g_memory.data() + kBytes : g_exported.data() + g_exported.size();
  const u32 endian = w.device.fetch[index][1] & 3;
  const u32 patches = geometry.instance_count, segments = std::min(w.tessellation[1], dense ? 64u : 4u);
  if (drawn)
    drawn->assign(patches, 1);
  if (w.copied_whole) {
    ++g_left_alone;
    Check(w.geometry.instance_count == patches && w.water_out == 0 && w.tessellation[2] == first && std::memcmp(&w.sc, &was, sizeof(was)) == 0,
          "a draw left alone was changed");
    return 0;
  }
  Check(!w.export_count && !g_dump_fetch && !native::g_occlusion_query_open && w.call.tessellation, "a draw with an effect of its own was taken");
  const u32 count = w.geometry.instance_count;
  Check(count >= 1 && count < patches, "a draw of no patches, or of more than there are");
  Check(w.sc.tessellation[0] == 3 && w.sc.tessellation[1] == was.tessellation[1] && w.sc.tessellation[3] == was.tessellation[3] &&
            w.geometry.index_count == geometry.index_count && w.geometry.indexed, "the grid or its level is another");
  Check(g_fetch_record.unusable && g_fetch_record.count == 0 && !g_fetch_from_pool, "the frame's own copy is told of as one that stays");
  Check(w.sc.vertex_fetch_data == kRingAddress && w.sc.vertex_fetch_bytes == g_ring.size(), "the fetch window is not the ring's");
  const u32 slot = w.sc.vertex_fetch_slots[index];
  const u8 *copy = &g_ring[slot & ~3u], *copy_end = copy + g_ring_size;
  Check((slot & 0xFC) == 0, "the copy's place is no multiple of 256");
  const auto same = [](const Control &a, const Control &b) { return std::memcmp(&a, &b, sizeof(a)) == 0; };
  const u32 shown = w.sc.tessellation[2];
  // The patches drawn, one after the other, and then the verify's.
  std::vector<uint8_t> is_drawn(patches, 0);
  u32 at = 0;
  const auto take = [&](u32 from, u32 n, uint8_t mark, const char *what) {
    at = 0;
    for (u32 i = 0; i < n; ++i) {
      const Control c = ReadControl(w, copy, copy_end, slot & 3, from + i);
      while (at < patches && (is_drawn[at] || !same(c, ReadControl(w, guest, guest_end, endian, uint64_t(first) + at))))
        ++at;
      if (at == patches) {
        Check(false, what);
        return;
      }
      is_drawn[at++] = mark;
    }
  };
  take(shown, count, 1, "a patch drawn is none of the game's, or out of its order");
  std::vector<uint8_t> marks = is_drawn;
  if (g_key_banjo_gpu2_water_patches_verify) {
    Check(count + w.water_out == patches, "the check's second draw is not all the patches left out");
    take(count, w.water_out, 2, "a patch of the check's second draw is none that was left out");
  } else {
    Check(w.water_out == 0, "a second draw without the check");
  }
  u32 out = 0, needed = 0;
  for (u32 p = 0; p < patches; ++p) {
    if (marks[p] && !dense)
      continue;
    const int sides = Sides(w, rows, ReadControl(w, guest, guest_end, endian, uint64_t(first) + p), segments, dense);
    needed += sides <= 0;
    if (marks[p])
      continue;
    ++out;
    Check(sides != -1, "a patch with a vertex that is no number was left out");
    Check(sides == -1 || sides != 0, "a patch left out has a vertex that is not past the side");
  }
  if (drawn)
    *drawn = marks;
  g_out += out;
  g_kept += count;
  g_patches += patches;
  g_needed += needed;
  return out;
}

// What the shader makes of a draw's patches, from the constants and the copy the GPU has: a triangle for each that is not past a side.
void DrawnByTheGpu(uint32_t next, uint32_t indices, uint32_t instances, uint32_t first, int32_t base, uint32_t first_instance) {
  Water &w = *g_at_hand;
  Check(first == 0 && base == 0 && first_instance == 0 && indices == w.geometry.index_count, "the check's draw has other numbers than the draw");
  Water as = w;
  as.sc = w.gpu;
  const Rows rows = RowsOf(as);
  const u32 slot = as.sc.vertex_fetch_slots[as.sc.bound_fetch[0][0]];
  const u8 *copy = &g_ring[slot & ~3u];
  uint64_t triangles = 0;
  for (u32 i = 0; i < instances && next != plume::Deko3DCommandList::kNextDiscarded; ++i)
    triangles += Sides(as, rows, ReadControl(as, copy, copy + g_ring_size, slot & 3, as.sc.tessellation[2] + i), 2, true) <= 0;
  if (!g_gpu_drops)
    g_gpu_work.push_back({0, triangles});
}

Water AnyWater(const Mesh &m, double size, bool plain) {
  Water w;
  std::memset(w.vs_constants.bytes, 0x41, sizeof(w.vs_constants.bytes));
  w.tessellation[1] = 1 + Int(20);
  const double yaw = Rnd(-3.2, 3.2);
  Camera(w, Rnd(-0.6, 0.6) * size, Rnd(-0.02, 0.2) * size, Rnd(-0.6, 0.6) * size, yaw, Rnd(-1, 0.4), Rnd(0.3, 1.8), Rnd(1, 2));
  Textures(w, plain);
  const double wave = size * std::exp(Rnd(-9, -1));
  Waves(w, float(Rnd(-1, 1) * wave), float(Rnd(-1, 1) * wave), float(Rnd(-0.05, 0.05) * size));
  Bind(w, m, 64 + Int(32));
  return w;
}

int main(int argc, char **argv) {
  const int cases = std::atoi(argv[1]);
  g_quiet = argc > 2;
  namespace wp = water_patches;
  // 1
  for (int i = 0; i < cases && g_fail < 40; ++i) {
    g_fused = Int(2), g_divide = Int(3);
    g_key_banjo_gpu2_water_patches_verify = Int(2);
    const double size = std::exp(Rnd(-2, 10));
    Mesh m = MakeMesh(32 + Int(400), size, Rnd(-0.1, 0.1) * size, Int(8));
    const bool broken = Int(6) == 0;
    if (broken) {  // control points that are no numbers
      const float none = Int(3) ? NAN : INFINITY;
      for (u32 k = 0; k < 3; ++k)
        PutFloat(At(m, Int(m.patches), Int(3)) + 4 * Int(3), none, m.endian);
    }
    for (u32 view = 0; view < 3; ++view) {
      Water w = AnyWater(m, size, false);
      const bool rewritten = Int(4) == 0;  // the game writes the mesh again
      if (view && rewritten) {
        ++g_flush_serial;
        for (u32 p = 0; p < m.patches; ++p)
          for (u32 k = 0; k < 3; ++k)
            Put(m, p, k, Rnd(-1, 1) * size, Rnd(-0.1, 0.1) * size, Rnd(-1, 1) * size);
        Written(m);
      }
      Draw(w, m);
      if (Int(3) == 0) {  // the same memory as another mesh: fewer patches, twice as far apart, the corners' places exchanged
        Mesh n = m;
        const u32 other = Int(3);
        if (other == 0) n.patches = 32 + Int(m.patches - 31);
        if (other == 1) n.stride *= 2, n.patches /= 2, n.first /= 2;
        if (other == 2) std::rotate(n.offset, n.offset + 1, n.offset + 3), n.offset[2] = n.offset[Int(2)];
        Water v = AnyWater(n, size, false);
        Draw(v, n);
      }
    }
  }
  const uint64_t taken_any = g_out;
  Check(g_fail || taken_any > uint64_t(cases) * 100, "hardly a patch is ever left out");
  // 2: Showdown Town's: 851 patches of a level some 400 across, the camera above the ground.
  g_out = g_kept = g_patches = g_needed = 0;
  g_key_banjo_gpu2_water_patches_verify = false;
  for (int i = 0; i < std::min(cases, 60) && g_fail < 40; ++i) {
    Mesh m = MakeMesh(851, 400, 0, 1);
    Water w = AnyWater(m, 400, true);
    w.tessellation[1] = 4;
    Camera(w, Rnd(-150, 150), Rnd(2, 30), Rnd(-150, 150), Rnd(-3.2, 3.2), Rnd(-0.5, 0.1), 1.0, 16.0 / 9.0);
    Waves(w, 0.5f, 0.7f, 0.1f);
    Draw(w, m, true);
  }
  Check(g_kept < g_needed * 13 / 10 + 200, "far more patches are kept than are to be seen");
  if (!g_quiet)
    std::printf("a level's water: of %.0f patches %.0f drawn, %.0f have a vertex that may be in view\n", double(g_patches) / 60, double(g_kept) / 60, double(g_needed) / 60);
  // 3: rows whose arithmetic is exact: x' = x, y' = y, w = z. The patch at hand is number 'own' of 64, the others are far behind.
  g_fused = false, g_divide = 0;
  for (int i = 0; i < std::max(cases, 200) && g_fail < 40; ++i) {
    Mesh m = MakeMesh(64, 1, 0, 1 | Int(8));
    for (u32 p = 0; p < 64; ++p)
      for (u32 k = 0; k < 3; ++k)
        Put(m, p, k, k, 0, -1000 - double(k));
    Water w = AnyWater(m, 1, true);
    w.tessellation[1] = 1u << Int(5);
    SetRegister(w.vs_constants, 0, 1, 0, 0, 0);
    SetRegister(w.vs_constants, 1, 0, 1, 0, 0);
    SetRegister(w.vs_constants, 3, 0, 0, 1, 0);
    const u32 side = u32(i) % 7, own = 1 + Int(63);  // (none in view: patch 0 is drawn)
    const double wave = side >= 5 ? 8 : 0, z = 1 + Int(200);
    Waves(w, float(wave), 0, 0);
    // How far past the side its nearest corner is: on it, or a few units in the last place to either side.
    const double by = (int(Int(9)) - 4) * std::ldexp(z, -23);
    const auto place = [&](double d) {
      for (u32 k = 0; k < 3; ++k) {
        const double away = k == own % 3 ? 0 : 4 * k + 4, along = side == 4 ? 0.0 : Int(3) - 1.0;
        const float edge = float(z + d);
        double x = along, y = along;
        if (side == 0) x = -edge - away;                     // w + x
        if (side == 1) x = edge + away;                      // w - x
        if (side == 2) y = -edge - away;                     // w + y
        if (side == 3) y = edge + away;                      // w - y
        if (side == 5) y = -edge - away - wave;              // w + y, by the waves' highest
        if (side == 6) y = edge + away;                      // w - y, by the waves' lowest (0)
        if (side == 4 && away) x = k == (own + 1) % 3 ? 500 : -500, y = -x;  // w alone: to either side of it the others are in view
        Put(m, own, k, x, y, side == 4 ? -d - away : z);
      }
      ++g_flush_serial;
      Written(m);
      std::vector<uint8_t> drawn;
      Water one = w;
      Draw(one, m, w.tessellation[1] <= 4, &drawn);
      return drawn[own];
    };
    if (side == 4)
      w.tessellation[1] = 1;
    Check(place(by), "a patch that touches a side was left out");
    Check(!place(z / 8 + wave / 4),  // (the waves' ranges have a 256th more to each end)
          "a patch clearly past a side was drawn");
  }
  // 4
  const uint64_t alone = g_left_alone;
  uint64_t reasons[wp::kWhyCount] = {};
  for (int i = 0; i < cases * 2 && g_fail < 40; ++i) {
    g_fused = Int(2);
    g_key_banjo_gpu2_water_patches_verify = Int(2);
    const double size = std::exp(Rnd(0, 6));
    Mesh m = MakeMesh(200, size, 0, Int(8));
    const u32 way = u32(i) % 26;
    if (way == 0) {  // another endian, in the type or in the fetch constant
      for (u32 p = 0; p < m.patches; ++p)
        for (u32 k = 0; k < 3; ++k) {
          float v[3];
          for (u32 a = 0; a < 3; ++a)
            v[a] = std::bit_cast<float>(std::bit_cast<u32>(GetFloat(At(m, p, k) + a * 4, 2)) & 0xFFFF0000u);  // (read wrongly: next to 0)
          m.endian = i & 32 ? 1 : 3;
          Put(m, p, k, v[0], v[1], v[2]);
          m.endian = 2;
        }
      m.endian = i & 32 ? 1 : 3;
    }
    Water w = AnyWater(m, size, true);
    const u32 index = w.sc.bound_fetch[0][0];
    std::vector<u8> up(64);
    bool must_stay = way == 0;
    using F = plume::RenderFormat;
    const u32 slot[4] = {0, 4, 5, 9}, r = slot[Int(4)];
    switch (way) {
    case 1: w.sc.bound_fetch[Int(3)][3] ^= 7u << 10; break;                                              // x is something else
    case 2: g_texture[r].host_format = F::R16G16B16A16_FLOAT; break;
    case 3: g_texture[r].render_target = true; break;
    case 4: g_bound[r] = false; must_stay = true; break;
    case 5:  // a literal in the place of a register
      w.entry.literalOffset = 1, w.entry.literalCount = 2;
      w.vs.entry = &w.entry;
      g_activeShaderLiterals[1] = {17, {1, 2, 3, 4}};
      g_activeShaderLiterals[2] = {patch_cull::kRegisters[Int(5)], {float(size), 0, float(size), float(size)}};
      break;
    case 6:  // an export's bytes
      g_export_at = m.at;
      g_exported.assign(&g_memory[m.at], &g_memory[m.at] + (m.first + m.patches) * m.stride + 64);
      for (u32 p = 0; p < m.patches; ++p)
        for (u32 k = 0; k < 9; ++k)
          PutFloat(&g_exported[(m.first + p) * m.stride + m.offset[k / 3] + k % 3 * 4], float(Rnd(-1, 1) * size), m.endian);
      break;
    case 7: w.viewport.screen_space = true; break;
    case 8: native::g_occlusion_query_open = true; break;
    case 9: w.export_count = 1; break;
    case 10: g_dump_fetch = true; break;
    case 11: w.call.tessellation = false; must_stay = true; break;
    case 12: w.vs.hash ^= 1; must_stay = true; break;
    case 13: w.call.up_vertices = up.data(); must_stay = true; break;
    case 14: w.call.up_indices = up.data(); must_stay = true; break;
    case 15: g_cp_fetch.src = up.data(); must_stay = true; break;
    case 16: w.tessellation[0] = 1 + Int(2) * 3; must_stay = true; break;
    case 17: w.device.fetch[index][1] -= 4 * (1 + Int(40)); must_stay = true; break;                      // the buffer ends before its patches do
    case 18: w.fetch_mask |= 1u << ((index - 64 + 1 + Int(31)) & 31); must_stay = true; break;
    case 19: g_unreadable = true; must_stay = true; break;
    case 20: g_ring_full = true; must_stay = true; break;
    case 21: g_key_banjo_gpu2_water_patches = false; must_stay = true; break;
    case 22: banjo::renut_gpu::g_ab_off_plain = 4332; must_stay = true; break;
    case 23: SetRegister(w.vs_constants, patch_cull::kRegisters[Int(5)], NAN, NAN, NAN, NAN); break;
    case 24: g_texture[r].mua2_exp_offset = 5; break;
    case 25:  // everything in view
      Camera(w, 0, size * 4, 0, 0, -1.57079, 1.0, 1.0);
      must_stay = true;
      break;
    default: break;
    }
    const uint64_t before = g_left_alone;
    Draw(w, m);
    Check(!must_stay || g_left_alone == before + 1, "a draw that must stay as it is was changed");
    for (u32 k = 0; k < wp::kWhyCount; ++k)
      reasons[k] += std::exchange(wp::g_water.why[k], 0);
    w.vs.entry = nullptr;
    g_exported.clear();
    native::g_occlusion_query_open = g_dump_fetch = g_unreadable = g_ring_full = false;
    g_cp_fetch.src = nullptr;
    g_key_banjo_gpu2_water_patches = true;
    banjo::renut_gpu::g_ab_off_plain = 0;
  }
  // 5: the check's counter, a draw a frame.
  {
    g_key_banjo_gpu2_water_patches_verify = true;
    Mesh m = MakeMesh(120, 100, 0, 1);
    uint64_t asked = 0, patches = 0, planted = 0, lost_lists = 0;
    int first_answer = -1;
    plume::Deko3DCheckedCounts c;
    for (int i = 0; i < 900 && g_fail < 40; ++i) {
      ++g_frame, ++g_flush_serial;
      Water w = AnyWater(m, 100, true);
      Camera(w, Rnd(-30, 30), Rnd(1, 10), Rnd(-30, 30), Rnd(-3.2, 3.2), Rnd(-0.4, 0.1), 0.8, 1.6);
      w.water_out = 0, w.copied_whole = false;
      w.Hook();
      if (w.copied_whole)
        continue;
      Check(w.water_out > 0, "no patch for the check");
      const bool last_hundred = i >= 800, plant = i >= 300 && i < 800 && i % 7 == 0, thrown_away = i % 50 == 20, dropped = i == 600;
      const u32 slot = w.sc.vertex_fetch_slots[w.sc.bound_fetch[0][0]], stride = m.stride;
      u8 *copy = &g_ring[slot & ~3u];
      if (plant) {  // a patch that is in view, in the place of one of those left out
        bool seen = false;
        for (u32 k = 0; k < w.geometry.instance_count && !seen; ++k)
          if (Sides(w, RowsOf(w), ReadControl(w, copy, copy + g_ring_size, slot & 3, k), 2, true) == 0) {
            std::memcpy(copy + (w.geometry.instance_count + Int(w.water_out)) * stride, copy + k * stride, stride);
            seen = true;
          }
        planted += seen && !thrown_away;
      }
      w.next = thrown_away ? plume::Deko3DCommandList::kNextDiscarded : 0;
      g_gpu_drops = dropped;
      w.Issue();
      g_gpu_drops = false;
      if (!thrown_away) {
        ++asked;
        patches += dropped ? 0 : w.water_out;
        lost_lists += dropped;
      }
      GpuRun(last_hundred ? 0 : Int(60));  // (six pieces of work a draw: up to ten draws behind)
      plume::Deko3DCheckedOwnDraws(c);
      if (c.draws && first_answer < 0)
        first_answer = i;
      Check(i >= 300 || c.wrong == 0, "the check counts a triangle where nothing wrong was planted");
    }
    // (The last answers are read when newer draws come: eight places, two a draw.)
    Check(c.lost == 2 * lost_lists && lost_lists == 1, "a list that was never submitted is not told of");
    Check(c.draws + lost_lists + 5 >= asked && c.draws < asked, "draws of the check are not looked at");
    Check(c.wrong == planted && c.triangles == planted && planted > 20, "a wrong patch planted among those left out is not counted");
    Check(c.instances <= patches && c.instances + 5 * 120 >= patches, "the patches looked at are miscounted");
    Check(c.otherDraws + lost_lists + 5 >= asked && c.otherTriangles > c.otherDraws, "the draw beside the check's is not counted");
    Check(first_answer >= 0 && first_answer < 40, "the first answer comes late");
    if (!g_quiet)
      std::printf("the check: the first answer at draw %d; %llu draws of %llu looked at, %llu patches, %llu triangles left in %llu draws (%llu wrong patches planted), %llu without an answer\n",
                  first_answer, (unsigned long long)c.draws, (unsigned long long)asked, (unsigned long long)c.instances, (unsigned long long)c.triangles, (unsigned long long)c.wrong,
                  (unsigned long long)planted, (unsigned long long)c.lost);
  }
  // A mesh the game writes at every frame: given up after a while, asked again when it rests.
  {
    Mesh m = MakeMesh(200, 100, 0, 0);
    Water plain = AnyWater(m, 100, true);
    Camera(plain, 0, 1, 0, 0, 0, 0.5, 1.0);
    u32 taken = 0;
    for (u32 i = 0; i < 400; ++i) {
      ++g_flush_serial;
      Written(m);
      Water w = plain;
      taken += Draw(w, m) != 0;
    }
    Check(taken < 40, "boxes are made of a mesh that never rests");
    taken = 0;
    for (u32 i = 0; i < 100; ++i) {
      Water w = plain;
      taken += Draw(w, m) != 0;
    }
    Check(taken > 30, "a mesh that came to rest is not taken again");
  }
  for (u32 k = 0; k < wp::kWhyCount; ++k)
    if (!reasons[k]) {
      Check(false, "a reason never came up");
      if (!g_quiet)
        std::printf("  %s\n", wp::kWhy[k]);
    }
  Check(!wp::Report().empty() && !wp::Report().empty(), "the 10 s line: with the check it always comes");
  g_key_banjo_gpu2_water_patches_verify = false;
  Check(wp::Report().empty(), "the 10 s line: nothing to say");
  if (!g_quiet) {
    std::printf("%llu draws looked at, %llu left alone; %llu patches left out in the first part\n", (unsigned long long)g_looked, (unsigned long long)(g_left_alone - alone), (unsigned long long)taken_any);
    Mesh m = MakeMesh(851, 400, 0, 1);
    Water w = AnyWater(m, 400, true);
    Camera(w, 0, 10, 0, 0.3, -0.2, 1.0, 16.0 / 9.0);
    g_key_banjo_gpu2_water_patches_verify = false;
    const Water start = w;
    ++g_flush_serial;
    w.Hook();
    const auto t0 = std::chrono::steady_clock::now();
    for (u32 i = 0; i < 20000; ++i) {
      w.geometry = start.geometry;
      std::memcpy(w.tessellation, start.tessellation, 16);
      w.Hook();
    }
    std::printf("%u of 851 kept: %.2f us a draw here\n", w.geometry.instance_count, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() * 1e6 / 20000);
  }
  std::printf("%s\n", g_fail ? "WRONG" : "ok");
  return g_fail ? 1 : 0;
}
'''


def read(path):
    with open(path, encoding='utf-8', newline='') as f:
        return f.read().replace('\r\n', '\n')


def hook():
    draw = read(RENDER + 'draw.cpp')
    start = draw.index('    if (call.tessellation && vs->hash == patch_cull::kWaterShader')
    end = draw.index('UploadVertexFetchData(device, call, fetch_mask, sc);\n', start)
    return draw[start:draw.index('\n', end) + 1]


def between(text, start, end, behind=True):
    at = text.index(start)
    to = text.index(end, at)
    return text[at:to + (len(end) if behind else 0)]


def check():
    """The check's lines: the draw and the second one (render/draw.cpp), the tags, the ring's glue and the way into it (plume)."""
    draw, head, commands = read(RENDER + 'draw.cpp'), read(PLUME + 'plume_deko3d.h'), read(PLUME + 'plume_deko3d_commands.cpp')
    return {
        'issue': between(draw, '#if defined(PLUME_DEKO3D)\n    if (water_out && pushed)', 'Pgr3DrawTag());\n'),
        'check': between(draw, '#if defined(PLUME_DEKO3D)\n  if (water_out && pushed)', '#endif\n'),
        'tags': between(head, '    constexpr uint32_t Deko3DCheckedDraw =', '\n') + between(head, '    constexpr int32_t Deko3DCheckedOwnLeftOut', '\n'),
        'plume': between(commands, '    static Deko3DCheckedRing g_ownChecks;', '\n    }\n'),
        'other': between(commands, '        if (startInstance == Deko3DCheckedDraw && (baseVertex | 1)', '\n        }\n'),
    }


def shader(rule):
    """The arithmetic patch_cull.h rests on, in the shader's own text."""
    folder = os.environ.get('RENUT_GLSL_DIR') or ROOT + '/out/deko3d_shaders/glsl_opt'
    path = folder + '/vs_F09B139EE9188255.glsl'
    if not os.path.exists(path):
        print('no shader text here: its arithmetic is not checked (RENUT_GLSL_DIR)')
        return True
    text = read(path)
    name = r'(_\d+)'
    ok = True

    def need(pattern, what):
        nonlocal ok
        found = re.findall(pattern, text)
        if len(found) != 1:
            ok = False
            print(f'WRONG the shader: {what} ({len(found)} times)')
            return ('',) * 9
        return found[0] if isinstance(found[0], tuple) else (found[0],)

    p, _, product, less, flow, flow2, less2, shore, p2 = need(
        name + r'\.y = \(\(\(\(\(' + name + r'\.y \+ \(-' + name + r'\)\) \* \(' + name + r'\.w \* ' + name + r'\.z\)\) \+ ' + name + r'\) \* \(1\.0 - ' + name +
        r'\.z\)\) \+ ' + name + r'\.y\) \+ g_UboVertex\.v\[230u\]\.x;', 'the waves on y')[0:1] + ('',) + need(
        r'\.y = \(\(\(\(\(' + name + r'\.y \+ \(-' + name + r'\)\) \* \(' + name + r'\.w \* ' + name + r'\.z\)\) \+ ' + name + r'\) \* \(1\.0 - ' + name + r'\.z\)\) \+ ' +
        name + r'\.y\) \+ g_UboVertex\.v\[230u\]\.x;', 'the waves on y')
    if not ok:
        return False
    if flow != flow2 or less != less2 or p != p2:
        print('WRONG the shader: the waves mix other numbers')
        return False
    both, = need(r'vec2 ' + product + r' = ' + name + r'\.xw \* g_UboVertex\.v\[253u\]\.zx;', 'the heights by c253')
    need(r'float ' + less + r' = ' + product + r'\.x;()', 'the first height')
    # P: once from the three control points, once the waves; then the rows.
    ways = re.findall(r'(?:vec4 )?' + p + r'(?:\.\w+)? = ', text)
    if len(ways) != 2:
        ok = False
        print('WRONG the shader: its place is set otherwise')
    weight = need(r'vec4 ' + p + r' = \(vec4\([^()]*\) \* ' + name + r'\.xxxx\) \+ \(\(vec4\([^()]*\) \* ' + name + r'\.yyyy\) \+ \(vec4\([^()]*\) \* ' + name + r'\.zzzz\)\);',
                  'three control points by three weights')
    if len(set(weight)) != 1:
        ok = False
        print('WRONG the shader: weights of different kinds')
    w, = need(r'float ' + name + r' = dot\(' + p + r', g_UboVertex\.v\[3u\]\.xyzw\);', 'w by c3')
    clip, = need(r'vec4 ' + name + r' = vec4\(dot\(' + p + r', g_UboVertex\.v\[0u\]\.xyzw\), dot\(' + p + r', g_UboVertex\.v\[1u\]\.xyzw\), dot\(' + p +
                 r', g_UboVertex\.v\[2u\]\.xyzw\), ' + w + r'\);', 'x, y and z by c0 to c2')
    # Where the five numbers come from: the fetch each is made of (its slot is the constant its words are read by).
    def source(value, parts):
        seen, todo = set(), [value]
        slots = set()
        while todo:
            v = todo.pop()
            if v in seen:
                continue
            seen.add(v)
            for line in re.findall(r'\n *(?:\w+ )?' + v + r'(?:\.\w+)? = ([^\n]*);', text):
                # (a fetch's own words: the sampler words begin at v[24], one a slot)
                slots |= {(int(row) - 24) * 4 + 'xyzw'.index(c) for row, c in re.findall(r'g_UboShared\.v\[(\d+)u\]\.(\w) >> 13u', line)}
                if 'textureLod(' not in line:
                    todo += re.findall(r'_\d+', line)
        return slots
    texts = {'flow': source(flow, 'zw'), 'shore': source(shore, 'z'), 'both': source(both, 'xw')}
    if texts != {'flow': {4}, 'shore': {5}, 'both': {0, 9}}:
        ok = False
        print(f'WRONG the shader: the numbers of the waves come from other fetches {texts}')
    if re.search(r'layout\(location[^;]*\bin\b', text):
        ok = False
        print('WRONG the shader: it has inputs by the vertex')
    used = [line for line in text.split('\n') if 'gl_InstanceID' in line]
    if len(used) != 1 or not re.search(r'float _\d+ = float\(g_UboShared\.v\[65u\]\.z \+ uint\(gl_InstanceID\)\);', used[0]):
        ok = False
        print('WRONG the shader: the number of the instance is used otherwise')
    print(f'the shader\'s text read: {clip} by c0-c3 of {p}, its heights by c253.zx, its level c230.x' if ok else 'the shader is another')
    return ok


def main():
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++')
    if not cxx:
        print('no host C++ compiler: skipped')
        return 0
    rule, glue, call = read(RENDER + 'patch_cull.h'), re.sub(r'REXCVAR_DEFINE_BOOL\(.*?kInitOnly\);\n', '', read(RENDER + 'water_patches.inl'), flags=re.S), hook()
    ring, checks = read(PLUME + 'plume_deko3d_checked_ring.h'), check()
    ok = shader(rule)

    def run(name, where=None, changes=(), cases=200):
        files = dict(checks, rule=rule, glue=glue, call=call, ring=ring)
        for a, b in changes:
            if files[where].count(a) != 1:
                return name, -1, f'{a!r} stands {files[where].count(a)} times'
            files[where] = files[where].replace(a, b)
        work = tempfile.mkdtemp(prefix='water_patches_')
        try:
            for file, text in (('patch_cull.h', files['rule']), ('water_patches.inl', files['glue']), ('plume_deko3d_checked_ring.h', files['ring']),
                               ('test.cpp', re.sub(r'^(HOOK|ISSUE|CHECK|TAGS|PLUME|OTHER)$', lambda m: files[{'HOOK': 'call'}.get(m[0], m[0].lower())], CPP, flags=re.M))):
                with open(work + '/' + file, 'w', encoding='utf-8', newline='\n') as f:
                    f.write(text)
            exe = work + '/test.exe'
            made = subprocess.run([cxx, '-std=c++2b', '-O1' if name else '-O2', '-ffp-contract=off', '-w', '-I' + work, '-I' + ROOT + '/app/thirdparty/plume', work + '/test.cpp', '-o', exe],
                                  capture_output=True, text=True)
            if made.returncode:
                return name, -1, made.stderr[:3000]
            if where in ('ring', 'check', 'other', 'plume'):  # (5 alone notices these)
                cases = 26
            ran = subprocess.run([exe, str(cases)] + (['quiet'] if name else []), capture_output=True, text=True, timeout=600)
            return name, ran.returncode, ran.stdout
        finally:
            shutil.rmtree(work, ignore_errors=True)

    _, code, out = run('', cases=1500)
    print(out, end='')
    if code != 0:
        print('FAILED')
        return 1
    if 'quick' in sys.argv:
        print('ALL OK (no faults planted)' if ok else 'FAILED')
        return 0 if ok else 1
    faults = [
        ('roundings to the other side', 'rule', [('v.limit[s] = -(sizes', 'v.limit[s] = (sizes')]),
        ('no room for roundings', 'rule', [('v.limit[s] = -(sizes', 'v.limit[s] = -(0.0f * sizes'), ('more = size * 0x1p-20f;', 'more = 0.0f;')]),
        ('the waves are not asked', 'rule', [('  return number ? Range{', '  return number ? Range{w.level, w.level} : false ? Range{')]),
        ('the level is forgotten', 'rule', [('float(lo + w.level - more), float(hi + w.level + more)', 'float(lo - more), float(hi + more)')]),
        ('the flow is taken for 1', 'rule', [('double(at & 4 ? w.flow_z.hi : w.flow_z.lo) * double(at & 8 ? w.flow_w.hi : w.flow_w.lo)', '1.0')]),
        ('the flow\'s lower end is forgotten', 'rule', [('w.flow_z.hi : w.flow_z.lo', 'w.flow_z.hi : 0.0f'), ('w.flow_w.hi : w.flow_w.lo', 'w.flow_w.hi : 0.0f')]),
        ('the shore\'s ends are forgotten', 'rule', [('w.shore.hi : w.shore.lo', '0.0f : 0.0f')]),
        ('the curve is forgotten', 'rule', [('double(at & 2 ? w.curve.hi : w.curve.lo)', '0.0')]),
        ('the textures\' scale is forgotten', 'rule', [('exponent > 0 ? exponent : 0', '0')]),
        ('a patch\'s first corner alone', 'rule', [('for (const uint32_t offset : offsets) {', 'for (const uint32_t offset : {offsets[0]}) {')]),
        ('a group without its last patch', 'rule', [('largest = hi > largest ? hi : largest;', 'largest = hi > largest && i + 1 < end ? hi : largest;')]),
        ('the other corner of the box', 'rule', [('(v.n[s][i] > 0.0f)', '(v.n[s][i] < 0.0f)')]),
        ('the waves\' highest for every side', 'rule', [('(v.n[s][1] > 0.0f ? lift.hi : lift.lo)', 'lift.hi')]),
        ('no numbers are not noticed', 'rule', [('number = number && std::fabs(v) < 1e18f;', '')]),
        ('rows that are no numbers are taken', 'rule', [('if (!(all < INFINITY))', 'if (false)')]),
        ('nothing is left out', 'rule', [('          n += !gone[i];', '          n += 1;')]),
        ('the groups alone decide', 'rule', [('          n += !gone[i];', '          n += 1;'), ('      if (out[k])', '      if (out[k] && g)')]),
        ('the groups backwards', 'rule', [('const uint32_t first = (g + k) * kGroup;', 'const uint32_t first = (g + (g + 4 <= groups ? 3 - k : k)) * kGroup;')]),
        ('a side is not asked', 'rule', [('for (uint32_t s = 0; s < 5; ++s) {\n    const float *const n =', 'for (uint32_t s = 0; s < 4; ++s) {\n    const float *const n =')]),
        ('two sides asked twice', 'rule', [('s < 2 ? x : y', 'x')]),
        ('2x - 1 is not asked', 'glue', [('Fetched(signs || twice,', 'Fetched(signs,')]),
        ('formats from -1 to 1 are taken for 0 to 1', 'glue', [('case F::BC5_SNORM: return 1;', 'case F::BC5_SNORM: return 0;')]),
        ('any format is taken', 'glue', [('default: return -1;', 'default: return 0;')]),
        ('a texture the GPU drew is taken', 'glue', [('u32(t->render_target) << 1 | ', '')]),
        ('a texture\'s other scale is not asked', 'glue', [(' |\n                                  u32(t->held_current) << 4 | u32(t->mua2_exp_offset != 0) << 5', '')]),
        ('the height\'s words of the wrong kind', 'glue', [('kFetchSlot[kHeight], 1, 0,', 'kFetchSlot[kHeight], 0, 0,')]),
        ('the heights\' constants exchanged', 'glue', [('waves.height_scale = value[4][2];\n  waves.curve_scale = value[4][0];', 'waves.height_scale = value[4][0];\n  waves.curve_scale = value[4][2];')]),
        ('literals are not asked', 'glue', [('          return Not(kConstants);', '          (void)Not(kConstants);')]),
        ('the endian is not asked', 'glue', [('((f[3] >> 24) & 1u ? (f[3] >> 22) & 3u : w1 & 3u) != 2u ||', '')]),
        ('the swizzle is not asked', 'glue', [('(f[3] & kTypeBits) != kThreeFloats || ', '')]),
        ('screen space is taken', 'glue', [('    return Not(kScreen);', '    (void)Not(kScreen);')]),
        ('an export on its way is not asked', 'glue', [('  if (FetchFromExportWindow(device, call, index, slot, offset))\n    return Not(kWritten);', '')]),
        ('a write is not noticed', 'glue', [('m->made && PagesClean(data, bytes, m->clean)', 'm->made')]),
        ('a mesh is known by its address alone', 'glue', [('e.data == data && e.count == count && e.stride == stride && std::equal(offsets, offsets + 3, e.offsets)', 'e.data == data')]),
        ('the first patch is forgotten', 'glue', [('uint64_t(tessellation[2]) * stride, bytes', '0, bytes')]),
        ('the buffer\'s end is not asked', 'glue', [('first + bytes > std::min(size, kMaxFetchCopyBytes)', 'false')]),
        ('none in view draws nothing', 'glue', [('    s.kept[0] = 0;\n    n = 1;', '')]),
        ('the copy has no room behind it', 'glue', [('Allocate(all * stride + 16, 256)', 'Allocate(all * stride, 256)'), ('  std::memset(to, 0, 16);\n', '')]),
        ('the endian is lost', 'glue', [('u32(at) | s.endian', 'u32(at)')]),
        ('the copy is told of as one that stays', 'glue', [('g_fetch_record.unusable = true;', 'g_fetch_record.unusable = false;')]),
        ('runs one patch too long', 'glue', [('    i += n;\n', '    i += n + (n > 3);\n')]),
        ('the check\'s patches are the wrong ones', 'glue', [('s.kept[n + s.out++] = uint16_t(p);', 's.kept[n + s.out++] = uint16_t(0);')]),
        ('a wrong patch is not counted', 'ring', [('add(wrong, left != 0);', ''), ('add(triangles, left);', '')]),
        ('a place is read before it is written', 'ring', [('if (!v[1] || !v[3])', 'if (false)')]),
        ('a place keeps its last answer', 'ring', [('            v[1] = 0;\n            v[3] = 0;\n', '')]),
        ('the draw beside it is taken for the check\'s', 'ring', [('slotOther[slot] = other;', 'slotOther[slot] = false;')]),
        ('a place without an answer stops the ring', 'ring', [('                ++read;\n            }\n            const', '            }\n            const')]),
        ('answers only when the ring comes round', 'ring', [('kSettled = 8', 'kSettled = 255')]),
        ('the check\'s draw has the draw\'s patches', 'check', [('    PushSharedConstants(cmd, sc);\n', '')]),
        ('the check\'s draw goes the usual way', 'check', [('plume::Deko3DCheckedOwnLeftOut, plume::Deko3DCheckedDraw', '0, 0')]),
        ('the check\'s tag is drawn with', 'other', [('startIndex, 0, 0); };', 'startIndex, baseVertex, 0); };')]),
        ('a draw thrown away is asked', 'other', [('next == Deko3DCommandList::kNextDiscarded ? draw() : ', '')]),
        ('both reports in one place', 'plume', [('at + 16', 'at')]),
        ('a mesh never given up', 'glue', [('if (m->tries > 12 && (frame & 63))', 'if (false)'), ('!PagesClean(data, bytes, g_flush_serial)', 'false')]),
        ('the first patch\'s number stays', 'call', [('        tessellation[2] = 0;\n', '')]),
        ('a draw in a query is taken', 'call', [(' && !native::g_occlusion_query_open', '')]),
        ('a draw that exports is taken', 'call', [(' && !export_count', '')]),
        ('any shader is taken', 'call', [(' && vs->hash == patch_cull::kWaterShader', '')]),
        ('the number of patches stays', 'call', [('        geometry.instance_count = water_patches::g_water.count;\n', '')]),
    ]
    with ThreadPoolExecutor(4) as pool:
        for name, code, out in pool.map(lambda f: run(*f), faults):
            if code in (0, -1):  # (one that crashes it is noticed too: patches out of their order overrun the check's list)
                ok = False
                print(f'WRONG not noticed: {name}' if code == 0 else f'WRONG {name} ({code}): {out[:900]}')
    print(f'{len(faults)} faults planted')
    print('ALL OK' if ok else 'FAILED')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
