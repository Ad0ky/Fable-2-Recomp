#!/usr/bin/env python3
"""Port 2357 (renut_cache_walk_slices): the passes over the kept vertex and index copies, a sixteenth of them a frame. The renderer's own text
(render/draw.cpp: the two rules, DropReplacedRanges, the walk and the part of the frame's end that begins it) over random caches that draws use,
fill and make grow, with pressure that comes and goes, against the whole passes' rules: nothing goes that a pass would have kept, everything
goes that a pass takes, a few frames later, no memo and no last pointer names an entry that is gone, and the byte counts stay right.
  python tools/tests/cache_walk_slices_test.py        (with the faults planted: each must be seen)"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CLANG = 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
RENDER = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render')
DRAW = open(os.path.join(RENDER, 'draw.cpp'), encoding='utf-8').read().replace('\r\n', '\n')
RULE = open(os.path.join(RENDER, 'cache_walk_slices.h'), encoding='utf-8').read().replace('\r\n', '\n')
assert RULE.count('kSliceFrom = 4096;') == 1
RULE = RULE.replace('kSliceFrom = 4096;', 'kSliceFrom = 400;')  # (an eighth of a level's entries, for the time it takes)


def between(source, start, end):
    a = source.index(start)
    return source[a:source.index(end, a)]


PRELUDE = r'''
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "stream_cache_math.h"
#include "cache_walk_slices.h"
using namespace renut::gpu;
using u8 = uint8_t; using u32 = uint32_t;
#define REXCVAR_DEFINE_BOOL(name, value, ...) static bool key_##name = value; static Lifecycle life_##name = Lifecycle()
#define REXCVAR_GET(name) key_##name
struct Lifecycle { Lifecycle lifecycle(int) { return *this; } };
namespace rex::cvar { struct Lifecycle { static constexpr int kInitOnly = 0; }; }
namespace banjo::renut_gpu {
static int g_ab_off_plain = 0; static bool g_low = false; static uint64_t g_most = 1ull << 40;
static bool MemoryLow() { return g_low; } static bool MemoryCritical() { return false; }
static uint64_t StreamCacheMaxBytes(uint64_t) { return g_most; }
}
namespace sasrt::gpu_round { enum { kRt2DropThrottle }; static bool On(int) { return false; } static void Count(int, int = 0, int = 0) {} }
static bool HeapShort() { return false; } static bool DrawDataAbOff(int, int) { return false; }
struct StreamKey { const u8 *guest; uint64_t layout_hash; u32 stream, stride, count, endian; bool operator==(const StreamKey &) const = default; };
struct StreamKeyHash { size_t operator()(const StreamKey &k) const { return size_t((uintptr_t(k.guest) * 31 + k.count) * 0x9E3779B97F4A7C15ull + k.stride); } };
struct IndexKey { const u8 *src; u32 count, primitive, endian; bool is32; bool operator==(const IndexKey &) const = default; };
struct IndexKeyHash { size_t operator()(const IndexKey &k) const { return size_t((uintptr_t(k.src) * 31 + k.count) * 0x9E3779B97F4A7C15ull + k.primitive); } };
struct Record { bool copy = false; u32 bytes = 0; uint64_t last_used = 0; bool whole = false, named = false; };
struct CachedStream : Record {}; struct CachedIndices : Record {};
struct WholeSpan { const u8 *lo, *hi; uint64_t layout_hash; u32 stream, stride; uint64_t frame; };
static std::unordered_map<StreamKey, CachedStream, StreamKeyHash> g_stream_cache; static std::unordered_map<IndexKey, CachedIndices, IndexKeyHash> g_index_cache;
static std::unordered_map<int, int> g_up_indices;
static std::vector<WholeSpan> g_whole_spans;
static uint64_t g_stream_cache_frame = 0, g_stream_cache_bytes = 0, g_replaced_bytes = 0, g_ranges_forgotten = 0, g_stream_cache_refused = 0, g_evict_last_frame = 0;
static size_t g_cache_walk_left = 0; static bool g_cache_walk = false;
constexpr uint64_t kWholeReplaceFrames = 4, kWholeReplacePeriod = 16, kRangeIdleFrames = 120, kStreamCacheMaxBytes = 0; constexpr u32 kWholeIndexPrimitive = 0x80000000u;
static struct { u32 draining_ = UINT32_MAX; } g_copy_pool;
struct Memo { std::unordered_set<const void *> holds; void Forget(size_t, const void *e) { holds.erase(e); } void Clear() { holds.clear(); } } g_stream_memo, g_index_memo;
static std::unordered_set<const void *> g_whole_last;  // what names whole entries
static void ClearWholeLast() { g_whole_last.clear(); }
template <class C> static void Drop(C &c) { if (c.copy) g_stream_cache_bytes -= c.bytes, c.copy = false, c.bytes = 0; }
static void DropCachedCopy(CachedStream &c) { Drop(c); } static void DropCachedIndices(CachedIndices &c) { Drop(c); }
static bool g_second = true; static bool SecondSightingOn() { return g_second; }
'''

MAIN = r'''
static const u8 *At(uint64_t a) { return reinterpret_cast<const u8 *>(uintptr_t(a)); }
static int bad = 0;
#define CHECK(ok, ...) do { if (!(ok) && bad++ < 6) { std::printf(__VA_ARGS__); std::puts(""); } } while (0)
static uint64_t g_idle = 1200;
static void EndOfFrame() {  // AdvanceStreamCacheFrameLocked, as far as it goes over the caches
  g_cache_walk = (g_stream_cache_frame + 1) % 60 == 0;
  DropReplacedRanges();
  ++g_stream_cache_frame;
  if (!g_cache_walk) { CacheWalkSliceLocked(); return; }
  const uint64_t idle_frames = g_idle, refused = std::exchange(g_stream_cache_refused, 0); const bool pressure = refused != 0; bool whole_gone = false;
@SEGMENT@
  const size_t streams_gone = sliced ? 0 : std::erase_if(g_stream_cache, [&](auto &e) {
    const uint64_t idle = WholeIdleFrames(g_stream_cache_frame, e.second.last_used, e.second.whole || e.second.named);
    if (idle < idle_frames && (!short_idle || idle < kRangeIdleFrames || e.second.copy || e.second.whole)) return false;
    whole_gone |= e.second.whole; DropCachedCopy(e.second); return true; });
  const size_t indices_gone = sliced ? 0 : std::erase_if(g_index_cache, [&](auto &e) {
    if (WholeIdleFrames(g_stream_cache_frame, e.second.last_used, e.second.whole || e.second.named) < idle_frames) return false;
    whole_gone |= e.first.primitive == kWholeIndexPrimitive; DropCachedIndices(e.second); return true; });
  if (streams_gone || indices_gone) { g_stream_memo.Clear(); g_index_memo.Clear(); if (whole_gone) ClearWholeLast(); }
  if (!sliced) g_cache_walk_left = g_stream_cache.size() + g_index_cache.size();
}
int main() {
  {  // a map that grows in the middle of a walk: the rest of it is still looked at
    std::unordered_map<int, int> m; cache_walk::Cursor c; size_t gone = 0; int turns = 0; for (int i = 0; i < 10000; ++i) m[i * 7919] = 1;
    for (c.Start(m); !c.Done(m) && turns < 100; ++turns) { if (turns == 8) for (int i = 0; i < 40000; ++i) m.try_emplace(i * 7919 + 1, 0); gone += cache_walk::EraseSlice(m, c, [](auto &e) { return e.second == 1; }); }
    CHECK(gone > 6000 && gone <= 10000 && turns >= 16 && turns <= 18, "a map that grew: %d of 10000 gone in %d slices", int(gone), turns);
  }
  std::mt19937 r(2357); uint64_t gone_all = 0, sliced_frames = 0, most = 0, ended = 0;
  for (int run = 0; run < 6; ++run) {
    g_stream_cache.clear(); g_index_cache.clear(); g_whole_spans.clear(); g_stream_memo.Clear(); g_index_memo.Clear(); ClearWholeLast(); CacheWalkStopLocked();
    g_stream_cache_bytes = 0; g_second = run % 2; g_idle = run % 2 ? 300 : 150;
    const bool calm = run % 3 == 2;  // (nothing presses in this one: all of it in slices)
    const u32 meshes = run == 3 ? 20 : 300;  // (few: the whole passes)
    for (int f = 0; f < 700 && bad == 0; ++f) {
      const uint64_t frame = g_stream_cache_frame; banjo::renut_gpu::g_most = run % 2 ? 1ull << 40 : g_stream_cache_bytes * 3 / 2 + 40000;  // (with room to spare, or hardly)
      if (!calm && r() % 400 == 0) g_stream_cache_refused = 1;
      if (!calm && r() % 300 == 0) banjo::renut_gpu::g_low = true; else if (r() % 20 == 0) banjo::renut_gpu::g_low = false;
      if (calm) banjo::renut_gpu::g_ab_off_plain = 0; else if (r() % 300 == 0) banjo::renut_gpu::g_ab_off_plain ^= 2357;
      for (int d = 0; d < 40; ++d) {  // draws: a mesh's ranges at first, its whole copy later
        const u32 m = (r() % 8 ? r() % 16 : r() % 96) + u32(f / 3) % meshes; const u8 *const lo = At(0x10000000ull + m * 0x100000ull);
        const auto use = [&](auto &map, auto &memo, const auto &key, bool whole, bool copy) {
          auto &e = *map.try_emplace(key).first; auto &c = e.second; c.last_used = !c.whole || !c.copy || frame - c.last_used >= kWholeMarkFrames ? frame : c.last_used; memo.holds.insert(&e);
          if (whole) c.whole = true, g_whole_last.insert(&e);
          if (copy && !c.copy) { c.copy = true; c.bytes = 1000; g_stream_cache_bytes += 1000; return true; }
          return false; };
        const u32 part = r() % 8;
        const StreamKey ws{lo, m % 5, 0, 16, 0x8000, 0}, rs{lo + part * 0x1000, m % 5, 0, 16, 0x100, 0}; const IndexKey wi{lo + 0x80000, 0x8000, kWholeIndexPrimitive, 1, false}, ri{lo + 0x80000 + part * 0x800, 0x300, 4, 1, false};
        if (r() % 100 < 97) {
          if (use(g_stream_cache, g_stream_memo, ws, true, r() % 8 == 0)) g_whole_spans.push_back({lo, lo + 0x80000, ws.layout_hash, 0, 16, frame});
          if (use(g_index_cache, g_index_memo, wi, true, r() % 8 == 0)) g_whole_spans.push_back({wi.src, wi.src + 0x10000, 0, 0x101u, 2, frame});
        }
        if (r() % 4 == 0) { use(g_stream_cache, g_stream_memo, rs, false, r() % 3 == 0); use(g_index_cache, g_index_memo, ri, false, r() % 3 == 0); }
      }
      if (r() % 20 == 0) for (int i = 0; i < 300; ++i) { const StreamKey k{At(0x900000000ull + r() % 100000 * 64), 9, 1, 8, 4, 0}; g_stream_cache.try_emplace(k).first->second.last_used = frame; }  // (a crowd of ranges: the map grows)
      const auto before_s = g_stream_cache; const auto before_i = g_index_cache; std::vector<WholeSpan> spans = g_whole_spans; spans.insert(spans.end(), g_walk_slices.spans.begin(), g_walk_slices.spans.end());
      std::sort(spans.begin(), spans.end(), [](const WholeSpan &a, const WholeSpan &b) { return a.lo < b.lo; });
      const std::vector<WholeSpan> walked = g_walk_slices.spans;
      EndOfFrame(); sliced_frames += g_walk_slices.active;
      if (!walked.empty() && !g_walk_slices.active && !CacheWalkCalmLocked() &&  // the walk was stopped: its spans wait again, or the whole pass took them
          std::none_of(g_whole_spans.begin(), g_whole_spans.end(), [&](const WholeSpan &s) { return s.lo == walked[0].lo && s.frame == walked[0].frame; }))
        for (const auto &[k, c] : g_stream_cache) CHECK(!StreamReplaced(walked, k, c, g_stream_cache_frame - 1), "frame %d: a replaced range outlives the walk that was stopped", f);
      size_t gone = 0;
      for (const auto &[k, c] : before_s) if (!g_stream_cache.count(k)) {
        ++gone; const uint64_t idle = WholeIdleFrames(g_stream_cache_frame, c.last_used, c.whole || c.named);
        CHECK(idle >= g_idle || (g_second && idle >= kRangeIdleFrames && !c.copy && !c.whole) || (idle >= kWholeReplaceFrames && SpansHold(spans, k.guest, k.guest + size_t(k.count) * k.stride, k.layout_hash, k.stream, k.stride)), "frame %d: a stream goes that was used %d frames ago", f, int(idle)); }
      for (const auto &[k, c] : before_i) if (!g_index_cache.count(k)) {
        ++gone; const uint64_t idle = WholeIdleFrames(g_stream_cache_frame, c.last_used, c.whole || c.named);
        CHECK(idle >= g_idle || (k.primitive != kWholeIndexPrimitive && idle >= kWholeReplaceFrames && SpansHold(spans, k.src, k.src + size_t(k.count) * 2, 0, 0x100u | k.endian, 2)), "frame %d: indices go that were used %d frames ago", f, int(idle)); }
      gone_all += gone; if (g_walk_slices.active) most = std::max<uint64_t>(most, gone);
      std::unordered_set<const void *> there; uint64_t bytes = 0;
      for (const auto &e : g_stream_cache) there.insert(&e), bytes += e.second.bytes; for (const auto &e : g_index_cache) there.insert(&e), bytes += e.second.bytes;
      CHECK(bytes == g_stream_cache_bytes, "frame %d: %lld bytes counted, %lld kept", f, (long long)g_stream_cache_bytes, (long long)bytes);
      for (const auto *set : {&g_stream_memo.holds, &g_index_memo.holds, &g_whole_last}) for (const void *p : *set) CHECK(there.count(p), "frame %d: something names an entry that is gone", f);
      // What is long due: gone after two passes and the walk's own frames (a crowd that made the maps grow may put one off).
      for (const auto &[k, c] : g_stream_cache) CHECK(WholeIdleFrames(g_stream_cache_frame, c.last_used, c.whole) < g_idle + 60 * 3, "frame %d: a stream idle for %d frames stays", f, int(g_stream_cache_frame - c.last_used));
      for (const auto &[k, c] : g_index_cache) CHECK(WholeIdleFrames(g_stream_cache_frame, c.last_used, c.whole) < g_idle + 60 * 3, "frame %d: indices idle for %d frames stay", f, int(g_stream_cache_frame - c.last_used));
    }
    ended += g_whole_spans.size() < 3000;
  }
  CHECK(sliced_frames > 1000 && gone_all > 20000 && g_replaced_bytes > 1000000 && ended == 6, "%llu frames in slices, %llu entries gone, %llu bytes replaced, %llu runs with their spans used up", (unsigned long long)sliced_frames, (unsigned long long)gone_all, (unsigned long long)g_replaced_bytes, (unsigned long long)ended);
  std::printf("%llu frames in slices, %llu entries gone, at most %llu in one of them; %d wrong\n", (unsigned long long)sliced_frames, (unsigned long long)gone_all, (unsigned long long)most, bad);
  return bad != 0;
}
'''


def program(draw, rule):
    code = between(draw, '// Whether one of \'spans\' (sorted by lo) holds', '// bangaio-nx (2026-10-29, v5): the range entries TrackConvertedStream doomed')
    segment = between(draw, '  const bool short_idle = SecondSightingOn();\n', '  size_t ranges_gone = 0;\n  const size_t streams_gone = sliced')
    with tempfile.TemporaryDirectory() as tmp:
        path, exe = os.path.join(tmp, 'walk.cpp'), os.path.join(tmp, 'walk.exe')
        open(path, 'w', encoding='utf-8').write(PRELUDE + code + MAIN.replace('@SEGMENT@', segment))
        open(os.path.join(tmp, 'cache_walk_slices.h'), 'w', encoding='utf-8').write(rule)
        env = dict(os.environ, PATH=os.path.dirname(CLANG) + os.pathsep + os.environ['PATH'])
        r = subprocess.run([CLANG, '-std=c++23', '-O2', '-static', '-w', '-I', tmp, '-I', RENDER, path, '-o', exe], capture_output=True, text=True, env=env)
        if r.returncode:
            sys.exit('cache_walk_slices_test: does not compile:\n' + r.stderr[:3500])
        r = subprocess.run([exe], capture_output=True, text=True, env=env, timeout=150)
        return r.returncode, r.stdout.strip()


FAULTS = {
    'the memo keeps an entry that goes': ('    DropCachedCopy(c);\n    g_stream_memo.Forget(StreamKeyHash{}(entry.first), &entry);\n', '    DropCachedCopy(c);\n'),
    'what holds whole entries keeps them': ('  if (whole_gone)  // (what holds whole entries, as in the whole passes)\n    ClearWholeLast();\n', ''),
    'an idle copy goes with its bytes counted': ('        whole_gone |= c.whole;\n        DropCachedCopy(c);\n', '        whole_gone |= c.whole;\n'),
    'the idle pass asked for in a walk is forgotten': ('  w.idle = std::exchange(w.idle_next, false);\n  w.streams.Start', '  w.idle = false;\n  w.streams.Start'),
    'a stopped walk loses its spans': ('    g_whole_spans.insert(g_whole_spans.begin(), g_walk_slices.spans.begin(), g_walk_slices.spans.end());', '    '),
    'a map that grew is begun behind': ('    c.at = c.buckets ? size_t(uint64_t(c.at) * count / c.buckets) : 0;', '    c.at = count;'),
}


def main():
    status, out = program(DRAW, RULE)
    print(out)
    if status:
        sys.exit('cache_walk_slices_test: failed')
    if '--quick' in sys.argv:
        return
    for what, (old, new) in FAULTS.items():
        if (DRAW + RULE).count(old) != 1:
            sys.exit('cache_walk_slices_test: %s: %d places' % (what, (DRAW + RULE).count(old)))
        status, out = program(DRAW.replace(old, new), RULE.replace(old, new))
        print('planted (%s): %s' % (what, out.split('\n')[0] if status else 'NOT SEEN'))
        if not status:
            sys.exit('cache_walk_slices_test: failed')
    print('cache_walk_slices_test: ok')


if __name__ == '__main__':
    main()
