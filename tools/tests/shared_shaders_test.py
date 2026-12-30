#!/usr/bin/env python3
"""banjo-nx (2026-12-29, banjo_renut_shared_shader_records, A/B 4101): one record for all shader objects in place that hold the same shader.

d3d/hooks/shared_shaders.h itself is compiled with a stand-in record and run on random work: shaders set up at addresses, set up again as others,
destroyed, bound (a record of their own from then on), with and without the A/B's second records. Checked against a plain map: the record at an
address is always one of the shader there; two addresses share a record when they hold the same shader and neither is bound, and never else; a
bind is seen at its own address alone; every record that goes was told so once, before it is freed, and none is left over. Forms broken on
purpose are noticed. And of the program's text: what RegisterGuestShader puts in a record, GuestShaderRules::Copy puts in a copy.

    python tools/tests/shared_shaders_test.py        (needs a host C++ compiler; that part is skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HOOKS = ROOT + '/app/src/renut_engine/gpu/d3d/hooks/'

MAIN = r'''
#include <cstdio>
#include <map>
#include <random>
#include <set>
#include <vector>
#include "shared.h"
int g_bad = 0;
void Want(bool holds, const char *what) {
  if (!holds && g_bad++ < 8)
    printf("WRONG %s\n", what);
}
struct Record;
std::set<const Record *> g_live, g_told;
struct Record {
  uint64_t hash;
  uint32_t kind;
  int odd;  // (two records of one hash that may not be one: Same says no)
  int bind = 0;
  bool stood = false;
  Record(uint64_t h, uint32_t k, int o) : hash(h), kind(k), odd(o) { g_live.insert(this); }
  ~Record() {
    Want(!stood || g_told.count(this), "a record freed without a word");
    g_live.erase(this);
    g_told.erase(this);
  }
};
struct Rules {
  static std::unique_ptr<Record> Copy(const Record &r) { return std::make_unique<Record>(r.hash, r.kind, r.odd); }
  static bool Same(const Record &a, const Record &b) { return a.hash == b.hash && a.kind == b.kind && a.odd == b.odd && !a.bind; }
  static void Leaves(Record &r, bool last) {
    Want(g_live.count(&r) != 0, "a record told to go after it went");
    if (last)
      Want(g_told.insert(&r).second, "a record told twice to go");
  }
};
struct Truth { uint64_t hash; uint32_t kind; int odd, bind; };
int main() {
  std::mt19937 rng(4101);
  auto below = [&](uint32_t n) { return uint32_t(rng() % n); };
  uint64_t shared_pairs = 0;
  for (int round = 0; round < 60; ++round) {
    const bool share = round % 4 != 3, both = round % 4 == 2;
    renut::gpu::GuestShaders<Record, Rules> shaders;
    std::map<uint32_t, Truth> truth;
    std::set<std::pair<uint64_t, uint32_t>> two_forms;  // (contents that had an 'odd' record in this round)
    const uint32_t span = 4 + below(60), contents = 1 + below(12);
    for (int step = 0; step < 4000; ++step) {
      const uint32_t va = 1 + below(span), what = below(100);
      if (what < 45) {
        const Truth t{below(contents) + (below(2) ? uint64_t(1) << 63 : 0), below(2), below(12) == 0 && below(contents) == 0, 0};
        if (t.odd) two_forms.insert({t.hash, t.kind});
        const Record *now = shaders.Find(va, true);
        Want(!now == !truth.count(va), "whether a shader stands there");
        shaders.Remove(va);
        shaders.Put(va, std::make_unique<Record>(t.hash, t.kind, t.odd), share, both);
        truth[va] = t;
        for (const bool half : {true, false})
          shaders.Find(va, half)->stood = true;
      } else if (what < 75) {
        shaders.Remove(va);
        truth.erase(va);
        Want(!shaders.Find(va, true) && !shaders.Find(va, false), "a shader there after it went");
      } else if (what < 82) {
        const Record *was = shaders.Find(va, true);
        bool other;
        Record *own = shaders.Own(va, &other);
        Want(!own == !truth.count(va) && other == (own != was), "a record of its own");
        if (own) {
          own->bind = truth[va].bind = 1 + step;
          Want(shaders.Find(va, true) == own && shaders.Find(va, false) == own, "a bound address has two records");
        }
      }
      if (step % 16)
        continue;
      std::map<const Record *, uint32_t> at[2];
      for (const bool half : {true, false})
        for (const auto &[a, t] : truth) {
          const Record *r = shaders.Find(a, half);
          Want(r && g_live.count(r) && r->hash == t.hash && r->kind == t.kind && r->odd == t.odd && r->bind == t.bind, "the record at an address is another shader's");
          if (!r)
            continue;
          if (const auto [it, fresh] = at[half].try_emplace(r, a); !fresh) {
            const Truth &o = truth[it->second];
            ++shared_pairs;
            Want(share && (half || !both) && !t.bind && !o.bind && o.hash == t.hash && o.kind == t.kind, "a record shared that may not be");
          }
        }
      if (share)
        for (const auto &[a, t] : truth)
          for (const auto &[b, o] : truth)
            if (a < b && !t.bind && !o.bind && t.hash == o.hash && t.kind == o.kind && !two_forms.count({t.hash, t.kind}))
              Want(shaders.Find(a, true) == shaders.Find(b, true), "two objects of one shader have two records");
      Want(shaders.Addresses() == truth.size() && shaders.Shaders() <= truth.size(), "the counts");
    }
    for (uint32_t va = 0; va <= span; ++va)
      shaders.Remove(va);
    Want(shaders.Addresses() == 0 && shaders.Shaders() == 0, "something is left");
    Want(g_live.empty() && g_told.empty(), "a record is left");
  }
  Want(shared_pairs > 10000, "(hardly a record was shared: this test shows nothing)");
  printf(g_bad ? "FAILED: %d\n" : "OK\n", g_bad);
  return g_bad != 0;
}
'''


def text_agrees(source):
    """Copy's fields are the ones RegisterGuestShader fills in (self_va: the first address's)."""
    register = source[source.index('auto shader = std::make_unique<ShaderRecord>();'):]
    register = register[:register.index('g_guest_shaders.Put(')]
    copy = source[source.index('static std::unique_ptr<ShaderRecord> Copy('):]
    copy = copy[:copy.index('return copy;')]
    put = set(re.findall(r'\bshader->(\w+) = ', register))
    copied = set(re.findall(r'\bcopy->(\w+) = ', copy))
    if put != copied or len(put) < 10:
        print('FAILED: set up and not copied:', sorted(put - copied), '; copied and not set up:', sorted(copied - put))
        return False
    return True


def build_and_run(cxx, header):
    env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ.get('PATH', ''))
    with tempfile.TemporaryDirectory() as d:
        open(d + '/test.cpp', 'w', encoding='utf-8').write(MAIN)
        open(d + '/shared.h', 'w', encoding='utf-8').write(header)
        r = subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-static', '-o', d + '/test.exe', d + '/test.cpp'], capture_output=True, text=True, env=env)
        if r.returncode:
            return -1, 'does not compile:\n' + r.stderr[:3000]
        p = subprocess.run([d + '/test.exe'], capture_output=True, text=True, timeout=120, env=env)
        return p.returncode, p.stdout.strip() or 'ended with %d' % p.returncode


def main():
    source = open(HOOKS + 'shader.cpp', encoding='utf-8').read().replace('\r\n', '\n')
    header = open(HOOKS + 'shared_shaders.h', encoding='utf-8').read().replace('\r\n', '\n')
    if 'banjo_renut_shared_shader_records, true' not in source or not text_agrees(source):
        print('FAILED: the key is off by default, or a copy is not whole')
        return 1
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not (os.path.exists(cxx) or shutil.which(cxx)):
        print('SKIP: no host C++ compiler')
        return 0
    bad = 0
    for name, was, now in [
            (None, '', ''),
            ('a bind kept in the shared record', '      *other = true;\n      if (!place.own)', '      return place.shared->record.get();\n      if (!place.own)'),
            ('shared without a look at Same', '|| Rules::Same(*c.record, *record)', '|| true'),
            ('one kind for both', 'contents_[uint32_t(record->kind)][record->hash]', 'contents_[0][record->hash]'),
            ('not told that the last address left', 'const bool last = --c->addresses == 0;', 'const bool last = --c->addresses == 1;'),
            ('own records left untold', '    if (it->second.own)\n', '    if (false)\n'),
            ('the second records shared', 'c.record = both ? Rules::Copy(*record) : std::move(record);', 'c.record = Rules::Copy(*record);\n        if (both) record.reset();')]:
        if name and header.count(was) != 1:
            print('FAILED: the text to break is gone:', name)
            bad = 1
            continue
        code, said = build_and_run(cxx, header.replace(was, now) if name else header)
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
