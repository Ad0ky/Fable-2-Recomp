"""Port 2518 (FNV-NX v1.3, CypherNoodle, 2026-12-30): backend/swap_keep_rule.h, a Swap without a picture keeps the last frame.

The rule against its description over 200,000 random rows of Swaps, with planted mistakes, and where present.cpp asks it."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BACKEND = os.path.join(HERE, '..', '..', 'app', 'src', 'renut_engine', 'gpu', 'backend')
HEADER = os.path.join(BACKEND, 'swap_keep_rule.h')
CXX = os.environ.get('RT_CXX', 'C:/devkitPro/msys2/clang64/bin/clang++.exe')

PROGRAM = r'''
#include "swap_keep_rule.h"
#include <cstdio>
#include <random>
using renut::gpu::SwapKeep;
#define CHECK(x) do { if (!(x)) { std::printf("%s at row %d, swap %d\n", #x, row, n); return 1; } } while (0)
int main() {
  std::mt19937 rng(2518);
  int row = -1, n = -1;
  uint64_t kept = 0, black = 0;
  for (row = 0; row < 20000; ++row) {
    SwapKeep k;
    bool any = false;    // a picture was shown
    uint32_t held = 0;   // Swaps kept since the last picture
    const uint32_t gap = rng() % 4 == 0 ? 40 : 2;
    uint32_t without = 0;
    for (n = 0; n < 200; ++n) {
      const bool has = without ? (--without, false) : rng() % 3 != 0;
      if (!has && !without && rng() % 8 == 0) without = gap;
      const bool taken = rng() % 16 == 0;
      const bool keep = k.Keep(has, taken);
      if (has) { CHECK(!keep); any = true; held = 0; continue; }
      if (!any) { CHECK(!keep); continue; }        // nothing on the display yet
      if (taken) { CHECK(!keep); continue; }       // the window's image has to come back to it
      CHECK(keep == (held < 30));
      held += keep;
      kept += keep;
      black += !keep;
    }
  }
  std::printf("%llu kept, %llu black", (unsigned long long)kept, (unsigned long long)black);
  row = n = 0;
  CHECK(kept > 100000 && black > 1000);
  return 0;
}
'''
PLANTED = (
    ('kept before the first picture', '!shown || ', ''),
    ('a taken image is lost', 'taken || ', ''),
    ('kept for ever', ' || kept >= kMost', ''),
    ('one too many', 'kept >= kMost', 'kept > kMost'),
    ('the count goes on over a picture', '      kept = 0;\n', ''),
    ('never kept', '    ++kept;\n    return true;', '    return false;'),
    ('a picture is kept back', '      return false;\n    }\n    if (!shown', '      return true;\n    }\n    if (!shown'),
)


def wiring():
    t = open(os.path.join(BACKEND, 'present.cpp'), encoding='utf-8').read().replace('\r\n', '\n')
    a = t.index('\nvoid PresentLocked(VideoState &s, const PresentImage *image')
    f = t[a:t.index('\n}\n', a)]
    keep = f.index('KeepShownFrameLocked()')
    yield 'on by default', 'REXCVAR_DEFINE_BOOL(renut_swap_keep_last_frame, true,' in t
    yield 'before anything takes a swap image', keep < f.index('g_early.pending') < f.index('acquire_image')
    yield 'the frame\'s work is submitted', 'detail::SubmitAndAdvance(s, nullptr, nullptr);' in f[keep:keep + 140]
    yield 'the game\'s Swaps alone', 'if (!overlay_only) {' in f[:keep]
    yield 'an image taken early is presented', 'g_swap_keep.Keep(false, g_early.pending)' in t
    yield 'every picture is noted', 'g_swap_keep.Keep(true, false);' in f[:keep]
    o = t[t.index('\nvoid Video::PresentOverlayOnly() {'):]
    o = o[:o.index('\n}\n')]
    yield 'the stall is asked for again under the lock', o.count('kGuestStallMs') == 2 and o.rindex('kGuestStallMs') > o.index('try_to_lock')


def main():
    bad = 0
    for what, ok in wiring():
        bad += not ok
        print('%s present.cpp: %s' % ('ok  ' if ok else 'FAIL', what))
    if not os.path.exists(CXX):
        print('SKIPPED: no %s' % CXX)
        return bad != 0
    text = open(HEADER, encoding='utf-8').read().replace('\r\n', '\n')
    env = dict(os.environ, PATH=os.path.dirname(CXX) + os.pathsep + os.environ['PATH'])
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 't.cpp'), 'w').write(PROGRAM)
        for what, old, new in ((None, '', ''),) + PLANTED:
            assert text.count(old) == 1 or what is None, what
            open(os.path.join(d, 'swap_keep_rule.h'), 'w', encoding='utf-8').write(text if what is None else text.replace(old, new))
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
