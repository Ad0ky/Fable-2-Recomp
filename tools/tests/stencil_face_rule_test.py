#!/usr/bin/env python3
"""Port 2234 (fh2-recompiled's aa46c72b5, 2026-12-30): which face's stencil state a draw takes. render/pipeline.cpp's own lines and
render/stencil_face_rule.h, compiled with stand-in types, against a model of what the Xenos does to one pixel of each kind of draw, over
random draws; then planted mistakes, each of which must be found.
    python tools/tests/stencil_face_rule_test.py
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CXX = os.path.join(os.environ.get('LLVM_BIN', r'C:\devkitPro\msys2\clang64\bin'), 'clang++.exe')
G = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render')


def read(name):
    with open(os.path.join(G, name), encoding='utf-8') as f:
        return f.read()


def between(text, first, last):
    a = text.index(first)
    return text[a:text.index(last, a)]


rule, pipeline, draw = read('stencil_face_rule.h'), read('pipeline.cpp'), read('draw.cpp')
build = between(pipeline, '  const u32 dc = DepthControlForFaces(', '    // sasrt-nx (2026-11-11, port 82; its GPU list')
start = draw.index('  key.depth_control = depth_words')
make = draw[start:draw.index(';', start) + 1]
bit = re.search(r"  if \(StencilFacesOn\(\)\)\n    key\.mode_control \|= [^;]*;", draw).group(0)
cull = re.search(r"    key\.mode_control &= ~3u;", draw).group(0)

PROGRAM = r'''
#include <cstdint>
#include <cstdio>
#include <random>
using u32 = uint32_t;
RULE
using namespace renut::gpu;
namespace plume { enum class RenderFormat { UNKNOWN, D24 }; }
#define REXCVAR_GET(x) x
static bool renut_depth_write_needs_test = true;
static bool PipelineWritesDepth(u32 dc, bool) { return dc & 4; }  // port 2318: its own test's
struct ShaderCacheEntry { u32 shaderFlags = 0; }; constexpr u32 kShaderFlagPixelDepth = 2;  // port 2279
bool g_on = true;
bool StencilFacesOn() { return g_on; }
u32 ConvertCompareFunction(u32 v) { return v; }
u32 ConvertStencilOp(u32 v) { return v; }
struct Face { u32 compareFunction = 0, failOp = 0, passOp = 0, depthFailOp = 0; };
struct Desc { bool pixelShaderDepth = false, depthEnabled = false, depthWriteEnabled = false, stencilEnabled = false; u32 depthFunction = 0, stencilReference = 0,
              stencilReadMask = 0, stencilWriteMask = 0; Face stencilFrontFace, stencilBackFace; };
struct Key { const void *pixel_shader = nullptr; plume::RenderFormat depth_format = plume::RenderFormat::D24; u32 depth_control = 0, stencil_ref_mask = 0, stencil_ref_mask_bf = 0, mode_control = 0; };
struct Cp { u32 DepthControl; };
enum { kRectangleList = 8 };
Key MakeKey(u32 primitive, u32 depth_control, u32 ref, u32 ref_bf, u32 mode) {
  Key key;
  const Cp cp{depth_control};
  const bool depth_words = true;
MAKE
  key.stencil_ref_mask = ref;
  key.stencil_ref_mask_bf = ref_bf;
  key.mode_control = mode & 7u;
BIT
  if (primitive == kRectangleList) {
CULL
  }
  return key;
}
Desc Build(const Key &key) {
  Desc desc;
BUILD
  }
  return desc;
}
u32 Pack(const Face &f) { return f.compareFunction | f.failOp << 3 | f.passOp << 6 | f.depthFailOp << 9; }
int main() {
  std::mt19937 rnd(2234);
  static const u32 kPrimitives[] = {1, 2, 3, 4, 5, 6, 8, 12, 13, 17, 18};
  long bad = 0, two = 0, limits = 0;
  for (int i = 0; i < 400000; ++i) {
    const u32 primitive = kPrimitives[rnd() % 11], dc = rnd(), mode = rnd() & 7u;
    u32 ref = rnd() & 0xFFFFFFu, bf = rnd() & 0xFFFFFFu;
    if (rnd() % 4 == 0) ref &= 0xFFFFu;
    if (rnd() % 4 == 0) bf &= 0xFFFFu;
    const Desc d = Build(MakeKey(primitive, dc, ref, bf, mode));
    // The Xenos: polygons alone have a back face and are culled; what is not a polygon is front whichever way the host's triangles run.
    const bool polygon = primitive == 4 || primitive == 5 || primitive == 6 || primitive == 13 || primitive == 17 || primitive == 18;
    if (d.stencilEnabled != bool(dc & 1) || !(dc & 1)) { bad += d.stencilEnabled != bool(dc & 1); continue; }
    const bool front_drawn = !polygon || !(mode & 1), back_drawn = polygon && !(mode & 2);
    const bool own = polygon && (dc & 0x80);
    two += own;
    const u32 front = (dc >> 8) & 0xFFF, back = own ? dc >> 20 : front;
    if (Pack(d.stencilFrontFace) != front) ++bad;          // the host's front triangles of any draw
    if (Pack(d.stencilBackFace) != back) ++bad;            // and its back ones
    const u32 words = d.stencilReference | d.stencilReadMask << 8 | d.stencilWriteMask << 16;
    if (own && back_drawn && !front_drawn) {
      const bool kept_front = !(ref >> 16) && (bf >> 16);  // taken for a draw that writes no stencil: it must not write
      limits += kept_front;
      if (words != (kept_front ? ref : bf)) ++bad;
    } else if (words != ref) ++bad;
    if (!(ref >> 16) && d.stencilWriteMask) ++bad;
  }
  // The key of a draw this port is not about is the one it was (saved pipeline lists).
  for (u32 p : kPrimitives)
    for (u32 dc : {0u, 0x80u, 0x1u, 0x700771u})
      if (MakeKey(p, dc, 1, 2, 4).mode_control != 4u) ++bad;
  g_on = false;
  const Desc off = Build(MakeKey(8, 0x087005F1, 1, 2, 1));
  if (off.stencilBackFace.compareFunction != 7 || off.stencilReference != 1) ++bad;
  g_on = true;
  const Desc fh2 = Build(MakeKey(8, 0x087005F1, 1, 2, 1));  // the back face's ALWAYS must not let the rectangle over the windows
  if (fh2.stencilBackFace.compareFunction != 5 || fh2.stencilReference != 1) ++bad;
  if (!two || !limits) ++bad;
  std::printf("%ld\n", bad);
  return bad != 0;
}
'''


def run(folder, name, texts):
    r, b, m, t, c = texts
    source = (PROGRAM.replace('RULE', r.replace('#pragma once', '')).replace('MAKE', m).replace('BIT', t).replace('CULL', c).replace('BUILD', b))
    cpp, exe = os.path.join(folder, name + '.cpp'), os.path.join(folder, name + '.exe')
    with open(cpp, 'w', encoding='utf-8') as f:
        f.write(source)
    env = dict(os.environ, PATH=os.path.dirname(CXX) + os.pathsep + os.environ['PATH'])
    made = subprocess.run([CXX, '-std=c++20', '-O1', '-static', cpp, '-o', exe], capture_output=True, text=True, env=env)
    if made.returncode:
        return None, made.stderr
    ran = subprocess.run([exe], capture_output=True, text=True, env=env)
    return ran.returncode == 0, ran.stdout


PLANTED = [
    ('rectangles have a back face', 0, 'primitive == 8u || ', ''),
    ('line strips have a back face', 0, 'primitive == 3u || ', ''),
    ('quad lists have none', 0, 'primitive == 12u);', 'primitive == 13u);'),
    ('the bit without the two-sided test', 0, '(depth_control & (kTwoSidedStencil | 1u)) == (kTwoSidedStencil | 1u) && !HasBackFace(primitive)', '!HasBackFace(primitive)'),
    ("the back's reference where the back is culled", 0, '(mode_control & 3u) != 1u', '(mode_control & 3u) != 2u'),
    ("the back's reference with both faces drawn", 0, '(mode_control & 3u) != 1u', '(mode_control & 3u) == 2u'),
    ("the back's reference without the two-sided test", 0, '!(depth_control & kTwoSidedStencil) || ', ''),
    ('writes where the renderer was told of none', 0, 'if (!(ref_mask & 0xFF0000u) && (ref_mask_back & 0xFF0000u))\n    return ref_mask;', ''),
    ("the pipeline reads the game's word", 1, 'DepthControlForFaces(key.depth_control, key.mode_control)', 'key.depth_control'),
    ('the masks from the front word', 1, '(stencil_ref_mask >> 8)', '(key.stencil_ref_mask >> 8)'),
    ('the switch does nothing', 3, 'if (StencilFacesOn())\n', ''),
]


def main():
    if not os.path.exists(CXX):
        print('SKIPPED: no %s' % CXX)
        return 0
    failed = 0
    texts = [rule, build, make, bit, cull]
    with tempfile.TemporaryDirectory() as folder:
        good, out = run(folder, 'good', texts)
        print(('ok   ' if good else 'FAIL ') + 'the lines against the model: ' + out.strip()[-1500:])
        failed += not good
        for n, (what, which, old, new) in enumerate(PLANTED):
            assert texts[which].count(old) == 1, (what, texts[which].count(old))
            wrong = list(texts)
            wrong[which] = re.sub(r'static_assert\([^;]*;', '', wrong[which].replace(old, new))
            good, out = run(folder, 'bad%d' % n, wrong)
            found = good is False
            print(('ok   found: ' if found else 'FAIL not found: ') + what + ('' if good is not None else ' (does not compile: %s)' % out[-600:]))
            failed += not found
    print('%d failed' % failed if failed else 'all ok')
    return failed != 0


if __name__ == '__main__':
    sys.exit(main())
