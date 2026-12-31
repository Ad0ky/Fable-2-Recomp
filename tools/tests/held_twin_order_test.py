#!/usr/bin/env python3
"""Port 2326 (LP3-nx's review): a held tile twin is queued before any draw another thread makes after it. FlushHeldTwin and TakeTwinCapture
(backend/queued.cpp) cut out of the source and run by two threads: one queues the held draw through the push hook, the queue is slow, and the
other makes a newer draw meanwhile. The order before (the flag cleared first) is the planted mistake. And port 2327: UpDrawFits.
Run: python tools/tests/held_twin_order_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/') + '/app/src/renut_engine/gpu/'
cxx = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++'), shutil.which('g++')) if c and os.path.isfile(c)), None)
if not cxx:
    print('held_twin_order_test: no C++ compiler: not run')
    sys.exit(0)


def take(text, start):
    at = text.index(start)
    depth, i = 0, text.index('{', at)
    while True:
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        i += 1
        if not depth:
            return text[at:i]


queued = open(ROOT + 'backend/queued.cpp', encoding='utf-8').read()
hooks = open(ROOT + 'd3d/hooks/draw.cpp', encoding='utf-8').read()
flush, capture = take(queued, 'void FlushHeldTwin() {'), take(queued, 'bool TakeTwinCapture(')
fits = take(hooks, 'constexpr bool UpDrawFits(')

PROGRAM = r'''
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>
using u8 = uint8_t; using u32 = uint32_t; using u64 = uint64_t;
struct DrawCall {
  bool tessellation = false, indexed = false;
  const u8 *up_vertices = nullptr, *up_indices = nullptr;
  u32 primitive = 0, start_vertex = 0, count = 0, base_vertex = 0, start_index = 0, own_declaration = 0;
};
struct DrawCapture { DrawCall call; bool staged = false; std::vector<u8> vertices, indices; int id = 0; };
struct HeldTwin { DrawCapture *capture = nullptr; u32 device_va = 0; int tile = -1; };
std::mutex g_twin_mutex;
HeldTwin g_twin_held;
std::atomic<bool> g_twin_holding{false};
thread_local bool t_twin_queueing = false;
std::atomic<uint64_t> g_twin_holds{0}, g_twin_flush_hook{0}, g_twin_flush_draw{0}, g_twin_flush_draw_tess{0};
namespace banjo::renut_gpu { int g_ab_off_plain = 0; }
int g_tile = 0;
int TwinTileOf(u32, u32 &tiles) { tiles = 2; return g_tile; }
bool TwinOnLatched() { return true; }
void FlushHeldTwin();
namespace render_thread { void RunBeforePushHook(int) {} }
std::mutex g_order_mutex;
std::vector<int> g_order;
std::atomic<bool> g_in_push{false};
void Push(int id) {
  if (t_twin_queueing) {  // the held one's: slow, as with a full ring
    g_in_push = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  std::lock_guard lock(g_order_mutex);
  g_order.push_back(id);
}
void QueueCapture(DrawCapture *c) { Push(c->id); }
void QueueTwinPair(DrawCapture *a, DrawCapture *b) { Push(a->id * 100 + b->id); }
%s
%s
%s
int main() {
  int bad = 0;
  for (int way = 0; way < 3; ++way) {  // the held draw goes by the hook, by another draw, with its twin
    g_order.clear(), g_in_push = false;
    DrawCapture held, next, newer;
    held.id = 1, next.id = 2, newer.id = 3;
    held.call.tessellation = true, held.call.count = 9;
    next.call = held.call;
    if (way == 1) next.call.count = 8;
    g_tile = 0;
    if (!TakeTwinCapture(16, held.call, &held) || !g_twin_holding) ++bad;
    g_tile = 1;
    std::thread first([&] {
      if (way == 0) FlushHeldTwin();
      else if (!TakeTwinCapture(16, next.call, &next)) QueueCapture(&next);
    });
    while (!g_in_push) std::this_thread::yield();
    if (!TakeTwinCapture(16, newer.call, &newer)) QueueCapture(&newer);  // no twin: taken only if one is held
    first.join();
    if (g_order.empty() || g_order[0] != (way == 2 ? 102 : 1) || g_twin_holding) bad += 10;
    if (g_order.size() != (way == 1 ? 3u : 2u)) bad += 100;
  }
  if (!UpDrawFits(3, 32, 0, 0) || !UpDrawFits(0x10000, 512, 0x10000, 2) || !UpDrawFits(4, 0, 0, 0) || !UpDrawFits(1u << 20, 32, 1u << 20, 4)) bad += 1000;
  if (UpDrawFits(0x20000000, 32, 0, 0) || UpDrawFits(3, 1028, 0, 0) || UpDrawFits(3, 32, 0x80000000u, 2) || UpDrawFits(~u64(0) >> 32, 1024, 0, 0)) bad += 1000;
  std::printf("%%d\n", bad);
}
'''


def run(f, c):
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.cpp', 'w', encoding='utf-8').write(PROGRAM % (f, c, fits))
        env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
        p = subprocess.run([cxx, '-std=c++20', '-O2', '-w', '-static', '-o', d + '/t.exe', d + '/t.cpp'], capture_output=True, text=True, env=env)
        if p.returncode:
            print(p.stderr[:3000])
            return None
        return int(subprocess.run([d + '/t.exe'], capture_output=True, text=True, env=env).stdout)


fails = []
if (got := run(flush, capture)) != 0:
    fails.append(f'as it is: {got}')


def early(text):  # the flag cleared as soon as nothing is held, as it was
    text = re.sub(r'\n *g_twin_holding\.store\(false[^\n]*', '', text)
    return re.sub(r'(g_twin_held = \{\};)', r'\1 g_twin_holding.store(false);', text, count=1)


if not run(early(flush), early(capture)):
    fails.append('the old order was not found')
print('held_twin_order_test:', '; '.join(fails) or 'ok')
sys.exit(1 if fails else 0)
