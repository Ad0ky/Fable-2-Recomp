#!/usr/bin/env python3
"""Port 2177 (naughty-bear-nx 4af571b0, 2026-12-22): EndTiling with pResolveRects resolves those rects, one a tile, each to its own corner, with
BeginTiling's clear values on all but the last; without them, or with the key off, the tiles' as before. EndTilingImpl's own text from
d3d/hooks/draw.cpp and the device's offsets from d3d_native.h, compiled with stand-ins.
    python tools/tests/end_tiling_rects_test.py
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CXX = os.path.join(os.environ.get('LLVM_BIN', r'C:\devkitPro\msys2\clang64\bin'), 'clang++.exe')
D3D = os.path.join(ROOT, 'app/src/renut_engine/gpu/d3d')
draw = open(os.path.join(D3D, 'hooks/draw.cpp'), encoding='utf-8').read()
native = open(os.path.join(D3D, 'd3d_native.h'), encoding='utf-8').read()
head = 'static u32 EndTilingImpl(u32 device, bool katamari, u32 resolve_flags, u32 rects_va, u32 dest_texture, u32 color_va,\n                         float clear_z, u32 clear_stencil, u32 params) {'
at = draw.index(head)
code = draw[at:draw.index('\n}\n', at) + 3]
at = draw.index('bool ReadRect(u32 va, ClearRect &rect) {')
code = draw[at:draw.index('\n}\n', at) + 3] + code
names = sorted(set(re.findall(r'native::off::(\w+)', code)))
offsets = ''.join('constexpr u32 %s = %s;\n' % (n, re.search(r'constexpr u32 %s = (0x[0-9A-F]+);' % n, native).group(1)) for n in names)

PROGRAM = r"""
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
using u8 = uint8_t; using u32 = uint32_t; using i32 = int32_t;
u8 memory[0x20000];  // guest memory; the device lies at 0x1000
struct be_u32 { u32 v; operator u32() const { return __builtin_bswap32(v); } be_u32 &operator=(u32 x) { v = __builtin_bswap32(x); return *this; } };
template <class T> T *GuestPtr(u32 va) { return va ? reinterpret_cast<T *>(memory + va) : nullptr; }
struct ClearRect { i32 x1, y1, x2, y2; bool operator==(const ClearRect &) const = default; };
constexpr u32 kFullViewport = 0x1234, kE_OUTOFMEMORY = 0x8007000E, kRenderStateHiZWriteEnable = 1;
bool g_key = true;
#define REXCVAR_GET(x) g_key
#define RGPU_INFO(...) ++g_said
int g_said = 0;
namespace native {
namespace off {
@OFFSETS@}
struct Device {
  u8 *bytes;
  explicit operator bool() const { return bytes; }
  u32 W(u32 at) const { return *reinterpret_cast<const be_u32 *>(bytes + at); }
  float F(u32 at) const { const u32 v = W(at); float f; std::memcpy(&f, &v, 4); return f; }
  u8 B(u32 at) const { return bytes[at]; }
  void SetW(u32 at, u32 v) const { *reinterpret_cast<be_u32 *>(bytes + at) = v; }
  void SetF(u32 at, float f) const { u32 v; std::memcpy(&v, &f, 4); SetW(at, v); }
  void SetB(u32 at, u8 v) const { bytes[at] = v; }
};
Device DeviceAt(u32 va) { return {va ? memory + va : nullptr}; }
u32 Extract(u32 v, u32 shift, u32 bits) { return (v >> shift) & ((1u << bits) - 1); }
u32 g_predication = 0;
void SetPredication(Device, u32 v) { g_predication = v; }
void SetRenderState(Device, u32, u32) {}
void KickOff(u32) {}
void UpdateTilePredicated(Device) {}
void RewindRing(Device) {}
void SetFence(u32) {}
void SetViewport(Device, u32) {}
void ResetAllState(Device) {}
}  // namespace native
namespace render_thread { template <class F> void Queue(F &&f) { f(); } }
void SetTilingExtentLocked(u32, u32) {}
void SetTilesLocked(const ClearRect *, u32) {}
bool IsRecordingCommandBuffer(u32) { return false; }
struct Made { u32 flags; ClearRect rect; i32 x, y; u32 color; float z; u32 stencil, params, predication; };
std::vector<Made> g_made;
void Resolve(u32, u32 flags, const ClearRect *rect, u32, i32 x, i32 y, u32, u32, u32 color, float z, u32 stencil, u32 params) {
  g_made.push_back({flags, *rect, x, y, color, z, stencil, params, native::g_predication});
}
@CODE@
int bad = 0;
void Check(bool ok, const char *what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
constexpr u32 kDevice = 0x1000, kSurface = 0x10000, kRects = 0x11000, kTexture = 0x12000, kColor = 0x13000;
void Put(u32 at, ClearRect r) { const i32 w[4] = {r.x1, r.y1, r.x2, r.y2}; for (u32 i = 0; i < 4; ++i) *GuestPtr<be_u32>(at + i * 4) = u32(w[i]); }
void Run(u32 rects, u32 texture = kTexture, bool katamari = true) {
  std::memset(memory, 0, sizeof(memory)); g_made.clear();
  const auto d = native::DeviceAt(kDevice);
  *GuestPtr<be_u32>(kSurface + 36) = (1280u - 1) << 18 | (718u - 1) << 3;  // a surface of 1280 x 718
  d.SetW(native::off::TilingSurface, kSurface); d.SetW(native::off::RenderTargets, kSurface); d.SetW(native::off::DepthStencil, kSurface);
  d.SetW(native::off::TileCount, 2);
  Put(kDevice + native::off::TileRects, {0, 0, 1280, 384}); Put(kDevice + native::off::TileRects + 16, {0, 384, 1280, 718});
  Put(kRects, {928, 48, 1216, 210}); Put(kRects + 16, {928, 400, 1280, 718});  // one apart, one ending at the surface's end
  d.SetF(native::off::TilingClearZ, 0.5f); d.SetW(native::off::TilingClearStencil, 9);
  EndTilingImpl(kDevice, katamari, 0x4, rects, texture, kColor, 1.0f, 3, 0x77);
}
int main(int argc, char **) {
  g_key = argc == 1;
  Run(0);
  Check(g_made.size() == 2 && g_made[0].rect == ClearRect{0, 0, 1280, 384} && g_made[0].x == 0 && g_made[0].y == 0 &&
        g_made[1].rect == ClearRect{0, 384, 1280, 720} && g_made[1].x == 0 && g_made[1].y == 384, "no pResolveRects: the tiles' rects, each to its corner, the last end rounded up to 8");
  Check(!g_said, "nothing said without rects");
  const Made first = g_made[0], last = g_made[1];
  Run(kRects);
  if (g_key)
    Check(g_made.size() == 2 && g_made[0].rect == ClearRect{928, 48, 1216, 210} && g_made[0].x == 928 && g_made[0].y == 48 &&
          g_made[1].rect == ClearRect{928, 400, 1280, 720} && g_made[1].x == 928 && g_made[1].y == 400, "pResolveRects: its rects, each to its own corner, only an end at the surface's end rounded up");
  else
    Check(g_made.size() == 2 && g_made[0].rect == first.rect && g_made[1].rect == last.rect && g_made[1].y == 384, "the key off: the tiles' rects, as before");
  Check(g_made[0].flags == (0x4 | 0x300) && g_made[0].color == kDevice + native::off::TilingClearColor && g_made[0].z == 0.5f && g_made[0].stencil == 9 && !g_made[0].params &&
        g_made[0].predication == 3, "all but the last: BeginTiling's clear values, its tile's predication");
  Check(g_made[1].flags == 0x4 && g_made[1].color == kColor && g_made[1].z == 1.0f && g_made[1].stencil == 3 && g_made[1].params == 0x77 && g_made[1].predication == 12, "the last: the caller's");
  Check(g_said == 1, "said once");
  Run(kRects, 0); Check(g_made.empty(), "no texture: nothing is resolved");
  Check(EndTilingImpl(0, true, 0, kRects, kTexture, 0, 0, 0, 0) == 0, "no device: nothing");
  return bad != 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    src, exe = os.path.join(tmp, 't.cpp'), os.path.join(tmp, 't.exe')
    open(src, 'w', encoding='utf-8').write(PROGRAM.replace('@OFFSETS@', offsets).replace('@CODE@', code))
    subprocess.run([CXX, '-std=c++20', '-O1', src, '-o', exe, '-static'], check=True)
    bad = subprocess.run([exe]).returncode != 0
    print('--- renut_tiling_resolve_rects = false', flush=True)
    bad |= subprocess.run([exe, 'off']).returncode != 0
sys.exit(1 if bad else 0)
