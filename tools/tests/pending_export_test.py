#!/usr/bin/env python3
"""banjo-nx (2026-12-29): which draws a pending memory export concerns (render/pending_export_rule.h, compiled for this PC), against the plain
overlap of two ranges and against the pieces draw.cpp's own bitmap test works out; and that the word of the pending exports' pieces is written
where their list is marked and nowhere else.

    python tools/tests/pending_export_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

BASE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
RENDER = os.path.join(BASE, 'app', 'src', 'renut_engine', 'gpu', 'render')
bad = 0


def check(what, ok):
    global bad
    print('%s %s' % ('ok   ' if ok else 'FAIL ', what))
    bad += not ok


SRC = r'''
#include <algorithm>
#include <cstdio>
#include <random>
#include "pending_export_rule.h"
using namespace renut::gpu::pending_export;
int main() {
  std::mt19937_64 rng(1);
  long wrong = 0, met = 0, near_only = 0;
  // ExportGranulesTouched's own way to the summary's bits (draw.cpp): by the 64 KB granules.
  const auto granules = [](uint32_t base, uint32_t size) {
    const uint32_t first = (base & 0x1FFFFFFFu) >> 16, last = std::min(((base & 0x1FFFFFFFu) + size - 1) >> 16, 0x1FFFu);
    return (~uint64_t(0) << (first / 128)) & (~uint64_t(0) >> (63 - last / 128));
  };
  const auto any = [&](bool edge) {
    const uint32_t piece = uint32_t(rng() % 64) << 23;
    return edge ? (piece + uint32_t(rng() % 5) - 2) & 0x1FFFFFFFu : uint32_t(rng() & 0x1FFFFFFFu);
  };
  for (long i = 0; i < 4000000; ++i) {
    const uint32_t a = any(i & 1), b = any(i & 2);
    const uint32_t as = uint32_t(rng() % (i & 4 ? 64 : 9000000)) + 1, bs = uint32_t(rng() % (i & 8 ? 64 : 9000000)) + 1;
    const bool overlap = a < uint64_t(b) + bs && b < uint64_t(a) + as;
    const bool near = (PiecesOf(a, as) & PiecesOf(b, bs)) != 0;
    wrong += (overlap && !near) || PiecesOf(a, as) != granules(a, as) || !PiecesOf(a, as);
    met += overlap;
    near_only += near && !overlap;
  }
  wrong += PiecesOf(0x1000, 0) != 0 || PiecesOf(0, 0x20000000u) != ~uint64_t(0) || PiecesOf(0x1FFFFFFFu, 0xFFFFFFFFu) != uint64_t(1) << 63;
  wrong += !Stands(5, 5, true, false) || Stands(5, 6, true, false) || Stands(5, 5, false, false) || Stands(5, 5, true, true);
  std::printf("%ld ranges that meet, %ld that only lie near, %ld wrong\n", met, near_only, wrong);
  return wrong || !met || !near_only;
}
'''


def rule():
    cxx = shutil.which('clang++') or shutil.which('g++')
    if not cxx:
        print('SKIPPED: no C++ compiler on the PATH')
        return
    with tempfile.TemporaryDirectory() as d:
        src, exe = os.path.join(d, 't.cpp'), os.path.join(d, 't.exe')
        open(src, 'w').write(SRC)
        subprocess.run([cxx, '-std=c++20', '-O2', '-Wall', '-Werror', '-I', RENDER, src, '-o', exe], check=True)
        check('two ranges that meet have a piece in common, as the bitmap\'s own test has it', subprocess.run([exe]).returncode == 0)


def source():
    t = open(os.path.join(RENDER, 'draw.cpp'), encoding='utf-8').read()
    writes = re.findall(r'\n[^\n]*\bg_export_summary\s*(?:\|=|=(?!=))[^\n]*', t)
    mark, build = (t[t.index(h):t.index('\n}\n', t.index(h))] for h in ('void MarkExportGranules(', 'void RebuildExportGranules('))
    inside = sum(w in mark or w in build for w in writes)
    check('the pieces of the pending exports are written where the list is marked (%d places, and their start)' % inside,
          inside == 2 and len(writes) == 3 and 'uint64_t g_export_summary = 0;' in t)
    check('and with them the number of the change', '++g_export_generation;' in mark and '++g_export_generation;' in build)


rule()
source()
sys.exit(1 if bad else 0)
