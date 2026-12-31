#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_gpu1_depth_resolve_short, A/B 4323): the scene depth's resolve by a shader for D24FS8 with its stencil alone.

  1. Every one of the 2^32 values a depth can be, with several stencils: the usual shader's word (cut out of depth_resolve.hlsli) and the short one's
     (cut out of depth_resolve_f24_ps.deko3d.glsl) give the same four channels, with and without small numbers taken for 0.
  2. Every pixel up to 16,384 with offsets either way: the same texel.
  3. ResolveDepth's own choice (cut out of render/draw.cpp): the short one only for one sample, the 20e4 word and the stencil, and with the offset it
     reads; everything else gets the usual one and its push constants unchanged.
Faults planted on purpose are found.

    python tools/tests/depth_resolve_short_test.py [--step N]     (N: every Nth depth, 1 = all, about half a minute)
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu')
read = lambda *p: open(os.path.join(GPU, *p), encoding='utf-8').read().replace('\r\n', '\n')


def piece(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a) + len(end)]


usual = read('shaders', 'host', 'depth_resolve.hlsli')
short = read('shaders', 'host', 'depth_resolve_f24_ps.deko3d.glsl')
draw = read('render', 'draw.cpp')
ENCODE = piece(usual, 'uint EncodeFloat20e4(float depth)', '\n}\n')
WORD = re.search(r'const uint word = (.*?);', usual).group(1)
OUT = re.search(r'output\.words = float4\((.*)\) / 255\.0;', usual).group(1)
TEXEL = re.search(r'ivec2 texel = (.*);', short).group(1)
SHORT_WORD = re.search(r'uint word = (.*);', short).group(1)
SHORT_OUT = re.search(r'out_words = vec4\((.*)\) \* 0\.0039215688593685626983642578125;', short).group(1)
FIT = piece(draw, 'inline bool DepthResolveIsF24(', '}\n')
CHOICE = piece(draw, '  if (words) {\n    // banjo-nx (2026-12-30, banjo_gpu1_depth_resolve_short', '\n  }\n')

