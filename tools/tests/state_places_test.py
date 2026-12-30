#!/usr/bin/env python3
"""pgr4-nx, host round 2, slice 4 (renut_state_more_places, A/B 4910): more places for the states' objects.

The program's own code (render/state_object.h; out of render/state_objects.inl the table, StateObjectsMake, StateTableChoose, RestateLocked's
look for the object and StateObjectNoteLocked's taking of a place) goes through random frames of states: some leave, others come, the names' world
moves, the halves of the A/B change at any frame, with either table first. Beside it a plain model of both tables.

1. The object found is the draw's by its whole name, and it is found exactly when the model has it, in the table of that half alone.
2. No object leads to one of the other table; nothing of a draw of before is left when the table changes; the draw before's object is never the one driven out.
3. With the key off, or in the other half, no more than 512 places are ever used, and the same ones as with a table of 512.
4. How many of a frame's states drive each other out: 250 states in 512 places many, in 2,048 next to none.
5. Broken on purpose in seven ways, each noticed.

    python tools/tests/state_places_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'

CPP = r'''
#include <algorithm>
#include <cstdio>
#include <memory>
#include <new>
#include <random>
#include <unordered_map>
#include <utility>
#include <vector>
#include "state_object.h"
using u8 = uint8_t; using u32 = uint32_t; using u64 = uint64_t;
using namespace renut::gpu;
bool g_key = true;
#define REXCVAR_GET(name) g_key
namespace banjo::renut_gpu { int g_ab_off_plain = 0; }
struct SpecKeep {} g_keep;
struct StateObject { state_object::StateName name; StateObject *next = nullptr; const SpecKeep *keep = nullptr; u64 answers = 0; };
struct StateHead { StateObject *current = nullptr, *before = nullptr, *want_at = nullptr; u32 want = 0, world = 1; } g_state_head;
//TABLE
struct StateObjects { u32 set_bits = kStateSetBitsFew; StateObjectTable *table = nullptr, *other = nullptr; state_object::StateName want; u32 made_over = 0; } g_state_objects;
//CHOOSE
enum { kSrUnknown };
u32 MarkFew(const state_object::StateName &n) { return draw_hash::Step(1801, state_object::MarkOf(n) % 30011) | 1u; }  // (now and then two names a mark)
u64 g_unknown = 0;
int StateRefuse(int) { ++g_unknown; return 0; }
// RestateLocked, from the name on: 1 with the object in 'found'.
StateObject *g_found;
int Look(const state_object::StateName &n) {
  StateHead &h = g_state_head;
  StateObjects &k = g_state_objects;
  StateObject *const before = h.before = h.current;
  h.current = nullptr, h.want = 0;
  StateObject *o = before ? before->next : nullptr;
  if (o && state_object::SameName(o->name, n)) {
  } else {
//LOOK
  }
  h.want_at = o, h.current = o, g_found = o;
  return 1;
}
// StateObjectNoteLocked's place.
StateObject *Note() {
  StateHead &h = g_state_head;
  StateObjects &k = g_state_objects;
  StateObject *const before = h.before;
  const u32 mark = std::exchange(h.want, 0u);
  if (!mark) return nullptr;
//TAKE
  StateObject &o = *h.want_at;
  o.name = k.want, o.keep = &g_keep;
  h.current = &o;
  if (before) before->next = &o;
  return &o;
}
#define CHECK(x) do { if (!(x)) { std::printf("WRONG line %d: %s\n", __LINE__, #x); return 1; } } while (0)
std::mt19937_64 rng;
u64 AnswersOf(const state_object::StateName &n) {  // what an object would hold: a function of the name alone
  u64 h = 1469598103934665603ull;
  for (size_t i = 0; i < sizeof(n); ++i) h = (h ^ reinterpret_cast<const u8 *>(&n)[i]) * 1099511628211ull;
  return h;
}
state_object::StateName NameOf(u64 v) {  // (few bytes differ, as in the game)
  state_object::StateName n; std::memset(&n, 0, sizeof(n));
  std::memcpy(n.vs, &v, 4); const u32 hi = u32(v >> 7) * 3; std::memcpy(n.values + 8, &hi, 4); n.primitive = u32(v & 1) + 4;
  n.world = g_state_head.world;
  return n;
}
size_t UsedPast(const StateObjectTable &t, u32 places) { size_t n = 0; for (u32 i = places; i < StatePlaces::kPlaces; ++i) n += t.objects[i].keep != nullptr; return n; }
int Frames(u32 seed, bool key, bool ab, u32 states) {
  rng.seed(seed), banjo::renut_gpu::g_ab_off_plain = ab && (seed & 1) ? 4910 : 0;
  delete g_state_objects.table; delete g_state_objects.other;
  g_state_objects = {}, g_state_head = {};
  std::vector<u64> live; u64 last = 1;
  for (u32 i = 0; i < states; ++i) live.push_back(last++);
  // The model: for either table what lies at each object, by its whole name, and where each name lies.
  struct Held { u64 name; u32 world; };
  struct Model { std::unordered_map<const StateObject *, Held> at; std::unordered_map<u64, const StateObject *> where; } held[2];
  u64 found = 0, looked = 0, changes = 0, worlds = 0, lost = 0;
  for (int frame = 0; frame < 260; ++frame) {
    const u32 was = g_state_objects.set_bits;
    if (ab && rng() % 6 == 0) banjo::renut_gpu::g_ab_off_plain = banjo::renut_gpu::g_ab_off_plain ? 0 : 4910;
    if (rng() % 9 == 0) banjo::renut_gpu::g_ab_off_plain = banjo::renut_gpu::g_ab_off_plain == 4910 ? 4910 : (rng() & 1 ? 1100 : 0);  // (another number's half)
    StateTableChoose();
    const bool more = key && banjo::renut_gpu::g_ab_off_plain != 4910;
    CHECK(g_state_objects.set_bits == (more ? 9u : 7u));
    if (was != g_state_objects.set_bits) { ++changes; CHECK(!g_state_head.current && !g_state_head.before && !g_state_head.want_at && !g_state_head.want); }
    if (rng() % 90 == 0) ++g_state_head.world, g_state_head.current = g_state_head.before = nullptr, ++worlds;  // StateNamesMove
    for (u32 i = 0; i < 2; ++i) if (rng() % 3 == 0) live[rng() % live.size()] = last++;
    auto &model = held[more];
    const u32 draws = states * 2;
    for (u32 d = 0; d < draws; ++d) {
      const u64 v = d < states ? live[d] : live[rng() % live.size()];
      const state_object::StateName n = NameOf(v);
      ++looked;
      const u64 whole = AnswersOf(n);
      const auto it = model.where.find(whole);
      const StateObject *const has = it == model.where.end() ? nullptr : it->second;
      if (Look(n)) {
        CHECK(g_found && has == g_found && g_found->answers == whole && std::memcmp(&g_found->name, &n, sizeof(n)) == 0);
        ++found;
      } else {
        CHECK(!has);
        const StateObject *const before = g_state_head.before;
        const state_object::StateName stays = before ? before->name : n;
        if (StateObject *const o = Note()) {
          CHECK(o != before && (!before || std::memcmp(&before->name, &stays, sizeof(n)) == 0));
          o->answers = AnswersOf(o->name);
          const StateObjectTable &t = *g_state_objects.table;
          CHECK(o >= t.objects && o < t.objects + StatePlaces::kPlaces);
          if (const auto old = model.at.find(o); old != model.at.end()) {
            lost += old->second.world == g_state_head.world;
            model.where.erase(old->second.name);
          }
          model.at[o] = {o->answers, g_state_head.world}, model.where[o->answers] = o;
        }
      }
    }
    // Nothing leads out of its table, and with few places no more are used.
    for (StateObjectTable *t : {g_state_objects.table, g_state_objects.other})
      for (u32 i = 0; t && i < StatePlaces::kPlaces; ++i)
        if (const StateObject *const to = t->objects[i].next) CHECK(to >= t->objects && to < t->objects + StatePlaces::kPlaces);
    if (!more && g_state_objects.table) CHECK(UsedPast(*g_state_objects.table, 512) == 0);
  }
  CHECK(!ab || !key || changes > 10);
  CHECK(states < 100 || found * 100 > looked * (key && !ab ? 95 : 40));
  if (states == 250 && !ab) CHECK(key ? lost < 3 * 260 : lost > 8 * 260);
  if (seed < 4) std::printf("key %d, halves %d, %u states: %.1f %% found, %llu changes of table, %llu of the world, %.2f driven out a frame\n", key, ab, states,
                            100.0 * double(found) / double(looked), (unsigned long long)changes, (unsigned long long)worlds, double(lost) / 260);
  return 0;
}
// 3.: few of the many sets are a table of few: the same places for the same marks.
int Few() {
  auto many = std::make_unique<state_object::Places<9>>(); auto few = std::make_unique<state_object::Places<7>>();
  rng.seed(3);
  for (int i = 0; i < 400000; ++i) {
    const u32 m = (u32(rng()) % 700 + 1) * 2654435761u, keep = u32(rng() % 512);
    const u32 at = many->Find(m, 0, 7);
    CHECK(at == few->Find(m));
    if (at != state_object::Places<7>::kNone) { CHECK(many->Find(m, at % 4 + 1, 7) == few->Find(m, at % 4 + 1)); continue; }
    const bool again = many->Again(m, 7);
    CHECK(again == few->Again(m));
    if (again) CHECK(many->Take(m, keep, 7) == few->Take(m, keep));
  }
  return 0;
}
// 4.: the states come four a frame, then one leaves for a new one every third frame.
double DrivenOut(u32 states, u32 bits) {
  auto p = std::make_unique<StatePlaces>(); std::vector<u64> name(StatePlaces::kPlaces); std::vector<u64> live; u64 last = 1, over = 0; u32 current = ~0u;
  rng.seed(states);
  const auto mark = [](u64 v) { return state_object::MarkOf(NameOf(v)); };
  for (int f = 0; f < 700; ++f) {
    for (int i = 0; i < 4 && live.size() < states; ++i) live.insert(live.begin() + rng() % (live.size() + 1), last++);
    if (f % 3 == 0) live[rng() % live.size()] = last++;
    for (const u64 v : live) {
      const u32 m = mark(v); u32 at = p->Find(m, 0, bits);
      while (at != p->kNone && name[at] != v) at = p->Find(m, at % 4 + 1, bits);
      if (at != p->kNone) { current = at; continue; }
      if (!p->Again(m, bits)) { current = p->kNone; continue; }
      const u32 to = p->Take(m, current, bits);
      over += f >= 500 && name[to] && std::find(live.begin(), live.end(), name[to]) != live.end();
      name[to] = v, current = to;
    }
  }
  return double(over) / 200;
}
int main(int, char **argv) {
  g_key = *argv[1] == '1';  // (read once: a run each)
  if (Few()) return 1;
  for (u32 seed = 1; seed <= 10; ++seed)
    for (const u32 states : {20u, 150u, 250u})
      if (Frames(seed, g_key, false, states) || Frames(seed, g_key, true, states)) return 1;
  for (const u32 states : {130u, 200u, 250u, 300u}) {
    const double few = DrivenOut(states, 7), more = DrivenOut(states, 9);
    std::printf("%u states a frame: %.1f driven out a frame of 512 places, %.2f of 2,048\n", states, few, more);
    CHECK(more < 1 && (states < 250 || few > 10));
  }
  std::printf("ALL OK\n");
  return 0;
}
'''


def main():
    clang = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not os.path.exists(clang):
        print('no host compiler: skipped')
        return 0
    inl = open(GPU + 'render/state_objects.inl', encoding='utf-8').read().replace('\r\n', '\n')

    def cut(start, end, more=''):
        assert inl.count(start) == 1, 'state_objects.inl has another %r' % start
        i = inl.index(start)
        return inl[i:inl.index(end, i)] + more

    bits = cut('constexpr u32 kStateSetBits = ', '\n', '\n')
    table = bits + cut('using StatePlaces = ', '\n};\n', '\n};\n')
    choose = cut('[[gnu::cold, gnu::noinline]] bool StateObjectsMake()', '\n', '\n') + cut('void StateTableChoose() {', '\n}\n', '\n}\n')
    look = cut('    if (!k.table && !StateObjectsMake())', '  h.want_at = o;\n')
    look = look[:look.rindex('  }\n')]
    assert look.count('state_object::MarkOf(n)') == 1
    look = look.replace('state_object::MarkOf(n)', 'MarkFew(n)')
    take = cut('  if (!h.want_at) {\n', '\n  }\n', '\n  }\n')
    draw = open(GPU + 'render/draw.cpp', encoding='utf-8').read().replace('\r\n', '\n')
    bad = 0
    if draw.count('  StateTableChoose();') != 1 or '  ++g_stream_cache_frame;\n#if defined(PLUME_DEKO3D)\n  StateTableChoose();' not in draw:
        print('FAIL: the table is not chosen once a frame')
        bad += 1
    if len([x for x in inl.split('places.')[1:] if not x.split(';')[0].split(')')[0].endswith('set_bits')]):
        print('FAIL: the table is asked without the number of its sets')
        bad += 1
    broken = {
        'real': None,
        'the draw before kept over a change': ('  g_state_head.current = g_state_head.before = g_state_head.want_at = nullptr;\n', '  g_state_head.want_at = nullptr;\n'),
        'the tables not changed': ('  std::swap(k.table, k.other);\n', ''),
        'the half not asked': (' && banjo::renut_gpu::g_ab_off_plain != 4910', ''),
        'found by the mark alone': ('      if (state_object::SameName(k.table->objects[at].name, n)) {', '      if (true) {'),
        'a place of all the sets': ('places.Take(mark, keep_at, k.set_bits)', 'places.Take(mark, keep_at)'),
        'looked for in all the sets': ('places.Find(mark, 0, set_bits)', 'places.Find(mark, 0)'),
        'the draw before driven out': ('places.Take(mark, keep_at, k.set_bits)', 'places.Take(mark, StatePlaces::kNone, k.set_bits)'),
    }
    with tempfile.TemporaryDirectory(prefix='state_places_') as d:
        for i, (name, change) in enumerate(broken.items()):
            parts = [table, choose, look, take]
            if change:
                assert sum(p.count(change[0]) for p in parts) == 1, name
                parts = [p.replace(*change) for p in parts]
            text = CPP
            for mark, part in zip(('//TABLE', '//CHOOSE', '//LOOK', '//TAKE'), parts):
                text = text.replace(mark, part)
            if name == 'the draw before driven out':  # (met only where the sets are full: more states)
                text = text.replace('{20u, 150u, 250u}', '{20u, 600u}')
            c, exe = '%s/t%d.cpp' % (d, i), '%s/t%d.exe' % (d, i)
            open(c, 'w', encoding='utf-8').write(text)
            r = subprocess.run([clang, '-std=c++20', '-O1', '-static', '-Wall', '-Wno-unused-variable', '-Wno-unused-function', '-I', GPU + 'render', '-I', GPU,
                                '-I', ROOT + '/app/src', c, '-o', exe], capture_output=True, text=True)
            if r.returncode:
                print(name + ': does not compile\n' + r.stderr[:2500])
                bad += 1
                continue
            runs = [subprocess.run([exe, key], capture_output=True, text=True, timeout=300) for key in '10']
            code = runs[0].returncode or runs[1].returncode
            said = [(r.stdout.strip().split('\n') or [''])[-1] for r in runs if r.returncode]
            if name == 'real':
                print('\n'.join(r.stdout.strip() for r in runs))
            else:
                print('noticed: %s (%s)' % (name, said[0]) if code else 'FAIL, not noticed: ' + name)
            bad += (code == 0) != (name == 'real')
    print('ok' if not bad else '%d faults' % bad)
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
