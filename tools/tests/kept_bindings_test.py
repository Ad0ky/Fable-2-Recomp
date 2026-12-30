#!/usr/bin/env python3
"""banjo_renut_record_kept_bindings (A/B 4257): a recording device's kept binds give the table's answer at every draw.

The program's own rule (guest/kept_bindings_rule.h) against a plain map: random draws of a few hundred shaders on several devices, binds made
between them (each raises the generation after its change, as d3d/hooks/shader.cpp does), shaders never bound (0), address 0, and a bind made
during a look (its answer may be either one at that draw, and must be the new one at the next). And in the sources: every change of the table
is followed by the generation.

    python tools/tests/kept_bindings_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'

MAIN = r'''
#include <cstdio>
#include <random>
#include <unordered_map>
#include "renut_engine/gpu/guest/kept_bindings_rule.h"
using namespace renut::gpu;
int main() {
  std::mt19937 rng(7);
  std::unordered_map<uint32_t, uint32_t> table;
  std::atomic<uint32_t> generation{0};
  kept_bindings::Kept kept[3];
  uint64_t looks = 0, draws = 0, binds = 0;
  int bad = 0;
  const auto bind = [&](uint32_t shader) { table[shader] = ++binds; generation.fetch_add(1, std::memory_order_release); };
  const auto shader = [&] { const uint32_t n = rng() % 300; return n ? 0xA0000000u + n * 0x140 : 0u; };
  const auto ask = [&](uint32_t s) { const auto it = table.find(s); return s && it != table.end() ? it->second : 0u; };
  for (uint32_t i = 0; i < 2000000; ++i) {
    if (rng() % 500 == 0)
      if (const uint32_t s = shader())
        bind(s);
    kept_bindings::Kept &k = kept[rng() % 3];
    const uint32_t s = shader(), want = ask(s);
    const bool during = rng() % 1000 == 0;
    bool bound = false;
    const uint32_t got = kept_bindings::Id(k, s, generation, looks, [&](uint32_t x) {
      if (during && x) { const uint32_t was = ask(x); bind(x), bound = true; return (rng() & 1) ? was : ask(x); }
      return ask(x);
    });
    ++draws;
    if (got != want && !(bound && got == ask(s)))
      ++bad;
    if (bound && kept_bindings::Id(k, s, generation, looks, ask) != ask(s))
      ++bad;
  }
  std::printf("%llu draws, %llu binds, %llu looks, %d wrong\n", (unsigned long long)draws, (unsigned long long)binds, (unsigned long long)looks, bad);
  return bad || looks >= draws;
}
'''


def main():
    bad = 0

    def check(what, ok):
        nonlocal bad
        bad += not ok
        print(('ok   ' if ok else 'BAD  ') + what)

    hooks = open(GPU + 'd3d/hooks/shader.cpp', encoding='utf-8').read()
    note = hooks[hooks.index('void NoteLastBindingFast('):]
    note = note[:note.index('\n}\n')]
    check('every way out of NoteLastBindingFast that changed something raises the generation after it',
          note.count('g_last_binding_gen.fetch_add(1') == 3 and note.index('.store(entry') < note.index('g_last_binding_gen', note.index('.store(entry')))
    intern = hooks[hooks.index('u32 InternBinding('):]
    intern = intern[:intern.index('\n}\n')]
    check('a bind writes the map and the record before the generation is raised',
          len(re.findall(r'g_last_binding\[shader_va\] = id;\s+KeepLastBinding\(shader_va, id\);\s+NoteLastBindingFast\(shader_va, id\);', intern)) == 2)
    buffers = open(GPU + 'guest/command_buffers.cpp', encoding='utf-8').read()
    check('A/B 4257 is the table', 'config.kept_binds && ab_off != 4257' in buffers)
    cxx = shutil.which('clang++') or shutil.which('g++')
    if not cxx:
        print('no host C++ compiler: the rule itself not run')
        return bad
    with tempfile.TemporaryDirectory(prefix='kept_bindings_') as d:
        open(d + '/main.cpp', 'w').write(MAIN)
        exe = d + '/main.exe'
        if subprocess.run([cxx, '-std=c++20', '-O2', '-I', ROOT + '/app/src', d + '/main.cpp', '-o', exe]).returncode:
            return 1
        done = subprocess.run([exe], capture_output=True, text=True)
        print(done.stdout.strip())
        bad += done.returncode != 0
    return bad


if __name__ == '__main__':
    failed = main()
    print('FAILED' if failed else 'OK')
    sys.exit(1 if failed else 0)
