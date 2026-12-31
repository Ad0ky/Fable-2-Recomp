"""Port 2435 (fc4-nx, 2026-12-30): the EDRAM depth restore's depth and stencil in one pass (shaders/host/depth_restore_pair_ps.hlsl) against the
passes it stands for (depth_restore_ps.hlsl: the depth, then a pass a stencil bit). Both texts are compiled as C++ and run over random
words, sizes, scales and both depth formats: the same two words for every pixel; with the depth kept, the target's own. Planted mistakes in the
text are found. And render/draw.cpp uses it only where a pixel is those two words (32-bit float depth with stencil, deko3d)."""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'

HEAD = r'''
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
using uint = uint32_t;
struct int2 { int x, y; int2(int a, int b) : x(a), y(b) {} template <class T> explicit int2(T v) : x(int(v.x)), y(int(v.y)) {}
  int2 operator+(int2 o) const { return {x + o.x, y + o.y}; } };
struct int3 { int x, y, z; int3(int a, int b, int c) : x(a), y(b), z(c) {} int3(int2 a, int c) : x(a.x), y(a.y), z(c) {} };
struct float2 { float x, y; };
struct uint2 { uint x, y; };
struct float4 { float x, y, z, w; float2 xy() const { return {x, y}; } float4 operator*(double k) const { return {float(x * k), float(y * k), float(z * k), float(w * k)}; } };
struct uint4 { uint x, y, z, w; explicit uint4(float4 f) : x(uint(f.x)), y(uint(f.y)), z(uint(f.z)), w(uint(f.w)) {} };
static float saturate1(float v) { return std::min(std::max(v, 0.0f), 1.0f); }
static float4 saturate(float4 v) { return {saturate1(v.x), saturate1(v.y), saturate1(v.z), saturate1(v.w)}; }
static float4 round(float4 v) { return {std::nearbyint(v.x), std::nearbyint(v.y), std::nearbyint(v.z), std::nearbyint(v.w)}; }
using std::floor; using std::max; using std::round;
static float max(float a, double b) { return std::max(a, float(b)); }
static float asfloat(uint v) { return std::bit_cast<float>(v); }
static uint asuint(float v) { return std::bit_cast<uint>(v); }
#define NonUniformResourceIndex(i) (i)
struct Texture { std::vector<float4> t; int w = 0, h = 0;
  float4 Load(int3 p) const { return p.x < 0 || p.y < 0 || p.x >= w || p.y >= h ? float4{} : t[size_t(p.y) * w + p.x]; } };
static Texture g_Textures[4];
struct Push { float2 scale{1, 1}, translate{0, 0}; uint textureIndex = 0, samplerIndex = 0; float param0 = 0, param1 = 0; } g_Push;
struct Discarded {};
#define discard throw Discarded()
'''
MAIN = r'''
int main() {
  std::mt19937 rng(11);
  uint64_t pixels = 0, differ = 0, own = 0;
  for (int round_ = 0; round_ < 60; ++round_) {
    const int w = 80 * (1 + rng() % 2) * (rng() % 2 + 1), h = 2;
    g_Push = {};
    g_Push.scale.x = g_Push.scale.y = w % 160 == 0 && rng() % 2 ? 2.0f : rng() % 2 ? 1.0f : 0.95f;
    g_Push.param0 = float(rng() % 2);
    g_Push.textureIndex = 1;
    Texture &c = g_Textures[1], &d = g_Textures[3];
    c = {}, d = {};
    c.w = d.w = w, c.h = d.h = h;
    for (int i = 0; i < w * h; ++i) {
      const uint v = rng() % 8 ? rng() : rng() & 0x001FFFFF;  // (small 20e4 exponents too)
      c.t.push_back({float(v & 255) / 255.0f, float(v >> 8 & 255) / 255.0f, float(v >> 16 & 255) / 255.0f, float(v >> 24) / 255.0f});
      d.t.push_back({float(rng() % 1000) / 999.0f, 0, 0, 0});
    }
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        const float4 at{float(x) + 0.5f, float(y) + 0.5f, 0, 1};
        g_Push.param1 = 0;
        const float depth = passes::main_(at);
        uint stencil = 0;
        for (int bit = 0; bit < 8; ++bit) {
          g_Push.param1 = -float(bit + 1);
          try { passes::main_(at); stencil |= 1u << bit; } catch (Discarded) {}
        }
        g_Push.param1 = 0;
        uint2 got = pair::main_(at);
        differ += got.x != asuint(depth) || got.y != stencil;
        g_Push.param1 = -4.0f;  // slot 3: the target's own depth
        got = pair::main_(at);
        own += got.x != asuint(d.t[size_t(y) * w + x].x) || got.y != stencil;
        ++pixels;
      }
  }
  std::printf("%llu pixels, %llu other than the passes', %llu other than the depth kept\n", (unsigned long long)pixels, (unsigned long long)differ, (unsigned long long)own);
  return (differ != 0) + 2 * (own != 0);
}
'''