SRC = r'''
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <atomic>
#include <vector>
using uint = uint32_t;
static inline uint asuint(float f) { uint u; memcpy(&u, &f, 4); return u; }
static inline float asfloat(uint u) { float f; memcpy(&f, &u, 4); return f; }
// Maxwell's: min and max take the number of a pair, a float to a whole number stops at both ends and takes no number for 0
static inline float fmin_(float a, float b) { return a != a ? b : b != b ? a : a < b ? a : b; }
static inline float fmax_(float a, float b) { return a != a ? b : b != b ? a : a > b ? a : b; }
static inline uint to_uint(float f) { return !(f > 0.0f) ? 0u : f >= 4294967296.0f ? 0xFFFFFFFFu : uint(f); }
template <bool kFlush> static inline float fl(float f) { return kFlush && (asuint(f) & 0x7F800000u) == 0 ? asfloat(asuint(f) & 0x80000000u) : f; }
template <bool kFlush> struct Usual {
  static float clamp(float x, float lo, float hi) { return fmin_(fmax_(fl<kFlush>(x), lo), hi); }
@ENCODE@
  static void run(float depth, uint stencil, uint (&o)[4]) { const uint word = @WORD@; const uint b[4] = {@OUT@}; memcpy(o, b, sizeof(b)); }
};
template <bool kFlush> struct Short {
  static float min(float a, float b) { return fmin_(fl<kFlush>(a), b); }
  static uint floatBitsToUint(float f) { return asuint(f); }
  static void run(float depth, uint stencil, uint (&o)[4]) { const uint word = @SHORT_WORD@; const uint b[4] = {@SHORT_OUT@}; memcpy(o, b, sizeof(b)); }
};
template <bool kFlush> static uint64_t all(uint64_t step) {
  std::atomic<uint64_t> wrong{0}; std::vector<std::thread> t;
  for (uint64_t k = 0; k < 4; ++k) t.emplace_back([&, k] {
    uint64_t bad = 0;
    for (uint64_t i = k << 30; i < (k + 1) << 30; i += step) {
      const float d = asfloat(uint(i)); const uint s = uint(i * 2654435761u >> 11) & 0x1FFu; uint a[4], b[4];  // (a ninth bit: both take a byte)
      Usual<kFlush>::run(d, s & 0xFF, a); Short<kFlush>::run(d, s, b);
      if (memcmp(a, b, 16) != 0 && !bad++) printf("depth %08x (%g) stencil %u: %u %u %u %u, short %u %u %u %u\n", uint(i), d, s, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
    }
    wrong += bad; });
  for (std::thread &x : t) x.join();
  return wrong;
}
struct vec2 { float x, y; vec2 operator+(float f) const { return {x + f, y + f}; } };
struct ivec2 { int x, y; ivec2 operator+(ivec2 o) const { return {int(uint(x) + uint(o.x)), int(uint(y) + uint(o.y))}; } };
static ivec2 floatBitsToInt(vec2 v) { return {int(asuint(v.x)), int(asuint(v.y))}; }
struct UtilityPush { float scale[2]; float translate[2]; uint texture_index, sampler_index; float param0, param1; };
@FIT@
struct P { int id; int get() const { return id; } explicit operator bool() const { return id != 0; } };
struct State { P depth_resolve_f24_pipeline, depth_resolve_pipeline[2]; };
struct Cmd { int pipeline = 0; void setPipeline(int p) { pipeline = p; } };
static int g_counted = 0;
namespace banjo::renut_gpu { static int g_ab_off_plain = 0; static void CountShortDepthResolve() { ++g_counted; } }
static void Choose(bool words, uint32_t variant, UtilityPush &push, const State &s, Cmd *cmd) {
@CHOICE@
}
int main(int, char **argv) {
  const uint64_t step = strtoull(argv[1], nullptr, 10);
  const uint64_t wrong = all<false>(step) + all<true>(step);
  long texels = 0, off = 0, choices = 0, few = 0;
  for (int t : {0, 1, 7, -8, 480, -540, 4096, -16383}) for (int x = 0; x < 16384; ++x) {
    UtilityPush push{}; push.param0 = push.param1 = 1; push.translate[0] = float(t); push.translate[1] = float(-t); State s{{9}, {{1}, {2}}}; Cmd c;
    Choose(true, 0, push, s, &c); struct { ivec2 offset; } g_Push; memcpy(&g_Push.offset, push.scale, 8);
    const struct { vec2 xy; } gl_FragCoord{{x + 0.5f, 16383 - x + 0.5f}};
    const ivec2 texel = @TEXEL@; ++texels;
    off += c.pipeline != 9 || texel.x != x + int(push.translate[0]) || texel.y != 16383 - x + int(push.translate[1]);
  }
  for (int i = 0; i < 128; ++i) {
    const bool words = i & 1, ms = i & 2, f24 = i & 4, stencil = i & 8, there = i & 16; const int part = i >> 5 == 1 ? 4323 : i >> 5 == 2 ? 631 : 0;
    UtilityPush push{{1, 1}, {3, 4}, 5, 6, f24 ? 1.0f : 0.0f, stencil ? 1.0f : 0.0f}; const UtilityPush before = push; State s{{there ? 9 : 0}, {{1}, {2}}}; Cmd c;
    banjo::renut_gpu::g_ab_off_plain = part; const int counted = g_counted; Choose(words, ms, push, s, &c);
    const bool want = words && !ms && f24 && stencil && there && part != 4323; const int pipeline = !words ? 0 : want ? 9 : ms ? 2 : 1;
    off += c.pipeline != pipeline || g_counted - counted != want || (!want && memcmp(&push, &before, sizeof(push)) != 0) || memcmp(push.translate, before.translate, 24) != 0;
    ++choices; few += want;
  }
  printf("depths %llu twice, differ %llu; texels %ld and choices %ld (%ld short ones), wrong %ld\n", (unsigned long long)((1ull << 32) / step), (unsigned long long)wrong, texels, choices, few, off);
  return wrong || off;
}
'''


