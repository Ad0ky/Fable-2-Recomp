#!/usr/bin/env python3
"""The vertex elements of 10:10:10:2 bits the GPU reads itself (pgr3_packed_vertices; integers: port 2316).
  - render/vertex_format.cpp's PackedFormat and DecodeComponent, compiled with stand-in types: for normalised and integer, signed and
    unsigned, and each w the swizzle can ask for (its own, 0, 1), the word after its mask read as the format says is what DecodeComponent
    and the swizzle give, for every value of every component; no other swizzle is taken, and the key turns only the integers off;
  - tools/deko3d_glsl_opt.py's dk_vin (the elements out of raw words), built as C++: the same values for the same formats.
Run: python tools/tests/packed_vertices_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
sys.path.insert(0, ROOT + '/tools')
import deko3d_glsl_opt as opt  # noqa: E402
import deko3d_variant_cache as vc  # noqa: E402

cxx = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++')) if c and os.path.isfile(c)), None)
if not cxx:
    print('packed_vertices_test: no clang++ (the vectors are its): not run')
    sys.exit(0)


def source(path):
    return open(ROOT + '/' + path, encoding='utf-8').read()


def take(text, start):
    at = text.index(start)
    depth, i = 0, text.index('{', at)
    while True:
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        i += 1
        if not depth:
            return text[at:i]


vertex = source('app/src/renut_engine/gpu/render/vertex_format.cpp')
names = vc.render_formats()
raw = '\n'.join(f'  if (f == plume::RenderFormat::{n}) return {v[0]};' for n, v in vc.RAW_FORMATS.items())

PROGRAM = r'''
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t;
namespace plume { enum class RenderFormat { %(names)s }; }
#define REXCVAR_GET(name) name
static bool pgr3_packed_vertices = true, renut_packed_integer_vertices = %(integers)s;
static bool IsDeko3D() { return true; }
%(enum)s;
struct FormatInfo { u32 dwords, components; bool is_float; };
struct DeclType { u32 format = 0; bool is_signed = false, is_integer = false; u8 swizzle[4] = {0, 1, 2, 3}; };
struct HostVertexElement { u32 word_and = ~0u, word_or = 0; };
%(native)s
%(decode)s
%(packed)s
static u32 RawNumber(plume::RenderFormat f) {
%(raw)s
  return 0;
}

// The shader's helper as C++.
typedef float vec4 __attribute__((ext_vector_type(4)));
typedef float vec3_ __attribute__((ext_vector_type(3)));
typedef float vec2_ __attribute__((ext_vector_type(2)));
typedef int ivec4 __attribute__((ext_vector_type(4)));
typedef unsigned uvec4 __attribute__((ext_vector_type(4)));
typedef unsigned uint;
static vec4 mkv(uvec4 v) { return __builtin_convertvector(v, vec4); }
static vec4 mkv(ivec4 v) { return __builtin_convertvector(v, vec4); }
static vec4 mkv(float a) { return vec4{a, a, a, a}; }
static vec4 mkv(vec3_ a, float b) { return vec4{a.x, a.y, a.z, b}; }
static vec4 mkv(vec2_ a, vec2_ b) { return vec4{a.x, a.y, b.x, b.y}; }
static vec4 mkv(float a, float b, float c, float d) { return vec4{a, b, c, d}; }
static uvec4 mku(uint a, uint b, uint c, uint d) { return uvec4{a, b, c, d}; }
static ivec4 mki(int a, int b, int c, int d) { return ivec4{a, b, c, d}; }
static vec4 fma(vec4 a, vec4 b, vec4 c) { for (int i = 0; i < 4; ++i) a[i] = std::fma(a[i], b[i], c[i]); return a; }
static vec4 max(vec4 a, vec4 b) { for (int i = 0; i < 4; ++i) a[i] = std::max(a[i], b[i]); return a; }
static float uintBitsToFloat(uint v) { float f; std::memcpy(&f, &v, 4); return f; }
static vec2_ unpackHalf2x16(uint) { return vec2_{0, 0}; }
static uvec4 dk_raw0, dk_raw1, dk_raw2, dk_raw3, dk_raw4, dk_raw5, dk_raw6, dk_raw7;
#define vec4(...) mkv(__VA_ARGS__)
#define uvec4(...) mku(__VA_ARGS__)
#define ivec4(...) mki(__VA_ARGS__)
%(helper)s
#undef vec4
#undef uvec4
#undef ivec4

int main() {
  int bad = 0, taken = 0;
  const FormatInfo info{1, 4, false};
  for (u32 mode = 0; mode < 4; ++mode)
    for (u32 swizzle = 0; swizzle < 6 * 6 * 6 * 6; ++swizzle) {
      DeclType t;
      t.format = k2_10_10_10;
      t.is_signed = mode & 1, t.is_integer = mode & 2;
      for (u32 i = 0, s = swizzle; i < 4; ++i, s /= 6) t.swizzle[i] = u8(s %% 6);
      HostVertexElement host;
      const plume::RenderFormat f = PackedFormat(t, info, host);
      const bool plain = t.swizzle[0] == 0 && t.swizzle[1] == 1 && t.swizzle[2] == 2 && t.swizzle[3] >= 3;
      if ((f != plume::RenderFormat::UNKNOWN) != (plain && (!t.is_integer || renut_packed_integer_vertices))) { ++bad; continue; }
      if (f == plume::RenderFormat::UNKNOWN) continue;
      ++taken;
      const u32 number = RawNumber(f);
      if (!number) { ++bad; continue; }
      // the format as its name says
      using F = plume::RenderFormat;
      const bool is_signed = f == F::R10G10B10A2_SNORM_VERTEX || f == F::R10G10B10A2_SSCALED_VERTEX;
      const bool scaled = f == F::R10G10B10A2_SSCALED_VERTEX || f == F::R10G10B10A2_USCALED_VERTEX;
      for (u32 n = 0; n < 4096; ++n) {  // every value of x, y and z, each with every w
        const u32 x = n & 1023u, w = n >> 10, word = x | ((x * 7 + 3) & 1023u) << 10 | ((x * 5 + 1) & 1023u) << 20 | w << 30;
        const u32 host_word = (word & host.word_and) | host.word_or;
        float want[4], got[4];
        for (u32 c = 0; c < 4; ++c) {
          const u32 s = t.swizzle[c];
          want[c] = s < 4 ? DecodeComponent(word, s * 10, s == 3 ? 2 : 10, t) : s == 5 ? 1.0f : 0.0f;
          const u32 bits = c == 3 ? 2 : 10, field = host_word >> (c * 10) & ((1u << bits) - 1);
          const int value = is_signed ? int(field << (32 - bits)) >> (32 - bits) : int(field);
          const int top = is_signed ? (1 << (bits - 1)) - 1 : (1 << bits) - 1;
          got[c] = scaled ? float(value) : std::max(float(value) / float(top), -1.0f);
        }
        dk_raw0 = uvec4{0, 0, host_word, 0};
        const vec4 shader = dk_vin(0x80000000u | number | 2u << 8);
        for (u32 c = 0; c < 4; ++c)
          if (std::memcmp(&want[c], &got[c], 4) || shader[c] != want[c]) ++bad;
      }
    }
  std::printf("%%d %%d\n", taken, bad);
  return 0;
}
'''


def run(integers=True, packed=lambda s: s, helper=lambda s: s):
    body = PROGRAM % {
        'names': ', '.join(names[k] for k in sorted(names)), 'integers': 'true' if integers else 'false',
        'enum': take(vertex, 'enum VertexFormat : u32 {'), 'native': take(vertex, 'bool IsNativeSwizzle('),
        'decode': take(vertex, 'float DecodeComponent('), 'packed': packed(take(vertex, 'plume::RenderFormat PackedFormat(')), 'raw': raw,
        'helper': helper(opt._rawvin_helpers())}
    with tempfile.TemporaryDirectory() as d:
        src, exe = d + '/t.cpp', d + '/t.exe'
        open(src, 'w', encoding='utf-8').write(body)
        env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
        p = subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-static', '-ffp-contract=off', '-o', exe, src], capture_output=True, text=True, env=env)
        if p.returncode:
            print(p.stderr[:3000])
            return None
        return tuple(int(v) for v in subprocess.run([exe], capture_output=True, text=True, env=env).stdout.split())


def swap(old, new):
    def change(s):
        assert s.count(old) == 1, old
        return s.replace(old, new)
    return change


fails = 0


def check(what, got, want):
    global fails
    ok = got == want if want != 'bad' else bool(got and got[1])
    if not ok:
        fails += 1
        print('FAIL:', what, got)


check('all twelve: four kinds, three w', run(), (12, 0))
check('the key turns the integers off, and only them', run(integers=False), (6, 0))
check('planted: an unsigned integer w of 3', run(packed=swap('type.is_signed || type.is_integer ? 1u << 30', 'type.is_signed ? 1u << 30')), 'bad')
check('planted: signed and unsigned exchanged', run(packed=swap('? F::R10G10B10A2_SSCALED_VERTEX : F::R10G10B10A2_USCALED_VERTEX',
                                                                 '? F::R10G10B10A2_USCALED_VERTEX : F::R10G10B10A2_SSCALED_VERTEX')), 'bad')
check('planted: the shader normalises them', run(helper=swap('(f == 22u) ? i :', '(f == 99u) ? i :')), 'bad')
print('packed_vertices_test:', 'ok' if not fails else f'{fails} FAILED')
sys.exit(1 if fails else 0)