def as_cpp(text, pair):
    lines, keep = [], [True]
    for line in text.replace('\r', '').split('\n'):
        if line.startswith('#ifdef DEPTH_RESTORE_PAIR'):
            keep.append(pair)
        elif line.startswith('#else'):
            keep[-1] = not keep[-1]
        elif line.startswith('#endif'):
            keep.pop()
        elif all(keep) and not line.startswith('#include'):
            lines.append(line)
    text = '\n'.join(lines).replace('position.xy', 'position.xy()')
    return re.sub(r'(float|uint2) main\(float4 position : SV_Position\) : \w+', r'static \1 main_(float4 position)', text)


def run(text, d):
    swap = open(GPU + 'shaders/host/half_tile_swap.hlsli', encoding='utf-8').read()  # (what the shader's #include brings: port 2590)
    program = HEAD + swap.replace('int SwapHalfTileAt', 'static int SwapHalfTileAt') + '\nnamespace passes {\n' + as_cpp(text, False) + '\n}\nnamespace pair {\n' + as_cpp(text, True) + '\n}\n' + MAIN
    open(d + '/t.cpp', 'w', encoding='utf-8').write(program)
    subprocess.check_call(['clang++', '-std=c++20', '-O1', '-w', '-static', '-o', d + '/t.exe', d + '/t.cpp'])
    r = subprocess.run([d + '/t.exe'], capture_output=True, text=True)
    return r.returncode, r.stdout.strip()


def main():
    text = open(GPU + 'shaders/host/depth_restore_ps.hlsl', encoding='utf-8').read()
    wrapper = open(GPU + 'shaders/host/depth_restore_pair_ps.hlsl', encoding='utf-8').read()
    assert '#define DEPTH_RESTORE_PAIR' in wrapper and '#include "depth_restore_ps.hlsl"' in wrapper
    draw = open(GPU + 'render/draw.cpp', encoding='utf-8').read()
    on = draw[draw.index('bool RestorePairOn('):]
    on = on[:on.index('\n}\n')]
    assert 'IsDeko3DSw()' in on and 'D32_FLOAT_S8_UINT' in on and 'depth->samples == plume::RenderSampleCount::COUNT_1' in on, on
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        rc, said = run(text, d)
        print(said)
        bad += rc != 0
        for what, a, b in (('the halves not swapped', 'SwapHalfTileAt(here.x, g_Push.scale.x), here.y', 'here.x, here.y'), ('another byte for the stencil', 'asuint(depth), b.x', 'asuint(depth), b.w'),
                           ('the wrong slot', 'Index(uint(-g_Push.param1 - 1.0))', 'Index(uint(-g_Push.param1))')):
            assert text.count(a) == 1, a
            rc, said = run(text.replace(a, b), d)
            print('planted (%s): %s' % (what, 'found' if rc else 'NOT FOUND'))
            bad += rc == 0
    print('ALL OK' if not bad else '%d WRONG' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
