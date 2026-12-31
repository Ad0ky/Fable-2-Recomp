# Port 2438 (render/padded_resolve_rule.h, textures.cpp PaddedResolveOf / CopyPaddedResolve): a colour resolve padded to 8 texels read
# through a header of the exact size.
#   python tools/tests/padded_resolve_test.py
# The rule is compiled and asked for 400,000 pairs of headers; whatever it takes must have every texel of the reader at the address and in
# the byte order the resolve wrote it (worked out here from the header's words, tiled and linear), and it must take the padded pairs of
# real games. Then planted mistakes, each of which has to be found, and the places in textures.cpp and draw.cpp the copy rests on.
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RENDER = os.path.join(ROOT, 'app/src/renut_engine/gpu/render')
CLANG = os.environ.get('CLANGXX', 'clang++')

MAIN = r'''
#include <cstdio>
#include <random>
#include <tuple>
#include "rule.h"
using namespace renut::gpu;
using W = uint32_t[6];
struct Tex { uint32_t w, h, pitch, page, endian, format, mips, dim, slices; bool tiled, stacked; };
static void Words(const Tex &t, W &d) {
  d[0] = 2u | (t.pitch / 32) << 22 | uint32_t(t.tiled) << 31;
  d[1] = t.format | t.endian << 6 | uint32_t(t.stacked) << 10 | t.page << 12;
  d[2] = t.dim == 2 ? (t.w - 1) | (t.h - 1) << 11 | (t.slices - 1) << 22 : (t.w - 1) | (t.h - 1) << 13 | (t.slices - 1) << 26;
  d[3] = 0;
  d[4] = t.mips << 6;
  d[5] = t.dim << 9;
}
// Where a texel is: its page, its offset (the tiled 2D address, 4 bytes a texel), its byte order.
static std::tuple<uint32_t, uint32_t, uint32_t> At(const Tex &t, uint32_t x, uint32_t y) {
  uint32_t offset = (y * t.pitch + x) * 4;
  if (t.tiled) {
    const uint32_t log = 2, macro = ((x >> 5) + (y >> 5) * (t.pitch >> 5)) << (log + 7);
    const uint32_t micro = ((x & 7) + ((y & 0xE) << 2)) << log;
    const uint32_t o = macro + ((micro & ~0xFu) << 1) + (micro & 0xF) + ((y & 1) << 4);
    offset = ((o & ~0x1FFu) << 3) + ((y & 16) << 7) + ((o & 0x1C0) << 2) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (o & 0x3F);
  }
  return {t.page, offset, t.endian};
}
int main() {
  std::mt19937 rng(7);
  int bad = 0, taken = 0;
  const auto fail = [&](const char *what, const Tex &a, const Tex &b) {
    if (bad++ < 4)
      std::printf("%s: %ux%u pitch %u read as %ux%u pitch %u\n", what, a.w, a.h, a.pitch, b.w, b.h, b.pitch);
  };
  // What games do: taken.
  for (const auto &[rw, rh, w, h] : {std::tuple{72u, 48u, 68u, 44u}, {272u, 184u, 272u, 180u}, {8u, 8u, 1u, 1u}, {640u, 368u, 640u, 360u},
                                     {8u, 8u, 4u, 4u}, {328u, 184u, 320u, 180u}}) {
    Tex a{rw, rh, (rw + 31) & ~31u, 0x1234, 2, 32, 0, 1, 1, true, false}, b = a;
    b.w = w, b.h = h;
    W x, y;
    Words(a, x), Words(b, y);
    if (!PaddedResolveRead(x, y, true)) fail("not taken", a, b);
    if (PaddedResolveRead(x, y, false)) fail("taken with other texels", a, b);
    if (PaddedResolveRead(y, x, true)) fail("a larger reader taken", b, a);
    if (PaddedResolveRead(x, x, true)) fail("the same header taken", a, a);
    a.mips = b.mips = 3;
    Words(a, x), Words(b, y);
    if (PaddedResolveRead(x, y, true)) fail("a reader with levels taken", a, b);
  }
  for (int n = 0; n < 400000; ++n) {
    Tex a{1 + rng() % 200, 1 + rng() % 120, 0, 0x100 + rng() % 2, rng() % 8 ? 2 : rng() % 4, 6, 0, 1, 1, rng() % 4 != 0, false};
    a.pitch = ((a.w + 31) & ~31u) + (rng() % 4 ? 0 : 32);
    Tex b = a;
    b.w = std::max<int>(1, int(a.w) - int(rng() % 40) + 2), b.h = std::max<int>(1, int(a.h) - int(rng() % 40) + 2);
    switch (rng() % 12) {
    case 0: b.pitch = ((b.w + 31) & ~31u); break;
    case 1: b.tiled = !b.tiled; break;
    case 2: b.endian = rng() % 4; break;
    case 3: b.page = 0x100 + rng() % 2; break;
    case 4: b.stacked = true, b.slices = 1 + rng() % 4; break;
    case 5: b.dim = 2, b.slices = 1 + rng() % 4; break;
    case 6: b.dim = 3, b.slices = 6; break;
    case 7: a.dim = 3, a.slices = rng() % 2 ? 6 : 1; break;
    }
    W x, y;
    Words(a, x), Words(b, y);
    if (!PaddedResolveRead(x, y, true))
      continue;
    ++taken;
    if (b.dim != 1 || a.dim != 1 || b.stacked) { fail("no plain 2D texture", a, b); continue; }
    if (b.w > a.w || b.h > a.h) { fail("past the resolve", a, b); continue; }
    for (uint32_t i = 0; i < 24; ++i) {
      const uint32_t tx = i ? rng() % b.w : b.w - 1, ty = i ? rng() % b.h : b.h - 1;
      if (At(a, tx, ty) != At(b, tx, ty)) { fail("a texel elsewhere", a, b); break; }
    }
  }
  if (taken < 20000) { std::printf("only %d pairs taken\n", taken); ++bad; }
  static_assert(PaddedCopySize(68, 68, 72) == 68 && PaddedCopySize(102, 100, 108) == 100 && PaddedCopySize(2, 2, 1) == 1);
  std::printf("%d pairs taken, %d wrong\n", taken, bad);
  return bad != 0;
}
'''