def run(tmp, name, step, **changed):
    parts = dict(ENCODE=ENCODE, WORD=WORD, OUT=OUT, TEXEL=TEXEL, SHORT_WORD=SHORT_WORD, SHORT_OUT=SHORT_OUT, FIT=FIT, CHOICE=CHOICE, **{})
    parts.update(changed)
    # the two languages' casts and names as C++
    parts['ENCODE'] = 'static ' + re.sub(r'uint\((d \* [\d.]+)\)', r'to_uint(\1f)', parts['ENCODE']).replace('1.99999988)', '1.99999988f)').replace('6.103515625e-5)', '6.103515625e-5f)').replace('0.0,', '0.0f,')
    parts['WORD'] = parts['WORD'].replace('g_Push.param0 != 0.0', 'true').replace('EncodeUnorm24(depth)', '0u')
    parts['SHORT_WORD'] = re.sub(r'uint\((depth \* [\d.]+)\)', r'to_uint(\1f)', parts['SHORT_WORD']).replace('1.99999988079071044921875)', '1.99999988079071044921875f)').replace('6.103515625e-05 ', '6.103515625e-05f ')
    parts['SHORT_OUT'] = parts['SHORT_OUT'].replace('float(', '(')
    parts['TEXEL'] = parts['TEXEL'].replace('8388607.5)', '8388607.5f)')
    src = SRC
    for k, v in parts.items():
        src = src.replace(f'@{k}@', v)
    path = os.path.join(tmp, name + '.cpp')
    open(path, 'w').write(src)
    cxx = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    exe = os.path.join(tmp, name + '.exe')
    r = subprocess.run([cxx, '-std=c++20', '-O2', '-ffp-contract=off', '-w', '-o', exe, path], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f'{name} does not compile:\n{r.stderr[:3000]}')
    r = subprocess.run([exe, str(step)], capture_output=True, text=True)
    return r.returncode, r.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--step', type=int, default=1)
    a = ap.parse_args()
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        code, out = run(tmp, 'all', a.step)
        print(out.strip())
        bad += code != 0
        # what the arithmetic is given: the constant the channels are multiplied by, the values fetched, the untouched depth
        for what, ok in (('1/255', '* 0.0039215688593685626983642578125;' in short), ('the depth as it is', 'out_depth = depth;' in short and 'output.depth = depth;' in usual),
                         ('the float form', 'layout(location = 0) out float out_depth;\nlayout(location = 1) out vec4 out_words;' in short),
                         ('nothing is written twice to the pipeline', draw.count('depth_resolve_f24_pipeline.get()') == 1)):
            bad += not ok
            print(('ok    ' if ok else 'FAIL  ') + what)
        faults = [
            ('one that is no number taken for a large one', dict(SHORT_WORD='!(depth < 6.103515625e-05 ) ? floatBitsToUint(min(depth, 1.99999988079071044921875)) >> 3u : uint(depth * 17179869184.0)')),
            ('the small ones left out', dict(SHORT_WORD='floatBitsToUint(min(depth, 1.99999988079071044921875)) >> 3u')),
            ('no upper end', dict(SHORT_WORD=SHORT_WORD.replace('min(depth, 1.99999988079071044921875)', 'depth'))),
            ('another shift', dict(SHORT_OUT=SHORT_OUT.replace('>> 16u', '>> 15u'))),
            ('the pixel rounded up', dict(TEXEL=TEXEL.replace('8388607.5', '8388608.5'))),
            ('a D24S8 target too', dict(FIT=FIT.replace('push.param0 != 0.0f', 'true'))),
            ('a multisampled one too', dict(FIT=FIT.replace('variant == 0', 'true'))),
            ('the offset with its high bits', dict(CHOICE=CHOICE.replace('int32_t(push.translate[1]) - 0x4B000000', 'int32_t(push.translate[1])'))),
            ("the A/B's number not asked", dict(CHOICE=CHOICE.replace(' && banjo::renut_gpu::g_ab_off_plain != 4323', ''))),
        ]
        found = 0
        for i, (what, change) in enumerate(faults):
            (key, text), = change.items()
            assert text != globals()[key], what
            ok = run(tmp, f'fault{i}', 251, **change)[0] == 1
            found += ok
            if not ok:
                print('FAIL  not found:', what)
        bad += found != len(faults)
        print(f'planted faults found: {found} of {len(faults)}')
    print('depth_resolve_short_test:', 'FAILED' if bad else 'ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
