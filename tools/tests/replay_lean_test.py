#!/usr/bin/env python3
"""banjo-nx (2026-12-29, banjo_renut_replay_lean): an op's state as the lean replay loop applies it is what the general loop's functions make of it.

guest/replay_lean_rule.h as it is, against the program's own ApplyState, ApplyExtents and ApplyResources (cut out of guest/command_buffers.cpp
with the constants they use) on random ops one after another: the device image, the group pointers, the slots' extents and the resources
must be the same bytes after every op, and nothing past the image's end may be written. The state's line count is the general loop's.
Also the text the rule leans on: a recording's lists are emptied where a new one starts, and every op that is no draw is in its list.

    python tools/tests/replay_lean_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GUEST = ROOT + '/app/src/renut_engine/gpu/guest'
CODE = r'''
#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <random>
#include <utility>
#include <vector>
#include "replay_lean_rule.h"
using u8 = uint8_t; using u32 = uint32_t; using i32 = int32_t;
// Nuts & Bolts' device (d3d.h): the fetch constants, the 512 float constants, the tail.
namespace d3d { constexpr u32 kDeviceSnapshotSize = 12720, kTextureFetchSlots = 26; }
constexpr u32 kFetchBegin = 0x480, kVertexShaderF = 0x780, kPixelShaderF = 0x1780, kTailBegin = 0x2780, kConstantGroupBytes = 64;
constexpr u32 kChunkBytes = 64, kFetchChunks = 12, kTailBytes = d3d::kDeviceSnapshotSize - kTailBegin;
constexpr u32 kTailChunks = (kTailBytes + 63) / 64, kPlainChunks = kFetchChunks + kTailChunks;
constexpr uint64_t kAllChunks = (uint64_t(1) << kPlainChunks) - 1;
constexpr u32 kStreamStateBytes = 512;
bool g_group_pointers_verify = false;
struct TextureObject { char bytes[192]; };
struct GeometryObject { char bytes[192]; };
struct SlotExtent { u32 pages[2], sizes[2]; };
struct DrawSlotExtents { u32 mask = 0, clear = 0, zone = 0; SlotExtent slot[d3d::kTextureFetchSlots]; };
struct DrawResources {
  TextureObject *slot[d3d::kTextureFetchSlots] = {};
  u32 mask = 0; mutable u32 stood = 0; u32 ib[3] = {}; bool ib_valid = false; u32 vb_mask = 0; u32 vb[16][2] = {}; u32 obj_mask = 0;
  GeometryObject *streams[16] = {}; GeometryObject *index_obj = nullptr;
};
void PrefetchGeometryCopies(const GeometryObject *, bool) {}
@PROGRAM@
namespace lean = renut::gpu::replay_lean;
using P = lean::Places<kFetchChunks, kFetchBegin, kTailBegin, kPlainChunks, kLastChunkBytes>;
constexpr u32 kGuard = 64;
struct World {
  alignas(64) u8 state[d3d::kDeviceSnapshotSize + kGuard];
  const u8 *groups[128 + 2];
  DrawSlotExtents extents;
  DrawResources resources;
};
World a, b;
int main() {
  std::mt19937_64 rng(4100);
  std::memset(static_cast<void *>(&a), 0x5A, sizeof(a));
  std::memcpy(static_cast<void *>(&b), &a, sizeof(a));
  std::vector<u8> arena(1 << 16);
  static TextureObject textures[64];
  static GeometryObject geometry[64];
  long bad = 0, asked = 0;
  for (int op = 0; op < 300000; ++op) {
    if (op % 64 == 0) for (size_t i = 0; i < arena.size(); i += 8) { const uint64_t v = rng(); std::memcpy(&arena[i], &v, 8); }
    const auto few = [&](u32 most) { uint64_t m = 0; for (u64_t_n n = rng() % (most + 1); n; --n) m |= uint64_t(1) << (rng() & 63); return m; };
    const bool all = rng() % 50 == 0;
    uint64_t plain = all ? kAllChunks : few(6) & kAllChunks, vs = all ? ~uint64_t(0) : few(6), ps = all ? ~uint64_t(0) : few(4);
    if (rng() % 3 == 0) vs |= (uint64_t(0xF) << 60) >> (rng() & 63);          // (runs of groups)
    if (rng() % 8 == 0) plain |= uint64_t(1) << (kPlainChunks - 1);            // the short last chunk
    const u8 *const from = arena.data() + (rng() % 512) * 8;
    ApplyState(a.state, from, plain, vs, ps, a.groups);
    const u8 *p = lean::ApplyChunks<P>(b.state, from, plain);
    p = lean::PointGroups(b.groups, p, vs);
    lean::PointGroups(b.groups + 64, p, ps);
    const u32 bytes = u32(std::popcount(plain)) * kChunkBytes + u32(std::popcount(vs) + std::popcount(ps)) * kConstantGroupBytes;
    u32 lines = 0;
    for (u32 at = 0; at < std::min(bytes, kStreamStateBytes); at += 64) ++lines;
    bad += lean::StateLines(plain, vs, ps, kStreamStateBytes / 64) != lines;
    // extents: the changed slots, those of them with one, those far from every export
    u8 *const record = arena.data() + 60000;
    u32 changed = u32(few(5)) & ((1u << d3d::kTextureFetchSlots) - 1), slots = changed & u32(rng()), clear = changed & ~slots & u32(rng());
    std::memcpy(record, &changed, 4); std::memcpy(record + 4, &slots, 4); std::memcpy(record + 8, &clear, 4);
    ApplyExtents(a.extents, record);
    lean::ApplyExtents(b.extents, record);
    // resources, as FinishResources writes them
    ResourceHead head;
    head.slots = u32(few(5)) & ((1u << d3d::kTextureFetchSlots) - 1);
    head.flags = u32(rng()) & 7;
    for (u32 &w : head.ib) w = u32(rng());
    head.vb_mask = u32(few(3)) & 0xFFFF;
    u8 *to = record;
    const auto put = [&](const auto &v) { std::memcpy(to, &v, sizeof(v)); to += sizeof(v); };
    put(head);
    for (u32 m = head.slots; m; m &= m - 1) { TextureObject *o = rng() % 4 ? &textures[rng() & 63] : nullptr; put(o); }
    for (u32 m = head.vb_mask; m; m &= m - 1) { const uint64_t w = rng(); put(w); }
    if (head.flags & 2) {
      const u32 mask[2] = {rng() % 5 ? head.vb_mask & u32(rng()) : 0, 0};
      put(mask);
      for (u32 m = mask[0]; m; m &= m - 1) { GeometryObject *o = &geometry[rng() & 63]; put(o); }
    }
    if (head.flags & 4) { GeometryObject *o = &geometry[rng() & 63]; put(o); }
    ApplyResources(a.resources, record, true, false);
    lean::ApplyDrawResources<ResourceHead>(b.resources, record, [&](const GeometryObject *o, bool) { asked += o != nullptr; });
    if (std::memcmp(static_cast<void *>(&a), &b, sizeof(a)) != 0) { ++bad; std::memcpy(static_cast<void *>(&b), &a, sizeof(a)); }
  }
  for (u32 i = 0; i < kPlainChunks; ++i) bad += P::At(i) != ChunkOffset(i);
  std::printf(bad ? "%ld BAD\n" : "ALL OK (%ld different, %ld objects asked for)\n", bad, asked);
  return bad != 0;
}
'''


def cut(text, start, end='\n}\n'):
    assert text.count(start) == 1, (text.count(start), start)
    a = text.index(start)
    return text[a:text.index(end, a) + len(end)]


def main():
    t = open(GUEST + '/command_buffers.cpp', encoding='utf-8').read().replace('\r\n', '\n')
    program = '\n'.join([
        cut(t, 'constexpr u32 ChunkOffset(u32 i) {'),
        cut(t, 'constexpr u32 kLastChunkBytes =', ';\n'),
        cut(t, 'constexpr u32 ChunkSize(u32 i) {'),
        cut(t, 'template <typename F>\nvoid ForEachGroupRun('),
        cut(t, 'void ApplyState(u8 *state, const u8 *from, uint64_t plain_dirty,'),
        cut(t, 'struct ResourceHead {', '\n};\n'),
        cut(t, 'inline void ApplyResources(DrawResources &table,'),
        cut(t, 'inline void ApplyExtents(DrawSlotExtents &table,'),
    ])
    code = CODE.replace('@PROGRAM@', program).replace('u64_t_n', 'uint64_t')
    # A new recording empties its lists, and the ops that are no draws are in them.
    clear = cut(t, '  void ClearSortPlan() {', '\n  }\n')
    for name in ('ups', 'others', 'runs', 'sort_facts'):
        assert re.search(r'\b' + name + r'\.clear\(\);', clear), name
    for start, line in (('void RecordClear(', 'buffer->others.emplace_back()'), ('void RecordResolve(', 'buffer->others.emplace_back()'),
                        ('void RecordRun(', 'buffer->runs.push_back(command_buffer_va)')):
        assert line in cut(t, start), start
    assert len(re.findall(r'NewOp\([^;]*OpKind::(?:Clear|Resolve|Run)\b', t)) == 3, 'another place records an op that is no draw'
    cxx = next((c for c in ('clang++', 'g++', 'C:/devkitPro/msys2/clang64/bin/clang++.exe') if shutil.which(c)), None)
    if not cxx:
        print('skipped: no host C++ compiler')
        return 0
    with tempfile.TemporaryDirectory() as d:
        src, exe = d + '/t.cpp', d + '/t.exe'
        open(src, 'w', encoding='utf-8').write(code)
        r = subprocess.run([cxx, '-std=c++20', '-O2', '-Wall', '-I' + GUEST, src, '-o', exe], capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[:4000])
            return 1
        r = subprocess.run([exe], capture_output=True, text=True)
        print(r.stdout.strip())
        return r.returncode


if __name__ == '__main__':
    sys.exit(main())
