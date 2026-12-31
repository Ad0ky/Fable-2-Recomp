#!/usr/bin/env python3
"""Port 2335 (td-nx): what a resolve of a 7e3 target into an unsigned texture, or one with an exponent bias, stores: the host shader
shaders/host/s4ep2_resolve_7e3_ps.hlsl, its text built as C++, with the factor of render/resolve_range_rule.h, against the console's steps
(held in EDRAM as 7e3 with a 2-bit alpha's range, times 2^bias, into the texture's range). Also that a call with param1 0 or 1 does what it did.
Run: python tools/tests/resolve_range_test.py [--mutants]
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
    print('resolve_range_test: no clang++ (the vectors are its): not run')
    sys.exit(0)


def read(path):
    return open(ROOT + path, encoding='utf-8').read()


PROGRAM = r'''
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
%s
typedef unsigned uint;
typedef float float2 __attribute__((ext_vector_type(2)));
typedef float float3 __attribute__((ext_vector_type(3)));
typedef float float4 __attribute__((ext_vector_type(4)));
struct bool3 { bool x, y, z; };
struct int3 { int x, y, z; };
static float sat(float v) { return std::isnan(v) ? 0.0f : std::clamp(v, 0.0f, 1.0f); }
static float saturate(float v) { return sat(v); }
static float4 saturate(float4 v) { return float4{sat(v.x), sat(v.y), sat(v.z), sat(v.w)}; }
static bool hl_isnan(float v) { return std::isnan(v); }
static bool3 hl_isnan(float3 v) { return {std::isnan(v.x), std::isnan(v.y), std::isnan(v.z)}; }
static float select(bool c, float a, float b) { return c ? a : b; }
static float3 select(bool3 c, float3 a, float3 b) { return float3{c.x ? a.x : b.x, c.y ? a.y : b.y, c.z ? a.z : b.z}; }
static float3 hl_clamp(float3 v, float a, float b) { return float3{std::clamp(v.x, a, b), std::clamp(v.y, a, b), std::clamp(v.z, a, b)}; }
static float4 f4(float3 a, float b) { return float4{a.x, a.y, a.z, b}; }
static float hl_abs(float v) { return std::fabs(v); }
struct Texture { float4 texel; float4 Load(int3) const { return texel; } } g_Textures[1];
struct { float2 translate; float param0, param1; uint textureIndex; } g_Push;
#define NonUniformResourceIndex(i) 0
%s
int main() {
  using renut::gpu::Resolve7e3After;
  using renut::gpu::UnsignedFractionTexture;
  const float inf = std::numeric_limits<float>::infinity(), nan = std::nanf("");
  const float values[] = {0.0f, 0.25f, 0.5f, 0.999f, 1.0f, 1.5f, 4.0f, 15.9f, 31.875f, 32.0f, 500.0f, -0.5f, -40.0f, inf, -inf, nan};
  int bad = 0, seen = 0;
  // the texture formats whose texels the console holds as unsigned fractions, by hand from the format list (no more, no less)
  for (uint f = 0; f < 64; ++f) {
    const bool fraction = (f >= 2 && f <= 10) || (f >= 14 && f <= 17) || f == 50 || (f >= 54 && f <= 56);
    if (UnsignedFractionTexture(f) != fraction)
      ++bad;
  }
  for (uint format : {6u, 7u, 62u, 32u})
    for (int bias = -5; bias <= 5; ++bias) {
      const float after = Resolve7e3After(true, format, bias);
      const bool fraction = format == 6 || format == 7;
      if (Resolve7e3After(false, format, bias) != 0.0f || (after != 0.0f) != (fraction || bias != 0)) {
        ++bad;
        continue;
      }
      for (float before : {1.0f, 0.25f})  // the target's own bias, when its image does not hold it
        for (float r : values)
          for (float a : values) {
            g_Textures[0].texel = float4{r, 0.5f, r * 0.5f, a};
            g_Push = {float2{0, 0}, before, after == 0.0f ? 1.0f : after, 0};
            const float4 got = shade(float4{0, 0, 0, 1});
            const auto stored = [&](float v, bool alpha) {
              const float in_edram = std::isnan(v) ? 0.0f : std::clamp(alpha ? v : v * before, 0.0f, alpha ? 1.0f : 31.875f);
              const float out = std::ldexp(in_edram, bias);
              return fraction ? std::clamp(out, 0.0f, 1.0f) : out;
            };
            ++seen;
            if (got.x != stored(r, false) || got.y != stored(0.5f, false) || got.z != stored(r * 0.5f, false) || got.w != stored(a, true))
              ++bad;
            if (bias == 0 && !fraction) {  // port 322's own calls: the same with 0 (a push left empty) and 1
              g_Push.param1 = 0.0f;
              const float4 none = shade(float4{0, 0, 0, 1});
              if (none.x != got.x || none.w != got.w)
                ++bad;
            }
          }
    }
  if (Resolve7e3After(true, 6, 99) != 0.0f)
    ++bad;
  std::printf("%%d resolves, %%d wrong\n", seen, bad);
  return bad != 0 || seen != 22528;
}
'''


def run(shader, rule):
    text = shader[shader.index('float4 main('):].replace(' : SV_Position', '').replace(' : SV_Target0', '').replace('float4 main(', 'static float4 shade(')
    text = re.sub(r'(?<![\w.])(\d+\.\d+)(?![\w.])', r'\1f', text)
    text = text.replace('const int2 texel = int2(position.xy) + int2(g_Push.translate);', '').replace('int3(texel, 0)', 'int3{0, 0, 0}')
    text = text.replace('float3(0.0f, 0.0f, 0.0f)', 'float3{0, 0, 0}').replace('float4(', 'f4(').replace('clamp(', 'hl_clamp(').replace('abs(', 'hl_abs(').replace('isnan(', 'hl_isnan(')
    text = text.replace('static f4(', 'static float4 (').replace('shade(float4 position', 'shade(float4')
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.cpp', 'w').write(PROGRAM % (rule.replace('#pragma once', ''), text))
        env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
        built = subprocess.run([cxx, '-std=c++20', '-O1', '-static', d + '/t.cpp', '-o', d + '/t.exe'], capture_output=True, text=True, env=env)
        if built.returncode:
            return 2, built.stderr[:1500]
        done = subprocess.run([d + '/t.exe'], capture_output=True, text=True)
        return done.returncode, done.stdout.strip()


shader, rule = read('shaders/host/s4ep2_resolve_7e3_ps.hlsl'), read('render/resolve_range_rule.h')
draw = read('render/draw.cpp')
code, text = run(shader, rule)
print(text)
fails = [] if code == 0 else ['the shader against the console: ' + text]
if '!(TdResolve7e3RangeOn() && TdResolveAfter(s, d, 0) != 0.0f)' not in draw[draw.index('bool ColourLeavesLocked('):][:2400]:
    fails.append('the colour hand-over takes such a resolve')
if fails == [] and '--mutants' in sys.argv:
    for what, old, new, where in (
            ('the bias before the clamp', 'clamp(rgb, 0.0, 31.875)', 'clamp(rgb * abs(g_Push.param1), 0.0, 31.875)', 'shader'),
            ('no saturate', 'g_Push.param1 < 0.0 ?', 'g_Push.param1 < -99.0 ?', 'shader'),
            ('an empty push is black', 'g_Push.param1 == 0.0 ? 1.0 :', 'g_Push.param1 == 9.0 ? 1.0 :', 'shader'),
            ('7e3 textures saturated', 'case 56:', 'case 56: case 62:', 'rule'),
            ('8_8_8_8 forgotten', 'case 6: ', '', 'rule'),
            ('unbiased ones into a float texture drawn', ': exp_bias != 0 ? scale : 0.0f', ': scale', 'rule')):
        a, b = shader, rule
        if where == 'shader':
            assert old in a, what
            a = a.replace(old, new)
        else:
            assert old in b, what
            b = b.replace(old, new)
        got = run(a, b)
        print(f'planted: {what}: {"found" if got[0] == 1 else "NOT FOUND " + got[1]}')
        if got[0] != 1:
            fails.append('planted, not found: ' + what)
for f in fails:
    print('FAILED:', f)
print('resolve_range_test:', 'FAILED' if fails else 'ok')
sys.exit(1 if fails else 0)
