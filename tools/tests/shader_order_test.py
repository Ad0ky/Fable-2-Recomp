#!/usr/bin/env python3
"""Port 1554 (renut_shader_order): a frame's shaders in the order the frame before looked them up, before FindShaderLocked's memo.

The program's own FindShaderLocked, ForgetShader and the two prefetches (d3d/hooks/shader.cpp) with the list itself (d3d/hooks/shader_order.h)
are compiled with a stand-in registry and run on random work: shaders made, destroyed and made anew at the same address (also of the other
kind, also none there), the key and the A/B switch turned at random, frames that repeat, lose draws, gain draws, turn round and have more
shaders than the list holds. Checked: every answer is the registry's; a frame that repeats asks the large memo nothing, however many
shaders it has (to the list's end); a frame that changed a little asks it little and a new order is learned in a frame; an order that never
repeats leaves the list alone but for a few frames; the lines are asked for before they are read.
banjo-nx (2026-12-29, renut_shader_order_whole, A/B 4301): the same with a list of 8,192 changes, and a frame that leaves out long runs of draws goes on
in the list behind them, also where its passes draw the same shaders in other orders; forms of the list broken on purpose are noticed.

    python tools/tests/shader_order_test.py [shader.cpp [shader_order.h]]        (needs a host C++ compiler; skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HOOKS = ROOT + '/app/src/renut_engine/gpu/d3d/hooks/'

HEAD = r'''
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <unordered_map>
#include <vector>
using u32 = uint32_t;
std::vector<const void *> g_asked;  // prefetches
#define __builtin_prefetch(p) g_asked.push_back(p)
#include "order.h"
bool g_key = true;
#define REXCVAR_GET(name) g_key
namespace rex { template <typename F> bool LatchedFlag(std::atomic<int8_t> &, F ask) { return ask(); } }  // (asked anew: the test turns the key)
namespace banjo::renut_gpu { int g_ab_off_plain = 0; }
uint64_t g_sets = 0;            // looks at the large memo's sets
uint64_t g_frame = 1;
namespace renut::gpu {
uint64_t TextureFrameLocked() { return g_frame; }
enum class RecordKind { VertexShader, PixelShader };
struct ShaderRecord { RecordKind kind; u32 self_va; int entry_[80]; const void *entry = entry_; };
struct GuestShaders : std::unordered_map<u32, std::unique_ptr<ShaderRecord>> {  // (shared_shaders.h has a test of its own)
  ShaderRecord *Find(u32 va, bool) const { const auto it = find(va); return it != end() ? it->second.get() : nullptr; }
} g_guest_shaders;  // the ones set up in place
bool g_shared_records = true;
struct { void Drop(u32) {} } g_recorded_shaders;  // banjo-nx (2026-12-30): what the ops name (recorded_shaders_test.py)
bool ShaderRecordAheadOn() { return g_key; }  // banjo-nx (2026-12-29, A/B 4102): the record of the list's next one asked for ahead
std::unordered_map<u32, std::unique_ptr<ShaderRecord>> g_registry;       // the ones created
static void NoteUnknownShader(u32, RecordKind) {}  // (port 2322: only sets a flag for the hooks)
template <typename T> T *FindRecord(u32 va, RecordKind kind) {
  auto it = g_registry.find(va);
  return it != g_registry.end() && it->second->kind == kind ? it->second.get() : nullptr;
}
'''

MAIN = r'''
ShaderRecord *Truth(u32 va, RecordKind kind) {
  for (auto *m : std::initializer_list<std::unordered_map<u32, std::unique_ptr<ShaderRecord>> *>{&g_registry, &g_guest_shaders})
    if (auto it = m->find(va); it != m->end() && it->second->kind == kind)
      return it->second.get();
  return nullptr;
}
}
using namespace renut::gpu;
int g_bad = 0;
void Want(bool holds, const char *what) {
  if (!holds && g_bad++ < 12)
    printf("WRONG %s\n", what);
}
std::mt19937 rng(1554);
u32 Below(u32 n) { return u32(rng() % n); }
u32 Address(u32 i) { return 0x40000000u + i * 0x3A0u; }
void Make(u32 va, RecordKind kind, bool in_place) {  // as the program: the address is forgotten, in order with the draws
  ForgetShader(va);
  g_registry.erase(va);
  g_guest_shaders.erase(va);
  auto r = std::make_unique<ShaderRecord>();
  r->kind = kind;
  r->self_va = va;
  (in_place ? static_cast<std::unordered_map<u32, std::unique_ptr<ShaderRecord>> &>(g_guest_shaders) : g_registry)[va] = std::move(r);
}
void Destroy(u32 va) {
  ForgetShader(va);
  g_registry.erase(va);
  g_guest_shaders.erase(va);
}
RecordKind Kind(u32 i) { return i ? RecordKind::PixelShader : RecordKind::VertexShader; }
bool InLists(const void *p) { return uintptr_t(p) - uintptr_t(g_shader_order) < sizeof(g_shader_order); }
void Look(u32 va, RecordKind kind, bool prefetches = true) {
  g_asked.clear();
  if (prefetches && (rng() & 1))
    PrefetchShaderLocked(va, kind);
  if (prefetches && (rng() & 1))
    PrefetchShaderRecordLocked(va, kind);
  const auto *truth = Truth(va, kind);
  for (const void *p : g_asked) {  // each a memo set's line, or the right record's (or its entry's)
    const auto at = reinterpret_cast<uintptr_t>(p), sets = reinterpret_cast<uintptr_t>(g_shader_memo), r = reinterpret_cast<uintptr_t>(truth);
    Want(at - sets < sizeof(g_shader_memo) || (truth && at - r < sizeof(ShaderRecord)), "a prefetch of another shader's record");
  }
  g_asked.clear();
  Want(FindShaderLocked(va, kind) == truth, "FindShaderLocked's answer is not the registry's");
  for (const void *p : g_asked)
    Want(InLists(p), "a line outside the lists asked for");
}
struct Draw { u32 vs, ps; };
uint64_t Frame(const std::vector<Draw> &draws, bool prefetches = false) {  // the large memo's looks
  const uint64_t before = g_sets;
  ++g_frame;
  for (const Draw &d : draws) {
    Look(d.vs, RecordKind::VertexShader, prefetches);
    Look(d.ps, RecordKind::PixelShader, prefetches);
  }
  return g_sets - before;
}
std::vector<Draw> Scene(u32 n) {
  std::vector<Draw> s;
  for (u32 i = 0; i < n; ++i)
    s.push_back({Address(i), Address(1000 + i)});
  std::shuffle(s.begin(), s.end(), rng);
  return s;
}
int main() {
  Want(FindShaderLocked(0, RecordKind::VertexShader) == nullptr, "no address, no shader");
  // 1. anything goes, few addresses and many
  for (u32 span : {6u, 30u, 40u, 90u, 700u}) {
    std::vector<Draw> scene;
    for (u32 i = 0; i < 300000; ++i) {
      const u32 va = Address(Below(span)), what = Below(4000);
      if (what < 6) Make(va, Kind(Below(2)), Below(2));
      else if (what < 10) Destroy(va);
      else if (what == 10) g_key = !g_key;
      else if (what == 11) banjo::renut_gpu::g_ab_off_plain = std::vector<int>{0, 1023, 4301}[Below(3)];
      else if (what < 30) ++g_frame;
      else if (what < 40) { scene.clear(); for (u32 k = Below(80); k--;) scene.push_back({Address(Below(span)), Address(Below(span))}); }
      else if (what < 60) Frame(scene, true);
      else if (what < 64 && scene.size() > 20) { std::vector<Draw> cut = scene; const u32 at = Below(u32(cut.size() - 12)); cut.erase(cut.begin() + at, cut.begin() + at + 12); Frame(cut, true); }
      else Look(va, Kind(Below(2)));
    }
  }
  g_key = true;
  banjo::renut_gpu::g_ab_off_plain = 0;
  // 2. frames that repeat
  for (u32 i = 0; i < 1000; ++i)
    Make(Address(i), RecordKind::VertexShader, i & 1);
  for (u32 i = 1000; i < 2500; ++i)
    Make(Address(i), RecordKind::PixelShader, i & 1);
  for (u32 n : {1u, 5u, 33u, 70u, 400u, 1000u}) {
    const std::vector<Draw> s = Scene(n);
    for (u32 k = 0; k < 130; ++k) Frame(s);  // (out of a rest, too)
    Want(Frame(s) == 0 && Frame(s, true) <= 4, "a frame that repeats asks the large memo");  // (prefetches before its first look: two a kind)
  }
  {  // each shader for several draws: only its first look is a change
    std::vector<Draw> s;
    for (const Draw &d : Scene(500)) s.insert(s.end(), 3, d);
    for (u32 k = 0; k < 130; ++k) Frame(s);
    Want(Frame(s) == 0, "a shader kept from draw to draw is looked for again");
  }
  {  // more changes than the list holds: the rest is the memo's
    std::vector<Draw> s = Scene(1000), more = Scene(300);
    s.insert(s.end(), more.begin(), more.end());
    for (u32 k = 0; k < 3; ++k) Frame(s);
    Want(Frame(s) == 0, "1,300 changes do not fit the long list");
    banjo::renut_gpu::g_ab_off_plain = 4301;
    for (u32 k = 0; k < 2; ++k) Frame(s);
    const uint64_t asked = Frame(s);
    Want(asked == 2 * (1300 - 1024) && Frame(s) == asked, "a short list that is full");
    banjo::renut_gpu::g_ab_off_plain = 0;
    Frame(s), Frame(s);
    Want(Frame(s) == 0, "the long list does not come back after the A/B's off half");
    s.clear();
    for (u32 k = 0; k < 9; ++k) { const std::vector<Draw> p = Scene(1000); s.insert(s.end(), p.begin(), p.end()); }
    for (u32 i = 1; i < s.size(); ++i) if (s[i].vs == s[i - 1].vs) std::swap(s[i], s[i + 1]);
    for (u32 k = 0; k < 3; ++k) Frame(s);
    const uint64_t of_long = Frame(s);
    Want(of_long == 2 * (9000 - 8192) && Frame(s) == of_long, "a long list that is full");
  }
  {  // banjo-nx (2026-12-29): long runs of draws left out, as when the camera turns; the second pass draws the same shaders in another order
    std::vector<Draw> s = Scene(900);
    const std::vector<Draw> second = Scene(900);
    s.insert(s.end(), second.begin(), second.end());
    for (u32 k = 0; k < 130; ++k) Frame(s);
    uint64_t most = 0, most_short = 0;
    for (u32 k = 0; k < 20; ++k) {
      std::vector<Draw> c = s;
      const u32 at = Below(300);
      c.erase(c.begin() + 1300 + at, c.begin() + 1340 + at);
      c.erase(c.begin() + 100 + at, c.begin() + 160 + at);
      most = std::max(most, Frame(c));
      Want(Frame(s) == 0, "the list is lost over a frame that left draws out");
      banjo::renut_gpu::g_ab_off_plain = 4301;
      Frame(s), Frame(s);
      most_short = std::max(most_short, Frame(c));
      banjo::renut_gpu::g_ab_off_plain = 0;
      Frame(s), Frame(s);
    }
    Want(most <= 2 * 2 * 2, "the place in the list is not found again behind draws left out");
    Want(most_short > 1000, "(the list as it was finds it too: this test shows nothing)");
  }
  {  // a new scene is learned in one frame
    const std::vector<Draw> a = Scene(80), b = Scene(80);
    for (u32 k = 0; k < 140; ++k) Frame(a);
    Frame(b), Frame(b);
    Want(Frame(b) == 0, "a new order takes more than a frame to notice and one to learn");
    // draws left out, and a few new ones
    std::vector<Draw> c = b;
    c.erase(c.begin() + 20, c.begin() + 25);
    c.erase(c.begin() + 50);
    c.insert(c.begin() + 40, {Address(900), Address(1900)});
    const uint64_t asked = Frame(c);
    Want(asked == 2, "a changed frame asks the large memo for more than what is new in it");
    for (u32 k = 0; k < 66; ++k) Frame(c);
    Want(Frame(c) == 0, "the new draws are never learned");
  }
  {  // the lines are asked for ahead: in a frame that repeats, each but the first ones before its first look
    const std::vector<Draw> s = Scene(100);
    for (u32 k = 0; k < 140; ++k) Frame(s);
    ++g_frame;
    std::vector<const void *> all;
    for (const Draw &d : s) { g_asked.clear(); FindShaderLocked(d.vs, RecordKind::VertexShader); for (auto p : g_asked) all.push_back(p); }
    Want(all.size() == 25, "a line of the list asked for more or less than once");
    for (u32 i = 0; i < all.size(); ++i)
      Want(uintptr_t(all[i]) == uintptr_t(&g_shader_order[0]) + (i * 4 + 12) * 16, "another line than the one three on");
  }
  {  // banjo-nx (2026-12-29): in a frame that repeats, a draw's record is asked for before its look (the list names it)
    const std::vector<Draw> s = Scene(100);
    for (u32 k = 0; k < 140; ++k) Frame(s);
    ++g_frame;
    FindShaderLocked(s[0].vs, RecordKind::VertexShader);
    for (u32 i = 1; i < s.size(); ++i) {
      g_asked.clear();
      PrefetchShaderLocked(s[i].vs, RecordKind::VertexShader);
      const auto *truth = Truth(s[i].vs, RecordKind::VertexShader);
      Want(g_asked.size() == 2 && g_asked[0] == truth && uintptr_t(g_asked[1]) == uintptr_t(truth) + 64, "the next record is not asked for");
      FindShaderLocked(s[i].vs, RecordKind::VertexShader);
    }
  }
  {  // an order that never repeats: left alone
    u32 rests = 0;
    for (u32 f = 0; f < 1000; ++f) { Frame(Scene(200)); rests += g_shader_order[0].Resting(); }
    Want(rests > 900 && rests < 1000, "an order that never repeats is not left alone, or never tried again");
    const std::vector<Draw> s = Scene(60);
    for (u32 k = 0; k < 125; ++k) Frame(s);
    Want(Frame(s) == 0, "the list is not in use again when the frames repeat");
    Destroy(Address(700));
    Want(Frame(s) > 100, "a list kept over a shader that went");
    Frame(s);
    Want(Frame(s) == 0, "the list does not come back after a shader went");
    g_key = false;
    Want(Frame(s) >= 118, "the key off does not leave the large memo alone in charge");
    g_key = true;
    Want(Frame(s) == 0, "the list is lost over the A/B's off half");
  }
  printf(g_bad ? "FAILED: %d\n" : "OK\n", g_bad);
  return g_bad != 0;
}
'''


def between(text, a, b):
    at = text.index(a)
    return text[at:text.index(b, at)]


def main():
    source = open(sys.argv[1] if len(sys.argv) > 1 else HOOKS + 'shader.cpp', encoding='utf-8').read().replace('\r\n', '\n')
    order = open(sys.argv[2] if len(sys.argv) > 2 else HOOKS + 'shader_order.h', encoding='utf-8').read()
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not (os.path.exists(cxx) or shutil.which(cxx)):
        print('SKIP: no host C++ compiler')
        return 0
    if 'renut_shader_order, true' not in source or 'case 1023:' not in open(ROOT + '/app/src/renut_engine/gpu/banjo_renut_tuning.cpp', encoding='utf-8').read():
        print('FAILED: the key is off by default or the A/B has no line')
        return 1
    memo = between(source, 'struct ShaderMemo {', '} // namespace\n')
    memo, n = re.subn(r'(ShaderMemoSet &ShaderMemoSetFor\([^)]*\) \{\n)', r'\1  ++g_sets;\n', memo)
    assert n == 1
    # (port 1640's look at the record itself comes first in the program; here it always says no, and the tables answer)
    asks = 'struct { char *bias = nullptr; } g_shader_look; static bool AskShaderRecord(u32) { return false; }\n'
    records = open(ROOT + '/app/src/renut_engine/gpu/guest/resources.h', encoding='utf-8').read()
    asks += between(records, '[[gnu::always_inline]] inline void AskShaderLines(', '\n}\n') + '\n}\n'  # port 1741
    parts = [HEAD, asks, memo, between(source, 'void PrefetchShaderLocked(', '\n}\n') + '\n}\n',
             between(source, 'void PrefetchShaderRecordLocked(', '\n}\n') + '\n}\n',
             between(source, 'static ShaderRecord *FindShaderInTables(', '\n}\n') + '\n}\n',
             'static ShaderRecord *FindShaderLocked(u32 va, RecordKind kind) { return va ? FindShaderInTables(va, kind) : nullptr; }\n', MAIN]
    forms = [(None, '', '')] + ([] if len(sys.argv) > 2 else [
        ('taken up again without a look at the address', 'i = std::exchange(again_, kMost); list_[i].va == va)', 'i = std::exchange(again_, kMost); i != kMost)'),
        ('only the last place of a shader', 'hops < kHops', 'hops < 1'),
        ('the list kept over a shader that went', '    list_[0] = {};\n    count_ = place_ = misses_ = 0;\n    again_', '    again_'),
        ('the off half as long', 'limit_ = longer_ ? kMost : kShort;', 'limit_ = kMost;')])
    order = order.replace('\r\n', '\n')
    bad = 0
    for name, was, now in forms:
        if name and order.count(was) != 1:
            print('FAILED: the text to break is gone:', name)
            bad = 1
            continue
        code, said = build_and_run(cxx, parts, order.replace(was, now) if name else order)
        if not name:
            print(said)
            if code:
                return 1
        else:
            print('%s: %s' % (name, 'noticed' if code > 0 else 'NOT NOTICED'))
            bad |= code <= 0
    return int(bad)


def build_and_run(cxx, parts, order):
    env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ.get('PATH', ''))
    with tempfile.TemporaryDirectory() as d:
        open(d + '/test.cpp', 'w', encoding='utf-8').write('\n'.join(parts))
        open(d + '/order.h', 'w', encoding='utf-8').write(order)
        r = subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-static', '-o', d + '/test.exe', d + '/test.cpp'], capture_output=True, text=True, env=env)
        if r.returncode:
            return -1, 'does not compile:\n' + r.stderr[:3000]
        p = subprocess.run([d + '/test.exe'], capture_output=True, text=True, timeout=120, env=env)
        return p.returncode, p.stdout.strip() or 'ended with %d' % p.returncode


if __name__ == '__main__':
    sys.exit(main())
