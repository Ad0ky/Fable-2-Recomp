#!/usr/bin/env python3
"""Port 2631: a depth view without multisampling over a 2x or 4x depth target's samples (render/depth_samples_rule.h, and the shader's own
SampleOfView out of shaders/host/depth_resolve.hlsli), against a model of the EDRAM: 2,048 tiles of 80x16 samples, each holding who wrote it (the
target's pixel and sample). For every pixel of the view the word at its place has to be the one the shader reads, at 1, 2, 4 and 8 samples a pixel of
this machine; views of another base or another number of tiles a row have to be refused, and the model has to show why. The order of the writes and
the rectangle's reach by their own models. Then planted mistakes, in the rules' text and in the shader's, which have to be seen; and the places
in the renderer that call them."""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu')
bad = 0


def check(ok, what):
    global bad
    bad += not ok
    print(('ok      ' if ok else 'FAILED  ') + what)


def read(*path):
    return open(os.path.join(GPU, *path), encoding='utf-8').read()


RULE, COUNTS, HLSL = read('render', 'depth_samples_rule.h'), read('render', 'sample_count_rule.h'), read('shaders', 'host', 'depth_resolve.hlsli')
m = re.search(r'(?ms)^uint2 SampleOfView\(.*?^}\n', HLSL)
check(bool(m), "the shader's function is found")
SHADER = m.group(0)

SRC = r'''
#include <cstdint>
#include <cstdio>
#include <vector>
%(rule)s
%(counts)s
typedef uint32_t uint;
struct uint2 { uint x, y; uint2(uint a, uint b) : x(a), y(b) {} };
#define out
%(shader)s
#undef out
using namespace renut::gpu;
struct Word { int x = -1, y = -1, s = -1; bool operator==(const Word &) const = default; };
static uint32_t g_seed = 12345;
static uint32_t Rnd(uint32_t n) { g_seed = g_seed * 1664525u + 1013904223u; return (g_seed >> 8) %% n; }
static uint32_t wrong = 0, pixels = 0, refused = 0, needless = 0, views = 0;
static std::vector<Word> edram(2048 * 80 * 16);
static uint32_t Place(uint32_t base, uint32_t columns, uint32_t X, uint32_t Y) { return ((base + Y / 16 * columns + X / 80) & 2047) * 1280 + (Y & 15) * 80 + X %% 80; }
int main() {
  for (int round = 0; round < 30; ++round) {
    const uint32_t msaa = 1 + Rnd(2), ax = msaa == 2 ? 2 : 1, pitch = 80 * (1 + Rnd(8)) / ax - Rnd(3) * 4, height = 8 * (2 + Rnd(24)), base = Rnd(1200);
    const uint32_t columns = (pitch * ax + 79) / 80;
    if (columns * ((height * 2 + 15) / 16) > 2048 - base) continue;
    for (Word &w : edram) w = {};
    for (uint32_t y = 0; y < height; ++y) for (uint32_t x = 0; x < pitch; ++x) for (uint32_t s = 0; s < 2 * ax; ++s)
      edram[Place(base, columns, x * ax + (ax == 2 ? s & 1 : 0), y * 2 + (ax == 2 ? s >> 1 : s))] = {int(x), int(y), int(s)};
    for (int v = 0; v < 12; ++v) {
      const uint32_t vpitch = v < 4 ? pitch * ax : v < 8 ? pitch * ax + Rnd(5) * 4 : 40 * (1 + Rnd(18)), vbase = v == 11 ? base + 1 + Rnd(3) : base;
      const bool over = DepthViewOverSamples(vbase, vpitch, base, pitch, msaa);
      const uint32_t vcolumns = (vpitch + 79) / 80, vw = vpitch < pitch * ax ? vpitch : pitch * ax, vh = height * 2;
      ++views;
      if (!SamplesHoldRect(0, 0, int(vw), int(vh), pitch, height, msaa) || SamplesHoldRect(0, 0, int(pitch * ax) + 1, 8, pitch, height, msaa) ||
          SamplesHoldRect(0, 0, 8, int(vh) + 1, pitch, height, msaa) || SamplesHoldRect(4, 4, 4, 8, pitch, height, msaa) || SamplesHoldRect(-1, 0, 8, 8, pitch, height, msaa))
        ++wrong;
      uint32_t differ = 0;
      for (uint32_t host : {1u, 2u, 4u, 8u}) {
        if (msaa == 1 && host == 4) continue;  // (TargetSamples: never)
        if (!over && host != 2 * ax) continue;  // (once is enough to show why)
        for (uint32_t Y = 0; Y < vh && differ < 100; ++Y) for (uint32_t X = 0; X < vw; ++X) {
          const Word &there = edram[Place(vbase, vcolumns, X, Y)];
          uint sample = 99;
          const uint2 at = SampleOfView(uint2(X, Y), ax - 1, host, sample);
          bool same = int(at.x) == there.x && int(at.y) == there.y && sample < host;
          const uint32_t guest = msaa == 2 ? 4 : 2;
          if (host == 8) same = same && int(GuestSampleOf8(sample, guest)) == there.s;
          else if (host == guest) same = same && int(sample) == there.s;
          else if (host == 2) same = same && int(sample) == there.s >> 1;  // two for four: the diagonal's, the one of the row
          ++pixels;
          differ += !same;
        }
      }
      if (over) wrong += differ;
      else { ++refused; needless += differ == 0 && vh > 16; }
    }
    if (DepthViewOverSamples(base, pitch * ax, base, pitch, 0) || DepthViewOverSamples(base, pitch * ax, base, pitch, 3) || DepthViewOverSamples(base, 0, base, 0, 1) || DepthViewOverSamples(2048, 80, 2048, 80, 1))
      ++wrong;
  }
  // The order of the writes: a history of writes through the view and into the target, and who wrote the EDRAM last.
  for (int round = 0; round < 20000; ++round) {
    uint64_t seq = 10 + Rnd(5), vw = 0, vo = 0, tw = 0, to = 0;
    int last = 0;  // nobody
    for (uint32_t n = Rnd(5); n; --n) { ++seq; if (Rnd(2)) ++vw, vo = seq, last = 1; else ++tw, to = seq, last = 2; }
    if (SamplesAreNewer(vw, vo, tw, to) != (last == 2)) ++wrong;
  }
  std::printf("%%s views %%u pixels %%u refused %%u wrong %%u needless %%u\n", wrong || needless ? "BAD" : "GOOD", views, pixels, refused, wrong, needless);
}
'''
clang = shutil.which('clang++')
if not clang:
    print('note: no clang++ here, nothing was run')
    sys.exit(1 if bad else 0)
