#!/usr/bin/env python3
"""banjo_renut_geometry_quick (A/B 4250): a replayed draw's whole buffers from its objects' own lines (render/draw.cpp GeometryObjectsQuick).

The program's own rules (render/geometry_quick.h, mesh_pages.h, pending_export_rule.h, card_group_quick.h, drop_stamps.h, PageSerialsOlder) against a
model of a buffer that is written, proven, dropped and copied anew while kicks pass and exports come and go:
- the pieces of memory of a buffer's pages hold every piece an export into the buffer can be in (never a 'no export near' that is wrong);
- the interval an answer keeps in 32 bits comes back whole, past the turn of the low word too;
- an answer that stands and is proven names the copy the buffer has now, with the bytes the buffer has now.
And in the sources: the span is kept only from a record proven in this interval, every place that fills an answer keeps range and span both, and the
geometry is filled only behind the last question.

    python tools/tests/geometry_quick_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'


def read(p):
    return open(GPU + p, encoding='utf-8').read().replace('\r\n', '\n')


def block(t, start):
    assert t.count(start) == 1, (t.count(start), start)
    i = t.index(start)
    k = t.index('{', i)
    n = 0
    while True:
        n += {'{': 1, '}': -1}.get(t[k], 0)
        k += 1
        if not n:
            return t[i:k] + '\n'


MAIN = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
#include "renut_engine/gpu/render/geometry_quick.h"
#include "renut_engine/gpu/render/mesh_pages.h"
#include "renut_engine/gpu/render/drop_stamps.h"
using u8 = uint8_t; using u32 = uint32_t; using u64 = uint64_t;
u32 g_page_serial[0x20000], g_page_serial_group[0x20000 / 16], g_page_serial_super[0x20000 / 256];
@OLDER@
using namespace renut::gpu;
int bad = 0;
#define CHECK(x) do { if (!(x)) { if (++bad < 20) std::printf("WRONG line %d: %s\n", __LINE__, #x); } } while (0)
std::vector<u8> g_groups(0x100000 / 64 + 16, 1);  // (no card's group is left written: the cards themselves are mesh_pages_test's)
// A page found written at interval 'at' (what the look at its card leaves behind).
void Written(u32 page, u32 at) {
  for (u32 p : {page}) { g_page_serial[p] = at; g_page_serial_group[p >> 4] = std::max(g_page_serial_group[p >> 4], at); g_page_serial_super[p >> 8] = std::max(g_page_serial_super[p >> 8], at); }
}
struct Copy { u32 span = 0, content = 0; bool there = false; };
struct Answer { const Copy *copy = nullptr; u32 span = 0, gen = 0, proven = 0, pages = 0; bool kept = false; };
int main() {
  std::mt19937_64 rng(4250);
  const auto r = [&](u32 n) { return u32(rng() % n); };
  // 1. The pieces.
  u64 near = 0, far = 0;
  for (u32 i = 0; i < 400000; ++i) {
    const u32 bytes = 4 + (r(6) ? r(0x8000) : r(0x1C0000)) & ~3u, more = r(4) ? 0 : r(0x3000);
    // Anywhere, or over the border of two pieces of 8 MB by a little.
    const u32 at = (r(4) ? r(0x20000000) : (1 + r(63)) * 0x800000u - std::min(bytes, r(0x2000))) & ~3u;
    if (!bytes || bytes + more > 0x20000000u - at) continue;
    mesh_pages::Span span;
    span.Add(at, bytes);
    span.Add(at, bytes + more);  // (what the hardware's words say may reach past the copy's vertices)
    const u64 pieces = geometry_quick::PiecesOfPages(span.Word());
    if (!span.Word()) { CHECK(pieces == ~u64(0)); continue; }
    // An export anywhere; around the buffer mostly.
    const int64_t e = r(3) == 0 ? int64_t(r(0x20000000)) : r(2) ? int64_t(at + bytes) - 4 : int64_t(at) + int64_t(r(0x1000000)) - 0x800000;
    const u32 size = 4 + r(0x20000), base = u32(std::clamp<int64_t>(e, 0, 0x1FFFFFFF - size));
    const u64 summary = pending_export::PiecesOf(base, size);
    const bool meets = base < at + bytes + more && at < base + size;
    if (meets) CHECK(pieces & summary);
    (pieces & summary) ? ++near : ++far;
  }
  CHECK(near > 1000 && far > 1000);
  // 2. The interval.
  for (u32 i = 0; i < 400000; ++i) {
    const u64 now = r(2) ? (u64(r(5)) << 32) + r(2000) + 1 : rng() >> 20, back = r(3) ? r(1000) : r(0xFFFFFFFF);
    const u64 was = back <= now ? now - back : now;
    CHECK(geometry_quick::Interval(u32(was), now) == was);
  }
  // 3. A few buffers (two may share a place among the drops' stamps) through the kicks.
  constexpr u32 kBuffers = 40;
  static drop_stamps::Drops drops;
  struct Buffer { u32 at, bytes, content = 1; Copy copy; Answer answer[2]; };
  std::vector<Buffer> b(kBuffers);
  u32 at = 0x01000000, spans = 1, mesh_gen = 1;
  u64 now = 5;
  for (Buffer &x : b) { x.at = at; x.bytes = 64 + r(0x20000); at += (x.bytes + 0x1FFF) & ~0xFFFu; if (r(6) == 0) at += 0x700000; }
  u64 hits = 0, proofs = 0, lefts = 0, stood = 0;
  const auto drop = [&](Buffer &x) { if (x.copy.there) { x.copy.there = false; ++mesh_gen; drops.Note(&x.copy, mesh_gen); } };
  for (u32 step = 0; step < 600000; ++step) {
    if (r(40) == 0) ++now;
    Buffer &x = b[r(kBuffers)];
    if (r(300) == 0) {  // the game writes a page of it: found at the next look, in this interval
      x.content++;
      Written((x.at + r(x.bytes)) >> 12, u32(now));
    }
    if (r(4000) == 0) drop(x);  // let go for room
    Answer &a = x.answer[r(2)];
    // GeometryObjectsQuick's questions in its order.
    bool ok = a.copy && a.kept;
    if (ok && a.gen != mesh_gen) {
      ok = drops.Stands(a.copy, a.gen);
      if (ok) a.gen = mesh_gen, ++stood; else a.kept = false;
    }
    if (ok && a.proven != u32(now)) {
      ok = a.pages && mesh_pages::Stand(a.pages, g_groups.data(), g_page_serial_super, a.proven, [&](u32 f, u32 l) { return PageSerialsOlder(f, l, a.proven); });
      if (ok) a.proven = u32(now), ++proofs;
    }
    if (ok) {
      ++hits;
      CHECK(x.copy.there && x.copy.span == a.span);
      // (A write in the very interval of the proof is seen by the next interval's: the rule of every whole copy.)
      if (x.copy.content != x.content) { bool this_interval = false; for (u32 p = x.at >> 12; p <= (x.at + x.bytes - 1) >> 12; ++p) this_interval |= g_page_serial[p] == u32(now); CHECK(this_interval); }
      continue;
    }
    // The long way: its copy holds the bytes, or a new one is made; the answer keeps range and span.
    ++lefts;
    if (x.copy.there && x.copy.content != x.content) drop(x);
    if (!x.copy.there) x.copy = {++spans, x.content, true};
    mesh_pages::Span s;
    s.Add(x.at, x.bytes);
    a = {&x.copy, x.copy.span, mesh_gen, u32(now), s.Word(), true};
  }
  CHECK(hits > 100000 && proofs > 10000 && lefts > 100 && stood > 100);
  std::printf("exports near %llu, far %llu; %llu draws the short way, %llu proofs, %llu the long one, %llu stood past another's drop\n", (unsigned long long)near,
              (unsigned long long)far, (unsigned long long)hits, (unsigned long long)proofs, (unsigned long long)lefts, (unsigned long long)stood);
  return bad != 0;
}
'''


def main():
    draw = read('render/draw.cpp')
    # The sources: what a kept span stands on.
    keep = block(draw, 'inline void GeometrySpanKeep(')
    assert 'c.proven_flush == g_flush_serial' in keep and 'c.bytes == bytes' in keep, 'the span is kept from a record not proven in this interval'
    make = block(draw, '[[gnu::noinline]] bool WholeGeometryMake(')
    assert make.count('GeometryRangeKeep(') == make.count('GeometrySpanKeep(') == make.count('GeometryAnswer &ga =') == 2, 'an answer made without its range or span'
    hit = block(draw, '[[gnu::noinline]] bool GeometryObjectsHit(')
    assert hit.count('GeometrySpanLeft(*a)') == hit.count('ProveCopyRange(') == 2
    assert all(m.start() > hit.index('ProveCopyRange(') for m in re.finditer(r'GeometrySpanKeep\(', hit))
    quick = block(draw, '[[gnu::noinline]] bool GeometryObjectsQuick(')
    assert quick.index('if (!all())') < quick.index('g.whole = true') and 'g.index' not in quick[:quick.index('if (!all())')], 'the geometry is filled before the last question'
    assert 'return !ExportsNear(pieces) || !GeometryExported(' in quick
    assert not re.search(r'static_cast<CachedStream \*>[^;]*\)->', quick), 'a hit reads a record'
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++')
    if not cxx:
        print('no host C++ compiler: skipped')
        return 0
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.cpp', 'w', encoding='utf-8').write(MAIN.replace('@OLDER@', block(draw, 'bool PageSerialsOlder(')))
        subprocess.check_call([cxx, '-std=c++20', '-O2', '-Wall', '-Wno-parentheses', '-I', ROOT + '/app/src', d + '/t.cpp', '-o', d + '/t.exe'])
        return subprocess.call([d + '/t.exe'])


if __name__ == '__main__':
    r = main()
    print('geometry_quick_test:', 'FAILED' if r else 'ok')
    sys.exit(r)
