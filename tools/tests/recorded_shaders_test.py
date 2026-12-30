#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_renut_shaders_in_ops, A/B 4310): a recorded draw's shader records and bind, written by the recording thread.

guest/recorded_shaders_rule.h as it is, on random work: shaders made, taken away and made anew at addresses used before (also of the other kind), binds
that change, recordings whose shaders repeat, lose draws or gain some, and which are replayed later than recorded, with changes in between and in the
middle of a recording. Checked: whatever a replay takes from an op is what the registry says at that moment; a bind is the table's when the draw was
recorded; while nothing changes, a recording that repeats looks nothing up and every draw of its replay has its records; the table takes
no more than it has room for, and is right again behind a Clear. Forms of it broken on purpose are noticed.
Also the program's text: every place that changes what an address stands for tells the table, behind ForgetShader.

    python tools/tests/recorded_shaders_test.py        (needs a host C++ compiler; skipped without)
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
#include <cstdlib>
#include <map>
#include <memory>
#include <random>
#include <utility>
#include "rule.h"
using namespace renut::gpu::recorded_shaders;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
struct alignas(16) Record { bool pixel; uint32_t va; char rest[96]; };
static Table table;
std::map<uint32_t, std::unique_ptr<Record>> registry;
std::map<uint32_t, uint32_t> binds;
std::atomic<uint32_t> bind_generation{0};
std::mt19937 rng(4310);
uint32_t Va(uint32_t n) { return 0x82000000u + n * 0x340u; }
void Take(uint32_t va) {  // (ForgetShader, then the record goes)
  table.Drop(va);
  registry.erase(va);
}
void Make(uint32_t va, bool pixel) {
  Take(va);
  auto r = std::make_unique<Record>();
  r->pixel = pixel, r->va = va;
  CHECK(table.Set(va, r.get(), pixel));
  registry[va] = std::move(r);
}
const Record *Find(uint32_t va, bool pixel) {
  const auto it = registry.find(va);
  return it != registry.end() && it->second->pixel == pixel ? it->second.get() : nullptr;
}
struct Op { uint32_t ps, vs, number[2], bind; };
struct Buffer { std::vector<Op> ops; List shaders; };
struct Device { Change shaders; uint32_t records = 0, binds = 0; } device[2];
uint64_t looks = 0;
void Change1() {
  const uint32_t n = rng() % 400;
  switch (rng() % 4) {
  case 0: Take(Va(n)); break;
  case 1: Make(Va(n), n % 2); break;
  case 2: Make(Va(n), rng() % 2); break;
  case 3: binds[Va(n)] = rng(); ++bind_generation; break;
  }
}
// (command_buffers.cpp RecordShaders and RecordShadersChanged)
void Record1(Device &set, Buffer &buffer, uint32_t ps, uint32_t vs, bool changes) {
  const uint64_t words = uint64_t(vs) << 32 | ps;
  const uint32_t records = table.Now(), bind_now = bind_generation;
  if (words != set.shaders.words || records != set.records || bind_now != set.binds || !buffer.shaders.now_records) {
    List &list = buffer.shaders;
    if (!list.now_records)
      list.Start(records, bind_now);
    set.shaders = list.Next(words, records, bind_now, looks, [&](uint64_t w) {
      if (changes && rng() % 50 == 0)
        Change1();  // (the other thread, between the generation and the look)
      Change c;
      c.words = w;
      c.number[0] = table.Look(uint32_t(w), true);
      c.number[1] = table.Look(uint32_t(w >> 32), false);
      const auto it = binds.find(uint32_t(w >> 32));
      c.bind = it != binds.end() ? it->second : 0;
      return c;
    });
    set.records = records;
    set.binds = bind_now;
  }
  const auto it = binds.find(vs);
  if (bind_generation == bind_now)
    CHECK(set.shaders.bind == (it != binds.end() ? it->second : 0));
  buffer.ops.push_back({ps, vs, {set.shaders.number[0], set.shaders.number[1]}, set.shaders.bind});
}
uint64_t taken = 0, asked = 0;
void Replay(const Buffer &buffer, bool changes) {
  for (const Op &op : buffer.ops) {
    if (changes && rng() % 400 == 0)
      Change1();
    // (resources.h RecordedShadersOf)
    if (buffer.shaders.now_records != table.Now() || op.number[1] <= kNoShader || op.number[0] == kUnknown) {
      ++asked;
      continue;
    }
    ++taken;
    CHECK(table.RecordOf<Record>(op.number[1]) == Find(op.vs, false));
    CHECK((op.number[0] == kNoShader ? nullptr : table.RecordOf<Record>(op.number[0])) == Find(op.ps, true));
  }
}
int main() {
  CHECK(table.Now() == 0 && table.Look(0, true) == kNoShader && table.Look(5, true) == kUnknown);
  CHECK(table.Wanted());
  table.MakePlaces();
  for (uint32_t n = 0; n < 400; ++n)
    if (n % 7)
      Make(Va(n), n % 2);
  std::vector<std::pair<uint32_t, uint32_t>> scene[3];
  const auto shader = [](bool pixel) { return rng() % 40 == 0 ? (pixel ? 0u : Va(rng() % 400)) : Va(rng() % 200 * 2 + pixel); };
  const auto fill = [&](auto &s, size_t count) {
    while (s.size() < count)
      s.insert(s.begin() + rng() % (s.size() + 1), {shader(true), shader(false)});
  };
  Buffer kept[3];
  for (int frame = 0; frame < 3000; ++frame) {
    const bool still = frame % 100 >= 60;  // nothing changes
    if (frame % 100 == 55)
      for (uint32_t n = 0; n < 400; ++n)
        if (n % 50 && !Find(Va(n), n % 2))
          Make(Va(n), n % 2);
    std::vector<Buffer> queued;
    const uint64_t looks_before = looks, asked_before = asked;
    size_t unknown = 0;
    for (uint32_t b = 0; b < 3; ++b) {
      if (!still) {
        for (int n = rng() % 4; n && scene[b].size() > 40; --n)
          scene[b].erase(scene[b].begin() + rng() % scene[b].size());
        fill(scene[b], 120 + rng() % 20);
      }
      if (rng() % 2) {
        kept[b].shaders.Follow(kept[b].shaders);
      } else {  // (its old recording is still to be replayed)
        Buffer fresh;
        fresh.shaders.Follow(kept[b].shaders);
        kept[b] = std::move(fresh);
      }
      kept[b].ops.clear();
      for (const auto &[ps, vs] : scene[b]) {
        Record1(device[b % 2], kept[b], ps, vs, !still);
        if (rng() % 3 == 0)
          Record1(device[b % 2], kept[b], ps, vs, !still);
        unknown += !Find(vs, false) || (ps && !Find(ps, true));
      }
      queued.push_back(kept[b]);
    }
    for (const Buffer &b : queued)
      Replay(b, !still);
    if (frame % 100 > 62) {
      CHECK(looks - looks_before <= unknown);
      CHECK(asked - asked_before <= 2 * unknown);
    }
  }
  CHECK(taken > 300000 && asked > 100000);
  // Without places nothing is known and the first look asks for them; a table told all addresses behind that says the same as this one.
  {
    static Table late;
    for (const auto &[va, r] : registry)
      CHECK(late.Set(va, r.get(), r->pixel));
    late.Clear();
    CHECK(late.Now() == 0 && !late.Wanted() && late.Look(0, true) == kNoShader && !late.Wanted());
    CHECK(late.Look(registry.begin()->first, registry.begin()->second->pixel) == kUnknown && late.Wanted());
    late.MakePlaces();
    CHECK(!late.Wanted());
    for (const auto &[va, r] : registry)
      CHECK(late.Set(va, r.get(), r->pixel));
    CHECK(late.Now() != 0);
    for (const auto &[va, r] : registry)
      CHECK(late.RecordOf<Record>(late.Look(va, r->pixel)) == r.get());
  }
  // Room: what does not fit is refused, and all of it is right again behind a Clear.
  static std::vector<Record> many(Table::kMost + 10);
  uint32_t in = 0;
  while (in < many.size() && table.Set(0x90000000u + in * 64, &many[in], in % 2))
    ++in;
  CHECK(table.used == Table::kMost && in < many.size());
  const uint32_t was = table.Now();
  table.Clear();
  CHECK(table.Now() != was && table.used == 0);
  for (const auto &[va, r] : registry)
    CHECK(table.Set(va, r.get(), r->pixel));
  for (const auto &[va, r] : registry)
    CHECK(table.RecordOf<Record>(table.Look(va, r->pixel)) == r.get() && table.Look(va, !r->pixel) == kUnknown);
  // A record too far off, or not on 16 bytes, has no number.
  CHECK(table.NumberOf(table.from + (int64_t(1) << 40), true) == kUnknown && table.NumberOf(table.from + 24, false) == kUnknown);
  CHECK(table.RecordOf<char>(table.NumberOf(table.from - (int64_t(1) << 32), true)) == table.from - (int64_t(1) << 32));
  std::printf("ok: %llu draws took their records from their ops, %llu looked up\n", (unsigned long long)taken, (unsigned long long)asked);
}
'''


def text_agrees():
    source = open(GPU + 'd3d/hooks/shader.cpp', encoding='utf-8').read().replace('\r\n', '\n')
    forget = source[source.index('\nvoid ForgetShader(u32 shader_va) {'):]
    forget = forget[:forget.index('\n}\n')]
    bad = [] if 'g_recorded_shaders.Drop(shader_va);' in forget else ['ForgetShader does not tell the table']
    # What changes the registry: Put and Own are followed by a note, Remove stands beside a ForgetShader.
    for call, want in (('.Put(', 'NoteRecordedShader('), ('.Own(', 'NoteRecordedShader(')):
        places = [m.start() for m in re.finditer(re.escape('g_guest_shaders' + call), source)]
        if not places or any(want not in source[p:p + 400] for p in places):
            bad.append('g_guest_shaders%s...) without %s' % (call, want))
    for m in re.finditer(re.escape('g_guest_shaders.Remove('), source):
        if 'ForgetShader(shader_va);' not in source[m.start() - 200:m.start() + 200]:
            bad.append('a Remove without ForgetShader')
    note = source[source.index('\nstatic void NoteRecordedShader(u32 shader_va) {'):]
    if 'FindRecord<ShaderRecord>(va, record->kind)' not in note[:note.index('\n}\n')]:
        bad.append('a created shader at the address is not asked for first')
    if 'g_recorded_shaders.Clear();' not in source[source.index('void SyncSharedShaderRecords() {'):][:500]:
        bad.append('the halves of A/B 4101 have other records')
    if 'REXCVAR_DEFINE_BOOL(banjo_renut_shaders_in_ops, true' not in open(GPU + 'guest/command_buffers.cpp', encoding='utf-8').read():
        bad.append('the key is off by default')
    for b in bad:
        print('FAILED:', b)
    return not bad


def build_and_run(cxx, header):
    env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ.get('PATH', ''))
    with tempfile.TemporaryDirectory() as d:
        open(d + '/test.cpp', 'w', encoding='utf-8').write(MAIN)
        open(d + '/rule.h', 'w', encoding='utf-8').write(header)
        r = subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-static', '-o', d + '/test.exe', d + '/test.cpp'], capture_output=True, text=True, env=env)
        if r.returncode:
            return -1, 'does not compile:\n' + r.stderr[:3000]
        p = subprocess.run([d + '/test.exe'], capture_output=True, text=True, timeout=300, env=env)
        return p.returncode, p.stdout.strip() or 'ended with %d' % p.returncode


def main():
    if not text_agrees():
        return 1
    header = open(GPU + 'guest/recorded_shaders_rule.h', encoding='utf-8').read().replace('\r\n', '\n')
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not (os.path.exists(cxx) or shutil.which(cxx)):
        print('SKIP: no host C++ compiler')
        return 0
    bad = 0
    for name, was, now in [
            (None, '', ''),
            ('a shader that goes raises nothing', '        if (was != kUnknown)\n          Raise();\n', ''),
            ('the kind is not looked at', '&& (uint32_t(e) & 1u) == uint32_t(pixel) ', ''),
            ('the last list is believed whatever went', 'if (last_records == records && last_binds == binds) {', 'if (last_binds == binds) {'),
            ('binds are kept past their change', 'if (last_records == records && last_binds == binds) {', 'if (last_records == records) {'),
            ('the last list is never used', '    last.swap(before.now);\n', ''),
            ('a pair further on is taken without its place', '        place = i + 1;\n', ''),
            ('an empty place ends no look for a new address', 'if (used >= kMost)', 'if (false)')]:
        if name and header.count(was) != 1:
            print('FAILED: the text to break is gone:', name)
            bad = 1
            continue
        try:
            code, said = build_and_run(cxx, header.replace(was, now) if name else header)
        except subprocess.TimeoutExpired:
            code, said = 1, 'does not end'
        if not name:
            print(said)
            if code:
                return 1
        else:
            print('%s: %s' % (name, 'noticed' if code != 0 and 'does not compile' not in said else 'NOT NOTICED ' + said))
            bad |= code == 0 or 'does not compile' in said
    return int(bad)


if __name__ == '__main__':
    sys.exit(main())