strip = lambda t: t.replace('#pragma once', '')
with tempfile.TemporaryDirectory() as tmp:
    def run(rule=RULE, shader=SHADER):
        with open(tmp + '/t.cpp', 'w', newline='\n') as f:
            f.write(SRC % {'rule': strip(rule), 'counts': strip(COUNTS), 'shader': re.sub(r'\bout uint\b', 'uint &', shader).replace('const uint2', 'const uint2')})
        r = subprocess.run([clang, '-std=c++20', '-O2', '-static', tmp + '/t.cpp', '-o', tmp + '/t.exe'], capture_output=True, text=True)
        return subprocess.run([tmp + '/t.exe'], capture_output=True, text=True).stdout if r.returncode == 0 else 'NOT COMPILED ' + r.stderr[:600]
    said = run()
    check(said.startswith('GOOD'), 'the rules and the shader against the EDRAM: ' + said.strip())
    for what, a, b in (('another row length taken', '(view_pitch + 79) / 80 == (pitch * SamplesAcross(msaa) + 79) / 80', 'view_pitch >= pitch'),
                       ('the pitches in pixels, not in tiles', '(view_pitch + 79) / 80 == (pitch * SamplesAcross(msaa) + 79) / 80', 'view_pitch == pitch'),
                       ('the base left out', 'view_base == base && ', ''), ('half the rows', 'uint64_t(height) * 2', 'uint64_t(height)'),
                       ('no order', '(view_writes == 0 || order > view_order)', 'true'), ('the view never to have been written', '|| order > view_order', ''),
                       ('a target never written', 'writes != 0 && (', '(')):
        assert RULE.count(a) >= 1, what
        said = run(rule=RULE.replace(a, b))
        check(said.startswith('BAD'), 'planted in the rules, seen: ' + what + ('' if said.startswith('BAD') else ': ' + said))
    for what, a, b in (('the sample of the column', 'view.y & 1u', 'view.x & 1u'), ('across and down swapped', 'place.x | (place.y << 1)', 'place.y | (place.x << 1)'),
                       ('the pixel not halved', 'view.y >> 1)', 'view.y)'), ('eight samples: another table', '0x2103u', '0x3103u'), ('two samples: always the first', 'host == 2u ? place.y', 'host == 2u ? 0u'),
                       ('4x read as 2x', 'view.x >> across', 'view.x')):
        assert SHADER.count(a) == 1, what
        said = run(shader=SHADER.replace(a, b))
        check(said.startswith('BAD'), 'planted in the shader, seen: ' + what + ('' if said.startswith('BAD') else ': ' + said))

draw, surfaces, cmake, video = read('render', 'draw.cpp'), read('render', 'surfaces.cpp'), read('gpu.cmake'), read('backend', 'video.cpp')
part = draw[draw.index('[[gnu::noinline]] static void ResolveDepthPartLocked('):draw.index('static bool ResolveColourPartLocked(')]
check(part.index('DepthSamplesUnderLocked(') < part.index('ResolveSignature(surface, src'), "the samples are asked for in front of the view's own resolve")
check('SamplesAreNewer(view->writes, view->write_seq, s->writes, s->write_seq)' in surfaces and 'SamplesHoldRect(x1, y1, x2, y2, s->width, s->height,' in surfaces and
      'DepthViewOverSamples(uint32_t(own) & 0xFFFu,' in surfaces, 'the renderer asks the three rules')
check('push.scale[0] = float(across - 1);' in draw and 'push.scale[1] = float(uint32_t(under->samples));' in draw, 'the shader gets what it is tested with')
for stem in ('depth_samples_ps', 'depth_samples_ms_ps'):
    check('renut_host_shader(${TARGET} %s ps_6_0)' % stem in cmake and video.count('host_shaders/%s.' % stem) == 3 and '#define DEPTH_RESOLVE_SAMPLES 1' in read('shaders', 'host', stem + '.hlsl'),
          stem + ' is built for the three back ends')
print('depth_samples_rule_test: ' + ('%d FAILED' % bad if bad else 'all hold'))
sys.exit(1 if bad else 0)
