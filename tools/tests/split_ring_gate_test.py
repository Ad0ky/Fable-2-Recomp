#!/usr/bin/env python3
"""Port 2127 (pgr3-nx's renut_split_ring_gate and renut_unlock_notes_relaxed): two questions every draw asked are asked for less.

1. Whether a long frame is to be split (render/draw.cpp SplitWhenLongLocked) needs the frame's upload ring only while a ring stands past its first
   chunk (UploadRing::PastFirst). The program's own SplitWhenLongLocked, EntrySwitchesMake's lines for the limits, its line in DrawOneLocked and the
   ring's lines that move its chunk go through random frames of three rings: with the key and without it the same draws split. The number of rings
   past their first chunk is the true one behind every move.
2. The textures unlocked since the last draw (render/textures.h) are looked at once for every move of their count, by both forms.
3. No line of render/upload_ring.cpp moves a ring's chunk without the count; forms broken on purpose are noticed.

Run: python tools/tests/split_ring_gate_test.py
"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
RENDER = ROOT / 'app/src/renut_engine/gpu/render'

CPP = r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <random>
using u32 = uint32_t;
int g_mb = 0, g_draws = 0, g_ab = 0;
bool g_low = false, g_key = false;
namespace banjo::renut_gpu { int SplitFrameMb() { return g_mb; } bool MemoryLow() { return g_low; } }
bool IsDeko3DSw() { return true; }
bool IsDeko3D() { return true; }
#define REXCVAR_GET(x) x
int32_t fnv_deko3d_split_draws = 0;
bool renut_split_ring_gate = false;
struct UploadRing {
  size_t current_ = 0;
  static inline uint32_t s_past_first_ = 0;
  static uint32_t PastFirst() { return s_past_first_; }
  size_t CurrentChunk() const { return current_; }
  void Next() { @NEXT@ }
  void Back() { @BACK@ }
} g_rings[3];
u32 g_frame = 0;
struct Video { static UploadRing &UploadsLocked() { return g_rings[g_frame]; } };
struct { u32 list_draws = 0; } g_state;
auto &State() { return g_state; }
size_t g_split_chunks = ~size_t(0);
uint32_t g_split_draws = 0;
constexpr uint64_t kEwSplit = 64, kEwSplitGate = 512;
@ABOFF@
uint64_t Entry() {
  @LIMITS@
  uint64_t w = 1;
  const auto bit = [&w](uint64_t b, bool value) { w |= value ? b : 0u; };
  @SPLIT@
  const int ab = g_ab;
  @GATE@
  return w;
}
u32 g_split = 0;
void SplitLongFrameLocked(bool draws) { g_split = draws ? 2 : 1; }
@WHEN@
u32 Ask(uint64_t ew) {
  const bool made = false;
  g_split = 0;
  @ASK@
  return g_split;
}
struct { std::atomic<uint32_t> notes{0}; uint32_t seen = 0; } g_unlock_notes;
u32 g_looked = 0;
void RecheckUnlockedTexturesLocked() { ++g_looked; }
@UNLOCK@
int main() {
  std::mt19937 r(2127);
  u32 splits = 0, asked = 0, spared = 0;
  for (u32 run = 0; run < 3000; ++run) {
    g_mb = r() % 4 ? int(r() % 120) : 0, fnv_deko3d_split_draws = r() % 3 ? 0 : int(r() % 300), g_ab = r() % 6 == 0 ? 3402 : r() % 6 == 0 ? 3449 : r() % 8 == 0 ? 3400 : 0;
    for (u32 n = 0; n < 200; ++n) {
      g_low = r() % 5 == 0, g_state.list_draws = r() % 400;
      if (r() % 9 == 0) g_rings[r() % 3].Next();
      if (r() % 20 == 0) g_frame = (g_frame + 1) % 3, g_rings[g_frame].Back();
      u32 past = 0;
      for (const UploadRing &x : g_rings) past += x.current_ != 0;
      if (past != UploadRing::PastFirst()) return std::printf("%u rings past their first chunk, %u counted\n", past, UploadRing::PastFirst()), 1;
      renut_split_ring_gate = true;
      const uint64_t with = Entry();
      const u32 a = Ask(with);
      renut_split_ring_gate = false;
      const u32 b = Ask(Entry());
      if (a != b) return std::printf("split %u with the key, %u without: chunk %zu, limits %zu and %u\n", a, b, g_rings[g_frame].current_, g_split_chunks, g_split_draws), 1;
      if (((with & kEwSplitGate) != 0) != ((with & kEwSplit) && !g_split_draws && g_ab != 3402 && g_ab != 3449)) return std::printf("the key's bit\n"), 1;
      splits += b != 0, ++asked, spared += (with & kEwSplitGate) && !UploadRing::PastFirst();
    }
  }
  u32 want = 0;
  for (u32 n = 0; n < 100000; ++n) {
    if (r() % 7 == 0) ++g_unlock_notes.notes;
    const bool moved = g_unlock_notes.notes != g_unlock_notes.seen;
    want += moved;
    r() % 2 ? RecheckUnlockedRelaxedLocked() : RecheckUnlockedLocked();
    if (g_looked != want || g_unlock_notes.seen != g_unlock_notes.notes) return std::printf("the unlocked textures looked at %u times, not %u\n", g_looked, want), 1;
  }
  std::printf("%u draws, %u split, %u did not ask a ring; %u looks at the unlocked textures\n", asked, splits, spared, g_looked);
  return splits > 1000 && spared > 1000 && g_looked > 1000 ? 0 : 2;
}
'''


def body(text, start, end='\n}\n'):
    i = text.index(start)
    return text[i:text.index(end, i) + len(end)]


def line(text, start):
    i = text.index(start)
    return text[i:text.index('\n', i)]


def main():
    read = lambda name: (RENDER / name).read_text(encoding='utf-8', errors='replace').replace('\r\n', '\n')
    draw, ring, textures = read('draw.cpp'), read('upload_ring.cpp'), read('textures.h')
    bad = 0
    # Every move of the chunk with its count before it.
    rows = [x.split('//')[0].strip() for x in ring.split('\n')]
    rows = [x for x in rows if x]
    moves = [i for i, x in enumerate(rows) if re.search(r'(\+\+current_|current_\+\+|\bcurrent_ [-+]?= )', x)]
    want = {'current_ = 0;': 's_past_first_ -= current_ != 0;', '++current_;': 's_past_first_ += current_ == 0;'}
    for i in moves:
        if want.get(rows[i]) != rows[i - 1]:
            print('WRONG a ring\'s chunk moves without the count:', rows[i - 1], '/', rows[i]); bad += 1
    if len(moves) != 3 or ring.count('s_past_first_') != 3:
        print('WRONG %d moves of a ring\'s chunk, not the 3 known' % len(moves)); bad += 1
    make = body(draw, 'uint64_t EntrySwitchesMake() {')
    pieces = {
        'NEXT': want['++current_;'] + ' ++current_;', 'BACK': want['current_ = 0;'] + ' current_ = 0;',
        'ABOFF': line(draw, 'constexpr bool StackedAbOff('),
        'LIMITS': make[make.index('  const int mb = '):make.index('  uint64_t w = kEwMade;')],
        'SPLIT': line(make, 'bit(kEwSplit, '), 'GATE': line(make, 'bit(kEwSplitGate, '),
        'WHEN': body(draw, '[[gnu::always_inline]] inline void SplitWhenLongLocked() {'),
        'ASK': body(draw, '  if (!made && (ew & kEwSplit) && (', '    SplitWhenLongLocked();\n'),
        'UNLOCK': body(textures, 'inline void RecheckUnlockedLocked() {') + body(textures, 'inline void RecheckUnlockedRelaxedLocked() {'),
    }
    broken = [('real', None, '', ''),
              ('a ring gone back to its first chunk not counted out', 'BACK', 's_past_first_ -= current_ != 0;', ''),
              ('every further chunk counted', 'NEXT', 's_past_first_ += current_ == 0;', '++s_past_first_;'),
              ('the gate beside the draws\' limit', 'GATE', '!g_split_draws && ', ''),
              ('no split any more', 'ASK', 'UploadRing::PastFirst()', 'false'),
              ('the count of the unlocks not kept', 'UNLOCK', 'std::atomic_thread_fence(std::memory_order_acquire);\n    g_unlock_notes.seen = now;', '')]
    cxx = os.environ.get('CXX') or shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not shutil.which(cxx):
        print('SKIP: no host C++ compiler')
        return bad != 0
    with tempfile.TemporaryDirectory() as d:
        for i, (what, where, was, now) in enumerate(broken):
            if where and pieces[where].count(was) != 1:
                print('WRONG the text to break is gone:', what); bad += 1
                continue
            code = CPP
            for name, text in pieces.items():
                code = code.replace('@' + name + '@', text.replace(was, now) if name == where else text)
            c, exe = pathlib.Path(d) / ('t%d.cpp' % i), pathlib.Path(d) / ('t%d.exe' % i)
            c.write_text(code, encoding='utf-8')
            r = subprocess.run([cxx, '-std=c++20', '-O1', '-w', str(c), '-o', str(exe)] + (['-static'] if os.name == 'nt' else []), capture_output=True, text=True)
            if r.returncode:
                print(what, 'does not compile:\n', r.stderr[:3000]); return 1
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
            print(what + ':', r.stdout.strip() or 'code %d' % r.returncode)
            if (r.returncode == 0) != (what == 'real'):
                print('WRONG' if what == 'real' else 'WRONG not noticed'); bad += 1
    print('ok' if not bad else 'FAILED')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