def run(rule):
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 'rule.h'), 'w', encoding='utf-8').write(rule)
        open(os.path.join(d, 'main.cpp'), 'w', encoding='utf-8').write(MAIN)
        exe = os.path.join(d, 't.exe')
        subprocess.run([CLANG, '-std=c++20', '-O1', '-static', '-I', d, os.path.join(d, 'main.cpp'), '-o', exe], check=True)
        p = subprocess.run([exe], capture_output=True, text=True)
        return p.returncode, p.stdout.strip()


# What the copy rests on outside the rule: (file, text) that must stand there once.
PLACES = [
    ('textures.cpp', 'if (slot && slot->of_color_resolve && !stacked_source) [[unlikely]] {'),   # no guest bytes into the target's format
    ('textures.cpp', 'source->has_stacked_alias = padded = true;'),                              # its resolves are copied and counted
    ('textures.cpp', 'if (x.page != y.page || x.offset != y.offset || x.pitch_texels != y.pitch_texels || x.tail_x_blocks != y.tail_x_blocks ||'),
    ('textures.cpp', 'if (source.handed_from || source.held_current)\n    DrawLeftResolveLocked(source);'),
    ('textures.cpp', 't.of_color_resolve = true;'),
    ('draw.cpp', 'if (dest->has_stacked_alias) [[unlikely]] {  // (port 2438\'s readers too: the usual form\'s)\n'
                 '      dest->color_resolve_seq = HostTexture::NextColorResolve();\n      ++g_texture_epoch;\n'
                 '      BumpTexturePage(dest->base_page);'),
]


def places(texts):
    return [t.split('\n')[0][:70] for f, t in PLACES if texts[f].count(t) != 1]


def main():
    read = lambda n: open(os.path.join(RENDER, n), encoding='utf-8', newline='').read().replace('\r\n', '\n')
    rule = read('padded_resolve_rule.h')
    failed = 0
    rc, out = run(rule)
    print('the rule:', out)
    failed += rc != 0
    for what, a, b in [
        ('the pitch not compared', '((resolve[0] ^ read[0]) & kPitchTiled) || ', '((resolve[0] ^ read[0]) & 0x80000000u) || '),
        ('the tiling not compared', '((resolve[0] ^ read[0]) & kPitchTiled) || ', '((resolve[0] ^ read[0]) & kPitch) || '),
        ('byte order and page not compared', '((resolve[1] ^ read[1]) & ~kFormat) ||', ''),
        ('a larger reader', 'rw - w < kPaddedMost &&', 'int(rw - w) < int(kPaddedMost) &&'),
        ('the same size', '(w != rw || h != rh) && ', ''),
        ('a reader with levels', '||\n      (read[4] & kMaxMip))', ')'),
        ('the resolve\'s dimension not asked', '(resolve[5] & kDimension) != k2D ||', ''),
        ('the formats not asked', '!alike || ', ''),
    ]:
        if rule.count(a) != 1:
            print('planted, not placed:', what)
            failed += 1
            continue
        rc, out = run(rule.replace(a, b))
        print('planted (%s): %s' % (what, 'found' if rc else 'NOT FOUND'))
        failed += rc == 0
    texts = {n: read(n) for n in ('textures.cpp', 'draw.cpp')}
    missing = places(texts)
    for m in missing:
        print('not there (once):', m)
    failed += len(missing)
    for f, t in PLACES:  # each of them is looked for
        cut = dict(texts)
        cut[f] = cut[f].replace(t, '')
        failed += not places(cut)
    # The hand-overs keep off a destination that is read so.
    keep = len(re.findall(r'!dest->has_stacked_alias|dest->has_stacked_alias \|\||d->has_stacked_alias \|\|', texts['draw.cpp']))
    if keep < 5:
        print('has_stacked_alias is asked %d times in draw.cpp, 5 expected' % keep)
        failed += 1
    print('FAILED' if failed else 'ALL OK')
    return failed != 0


if __name__ == '__main__':
    sys.exit(main())
