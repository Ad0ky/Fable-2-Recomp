#!/usr/bin/env python3
"""fable2-nx (2026-12-31): fable2_export_owner_rule.h, and that every place that takes an export's window or its kept results asks it.
The block sizes are the console logs' (export of 86,740 bytes 'written up to' +3968, +2112, +19776, +8128)."""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RENDER = os.path.join(ROOT, 'app/src/renut_engine/gpu/render')
TEXT = r'''
#include "fable2_export_owner_rule.h"
#include <cstdio>
#include <initializer_list>
using namespace fable2::export_owner;
static int bad = 0;
static void Is(bool ok, const char *what) { if (!ok) { ++bad; std::printf("WRONG: %s\n", what); } }
int main() {
  const uint32_t n = 86740, w = 0x17E07040;
  for (uint32_t block : {0xF80u, 0x840u, 0x4D40u, 0x1FC0u}) {
    const uint32_t own = Owned(n, kMarker, block);
    Is(own == block, "the block's size");
    Is(Reads(w, n, own, w, n), "the object's own stream");
    Is(Reads(w, n, own, w, 256), "its first vertices");
    Is(Reads(w, n, own, w + block + 64, n - block - 64), "the rest of its own stream");
    Is(!Reads(w, n, own, w + block + 24, 4096), "another mesh behind the block");
    Is(!Reads(w, n, own, w + n - 4096, 65536), "another mesh over the window's end");
    Is(Reads(w, n, own, w - 4096, 8192), "a read that begins before it");
    Is(!Reads(w, n, own, w + n, 64) && !Reads(w, n, own, w - 64, 64), "neighbours");
  }
  for (uint32_t at = 0; at < n; at += 4096)  // the block holds all of it, or there is no header: as before
    Is(Reads(w, n, Owned(n, kMarker, 0x15FC0), w + at, 512) && Reads(w, n, Owned(n, 0, 0xF80), w + at, 512) &&
       Reads(w, n, Owned(n, kMarker, 0), w + at, 512), "a window of its own");
  return bad != 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    open(os.path.join(d, 't.cpp'), 'w').write(TEXT)
    subprocess.check_call(['g++', '-std=c++20', '-Wall', '-Werror', '-I', RENDER, os.path.join(d, 't.cpp'), '-o', os.path.join(d, 't')])
    subprocess.check_call([os.path.join(d, 't')])
src = open(os.path.join(RENDER, 'draw.cpp'), encoding='utf-8').read()


def body(name):
    at = src.index(name)
    return src[at:src.index('\n}\n', at)]


for name in ('u32 PendingExportSlots(u32 address, u32 size) {', 'bool FindExportWindow(u32 base, u32 size, u32 &slot'):
    assert 'ExportWindowRead(p, base, size)' in body(name), name
for name in ('static void ExportSeedSnapshot(', 'static ExportSeeds::Buffer SharedExportSeed(', 'bool SeedFromPendingExportsLocked(',
             'const PendingExport *InPlaceWindow('):
    assert 'export_owner::Foreign(' in body(name), name
assert 'h.owned / 4' in body('bool HeldExportOverwritten(')
assert src.count('g_held_exports.upper_bound(') == src.count('export_owner::Foreign(it->first') == 1
print('fable2_export_owner: ok')
