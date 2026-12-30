#!/usr/bin/env python3
"""banjo-nx (2026-12-30, banjo_renut_exports_told): what a recording says about its textures and the exports holds at the draw.

render/export_zone_rule.h as it is and the recorder's RecordExtents with the replay's ApplyExtents (cut out of guest/command_buffers.cpp), in a
made-up game: exports queued and completed at random, most of them in the same few places, frames, recordings that begin and end anywhere
between and are replayed later, some many frames later. At every replayed draw the textures the draw is told are clear are compared byte by byte
with the exports pending then: one that meets is wrong. The set must also be good for something: with the exports in the same places its number
has to stand still and nearly every far texture has to be told clear. Then the same with a fault planted in the rule, one at a time: each must be found.
Half of the recordings know their textures by their objects (banjo_renut_objects_in_order): the number an object's place keeps must say the same.
Last the text: where the set is marked, where a recording's number starts, and that a draw leaves out only what it was told.

    python tools/tests/export_zone_test.py        (needs a host C++ compiler; that part is skipped without)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu'
bad = 0


def check(what, ok):
    global bad
    print('%s %s' % ('ok   ' if ok else 'FAIL ', what))
    bad += not ok


def read(path):
    return open(GPU + path, encoding='utf-8').read().replace('\r\n', '\n')


def cut(text, start, end='\n}\n'):
    assert text.count(start) == 1, (text.count(start), start)
    a = text.index(start)
    return text[a:text.index(end, a) + len(end)]


CODE = r'''
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "export_zone_rule.h"
#include "recorded_objects_rule.h"
using u8 = uint8_t; using u32 = uint32_t;
namespace renut::gpu {
namespace d3d {
constexpr u32 kTextureFetchSlots = 26;
struct TextureFetchConstant { u32 w[6]; };
struct Device { struct { TextureFetchConstant TextureFetch[kTextureFetchSlots]; } m_Constants; };
}  // namespace d3d
namespace native { constexpr u32 kTouchSlots = 2; }
struct SlotExtent { u32 pages[2], sizes[2]; };
struct DrawSlotExtents { u32 mask = 0, clear = 0, zone = 0; SlotExtent slot[d3d::kTextureFetchSlots]; };
struct ExtentMemo {};
ExtentMemo g_extent_memos[native::kTouchSlots];
export_zone::Zone g_export_zone;
constexpr u32 kFetchChunks = 12, kChunkBytes = 64, kNoExtents = 0xFFFFFFFFu;
struct HostCommandBuffer { std::vector<int> ops; std::vector<u8> arena; u32 export_zone = 0; };
void GrowArena(std::vector<u8> &arena, size_t size) { arena.resize(size); }
struct ResourceMemo {
  struct Tex { u32 va = 0, words[12] = {}, at = 0; const void *obj = nullptr; };
  Tex tex[d3d::kTextureFetchSlots];
};
ResourceMemo g_resource_memos[native::kTouchSlots];
recorded_objects::TextureSlot g_places[4096];
template <u32 n> bool SameWords(const u32 *a, const u32 *b) { return std::memcmp(a, b, n * 4) == 0; }
#define REXCVAR_GET(key) false
[[maybe_unused]] void VerifyFar(const d3d::TextureFetchConstant &, u32) {}
// (the made-up fetch words are the extent itself; the first not set: no texture)
bool SlotExtentOf(const d3d::TextureFetchConstant &f, ExtentMemo *, u32, SlotExtent &out) {
  if (!f.w[0]) return false;
  out = {{f.w[1], f.w[2]}, {f.w[3], f.w[4]}};
  return true;
}
@PROGRAM@
}  // namespace renut::gpu
using namespace renut::gpu;
struct Range { u32 base, size; };
struct Recording {
  HostCommandBuffer buffer;
  std::vector<u32> extents;  // an op's record
  std::vector<uint64_t> dirty;
  std::vector<d3d::Device> devices;
  u32 replays = 0;
};
int main() {
  std::mt19937_64 rng(7);
  namespace ez = export_zone;
  long wrong = 0, told = 0, asked = 0, clear_far = 0, far_all = 0, numbers = 0, met = 0, now_told = 0, now_asked = 0;
  // Near, Add against the plain overlap of 64 KB pieces, at the edges too.
  for (int i = 0; i < 200000; ++i) {
    static ez::Zone z;
    static bool set[ez::kGranules];
    if (i % 500 == 0) { for (auto &w : z.words) w = 0; z.pieces = 0; std::fill(set, set + ez::kGranules, false); }
    const auto at = [&] { return rng() % 3 ? u32(rng() % 200) * 0x10000u + u32(rng() % 5) - 2 : u32(rng()); };
    const auto size = [&] { return rng() % 4 ? u32(rng() % 200000) : rng() % 3 ? u32(rng() % 20000000) : 0u; };
    const u32 b = at(), n = size();
    const u32 p = b & 0x1FFFFFFFu, last = n ? std::min((p + n - 1) >> 16, ez::kGranules - 1) : 0;
    if (i % 5 == 0) {
      ez::Add(z, b, n);
      if (n) for (u32 g = p >> 16; g <= last; ++g) set[g] = true;
    } else {
      bool any = false;
      if (n) for (u32 g = p >> 16; g <= last; ++g) any |= set[g];
      wrong += any != ez::Near(z, b, n);
    }
  }
  if (wrong) std::printf("%ld ranges answered wrong\n", wrong);
  ez::Zone &z = g_export_zone;
  std::vector<std::vector<Range>> slots(5);  // the exports pending, by the frame that completes them
  static uint64_t pending[ez::kWords];
  const auto rebuild = [&] {
    std::memset(pending, 0, sizeof(pending));
    for (auto &s : slots) for (const Range &r : s) {
      const auto span = ez::SpanOf(r.base, r.size);
      for (u32 g = span.first; g <= span.last; ++g) pending[g / 64] |= uint64_t(1) << (g % 64);
    }
  };
  const auto place = [&](u32 k) { return Range{0x04000000u + k * 0x00230000u, 30000u + k * 7000u}; };
  std::vector<Recording> held, now;
  std::vector<d3d::TextureFetchConstant> pool;  // the textures there are: a place of the table each
  uint64_t known = 0;
  bool steady = true;
  Range last{};
  const auto wander = [&]() -> Range {  // a new place: the last one again, anywhere, or where a texture recorded lately lies
    if (last.size && rng() % 8) return last;
    const auto &from = now.empty() || rng() % 2 ? held : now;
    if (from.empty() || from.back().devices.empty() || rng() % 4 == 0) return last = {u32(rng() % 0x1E000000u), u32(rng() % 400000) + 1};
    const Recording &rec = rng() % 2 ? from.back() : from.front();
    if (rec.devices.empty()) return last = place(9);
    return last = {(rec.devices[rng() % rec.devices.size()].m_Constants.TextureFetch[rng() % d3d::kTextureFetchSlots].w[1] & 0x1DFFF) << 12, 60000u};
  };
  for (u32 frame = 0; frame < 4500; ++frame) {
    if (frame % 750 == 0) steady = (frame / 750) % 2 == 0;   // turns: the same places, or wandering ones
    auto &done = slots[frame % 5];
    done.clear();
    rebuild();
    ez::Frame(z, pending, frame % 1000 < 900);
    const u32 number = z.number;
    for (int step = 0; step < 24; ++step) {
      if (step % 6 == 0) {  // an export is queued: first into the set, then pending
        Range r = place(u32(step / 6) + 4 * (frame & 1));
        if (!steady && rng() % 8 == 0) r = wander();
        ez::Add(z, r.base, r.size);
        done.push_back(r);
        rebuild();
      }
      if (now.empty() || rng() % 4 == 0) now.emplace_back();
      Recording &rec = now[rng() % now.size()];
      d3d::Device d = rec.devices.empty() ? d3d::Device{} : rec.devices.back();
      const bool first = rec.devices.empty();
      uint64_t dirty = first ? 0xFFF : uint64_t(1) << (rng() % 12);
      for (u32 r = 0; r < d3d::kTextureFetchSlots; ++r) {
        if (!first && !((SlotsOfFetchChunks(dirty) >> r) & 1)) continue;
        auto &w = d.m_Constants.TextureFetch[r].w;
        const auto page = [&] {
          if (rng() % 6 == 0) { const Range e = place(u32(rng() % 8)); return (e.base + u32(rng() % 90000) - 20000u) >> 12; }
          return u32(rng() % 0x1E000);
        };
        w[0] = rng() % 10 != 0; w[1] = rng() % 12 ? page() : 0; w[2] = rng() % 4 ? page() : 0;
        w[3] = rng() % 12 ? u32(rng() % 90000) : 0; w[4] = u32(rng() % 30000);
        // Half are of the pool's last ones, where new ones come all the time (else each place a texture has is one of the set's before long).
        // The recording's memory names the slot's object, or still another's.
        auto &named = g_resource_memos[1].tex[r];
        const u32 lately = std::min<u32>(u32(pool.size()), 60);
        if (rng() % 2 && lately) {
          const u32 n = u32(pool.size() - 1 - rng() % lately);
          d.m_Constants.TextureFetch[r] = pool[n];
          const u32 its = rng() % 8 ? n : u32(rng() % pool.size());
          named.at = recorded_objects::LowOf(&g_places[its]);
          named.obj = &pool;
          std::memcpy(named.words + 6, &pool[its], 24);
        } else if (pool.size() < 4096 && rng() % 60 == 0) {
          pool.push_back(d.m_Constants.TextureFetch[r]);
        }
      }
      rec.buffer.ops.push_back(0);
      rec.dirty.push_back(dirty);
      rec.devices.push_back(d);
      rec.extents.push_back(RecordExtents(rec.buffer, reinterpret_cast<const u8 *>(&d), dirty, ~0u, 1, rng() % 2 ? g_places : nullptr, &known));
    }
    // (some recordings go on into the next frames, the oldest for long: past a change of the set, with what they said before it)
    std::vector<Recording> on;
    for (auto &rec : now) ((&rec == &now.front() ? rng() % 8 == 0 : rng() % 4 != 0) ? held : on).push_back(std::move(rec));
    now = std::move(on);
    // Replays, while exports go on being queued between the draws.
    for (size_t i = 0; i < held.size(); ++i) {
      Recording &rec = held[i];
      DrawSlotExtents table;
      table.zone = rec.buffer.export_zone;
      for (size_t op = 0; op < rec.devices.size(); ++op) {
        if (rng() % 60 == 0) {
          Range r = place(u32(rng() % 8));
          if (!steady && rng() % 60 == 0) r = wander();
          ez::Add(z, r.base, r.size);
          done.push_back(r);
          rebuild();
        }
        if (rec.extents[op] != kNoExtents) ApplyExtents(table, rec.buffer.arena.data() + rec.extents[op]);
        const bool good = table.zone == z.number;
        ++(good ? told : asked);
        if (steady && frame % 750 > 10 && frame % 1000 < 900 && frame % 1000 > 5 && !rec.replays) ++(good ? now_told : now_asked);
        for (u32 r = 0; r < d3d::kTextureFetchSlots; ++r) {
          const auto &w = rec.devices[op].m_Constants.TextureFetch[r].w;
          const bool known = (table.mask >> r) & 1, clear = (table.clear >> r) & 1;
          wrong += (known && clear) || (known || clear) != (w[0] != 0);
          if (known) {
            const u32 mine[4] = {w[1], w[2], w[3], w[4]};
            wrong += std::memcmp(mine, &table.slot[r], 16) != 0;
          }
          bool meets = false;
          for (const auto &s : slots) for (const Range &e : s)
            for (int l = 0; l < 2; ++l) {
              const uint64_t b = uint64_t(w[1 + l]) << 12, n = w[3 + l];
              meets |= w[0] && w[1 + l] && n && b < uint64_t(e.base) + e.size && e.base < b + n;
            }
          met += meets;
          if (good) wrong += clear && meets;
          if (good && steady && w[0] && !meets) { ++far_all; clear_far += clear; }
        }
      }
      if (++rec.replays > (i % 7 == 0 ? 700u : 0u)) { held.erase(held.begin() + long(i)); --i; }
      if (held.size() > 60) held.erase(held.begin());
    }
    numbers += steady && frame % 750 > 10 && z.number != number;
  }
  std::printf("%llu textures known by their place; ", static_cast<unsigned long long>(known));
  std::printf("%ld draws told, %ld that ask (of this frame's recordings while steady: %ld, %ld), %ld textures met an export, %ld of %ld far ones told clear, number moved %ld times while steady, %ld wrong\n",
              told, asked, now_told, now_asked, met, clear_far, far_all, numbers, wrong);
#if defined(WRONG_ONLY)
  return wrong != 0;
#endif
  return wrong || known < 20000 || now_told < 9 * now_asked || !now_told || !met || clear_far * 10 < far_all * 7 || numbers > 6;
}
'''


def compiled(cxx, rule, program, whole=False, sweep=600):
    assert rule.count('kSweepFrames = 600') == 1
    rule = rule.replace('kSweepFrames = 600', 'kSweepFrames = %d' % sweep)
    with tempfile.TemporaryDirectory() as d:
        open(os.path.join(d, 'export_zone_rule.h'), 'w').write(rule)
        open(os.path.join(d, 'recorded_objects_rule.h'), 'w').write(read('/guest/recorded_objects_rule.h'))
        src, exe = os.path.join(d, 't.cpp'), os.path.join(d, 't.exe')
        open(src, 'w').write(CODE.replace('@PROGRAM@', program))
        subprocess.run([cxx, '-std=c++20', '-O2', '-Wall', '-Wno-unused-function'] + (['-Werror'] if whole else ['-w']) + (['-DWRONG_ONLY'] if sweep < 9 else []) + [ '-I', d, src, '-o', exe], check=True)
        done = subprocess.run([exe], capture_output=True, text=True)
        return done.returncode, done.stdout.strip()


def main():
    rule = read('/render/export_zone_rule.h')
    guest = read('/guest/command_buffers.cpp')
    draw = read('/render/draw.cpp')
    program = '\n'.join([cut(guest, 'constexpr std::array<u32, kFetchChunks> kSlotsOfChunk', '\n}();\n'), cut(guest, 'inline u32 SlotsOfFetchChunks(uint64_t chunks) {'), cut(guest, '\nu32 RecordExtents('),
                         cut(guest, 'inline void ApplyExtents(DrawSlotExtents &table,')])
    cxx = next((c for c in ('clang++', 'g++', 'C:/devkitPro/msys2/clang64/bin/clang++.exe') if shutil.which(c)), None)
    if not cxx:
        print('SKIPPED: no C++ compiler on the PATH')
    else:
        code, said = compiled(cxx, rule, program, True)
        print('     ' + said)
        check('what a draw is told holds, and in a steady game nearly all of it is told', code == 0)
        code, said = compiled(cxx, rule, program, True, 2)
        print('     ' + said)
        check('so with the set swept every other frame, exports pending behind it', code == 0)
        for name, where, a, b in (
                ('a new place without a new number', 'rule', '  if (!moved)', '  if (moved)'),
                ('the pending exports leave the set', 'rule', 'z.lately[w] = pending[w];', 'z.lately[w] = 0;'),
                ('the last piece of a range forgotten', 'rule', '(at + size - 1) >> kGranuleShift;\n  return', '(at + size - 1 - 65536) >> kGranuleShift;\n  return'),
                ('only the first level looked at', 'program', '&&\n        !(e.pages[1] && export_zone::Near(g_export_zone, e.pages[1] << 12, e.sizes[1]))', ''),
                ('a recording keeps the number of its last op', 'program', 'buffer.export_zone = 0;', 'buffer.export_zone = told;'),
                ('a changed slot stays clear', 'program', '(table.clear & ~changed) | clear', 'table.clear | clear'),
                ('a texture far once is far for good', 'program', 'away->load(std::memory_order_relaxed) == told', 'away->load(std::memory_order_relaxed)'),
                ("another texture's place is believed", 'program', 'named.obj && SameWords<6>(named.words + 6, words)', 'named.obj'),
                ('a texture beside an export is kept as far', 'program', """      slots |= 1u << r;
      ++count;
