#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_gpu7_index_ranges, A/B 4454): EmitFastDraw, EmitOtherPieces (render/draw.cpp) and range_cull::Take (render/range_cull.inl) as they stand,
against a list that says what it is given: a draw that its recording cut has to read the indices of its pieces, in their order, from the list that the whole draw would have
read; the streams go with the first piece, base vertex and index buffer are the whole draw's, and so is the answer. A cut that is of another list (a depth twin's or the
game's, another count) or a draw of several instances is drawn whole and counted. Then mistakes are planted, each of which has to be noticed."""
import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RENDER = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render')
CLANG = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe',) if os.path.exists(c)), 'clang++')
HEAD = r'''
#include <cstdio>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>
#include "renut_engine/gpu/render/recorded_view_rule.h"
#define PLUME_DEKO3D 1
using u32 = uint32_t; using u8 = uint8_t;
namespace recorded_view = renut::gpu::recorded_view;
struct Done { int kind; u32 count, instances, first; int32_t base; u32 streams; const void *buffer; uint64_t offset; int format; };
std::vector<Done> g_done; int g_binds;
const void *g_buffer; uint64_t g_offset; int g_format;
namespace plume {
enum class RenderFormat { R16_UINT, R32_UINT };
struct RenderBuffer {};
struct RenderBufferReference { const RenderBuffer *ref = nullptr; uint64_t offset = 0; RenderBufferReference() = default; RenderBufferReference(const RenderBuffer *r, uint64_t o) : ref(r), offset(o) {} };
struct RenderIndexBufferView { RenderBufferReference buffer; u32 size = 0; RenderFormat format{}; RenderIndexBufferView() = default; RenderIndexBufferView(RenderBufferReference b, u32 s, RenderFormat f) : buffer(b), size(s), format(f) {} };
struct RenderCommandList {
  void drawIndexedInstanced(u32 n, u32 i, u32 f, int32_t b, u32) { g_done.push_back({0, n, i, f, b, 0, g_buffer, g_offset, g_format}); }
  void drawInstanced(u32 n, u32 i, u32 f, u32) { g_done.push_back({3, n, i, f, 0, 0, nullptr, 0, 0}); }
};
}
struct Geometry { bool indexed = true; plume::RenderIndexBufferView index_view; u32 first_index = 0, index_count = 0, instance_count = 1, whole_base = 0, vertex_count = 0; };
struct ShaderRecord {};
enum { kFwWholeIndexPlace, kFtOpsInline };
bool Fw(uint64_t w, u32 b) { return w >> b & 1; }
bool Ft(uint64_t w, u32 b) { return w >> b & 1; }
bool OpsInline(plume::RenderCommandList *, bool on) { return on; }
u32 Pgr3DrawTag() { return 0; }
u32 Pgr3DiagCount(u32 n) { return n; }
struct { uintptr_t index_chunk = 0; } g_bound;
int g_new_streams[4];
void SetIndexBuffer(plume::RenderCommandList *, const plume::RenderIndexBufferView &v, bool) { ++g_binds; g_buffer = v.buffer.ref, g_offset = v.buffer.offset, g_format = int(v.format); }
namespace renut::gpu::census { enum { kHostDraw }; struct Scope { explicit Scope(int) {} }; }
namespace banjo::renut_gpu::record::detail {
void DrawStreams(bool indexed, u32 n, u32 i, u32 f, int32_t b, u32, const int *, u32 streams) { g_done.push_back({indexed ? 1 : 3, n, i, f, b, streams, g_buffer, g_offset, g_format}); }
void DrawIndexed(u32 n, u32 i, u32 f, int32_t b, u32) { g_done.push_back({2, n, i, f, b, 0, g_buffer, g_offset, g_format}); }
void Draw(u32 n, u32 i, u32 f, u32) { g_done.push_back({3, n, i, f, 0, 0, nullptr, 0, 0}); }
}
plume::RenderBuffer g_game[2], g_lists;
namespace depth_twins {
u32 g_draw_twin = 0, g_twin_count = 0, g_twin_first = 0;
void Take(const ShaderRecord &, plume::RenderIndexBufferView &v, u32 &first, u32 &count) { v.buffer = {&g_lists, 4096}; first = g_twin_first; count = g_twin_count; }
}
namespace range_cull {
using recorded_view::Cut;
enum Not : u32 { NOT };
struct State { uint64_t taken = 0, twins = 0, copies = 0, pieces = 0, indices = 0, left = 0, not_taken[kNotCount] = {}; } g_state;
const Cut *g_draw = nullptr;
//@@
}
'''
MAIN = r'''
int g_bad;
#define CHECK(x) do { if (!(x) && g_bad++ < 10) printf("WRONG line %d: %s\n", __LINE__, #x); } while (0)
int main() {
  std::mt19937 rng(11);
  const auto below = [&](u32 n) { return u32(rng() % n); };
  plume::RenderCommandList cmd;
  ShaderRecord shader;
  uint64_t cuts = 0, whole_all_the_same = 0, twins = 0;
  for (int turn = 0; turn < 300000; ++turn) {
    Geometry g;
    const bool wide = below(4) == 0, whole = below(12) != 0, base_draw = below(2);
    g.indexed = below(20) != 0;
    g.index_view = {{&g_game[below(2)], uint64_t(below(5000)) * 2 + (below(40) == 0)}, 40000, wide ? plume::RenderFormat::R32_UINT : plume::RenderFormat::R16_UINT};
    if (wide && below(8)) g.index_view.buffer.offset &= ~3ull;
    g.first_index = below(9000), g.index_count = 3 * (400 + below(4000)), g.instance_count = below(12) ? 1 : 2 + below(3), g.whole_base = below(3000), g.vertex_count = below(500);
    const int32_t place = below(5000);
    const uint64_t fw = below(30) != 0, ft = below(3) ? uint64_t(1) << kFtOpsInline : 0;
    const u32 streams = below(3) == 0 ? 1 + below(4) : 0;
    const ShaderRecord *const alone = below(2) ? &shader : nullptr;
    depth_twins::g_draw_twin = below(2) ? 77 : 0, depth_twins::g_twin_count = 3 * (400 + below(3000)), depth_twins::g_twin_first = below(700);
    const bool twin = alone && depth_twins::g_draw_twin && whole && fw;
    const u32 count = twin ? depth_twins::g_twin_count : g.index_count;
    // The draw without a cut, for its answer and what it binds.
    const auto bound = g_bound; const auto buffer = g_buffer; const auto offset = g_offset; const int format = g_format;
    if (below(6) == 0) g_bound = {};
    const auto before = g_bound;
    g_done.clear(), g_binds = 0, range_cull::g_draw = nullptr;
    const u32 answer = EmitFastDraw(&cmd, g, whole, base_draw, place, fw, ft, streams, alone);
    const std::vector<Done> plain = g_done;
    const int binds = g_binds;
    const auto behind = g_bound.index_chunk;
    CHECK(plain.size() == 1);
    // The same with one.
    recorded_view::Cut cut;
    cut.count = count, cut.twin = twin, cut.copies = below(2), cut.pieces = 1 + below(4);
    u32 at = 3 * below(3);
    for (u32 k = 0; k < cut.pieces; ++k) {
      cut.piece[k] = {at, 3 * (1 + below(90))};
      at += cut.piece[k].count + 3 * (1 + below(30));
    }
    cut.left = below(1000);
    const u32 kind = below(5) ? 0 : 1 + below(2);  // (one of another list)
    if (kind == 1) cut.twin = !cut.twin;
    if (kind == 2) cut.count += 3;
    g_bound = before, g_buffer = buffer, g_offset = offset, g_format = format;
    (void)bound;
    g_done.clear(), g_binds = 0, range_cull::g_state = {}, range_cull::g_draw = &cut;
    CHECK(EmitFastDraw(&cmd, g, whole, base_draw, place, fw, ft, streams, alone) == answer);
    CHECK(g_binds == binds && g_bound.index_chunk == behind);
    const auto &s = range_cull::g_state;
    const bool asked = g.indexed && whole && fw, taken = asked && !kind && g.instance_count == 1;
    CHECK((range_cull::g_draw == nullptr) == asked);
    CHECK(s.taken == taken && s.not_taken[range_cull::kNotInstances] == (asked && g.instance_count != 1) && s.not_taken[range_cull::kNotList] == (asked && kind && g.instance_count == 1));
    const Done &w = plain[0];
    if (!taken) {
      whole_all_the_same += asked;
      CHECK(g_done.size() == 1 && g_done[0].kind == w.kind && g_done[0].count == w.count && g_done[0].first == w.first && g_done[0].instances == w.instances && g_done[0].streams == w.streams);
      continue;
    }
    ++cuts, twins += twin;
    CHECK(s.pieces == cut.pieces && s.twins == twin && s.copies == cut.copies && s.indices == count && s.left == cut.left && w.count == count);
    CHECK(g_done.size() == cut.pieces);
    for (u32 k = 0; k < g_done.size() && k < cut.pieces; ++k) {
      const Done &d = g_done[k];
      CHECK(d.first == w.first + cut.piece[k].first && d.count == cut.piece[k].count && d.instances == 1 && d.base == w.base);
      CHECK(d.buffer == w.buffer && d.offset == w.offset && d.format == w.format);
      CHECK(d.streams == (k ? 0 : w.streams) && d.kind == (k ? (ft ? 2 : 0) : w.kind));
    }
  }
  CHECK(cuts > 100000 && whole_all_the_same > 10000 && twins > 10000);
  printf("%llu draws in pieces, %llu of them by a twin's list; %llu whole all the same\n", (unsigned long long)cuts, (unsigned long long)twins, (unsigned long long)whole_all_the_same);
  return g_bad != 0;
}
'''
FAULTS = [
    ('the first piece at the list\'s beginning', 'first_drawn += cut->piece[0].first', 'first_drawn += 0'),
    ('the first piece as long as the list', 'index_count = cut->piece[0].count, ', ''),
    ('the others from the first piece on', 'EmitOtherPieces(cmd, *cut, first_index,', 'EmitOtherPieces(cmd, *cut, first_drawn,'),
    ('the others without the base vertex', 'EmitOtherPieces(cmd, *cut, first_index, base_draw ? int32_t(geometry.whole_base) + whole_place : 0,', 'EmitOtherPieces(cmd, *cut, first_index, 0,'),
    ('the last piece forgotten', 'for (u32 k = 1; k < cut.pieces; ++k)', 'for (u32 k = 1; k + 1 < cut.pieces; ++k)'),
    ('the first piece again', 'for (u32 k = 1; k < cut.pieces; ++k)', 'for (u32 k = 0; k < cut.pieces; ++k)'),
    ('an answer that is not the whole draw\'s', '    return first_index;\n  }\n  ::renut', '    return first_drawn;\n  }\n  ::renut'),
    ('the pieces of the other list', 'cut->twin != twin || ', ''),
    ('the pieces of a list of another length', 'cut->count != count || ', ''),
    ('several instances', ' || instances != 1', ''),
    ('the pieces left for the next draw', 'std::exchange(g_draw, nullptr)', 'g_draw'),
    ('the twin\'s list not looked at', 'index_view.buffer.ref != geometry.index_view.buffer.ref', 'false'),
]


