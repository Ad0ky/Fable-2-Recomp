#!/usr/bin/env python3
"""Port 2321: one EDRAM view's pixels read through another where one side is a 32_FLOAT target: shaders/host/s4ep2_view_bits_ps.hlsl, its
text built as C++, in the mode render/view_bits_rule.h gives, against render/edram_word.h's PackEdram32 and UnpackEdram32 (the words as the console
holds them): the words a view of each layout can hold, all values of every component. Pairs without a mode are the ones both sides lack.
Run: python tools/tests/view_bits_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/') + '/app/src/renut_engine/gpu/'
cxx = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++')) if c and os.path.isfile(c)), None)
if not cxx:
    print('view_bits_test: no clang++ (the vectors are its): not run')
    sys.exit(0)


def read(path):
    return open(ROOT + path, encoding='utf-8').read()


def take(text, start):
    at = text.index(start)
    depth, i = 0, text.index('{', at)
    while True:
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        i += 1
        if not depth:
            return text[at:i]


draw, shader, rule = read('render/edram_word.h'), read('shaders/host/s4ep2_view_bits_ps.hlsl'), read('render/view_bits_rule.h')
shader = shader[shader.index('uint Encode7e3U('):].replace(' : SV_Position', '').replace(' : SV_Target0', '').replace('float4 main(', 'float4 shade(')
shader = re.sub(r'(?<![\w.])(\d+\.\d+)(?![\w.])', r'\1f', shader)
host = '\n'.join(take(draw, s) for s in ('inline uint32_t Encode7e3Channel(', 'inline float Decode7e3Channel(', 'inline uint32_t PackEdram32(', 'inline void UnpackEdram32('))

PROGRAM = r'''
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
%s
%s
typedef unsigned uint;
typedef float float2 __attribute__((ext_vector_type(2)));
typedef float float3 __attribute__((ext_vector_type(3)));
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int2 __attribute__((ext_vector_type(2)));
typedef int int3 __attribute__((ext_vector_type(3)));
typedef unsigned uint3 __attribute__((ext_vector_type(3)));
typedef unsigned uint4 __attribute__((ext_vector_type(4)));
static float4 f4(float a, float b, float c, float d) { return float4{a, b, c, d}; }
static float4 f4(float3 a, float b) { return float4{a.x, a.y, a.z, b}; }
static uint4 u4(float4 v) { return __builtin_convertvector(v, uint4); }
static uint3 u3(float3 v) { return __builtin_convertvector(v, uint3); }
static uint3 u3(uint a, uint b, uint c) { return uint3{a, b, c}; }
static int2 i2(float2 v) { return __builtin_convertvector(v, int2); }
static int3 i3(int2 a, int b) { return int3{a.x, a.y, b}; }
template <class T> static T each(T v, float (*f)(float)) { for (unsigned i = 0; i < sizeof(T) / 4 && i < __builtin_vectorelements(T); ++i) v[i] = f(v[i]); return v; }
static float sat(float v) { return std::isnan(v) ? 0.0f : std::clamp(v, 0.0f, 1.0f); }
static float even(float v) { return std::nearbyint(v); }  // (HLSL's round: to even; no x.5 comes out of these widths)
static float hl_saturate(float v) { return sat(v); }
static float3 hl_saturate(float3 v) { return each(v, sat); }
static float4 hl_saturate(float4 v) { return each(v, sat); }
static float hl_round(float v) { return even(v); }
static float3 hl_round(float3 v) { return each(v, even); }
static float4 hl_round(float4 v) { return each(v, even); }
static float hl_clamp(float v, float a, float b) { return std::clamp(v, a, b); }
static float hl_floor(float v) { return std::floor(v); }
static uint hl_min(uint a, uint b) { return std::min(a, b); }
static uint asuint(float v) { return std::bit_cast<uint>(v); }
static float asfloat(uint v) { return std::bit_cast<float>(v); }
struct Texture { float4 texel; float4 Load(int3) const { return texel; } } g_Textures[1];
struct { float2 translate; float param0, param1; uint textureIndex; } g_Push;
#define NonUniformResourceIndex(i) 0
#define saturate hl_saturate
#define round hl_round
#define clamp hl_clamp
#define floor hl_floor
#define min hl_min
#define float4(...) f4(__VA_ARGS__)
#define uint4(...) u4(__VA_ARGS__)
#define uint3(...) u3(__VA_ARGS__)
#define int2(...) i2(__VA_ARGS__)
#define int3(...) i3(__VA_ARGS__)
%s
#undef saturate
#undef round
#undef clamp
#undef floor
#undef min
#undef float4
#undef uint4
#undef uint3
#undef int2
#undef int3
static void Hold(int kind, uint32_t word, float out[4]) {  // the picture a target of that layout has for the word
  if (kind == 4) out[0] = asfloat(word), out[1] = out[2] = 0.0f, out[3] = 1.0f;
  else UnpackEdram32(kind, word, out);
}
int main() {
  using namespace renut::gpu;
  std::mt19937 rng(2321);
  int pairs = 0, bad = 0;
  for (int drawn : {0, 2, 3, 4})
    for (int read : {0, 2, 3, 4}) {
      const int mode = ViewBitsMode(drawn, read);
      if (!mode) { bad += (drawn == 4) != (read == 4) && !(drawn == 4 && read == 3); continue; }
      ++pairs;
      for (uint32_t n = 0; n < 400000; ++n) {
        uint32_t word = n < 4096 ? n * 0x00100401u : rng();
        if (drawn == 4 || read == 4)
          if ((word >> 23 & 255) == 255 || (word >> 23 & 255) == 0) word ^= 0x01000000u;  // (a NaN or denormal: this machine's own rules)
        float held[4], want[4];
        Hold(drawn, word, held), Hold(read, word, want);
        g_Textures[0].texel = float4{held[0], held[1], held[2], held[3]};
        g_Push.param0 = float(mode), g_Push.param1 = 1.0f;
        const float4 got = shade(float4{0.5f, 0.5f, 0, 1});
        for (int i = 0; i < 4; ++i)
          if (std::bit_cast<uint32_t>(float(got[i])) != std::bit_cast<uint32_t>(want[i])) { ++bad; break; }
      }
    }
  std::printf("%%d %%d\n", pairs, bad);
}
'''


def run(shader):
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.cpp', 'w', encoding='utf-8').write(PROGRAM % (rule.replace('#pragma once', ''), host, shader))
        env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
        p = subprocess.run([cxx, '-std=c++20', '-O2', '-w', '-static', '-o', d + '/t.exe', d + '/t.cpp'], capture_output=True, text=True, env=env)
        if p.returncode:
            print(p.stderr[:3000])
            return None
        return tuple(int(v) for v in subprocess.run([d + '/t.exe'], capture_output=True, text=True, env=env).stdout.split())


fails = []
if (got := run(shader)) != (5, 0):
    fails.append(f'five pairs, none wrong: {got}')
for old, new in (('v10.g << 10u', 'v10.g << 11u'), ('float(f >> 30u) / 3.0f', 'float(f >> 30u) / 4.0f')):
    assert shader.count(old) == 1, old
    got = run(shader.replace(old, new))
    if not got or not got[1]:
        fails.append(f'planted ({new}) not found')
print('view_bits_test:', '; '.join(fails) or 'ok')
sys.exit(1 if fails else 0)