""", """      slots |= 1u << r;
      ++count;
      if (away) away->store(told);
"""),
                ('the set never told', 'rule', 'z.settled == kSettleFrames ? z.number : 0u', 'z.settled > kSettleFrames ? z.number : 0u')):
            text = rule if where == 'rule' else program
            assert text.count(a) == 1, (text.count(a), name)
            text = text.replace(a, b)
            code, _ = compiled(cxx, text if where == 'rule' else rule, program if where == 'rule' else text, False, 2 if 'leave' in name else 600)
            check('planted, found: ' + name, code != 0)
    # The text.
    mark = cut(draw, 'void MarkExportGranules(u32 base, u32 size) {')
    check('an export joins the set before anything else of its marking', mark.index('export_zone::Add(g_export_zone, base, size);') < mark.index('++g_export_generation'))
    check('the bitmap of pending exports is written there and where it is emptied, nowhere else',
          len(re.findall(r'g_export_granules\[[^\]]*\] *\|?= ', draw)) == 1 and 'g_export_granules[g / 64] |=' in mark and
          draw.count('memset(g_export_granules,') == 1)
    check('the set changes at the exports and once a frame alone',
          len(re.findall(r'export_zone::(?:Add|Sweep|Frame)\(', draw)) == 2 and 'ExportsToldFrame();' in cut(draw, 'void AdvanceStreamCacheFrameLocked() {'))
    check('a new recording has no number', 'export_zone = 0;' in cut(guest, '  void ClearSortPlan() {', '\n  }\n'))
    check('a replay takes its recording\'s number with no slot known',
          re.search(r'extents\.mask = 0;\n  extents\.clear = 0;\n  extents\.zone = buffer\.export_zone;', guest) is not None)
    check('no slot is forgotten as recorded and kept as clear', not re.search(r'extents\.mask (?:&=|= 0;)(?!\n  extents\.clear = 0;)', guest))
    fdl = draw[draw.index('const bool told = g_exports_told.on, told_buffers = '):]
    fdl = fdl[:fdl.index('ExportsToldVerify(')]
    check('buffers are told only by the geometry of this draw, whole, and of a shader that reads no other',
          'told_buffers = told && whole && !made && !summary.bound_fetches;' in fdl)
    check('the number is compared at each draw', 'e && e->zone == g_export_zone.number ? mask & ~e->clear : mask' in draw)
    print('ALL OK' if not bad else '%d BAD' % bad)
    return bad != 0


sys.exit(main())