def between(text, a, b):
    at = text.index(a)
    return text[at:text.index(b, at) + len(b)]


def run(folder, number, fault):
    draw, ranges = (open(os.path.join(RENDER, f), encoding='utf-8').read().replace('\r\n', '\n') for f in ('draw.cpp', 'range_cull.inl'))
    parts = [between(ranges, '[[gnu::noinline]] const Cut *Take(', '\n}\n'), between(draw, '[[gnu::noinline]] void EmitOtherPieces(', '\n}\n'),
             between(draw, '[[gnu::always_inline]] inline u32 EmitFastDraw(', '\n}\n')]
    if fault:
        if sum(p.count(fault[1]) for p in parts) != 1:
            return -1, 'the text to break is there %d times' % sum(p.count(fault[1]) for p in parts)
        parts = [p.replace(fault[1], fault[2]) for p in parts]
    names = re.search(r'enum Not : u32 \{([^}]*)\};', ranges)[1]
    source, exe = os.path.join(folder, '%d.cpp' % number), os.path.join(folder, '%d.exe' % number)
    open(source, 'w', encoding='utf-8').write(HEAD.replace('NOT', names, 1).replace('//@@', parts[0]) + parts[1] + parts[2] + MAIN)
    env = dict(os.environ, PATH=os.path.dirname(CLANG) + os.pathsep + os.environ.get('PATH', ''))
    r = subprocess.run([CLANG, '-std=c++20', '-O1', '-w', '-static', '-I', os.path.join(ROOT, 'app', 'src'), source, '-o', exe], capture_output=True, text=True, env=env)
    if r.returncode:
        return -1, r.stderr[:2000]
    r = subprocess.run([exe], capture_output=True, text=True, timeout=300, env=env)
    return r.returncode, r.stdout.strip()


def main():
    bad = 0
    with tempfile.TemporaryDirectory() as folder, concurrent.futures.ThreadPoolExecutor(2) as pool:
        for fault, (code, said) in zip([None] + FAULTS, pool.map(lambda x: run(folder, *x), enumerate([None] + FAULTS))):
            if not fault:
                print('ok' if code == 0 else 'FAILED', said)
                bad += code != 0
            elif code <= 0:
                print('FAILED: not noticed:' if code == 0 else 'FAILED:', fault[0], said)
                bad += 1
    print('emit_pieces_test: %d faults planted, %s' % (len(FAULTS), 'FAILED' if bad else 'all noticed; ok'))
    return bool(bad)


if __name__ == '__main__':
    sys.exit(main())
