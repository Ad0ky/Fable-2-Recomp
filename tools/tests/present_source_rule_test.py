"""Port 2517 (FNV-NX, CypherNoodle, 2026-12-30): render/present_source_rule.h, the shown part of the front buffer in host pixels.

The rule against every ratio dynamic resolution gives a scale code, with images made at one ratio and asked for at another, as a front
buffer that is shown on while the code goes to another height; the planted mistakes show that the program finds each of them."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
RENDER = os.path.join(HERE, '..', '..', 'app', 'src', 'renut_engine', 'gpu', 'render')
HEADER = os.path.join(RENDER, 'present_source_rule.h')
CXX = os.environ.get('RT_CXX', 'C:/devkitPro/msys2/clang64/bin/clang++.exe')

PROGRAM = r'''
#include "present_source_rule.h"
#include <cstdio>
#include <initializer_list>
using renut::gpu::PresentSourceSize;
static uint32_t Size(uint32_t guest, uint32_t lines) {  // RenderScale::Size at lines / 720
  const uint32_t v = uint32_t((2ull * guest * lines + 720) / 1440);
  return v ? v : 1;
}
#define CHECK(x) do { if (!(x)) { std::printf("%s (made at %u lines, now %u, guest %u, edge %u: %u)\n", #x, made, now, guest, edge, got); return 1; } } while (0)
int main() {
  uint64_t cases = 0;
  for (uint32_t made = 360; made <= 1080; made += 9)
    for (uint32_t now = 360; now <= 1080; now += 9)
      for (uint32_t guest : {1280u, 720u, 1152u, 640u, 480u, 1u})
        for (uint32_t edge : {1u, 7u, 480u, 600u, 639u, 640u, 720u, 1279u, 1280u}) {
          if (edge > guest) continue;
          const uint32_t image = Size(guest, made);
          const uint32_t got = PresentSourceSize(edge, guest, image, false, Size(edge, now), Size(guest, now));
          ++cases;
          CHECK(got >= 1 && got <= image);                         // never outside the image
          if (edge == guest) CHECK(got == image);                  // the whole picture is the whole image
          if (made == now) CHECK(got == Size(edge, now));          // the usual case: as before
          const int64_t off = int64_t(got) - int64_t(Size(edge, made));
          CHECK(off >= -1 && off <= 1);                            // what it was when the image was made
          CHECK(PresentSourceSize(edge, guest, image + 3, true, Size(edge, now), Size(guest, now)) == Size(edge, now));  // whole blocks
        }
  const uint32_t made = 0, now = 0, guest = 0, edge = 0;
  uint32_t got = PresentSourceSize(5, 0, 9, false, 5, 1);
  CHECK(got == 5);
  got = PresentSourceSize(5, 9, 0, false, 5, 9);
  CHECK(got == 5);
  got = PresentSourceSize(1, 1000, 100, false, 1, 500);
  CHECK(got == 1);
  got = PresentSourceSize(0xFFFFFFF0u, 0xFFFFFFFFu, 0xFFFFFFFEu, false, 1, 2);
  CHECK(got >= 0xFFFFFF00u);
  std::printf("%llu cases\n", (unsigned long long)cases);
  return 0;
}
'''
PLANTED = (
    ('as before the port', 'if (padded || !guest || !image || image == scaled_guest)', 'if (true)'),
    ('a padded texture is taken whole', 'if (padded || ', 'if ('),
    ('no guard for an empty picture', '!guest || ', ''),
    ('no guard for an empty image', '!image || ', ''),
    ('rounded down twice', 'uint64_t(edge) * image + guest / 2', 'uint64_t(edge) * (image - image / 100)'),
    ('32-bit product', 'uint64_t(edge) * image', 'edge * image'),
    ('no smallest size', 'return size ? size : 1u;', 'return size;'),
    ('the new ratio for the whole', 'return image;', 'return scaled_guest;'),
)


def main():
    if not os.path.exists(CXX):
        print('SKIPPED: no %s' % CXX)
        return 0
    text = open(HEADER, encoding='utf-8').read().replace('\r\n', '\n')
    env = dict(os.environ, PATH=os.path.dirname(CXX) + os.pathsep + os.environ['PATH'])
    bad = 0
    # Where it is used: the two sizes and the scaler's two, none by the ratio alone.
    src = open(os.path.join(RENDER, 'draw.cpp'), encoding='utf-8').read()
    for size in ('width', 'height'):
        sets = [l.split('=', 1)[1] for l in src.split('\n') if 'image.source_%s = ' % size in l]
        ok = len(sets) == 2 and all('FrontBufferPixels(*texture, ' in s and 'texture->alloc_%s)' % size in s for s in sets)
        bad += not ok
        print('%s draw.cpp: source_%s from the image' % ('ok  ' if ok else 'FAIL', size))
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 't.cpp'), 'w').write(PROGRAM)
        for what, old, new in ((None, '', ''),) + PLANTED:
            assert text.count(old) == 1 or what is None, what
            open(os.path.join(d, 'present_source_rule.h'), 'w', encoding='utf-8').write(text if what is None else text.replace(old, new))
            exe = os.path.join(d, 't.exe')
            subprocess.run([CXX, '-std=c++20', '-O1', '-static', os.path.join(d, 't.cpp'), '-o', exe], check=True, env=env)
            r = subprocess.run([exe], capture_output=True, text=True)
            ok = (r.returncode == 0) == (what is None)
            bad += not ok
            print('%s %s' % ('ok  ' if ok else 'FAIL', 'the rule: ' + r.stdout.strip() if what is None else 'planted, found: ' + what))
    print('%d failed' % bad if bad else 'all ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
