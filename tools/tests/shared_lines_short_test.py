#!/usr/bin/env python3
"""port 2206 (pgr3-nx, 2026-12-30; renut_shared_lines_short, in-run A/B 6202): PushSharedDirty's short way against PushLines.

The program's own PushSharedDirty (render/draw.cpp) and PushLines (banjo_renut_record.h) go through random blocks, held copies and marked lines (the
block's 16-byte tail line among them, and bits past the block's end), each draw twice: by PushLines (the switch off) and by the short way (on), on
a stream of the same state. Checked: the command (its head, the block's words, every byte of its lines, its size), the cursor behind it, the held
copy, the marks left and the bytes counted are the same; with the vector copy and with the plain one. Forms broken on purpose are noticed.

    python tools/tests/shared_lines_short_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.join(HERE, '..', '..', 'app', 'src')
sys.path.insert(0, HERE)
from stage_pushes_test import NEON  # noqa: E402

TEST = r'''
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <utility>
#include <vector>
#include "renut_engine/gpu/stage_pushes.h"
#if defined(TEST_NEON)
#include <arm_neon.h>
#endif
using u8 = uint8_t; using u32 = uint32_t;
namespace banjo::renut_gpu {
int g_ab_off_plain = 0;
uint64_t g_counted = 0;
void CountPushedConstants(uint64_t bytes, int what) { if (what == 1) g_counted += bytes; }
namespace record {
struct EmitCursor { uint8_t *wp = nullptr, *publish_at = nullptr; } g_emit;
constexpr size_t kEmitRoom = 128u << 10;
struct Emitted { uint8_t *at; bool due; };
constexpr uint16_t kEmitOpD3PushGroups = 61, kEmitOpD3PushLines = 62;
inline Emitted EmitBegin(uint16_t op, size_t payload) {  // (banjo_renut_record.h's, without the chunks)
  const size_t size = 8 + ((payload + 7) & ~size_t(7));
  if (size > kEmitRoom) std::printf("FAIL: room\n"), std::exit(3);
  uint8_t *const p = g_emit.wp, *const next = p + size;
  g_emit.wp = next;
  const uint64_t head = uint64_t(op) | uint64_t(uint32_t(size)) << 32;
  std::memcpy(p, &head, sizeof(head));
  return {p + sizeof(head), next >= g_emit.publish_at};
}
inline void EmitEnd(const Emitted &e) { if (e.due) std::printf("FAIL: due\n"), std::exit(4); }
template <typename... Words> void PutWords(uint8_t *p, Words... words) { ((std::memcpy(p, &words, 4), p += 4), ...); }
@EMITS@
}  // namespace record
}  // namespace banjo::renut_gpu
struct SharedConstants { u8 b[1552]; };
constexpr u32 kSharedPushLine = 64, kSharedPushSize = u32(sizeof(SharedConstants));
constexpr uint64_t kPushedSharedOffset = 0x2200;
struct { uint64_t address = 0x70000; } g_pushed_buffers;
alignas(64) SharedConstants g_draw_sc;
struct { alignas(64) SharedConstants pushed_shared; } g_bound;
u32 g_sc_dirty = 0;
bool g_short = false;
inline bool SharedLinesShortOn() { return g_short; }
u32 PushSharedLineRuns(uint64_t, u32, const u8 *, u8 *) { std::printf("FAIL: A/B 1152's way\n"), std::exit(5); }
@PUSH@
alignas(64) u8 g_stream[2][8192];
int main() {
  std::mt19937_64 rng(1234);
  int bad = 0;
  uint64_t lines_pushed = 0, tails = 0;
  for (int round = 0; round < 20000 && bad < 10; ++round) {
    SharedConstants block, held;
    for (u8 &x : block.b) x = u8(rng());
    for (u8 &x : held.b) x = u8(rng());
    u32 lines = u32(rng());
    switch (rng() % 4) {
      case 0: lines &= 1u << (rng() % 25); break;  // one line (the usual draw)
      case 1: lines &= u32(rng()) & u32(rng()); break;
      case 2: lines |= 1u << 24; break;            // the tail with others
      default: break;
    }
    const u32 offset = u32(rng() % 64) * 8;        // where the command starts in its stream
    std::vector<u8> out[2], kept[2];
    uint64_t moved[2], counted[2];
    for (int way = 0; way < 2; ++way) {
      std::memset(g_stream[way], 0xEE, sizeof(g_stream[way]));
      banjo::renut_gpu::record::g_emit = {g_stream[way] + offset, g_stream[way] + sizeof(g_stream[way])};
      g_draw_sc = block, g_bound.pushed_shared = held, g_sc_dirty = lines, g_short = way == 1, banjo::renut_gpu::g_counted = 0;
      PushSharedDirty();
      if (g_sc_dirty) std::printf("FAIL: marks left (round %d)\n", round), ++bad;
      moved[way] = uint64_t(banjo::renut_gpu::record::g_emit.wp - (g_stream[way] + offset));
      out[way].assign(g_stream[way], g_stream[way] + sizeof(g_stream[way]));
      kept[way].assign(g_bound.pushed_shared.b, g_bound.pushed_shared.b + sizeof(SharedConstants));
      counted[way] = banjo::renut_gpu::g_counted;
    }
    if (out[0] != out[1]) std::printf("FAIL: the stream differs (round %d, lines %08X)\n", round, lines), ++bad;
    if (moved[0] != moved[1]) std::printf("FAIL: the cursor differs (round %d)\n", round), ++bad;
    if (kept[0] != kept[1]) std::printf("FAIL: the held copy differs (round %d)\n", round), ++bad;
    if (counted[0] != counted[1]) std::printf("FAIL: the count differs (round %d)\n", round), ++bad;
    lines_pushed += std::popcount(lines & 0x1FFFFFFu), tails += (lines >> 24) & 1;
  }
  if (!bad) std::printf("20000 pushes, %llu lines (%llu tails): the same commands, cursor, held copy and counts\n", (unsigned long long)lines_pushed,
                        (unsigned long long)tails);
  return bad ? 1 : 0;
}
'''


def cut(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


def main():
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or \
        next((p for p in (r'C:\devkitPro\msys2\clang64\bin\clang++.exe',) if os.path.exists(p)), None)
    if not cxx:
        print('SKIP: no host C++ compiler')
        return 0
    record = open(os.path.join(APP, 'renut_engine', 'gpu', 'banjo_renut_record.h'), encoding='utf-8').read().replace('\r\n', '\n')
    emits = 'namespace detail {\n' + cut(record, 'template <typename Copy>\n[[gnu::always_inline]] inline void PushGroups(',
                                         "// pgr4-nx (2026-12-09, A/B 588): the recorder's drawInstanced") + '}\n'
    draw = open(os.path.join(APP, 'renut_engine', 'gpu', 'render', 'draw.cpp'), encoding='utf-8').read().replace('\r\n', '\n')
    push = cut(draw, '[[gnu::noinline]] void PushSharedDirty() {', '\n#endif  // PLUME_DEKO3D')
    broken = {
        'real': None,
        'the tail copied as a whole line': ('if (at < kWhole * kSharedPushLine) [[likely]] {', 'if (at <= kWhole * kSharedPushLine) [[likely]] {'),
        'the held copy left as it was': ('vst1q_u8(keep, a), vst1q_u8(keep + 16, b), vst1q_u8(keep + 32, c), vst1q_u8(keep + 48, d);', ''),
        'the lines past the block pushed': ('lines & banjo::renut_gpu::stage_pushes::LinesIn(kSharedPushSize); rest;', 'lines & 0x7FFFFFFu; rest;'),
        'the head without the marked lines\' word': ('record::PutWords(p + 8, kSharedPushSize, lines);', 'record::PutWords(p + 8, kSharedPushSize, 0u);'),
    }
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        neon = os.path.join(d, 'neon')
        os.makedirs(os.path.join(neon, 'renut_engine', 'gpu'))
        open(os.path.join(neon, 'arm_neon.h'), 'w', encoding='utf-8').write(NEON)
        rules = open(os.path.join(APP, 'renut_engine', 'gpu', 'stage_pushes.h'), encoding='utf-8').read()
        open(os.path.join(neon, 'renut_engine', 'gpu', 'stage_pushes.h'), 'w', encoding='utf-8').write(rules.replace('#if defined(__aarch64__)', '#if 1'))
        for i, (name, change) in enumerate(broken.items()):
            p = push
            if change:
                if p.count(change[0]) != 1:
                    print('FAIL: the text to break is gone:', name)
                    bad += 1
                    continue
                p = p.replace(*change)
            for form, include, body in (('plain', APP, p), ('NEON', neon, p.replace('#if defined(__aarch64__)', '#if 1'))):
                if name != 'real' and form == 'plain' and 'vst1q' in change[0]:
                    continue  # (that break is in the vector copy)
                src, exe = os.path.join(d, 't%d%s.cpp' % (i, form)), os.path.join(d, 't%d%s.exe' % (i, form))
                open(src, 'w', encoding='utf-8').write(
                    ('#define TEST_NEON 1\n' if form == 'NEON' else '') + TEST.replace('@EMITS@', emits).replace('@PUSH@', body))
                r = subprocess.run([cxx, '-std=c++23', '-O2', '-w', '-I', include, '-o', exe, src] + (['-static'] if os.name == 'nt' else []),
                                   capture_output=True, text=True)
                if r.returncode:
                    print(name, form, 'does not compile:\n', r.stderr[:4000])
                    return 1
                run = subprocess.run([exe], capture_output=True, text=True, timeout=200)
                print('%s (%s): %s' % (name, form, run.stdout.strip().split('\n')[0] if run.stdout.strip() else 'code %d' % run.returncode))
                if (run.returncode == 0) != (name == 'real'):
                    print('FAIL' if name == 'real' else 'FAIL: not noticed')
                    bad += 1
    print('ok' if not bad else '%d faults' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
