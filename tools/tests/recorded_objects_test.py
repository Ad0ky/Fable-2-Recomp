#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_renut_objects_in_order, A/B 4111): a recorded op's objects by their place in the last recording.

guest/recorded_objects_rule.h as it is, with a made-up PlanResources (the device's memory first, then the tables), on random work: command buffers
recorded again and again by two devices in turn, each as the last time, with draws left out, put in or exchanged, a hundred at once too, all of
them others, and the key off for some ops in the middle. Checked: whatever an op takes is its key's own object, always; a recording that
repeats asks the tables for nothing behind its first draws; one that changed asks for little more than what is new in it; the list holds each
op once. Forms of the rule broken on purpose are noticed.
Also the program's text: what is given comes in front of the plan and what was taken behind the look-ups, the extents behind both.

    python tools/tests/recorded_objects_test.py        (needs a host C++ compiler; skipped without)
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
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include "rule.h"
using namespace renut::gpu::recorded_objects;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
struct alignas(64) Object { uint32_t va, words[12]; char rest[128]; };
struct alignas(64) Mesh { uint32_t key[6]; char rest[128]; };
constexpr uint32_t kMany = 4096;
static TextureSlot textures[kMany];
static GeometrySlot<6> streams[kMany];
static GeometrySlot<3> indices[kMany];
static Object objects[kMany + 1];
static Mesh meshes[2 * kMany + 1];
struct Memo {
  struct Tex { uint32_t va = 0, words[12] = {}, at = 0; Object *obj = nullptr; } tex[26];
  struct Geo { uint32_t key[6] = {}; Mesh *obj = nullptr; } stream[16];
  uint32_t ib[3] = {};
  Mesh *ib_obj = nullptr;
} memo[2];
std::mt19937 rng(4111);
struct Draw { uint32_t mesh, tex[2]; bool two, bare; };  // (the index buffer and one or two streams of a mesh; two texture slots; bare: no draw)
uint64_t looks, right;
void Words(uint32_t *to, uint32_t n, uint32_t count) {
  for (uint32_t i = 0; i < count; ++i) to[i] = n * 0x9E3779B1u + i / 2 * (n & 1);  // (some alike in their first words)
}
// The plan and the look-ups: the memory's object if its key is this one, else the table's (where it goes into the memory).
void Op(Memo &m, List &list, const Tables &t, const Draw &d, bool on) {
  uint64_t given = 0, used = 0, found = 0;
  const void *at[kWheres];
  for (auto &a : at) a = &looks;
  if (on) given = Give<sizeof(Object), sizeof(Mesh)>(list, m, t);
  const auto hit = [&](uint32_t where, bool same, const void *place) {
    if (same) used |= uint64_t(1) << where;
    else found |= uint64_t(1) << where, at[where] = place, ++looks;
    return same;
  };
  for (uint32_t k = 0; k < 2; ++k) {
    const uint32_t n = d.tex[k];
    auto &e = m.tex[k * 7];
    uint32_t words[12];
    Words(words, n, 12);
    if (!hit(k * 7, e.obj && e.va == n / 2 && !std::memcmp(words, e.words, 48), &textures[n])) {
      e.va = n / 2, e.at = LowOf(&textures[n]), e.obj = &objects[n];
      std::memcpy(e.words, words, 48);
    }
    CHECK(e.obj->va == n / 2 && !std::memcmp(e.obj->words, words, 48) && PlaceAt(textures, e.at) == &textures[n]);
  }
  if (!d.bare) {
    for (uint32_t s = 0; s < (d.two ? 2u : 1u); ++s) {
      const uint32_t n = d.mesh * 2 + s;
      auto &e = m.stream[s];
      uint32_t key[6];
      Words(key, n, 6);
      if (!hit(kStream0 + s, e.obj && !std::memcmp(e.key, key, 24), &streams[n])) std::memcpy(e.key, key, 24), e.obj = &meshes[n];
      CHECK(!std::memcmp(e.obj->key, key, 24));
    }
    uint32_t key[3];
    Words(key, d.mesh, 3);
    if (!hit(kIndex, m.ib_obj && !std::memcmp(m.ib, key, 12), &indices[d.mesh])) std::memcpy(m.ib, key, 12), m.ib_obj = &meshes[kMany + d.mesh];
    CHECK(!std::memcmp(m.ib_obj->key, key, 12) && m.ib_obj >= meshes + kMany);
  }
  if (!on) return;
  used &= given;
  right += uint64_t(std::popcount(used));
  list.Took(given, used, found, at);
}
Draw Some() { return {rng() % 2000, {rng() % 300, rng() % 5}, rng() % 2 == 0, rng() % 12 == 0}; }
int main() {
  for (uint32_t n = 0; n < kMany; ++n) {  // (an object's number is not its place: turned round)
    textures[n].id = kMany - n, textures[n].va = n / 2, Words(textures[n].words, n, 12);
    streams[n].id = kMany - n, Words(streams[n].key, n, 6);
    indices[n].id = 2 * kMany - n, Words(indices[n].key, n, 3);
  }
  static Object turned[kMany]; static Mesh turned_meshes[2 * kMany];
  for (uint32_t n = 0; n < kMany; ++n) {
    objects[n].va = n / 2, Words(objects[n].words, n, 12), turned[kMany - n - 1] = objects[n];
    Words(meshes[n].key, n, 6), turned_meshes[kMany - n - 1] = meshes[n];
    Words(meshes[kMany + n].key, n, 3), turned_meshes[2 * kMany - n - 1] = meshes[kMany + n];
  }
  Tables t;
  t.textures = textures, t.streams = streams, t.indices = indices;
  t.texture_objects = reinterpret_cast<char *>(turned), t.geometry_objects = reinterpret_cast<char *>(turned_meshes);
  t.made = true;
  struct Buffer { std::vector<Draw> draws; List lists[2]; uint32_t which = 0; } buffers[6];
  for (Buffer &b : buffers)
    for (uint32_t i = 0, n = 100 + rng() % 500; i < n; ++i) b.draws.push_back(rng() % 4 || b.draws.empty() ? Some() : b.draws.back());
  uint64_t same_looks = 0, same_ops = 0, extra = 0, changed_ops = 0, news = 0;
  for (uint32_t frame = 0; frame < 6000; ++frame) {
    Buffer &b = buffers[rng() % 6];
    auto &draws = b.draws;
    uint32_t what = frame < 200 ? 0 : rng() % 8, fresh = 0;
    const uint32_t at = rng() % uint32_t(draws.size());
    if (what == 1) draws.erase(draws.begin() + at), fresh = 1;
    if (what == 2) draws.insert(draws.begin() + at, Some()), fresh = 1;
    if (what == 3) draws[at].tex[rng() % 2] = rng() % 300, fresh = 1;
    if (what == 4) draws[at] = Some(), fresh = 1;
    if (what == 5 && draws.size() > 450) draws.erase(draws.begin() + 20, draws.begin() + 20 + 100), fresh = 1;
    if (what == 6 && rng() % 8 == 0) for (Draw &d : draws) d = Some(), ++fresh;
    if (what == 7 && draws.size() < 500) { for (uint32_t i = 0; i < 60; ++i) draws.insert(draws.begin() + at, Some()), ++fresh; }
    // The recording: into the same object again, or another (a queued run still holds the last one).
    List *list = &b.lists[b.which];
    if (rng() % 2) {
      List &before = *list;
      list = &b.lists[b.which ^= 1];
      list->Forget();
      list->Follow(before);
    } else {
      list->Follow(*list);
    }
    CHECK(list->last_count + List::kAhead <= std::max<size_t>(list->last.size(), List::kAhead));
    Memo &m = memo[rng() % 2];
    static uint32_t knows[6] = {}, still[6] = {};  // recordings whole since the key was off, and without a change
    const uint32_t which = uint32_t(&b - buffers);
    const bool off = rng() % 40 == 0;
    uint32_t first_looks = 0, i = 0;
    const uint64_t before = looks;
    for (const Draw &d : draws) {
      Op(m, *list, t, d, !(off && i > 30 && i < 60));
      if (++i == 3) first_looks = uint32_t(looks - before);
    }
    uint32_t ops = 0;
    for (uint32_t e = 0; e < list->count; ++e) ops += uint32_t(list->now[e] >> 63);
    CHECK(ops == draws.size() - (off ? std::min<size_t>(draws.size(), 60) - 31 : 0));
    const uint64_t more = looks - before - first_looks;
    // (Two recordings after an op without the key; the memory's first draws are another buffer's. Behind a change one more recording asks a
    // little: what a wrong guess had left in the memory was found there, and no op noted it.)
    if (fresh || off) still[which] = 0;
    else if (++still[which] > 2) same_looks += more, same_ops += draws.size();
    if (knows[which] >= 2 && fresh) extra += more, news += fresh * 4, changed_ops += draws.size();
    knows[which] = off ? 0 : knows[which] + 1;
  }
  std::printf("%llu ops as the last time: %llu looks into the tables; %llu ops of recordings that changed: %llu looks for about %llu new objects; %llu right at their place\n",
              (unsigned long long)same_ops, (unsigned long long)same_looks, (unsigned long long)changed_ops, (unsigned long long)extra, (unsigned long long)news, (unsigned long long)right);
  CHECK(same_ops > 100000 && !same_looks);
  CHECK(changed_ops > 300000 && extra * 100 < news * 178);
}
'''


def text_agrees():
    src = open(GPU + 'guest/command_buffers.cpp', encoding='utf-8').read().replace('\r\n', '\n')
    op = src[src.index('\nOp *NewOp('):]
    op = op[:op.index('\n}\n')]
    order = ['given = GiveObjects(set, buffer.objects, g_resource_memos[touch_slot]);', 'PlanResources(plan, bytes,', 'op.resources = FinishResources(buffer, plan);',
             'TookObjects(buffer.objects, plan, given, counts, config.verify_objects);', 'set.tables.textures, &counts.extents_known);']
    ok = all(op.count(t) == 1 for t in order) and [op.index(t) for t in order] == sorted(op.index(t) for t in order)
    ok &= 'ab_off != 4111 && ab_off != 50 &&' in op  # (50's off half looks at no memory: what is put there would not be found used)
    # Each recording begins with the last one's list: where the shaders' list does.
    ok &= len(re.findall(r'shaders\.Follow\(', src)) == len(re.findall(r'objects\.(?:Follow|Forget)\(', src)) == 3
    print('ok    the program gives, plans, looks up and takes in this order' if ok else 'FAILED: the order in NewOp, or a recording without its list')
    return ok


def build_and_run(cxx, header):
    env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ.get('PATH', ''))
    with tempfile.TemporaryDirectory() as d:
        open(d + '/rule.h', 'w', encoding='utf-8').write(header)
        open(d + '/test.cpp', 'w', encoding='utf-8').write(MAIN)
        r = subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-static', '-o', d + '/test.exe', d + '/test.cpp'], capture_output=True, text=True, env=env)
        if r.returncode:
            return -1, 'does not compile:\n' + r.stderr[:3000]
        p = subprocess.run([d + '/test.exe'], capture_output=True, text=True, timeout=300, env=env)
        return p.returncode, p.stdout.strip() or 'ended with %d' % p.returncode


def main():
    if not text_agrees():
        return 1
    header = open(GPU + 'guest/recorded_objects_rule.h', encoding='utf-8').read().replace('\r\n', '\n')
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not (os.path.exists(cxx) or shutil.which(cxx)):
        print('SKIP: no host C++ compiler')
        return 0
    bad = 0
    for name, was, now in [
            (None, '', ''),
            ("a texture's object without its key", '      m.va = s.va;\n      std::memcpy(m.words, s.words, sizeof(s.words));\n', ''),
            ("a stream's object without its key", '      std::memcpy(m.key, s.key, 24);\n', ''),
            ("an object's number taken for its place", 'm.at = LowOf(&s);', 'm.at = LowOf(t.textures + s.id - 1);'),
            ('the last list is never used', '    last.swap(before.now);\n', ''),
            ('a list that goes on behind the old one', '    before.count = 0;\n    count = place', '    count = before.count; place'),
            ('an op with nothing new leaves nothing behind', '    if (!n)\n      to[n++] = kNothing;\n', '    if (!n)\n      return;\n'),
            ('a wrong place is kept', '    ++lost;\n    if (!found', '    place = end;\n    ++lost;\n    if (!found'),
            ('no look further on', 'ops < most', 'ops < 1'),
            ('a hundred draws gone are never found again', '    if (!found || (lost > 16 && lost % 16))\n', '    if (!found || lost > 16)\n'),
            ('five entries copied as four', '      if (n > kAhead) [[unlikely]]\n        std::memcpy(now.data() + count, last.data() + place, n * sizeof(Entry));\n', '      if (n > 3) --count;\n')]:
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
