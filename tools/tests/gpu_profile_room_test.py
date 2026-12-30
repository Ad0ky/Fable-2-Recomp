#!/usr/bin/env python3
"""banjo-nx (2026-12-30): the GPU profile's marks (gpu/backend/gpu_profile.cpp). A frame with more marks than its table holds gave everything behind the
last one to the label that happened to be open. The program's own functions, cut out, on a clock of their own: random frames of several lists, below
the table's room, at its edge and far above it. No label may have more time than its work took, and nothing of a list may be missing.

    python tools/tests/gpu_profile_room_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TEXT = open(os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'backend', 'gpu_profile.cpp'), encoding='utf-8').read().replace('\r\n', '\n')


def piece(start, end):
    a = TEXT.index(start)
    return TEXT[a:TEXT.index(end, a) + len(end)]


CONSTANTS = piece('constexpr uint32_t kMarks = 2048', 'constexpr uint32_t kNoRoom = 2;')
SLOT = piece('struct Slot {', '\n};\n')
WRITE = piece('void Write(VideoState &s, Slot &slot, uint32_t label) {', '\n}\n')
SPANS = piece('template <typename F>\n[[gnu::always_inline]] inline void ForSpans', '\n}\n')
MARK = piece('void MarkTimed(VideoState &s, uint32_t label) {', '\n}\n')
POOLS = piece('[[gnu::cold, gnu::noinline]] static void MakePools', '\n}\n')
BEGIN = piece('  if (slot.active && slot.count + 2 < slot.room)', ';\n')
END = piece('void EndListNow(VideoState &s, bool last_in_frame) {', '\n}\n')
COUNTED = piece('    g_frames_no_room += marks_dropped != 0;', 'g_marks_no_room += marks_dropped;\n')

SRC = r'''
#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>
namespace plume { struct RenderQueryPool { std::vector<uint64_t> at; bool partialResults() const { return true; } }; }
static uint64_t g_now = 0; static bool g_past = false;
struct CommandList { void writeTimestamp(plume::RenderQueryPool *p, uint32_t i) { if (i >= p->at.size()) { g_past = true; return; } p->at[i] = g_now; } };
struct Device { std::unique_ptr<plume::RenderQueryPool> createQueryPool(uint32_t n) { auto p = std::make_unique<plume::RenderQueryPool>(); p->at.assign(n, 0); return p; } };
struct VideoState { CommandList *command_list; Device *device; uint32_t frame = 0; };
static bool IsVulkan() { return false; } static bool CountersOn() { return false; } static void DiagAtEnd() {}
static bool g_banjo_renut_diag_gpu_shaders = false;
#define REXCVAR_GET(x) g_##x
@CONSTANTS@
@SLOT@
static std::array<Slot, 2> g_slots;
static uint64_t g_frames_no_room = 0, g_marks_no_room = 0;
@WRITE@
@SPANS@
@MARK@
@POOLS@
static void Begin(VideoState &s) {  // the end of BeginList
  Slot &slot = g_slots[s.frame];
@BEGIN@
}
@END@
static int failed = 0;
static void Check(const char *what, bool ok) { if (!ok) { std::printf("FAIL %s\n", what); ++failed; } }
int main() {
  std::mt19937 r(7); CommandList cl; Device dev; uint64_t frames = 0, over = 0, marks = 0, told = 0;
  for (int shaders = 0; shaders < 2; ++shaders) {
    g_banjo_renut_diag_gpu_shaders = shaders; g_slots = {};
    const uint32_t room = shaders ? 8192 : 2048;
    for (int k = 0; k < 1500; ++k) {
      VideoState s{&cl, &dev, uint32_t(k & 1)}; Slot &slot = g_slots[s.frame];
      slot.count = slot.dropped_marks = slot.list = 0; slot.active = true;
      if (!slot.pool) MakePools(s, slot);
      Check("the table has its size", slot.room == room && slot.labels.size() == room && slot.pool->at.size() == room);
      if (failed) return 1;
      const uint32_t lists = 1 + r() % 20; const uint32_t about = k % 3 == 0 ? r() % 1500 : k % 3 == 1 ? room - 80 + r() % 100 : room + r() % 3000;
      std::vector<uint64_t> truth(40, 0), got(40, 0); uint64_t whole = 0, seen = 0; uint32_t asked = 0;
      for (uint32_t l = 0; l < lists; ++l) {
        g_now += 50; Begin(s); uint32_t open = kOther;  // (between two lists: nobody's)
        const auto work = [&] { const uint64_t t = 1 + r() % 1000; g_now += t; truth[open] += t; whole += t; };
        work();
        for (uint32_t m = 0; m < about / lists; ++m) { open = 3 + r() % 37; MarkTimed(s, open); ++asked; work(); }
        EndListNow(s, l + 1 == lists);
      }
      ForSpans(slot, slot.pool->at.data(), slot.count, [&](uint32_t label, uint64_t ns, uint32_t) { got[label] += ns; seen += ns; });
      Check("no mark behind the pool's end", !g_past);
      Check("nothing of a list is missing", seen == whole);
      for (uint32_t l = 1; l < 40; ++l) if (l != kNoRoom) Check("no label has more than its work", got[l] <= truth[l]);
      Check("told that marks ran out", (slot.dropped_marks != 0) == (got[kNoRoom] != 0));
      if (!slot.dropped_marks) Check("each label has its work", [&] { for (uint32_t l = 1; l < 40; ++l) if (got[l] != truth[l]) return false; return true; }());
      const uint32_t marks_dropped = slot.dropped_marks; const uint64_t f = g_frames_no_room, m = g_marks_no_room;
@COUNTED@
      Check("counted", g_frames_no_room == f + (got[kNoRoom] != 0) && g_marks_no_room == m + marks_dropped);
      if (about + 2 * lists + kKeptMarks < room) Check("a frame that fits is told apart whole", !slot.dropped_marks);
      ++frames; over += slot.dropped_marks != 0; marks += asked; told += slot.count;
    }
  }
  std::printf("%llu frames, %llu of them with more marks than room; %llu marks asked for, %llu written\n", (unsigned long long)frames, (unsigned long long)over, (unsigned long long)marks, (unsigned long long)told);
  Check("both kinds seen", over > 500 && frames - over > 500);
  return failed != 0;
}
'''


def run(**change):
    parts = dict(CONSTANTS=CONSTANTS, SLOT=SLOT, WRITE=WRITE, SPANS=SPANS, MARK=MARK, POOLS=POOLS, BEGIN=BEGIN, END=END, COUNTED=COUNTED)
    parts.update(change)
    src = SRC
    for k, v in parts.items():
        src = src.replace('@' + k + '@', v)
    tmp = tempfile.mkdtemp()
    try:
        open(os.path.join(tmp, 't.cpp'), 'w').write(src)
        cxx = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
        exe = os.path.join(tmp, 't.exe')
        r = subprocess.run([cxx, '-std=c++20', '-O2', '-o', exe, os.path.join(tmp, 't.cpp')], capture_output=True, text=True)
        if r.returncode:
            return 2, r.stderr[:2500]
        r = subprocess.run([exe], capture_output=True, text=True, timeout=120)
        return r.returncode, '\n'.join(sorted(set(r.stdout.splitlines())))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    code, out = run()
    print(out)
    bad = code != 0
    faults = [
        ('the rest left with the label that is open (as it was)', dict(MARK=MARK.replace('label = kNoRoom;', 'return;'))),
        ('no marks kept for the lists behind', dict(CONSTANTS=CONSTANTS.replace('kKeptMarks = 64', 'kKeptMarks = 2'))),
        ('a list behind the last mark not begun', dict(BEGIN=BEGIN.replace('slot.count + 2', 'slot.count + kKeptMarks'))),
        ('the pool smaller than the table', dict(POOLS=POOLS.replace('createQueryPool(slot.room)', 'createQueryPool(kMarks)', 1))),
        ('the rest marked again and again', dict(MARK=MARK.replace('slot.current == kNoRoom || ', ''))),
        ('not counted', dict(COUNTED=COUNTED.replace('g_marks_no_room += marks_dropped;', ''))),
    ]
    found = 0
    for name, change in faults:
        assert all(v != globals()[k] for k, v in change.items()), name
        code, out = run(**change)
        found += code == 1
        print(('ok    found: ' if code == 1 else 'FAIL  not found: ') + name + (out if code == 2 else ''))
    bad |= found != len(faults)
    print('gpu_profile_room_test:', 'FAILED' if bad else f'ok, {found} of {len(faults)} faults found')
    return bad


if __name__ == '__main__':
    sys.exit(main())
