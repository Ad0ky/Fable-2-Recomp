#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_renut_pipeline_tags, A/B 4161): the table that says in which of its two places a draw's pipeline stands.

The program's own FastPipelineHash, FastPipelineIndex and the look of ShortPipelineOther, compiled: with the numbers and without, and with numbers
that are wrong, every draw gets the entry made for it or makes it; with them nearly every entry that is there is found at the first look. And an
entry's number is written where the entry is made, and nowhere else.

    python tools/tests/pipeline_tags_test.py        (needs a host C++ compiler; the second part is skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'
bad = []


def read(path):
    return open(GPU + path, encoding='utf-8').read().replace('\r\n', '\n')


def between(text, start, end, more=0):
    i = text.index(start)
    return text[i:text.index(end, i) + more]


def check(ok, what):
    print('%-118s %s' % (what[:118], 'ok' if ok else 'WRONG'))
    if not ok:
        bad.append(what)


draw, short = read('render/draw.cpp'), read('render/short_draw.inl')
make = between(draw, '[[gnu::noinline]] void FastPipelineMake(', '\n}\n', 3)
line = 'g_fast_pipeline_tags.of[&c - g_fast_pipelines] = uint16_t(FastPipelineHash(c.rs_epoch, c.vs, c.ps, c.layout_hash, c.misc));'
check(line in make and make.index(line) > make.index('c.misc = a.misc;') and draw.count('g_fast_pipeline_tags.of[') == 1 and 'g_fast_pipeline_tags' not in short,
      'an entry\'s number is written behind its inputs, there alone')
check('case 4161:' in read('banjo_renut_tuning.cpp') and re.search(r'\{4160, 416\d\}', read('ab_kept.h')) and 'g_ab_off_plain != 4161' in draw, 'A/B 4161 has its name and changes no kept answer')
check('FastPipelineTagsTurn();' in between(draw, 'ReplayWay ReplayWayLocked() {', '\n}\n'), 'the switch is looked at once a replay')

SOURCE = r'''
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
using u32 = uint32_t;
struct ShaderCacheEntry { int n; };
@HASH@
struct FastPipeline { const int *pipeline; uint64_t rs_epoch, layout_hash; const ShaderCacheEntry *vs, *ps; u32 misc, answers; uint8_t stamp; int made_for; };
constexpr u32 kFastPipelines = 4096;
FastPipeline g_fast_pipelines[kFastPipelines];
#define REXCVAR_DEFINE_BOOL(name, value, ...) bool name = value; struct name##_ { name##_ &lifecycle(int) { return *this; } }; static name##_ name##_it = name##_()
namespace rex::cvar { namespace Lifecycle { constexpr int kInitOnly = 0; } }
#define REXCVAR_GET(x) x
namespace rex { template <class F> bool LatchedFlag(std::atomic<int8_t> &, F f) { return f(); } }
namespace banjo::renut_gpu { int g_ab_off_plain = 0; }
@TAGS@
struct Key { uint64_t rs, layout; const ShaderCacheEntry *vs, *ps; u32 misc, answers; };
uint8_t g_stamp = 0;
uint64_t g_first = 0, g_second = 0, g_made = 0;
// ShortPipelineOther's look and its choice of the entry that goes.
int Look(const Key &k, int name) {
  const u32 index = FastPipelineIndex(k.rs, k.vs, k.ps, k.layout, k.misc);
  const auto same = [&](const FastPipeline &e) {
    return e.pipeline && e.rs_epoch == k.rs && e.vs == k.vs && e.ps == k.ps && e.layout_hash == k.layout && e.misc == k.misc && e.answers == k.answers;
  };
  FastPipeline *cp = &g_fast_pipelines[index];
  bool hit = same(*cp);
  g_first += hit;
  if (!hit) {
    FastPipeline &other = g_fast_pipelines[index ^ 1u];
    if (same(other))
      cp = &other, hit = true, ++g_second;
    else if (!other.pipeline || (cp->pipeline && uint8_t(g_stamp - other.stamp) > uint8_t(g_stamp - cp->stamp)))
      cp = &other;
  }
  FastPipeline &c = *cp;
  c.stamp = ++g_stamp;
  if (!hit) {
    static const int one = 1;
    ++g_made;
    c = {&one, k.rs, k.layout, k.vs, k.ps, k.misc, k.answers, c.stamp, name};
    if (@WRITTEN@)
      g_fast_pipeline_tags.of[&c - g_fast_pipelines] = uint16_t(FastPipelineHash(c.rs_epoch, c.vs, c.ps, c.layout_hash, c.misc));
  }
  return c.made_for;
}
int main() {
  std::mt19937_64 rng(4161);
  std::vector<ShaderCacheEntry> shaders(700);
  std::vector<Key> keys;
  for (int i = 0; i < 3200; ++i)
    keys.push_back({1 + rng() % 90, rng(), &shaders[rng() % 700], rng() % 4 ? &shaders[rng() % 700] : nullptr, u32(rng() % 6) << 9 | 4u, u32(rng() % 3)});
  uint64_t first[3], second[3], made[3];
  for (int way = 0; way < 3; ++way) {  // (as before; with the numbers; with a wrong one now and then)
    for (FastPipeline &e : g_fast_pipelines) e = {};
    for (uint16_t &t : g_fast_pipeline_tags.of) t = 0;
    banjo::renut_gpu::g_ab_off_plain = way ? 0 : 4161;
    FastPipelineTagsTurn();
    std::mt19937_64 order(7);
    for (int n = 0; n < 2000000; ++n) {
      if (n == 200000) g_first = g_second = g_made = 0;
      if (way == 2 && n % 16 == 0) g_fast_pipeline_tags.of[order() % kFastPipelines] = uint16_t(order());
      const int i = int((n + order() % 24) % keys.size());
      const int got = Look(keys[i], i);
      const Key &a = keys[got], &b = keys[i];
      if (a.rs != b.rs || a.layout != b.layout || a.vs != b.vs || a.ps != b.ps || a.misc != b.misc || a.answers != b.answers) {
        puts("WRONG another draw's pipeline");
        return 1;
      }
    }
    first[way] = g_first, second[way] = g_second, made[way] = g_made;
  }
  const auto share = [&](int w) { return 100.0 * double(second[w]) / double(first[w] + second[w] + made[w]); };
  printf("%s in the second place: %.1f %% of the looks before, %.2f %% with the numbers, %.1f %% with wrong ones among them; made %.1f %% and %.1f %%\n",
         share(0) > 20 && share(1) < 1 && share(2) < share(0) ? "found" : "WRONG: found", share(0), share(1), share(2),
         100.0 * double(made[0]) / 1.8e6, 100.0 * double(made[1]) / 1.8e6);
  return !(share(0) > 20 && share(1) < 1 && share(2) < share(0));
}
'''


def run(written):
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not (os.path.exists(cxx) or shutil.which(cxx)):
        return None
    hashes = read('render/draw_hash.h').replace('#pragma once', '')
    tags = between(draw, 'inline u32 FastPipelineHash(', '// banjo-nx (2026-10-27, banjo_renut_diag_draw_kinds)')
    tags = re.sub(r'\n\s*\.lifecycle\([^;]*;', ';', tags).replace('draw_hash::', 'renut::gpu::draw_hash::')
    source = SOURCE.replace('@HASH@', hashes).replace('@TAGS@', tags).replace('@WRITTEN@', written)
    work = tempfile.mkdtemp(prefix='pipeline_tags_')
    try:
        path, exe = work + '/test.cpp', work + '/test.exe'
        with open(path, 'w', encoding='utf-8') as out:
            out.write(source)
        done = subprocess.run([cxx, '-std=c++20', '-O2', '-w', path, '-o', exe, *(['-static'] if os.name == 'nt' else [])], capture_output=True, text=True)
        if done.returncode:
            return 1, 'does not compile: ' + done.stderr[:3000]
        done = subprocess.run([exe], capture_output=True, text=True)
        return done.returncode, done.stdout.strip() or 'exit code %d' % done.returncode
    finally:
        shutil.rmtree(work, ignore_errors=True)


answer = run('true')
if answer is None:
    print('SKIP: no host C++ compiler')
else:
    print(answer[1])
    check(answer[0] == 0, 'every draw gets its own pipeline, and with the numbers at the first look')
    answer = run('g_made % 2')
    check(answer[0] == 1 and answer[1].startswith('WRONG: found'), 'noticed: a number not written' + ('' if answer[0] == 1 else ': ' + answer[1]))
print('%d wrong' % len(bad) if bad else 'all ok')
sys.exit(1 if bad else 0)
