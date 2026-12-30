#!/usr/bin/env python3
"""banjo_renut_record_one_pass (A/B 4253) and banjo_renut_record_slot_words (A/B 4254): a recorded op's look at its device in one pass.

The program's own rule (guest/record_pass_rule.h), its NEON form too (through simde), against the plain way on random devices, op after op:
- the changed chunks, the shadow after the op, the fields of the mixed chunks' changed words;
- the words other than at Begin: the same as a scan of the whole device at every op, though the Begin image is not looked at;
- the texture slots: those of whose words one changed, no other and none left out, for every word of the device;
- a replay that applies records of these slots only holds after every op the slots a replay of whole chunks' records holds;
- the changed words' places (banjo_renut_record_words, 2026-12-30): written and applied as blocks they make the shadow of the op before this
  op's, byte for byte, and an op with more places than they hold says so.
And in the sources: the pass only behind the setters' marks and never at a buffer's first op, an op that changed fetch chunks but no slot leaves
an empty record (no record makes the replay forget the chunks' slots).

    python tools/tests/record_pass_test.py        (needs a host C++ compiler; skipped without)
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
#include <vector>
#include "renut_engine/gpu/guest/replay_lean_rule.h"
#include "renut_engine/gpu/guest/record_pass_rule.h"
using namespace renut::gpu;
using u8 = uint8_t; using u32 = uint32_t; using u64 = uint64_t;
int bad = 0;
#define CHECK(x) do { if (!(x)) { if (++bad < 20) std::printf("WRONG line %d: %s\n", __LINE__, #x); } } while (0)

template <u32 LastBytes>
void Run(u32 seed) {
  // This game's places: twelve fetch chunks at 0x480, the tail at 0x2780 with the texture addresses at 0x3108.
  constexpr u32 kFetch = 12, kFetchBegin = 0x480, kTail = 0x2780, kChunks = 53, kSlots = 26, kAddress = (0x3108 - kTail) / 4;
  using P = replay_lean::Places<kFetch, kFetchBegin, kTail, kChunks, LastBytes>;
  constexpr u32 kSize = kTail + (kChunks - kFetch - 1) * 64 + LastBytes;
  std::mt19937 rng(seed);
  const auto size = [](u32 c) { return c == kChunks - 1 ? LastBytes : 64u; };
  std::vector<u8> device(kSize), shadow, begin, shadow2;
  for (u8 &b : device) b = u8(rng());
  shadow = begin = device;
  static u32 fields[64][16];
  u64 mixed = 0;
  for (u32 c = 0; c < kChunks; ++c) {
    const u32 one = 1u << rng() % 18;
    if (rng() % 4 == 0) mixed |= u64(1) << c;
    for (u32 w = 0; w < 16; ++w) fields[c][w] = (mixed >> c) & 1 ? 1u << rng() % 18 : one;
  }
  std::vector<u32> set((kSize / 4 + 31) / 32), want_set(set.size());
  // the slots of a device word, by its byte offset
  const auto slot_of = [&](u32 at) -> int {
    if (at >= kFetchBegin && at < kFetchBegin + kSlots * 24) return int(at - kFetchBegin) / 24;
    if (at >= 0x3108 && at < 0x3108 + kSlots * 4) return int(at - 0x3108) / 4;
    return -1;
  };
  // two replays' tables: what a slot is recorded as (all of its words, as one number)
  const auto value = [&](u32 r) {
    u64 h = 1;
    u32 v;
    for (u32 i = 0; i < 6; ++i) { std::memcpy(&v, &device[kFetchBegin + r * 24 + i * 4], 4); h = h * 0x9E3779B97F4A7C15ull + v; }
    std::memcpy(&v, &device[0x3108 + r * 4], 4);
    return h * 31 + v;
  };
  u64 by_words[kSlots], by_chunks[kSlots];
  for (u32 r = 0; r < kSlots; ++r) by_words[r] = by_chunks[r] = value(r);  // (a buffer's first op gives every slot)
  u32 left_out = 0, by_places = 0, too_many = 0;
  for (u32 op = 0; op < 3000; ++op) {
    u64 marked = rng() & rng() & ((u64(1) << kChunks) - 1), touched = 0;
    if (op % 3 == 0) marked |= u64(rng()) << 32 & ((u64(1) << kChunks) - 1);
    const std::vector<u8> was = device;
    for (u32 n = op % 50 == 7 ? 40 : rng() % 8; n; --n) {  // the game's writes: single words, some back to Begin's, some the same again
      const u32 c = rng() % kChunks, w = rng() % (size(c) / 4), at = P::At(c) + w * 4;
      const u32 how = rng() % 4;
      if (how == 0) std::memcpy(&device[at], &begin[at], 4);
      else if (how == 1) device[at + rng() % 4] ^= u8(1 + rng() % 255);
      else if (how == 2) for (u32 k = 0; k < size(c); ++k) device[P::At(c) + k] = u8(rng());
      marked |= u64(1) << c;
    }
    u64 want_changed = 0;
    u32 want_fields = 0, want_slots = 0, chunk_slots = 0;
    for (u32 c = 0; c < kChunks; ++c) {
      for (u32 w = 0; w < size(c) / 4; ++w) {
        const u32 at = P::At(c) + w * 4;
        if (std::memcmp(&device[at], &was[at], 4)) {
          want_changed |= u64(1) << c;
          if ((mixed >> c) & 1) want_fields |= fields[c][w];
          if (slot_of(at) >= 0) want_slots |= 1u << slot_of(at);
        }
        if (std::memcmp(&device[at], &begin[at], 4)) want_set[at / 128] |= 1u << (at / 4 & 31);
      }
      if ((want_changed >> c) & 1)
        for (u32 w = 0; w < size(c) / 4; ++w)
          if (slot_of(P::At(c) + w * 4) >= 0) chunk_slots |= 1u << slot_of(P::At(c) + w * 4);
    }
    std::vector<u8> image = shadow;
    record_pass::WordPlaces places;
    const auto got = record_pass::TakeMarked<P, kAddress, kSlots>(device.data(), shadow.data(), set.data(), marked, mixed, fields, places);
    u32 want_places = 0;
    for (u32 c = 0; c < kChunks; ++c)
      for (u32 q = 0; q < size(c) / 8; ++q)
        want_places += std::memcmp(&device[P::At(c) + q * 8], &was[P::At(c) + q * 8], 8) != 0;
    CHECK(places.all() == (want_places <= record_pass::WordPlaces::kMost));
    if (places.all()) {
      CHECK(places.count == want_places);
      const u32 blocks = replay_lean::BlocksOf(places.count);
      std::vector<u8> record(blocks * replay_lean::kBlockBytes + 8, 0xC5);
      replay_lean::WriteBlocks(record.data(), device.data(), places.at, places.count);
      CHECK(record[blocks * replay_lean::kBlockBytes] == 0xC5);
      replay_lean::ApplyBlocks(image.data(), record.data(), blocks);
      for (u32 c = 0; c < kChunks; ++c) CHECK(!std::memcmp(&image[P::At(c)], &shadow[P::At(c)], size(c)));
      ++by_places;
    } else {
      ++too_many;
    }
    CHECK(got.changed == want_changed);
    CHECK(got.fields == want_fields);
    CHECK(got.slots == want_slots);
    for (u32 c = 0; c < kChunks; ++c)
      CHECK(!std::memcmp(&shadow[P::At(c)], &device[P::At(c)], size(c)));
    CHECK(set == want_set);
    for (u32 r = 0; r < kSlots; ++r) {
      if ((got.slots >> r) & 1) by_words[r] = value(r);
      if ((chunk_slots >> r) & 1) by_chunks[r] = value(r);
      CHECK(by_words[r] == by_chunks[r]);
    }
    left_out += u32(std::popcount(chunk_slots & ~got.slots));
  }
  CHECK(by_places > 1000 && too_many > 20);  // (both kinds of op were there)
  CHECK(left_out > 3000);  // (the test had something to leave out)
}

int main() {
  // every word of the fetch chunks and of the address chunks, one at a time and all pairs within a chunk
  for (u32 c = 0; c < 12; ++c)
    for (u32 a = 0; a < 16; ++a)
      for (u32 b = 0; b < 16; ++b) {
        const u32 words = 1u << a | 1u << b;
        CHECK(record_pass::SlotsOfFetchWords(c, words) == (1u << (c * 16 + a) / 6 | 1u << (c * 16 + b) / 6));
      }
  for (u32 first = 600; first < 640; ++first)
    for (u32 t = first / 16; t <= (first + 25) / 16; ++t)
      for (u32 w = 0; w < 16; ++w) {
        const int r = int(t * 16 + w) - int(first);
        CHECK((record_pass::SlotsOfAddressWords(t, 1u << w, first) & 0x3FFFFFF) == (r >= 0 && r < 26 ? 1u << r : 0u));
      }
  Run<24>(1); Run<32>(2); Run<40>(3); Run<48>(4); Run<64>(5); Run<48>(6);
  std::printf(bad ? "%d wrong\n" : "record_pass_rule.h (%d wrong)\n", bad);
  return bad != 0;
}
'''


def main():
    src = open(GPU + 'guest/command_buffers.cpp', encoding='utf-8').read().replace('\r\n', '\n')
    new_op = src[src.index('\nOp *NewOp('):]
    new_op = new_op[:new_op.index('\n}\n')]
    said = []

    def check(what, ok):
        said.append(ok)
        print(('ok    ' if ok else 'WRONG ') + what)

    check('the pass runs only for an op compared from the marks, never for a buffer\'s first',
          'const bool one_pass = from_marks && !first && config.one_pass && ' in new_op and
          re.search(r'if \(one_pass\)[^{]*\{[^}]*RecordPassTake\(', new_op) is not None and new_op.count('RecordPassTake(') == 1)
    check('it is off where the words set since Begin are noted by a whole scan',
          re.search(r'REXCVAR_GET\(banjo_renut_record_one_pass\) && REXCVAR_GET\(banjo_renut_set_words_changed\) &&\s*'
                    r'!REXCVAR_GET\(banjo_renut_set_words_verify\) && RecordPassSelfTest\(\)', new_op) is not None)
    check("a buffer's first op records everything, whichever way",
          re.search(r'if \(first \|\| !config\.slot_words \|\| ab_off == 4254\)\s*word_slots = ~0u;', new_op) is not None
          and 'op.plain_dirty = first ? kAllChunks : changed;' in new_op)
    check('without the pass every slot of a changed chunk is looked up', 'u32 word_slots = ~0u;' in new_op and
          len(re.findall(r'word_slots = ', new_op)) == 3)
    check('a chunk found changed without a mark counts with all its slots, and its words are noted',
          'word_slots |= TextureSlotsOfChunks(unmarked);' in new_op and 'unnoted |= unmarked;' in new_op)
    check("words set since Begin: a first op's all, the three passes' changed chunks, none of the one pass's",
          re.search(r'if \(first\)\s*unnoted = kAllChunks;\s*if \(unnoted\)\s*NoteSetWordsOf\(buffer, set, bytes, unnoted\);', new_op) is not None
          and 'unnoted = 0;' in new_op and 'unnoted = changed = RecordChunksOneByOne(' in new_op)
    check('both lookups get the slots by words', 'PlanResources(plan, bytes, chunk_slots, word_slots, kind, touch_slot);' in new_op and
          'RecordExtents(buffer, bytes, op.plain_dirty, word_slots, touch_slot);' in new_op)
    # banjo_renut_record_words (2026-12-30)
    check('changed words only from the one pass, and not where a chunk was found changed without a mark',
          'bool as_words = one_pass && config.words && ' in new_op and
          re.search(r'word_slots \|= TextureSlotsOfChunks\(unmarked\);\s*as_words = false;', new_op) is not None and
          'as_words = as_words && places.all();' in new_op)
    keys = src[src.index('\nbool RecordWordsKeys('):]
    keys = keys[:keys.index('\n}\n')]
    check('and only where nothing else reads the ops\' chunks', all(k in keys for k in (
        'LeanReplayKeys()', '!ShadowSortOn()', '!REXCVAR_GET(banjo_renut_replay_inherits)', '!REXCVAR_GET(banjo_renut_diag_fast_census)')))
    readers = re.findall(r'arena(?:\.data\(\))? \+ (?:op|ops\[j\]|next)(?:\.|->)state\b', src)
    check('no new place reads an op\'s state (%d known)' % len(readers), len(readers) == 8)
    ext = src[src.index('\nu32 RecordExtents('):]
    ext = ext[:ext.index('\n}\n')]
    check('fetch chunks changed, but no slot: an empty record of extents, not none',
          re.search(r'if \(!\(plain_dirty & \(\(uint64_t\(1\) << kFetchChunks\) - 1\)\)\)\s*\n?\s*return kNoExtents;', ext) is not None
          and ext.count('return kNoExtents') == 1)
    fin = src[src.index('\nu32 FinishResources('):]
    fin = fin[:fin.index('\n}\n')]
    check("chunks with slots changed, but no slot: a record of resources, not none", 'if (!p.chunk_slots && !head.flags && !head.vb_mask)' in fin)

    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++')
    if not cxx:
        print('no host compiler: the rule itself was not run')
        return 1 if not all(said) else 0
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.cpp', 'w').write(MAIN)
        os.mkdir(d + '/neon')
        open(d + '/neon/arm_neon.h', 'w').write('#define SIMDE_ENABLE_NATIVE_ALIASES\n#include <simde/arm/neon.h>\n')
        for name, more in (('plain', []), ('NEON through simde', ['-DRECORD_PASS_NEON_TEST', '-I', d + '/neon', '-I', ROOT + '/sdk/thirdparty/simde'])):
            exe = d + '/t%d.exe' % len(more)
            r = subprocess.run([cxx, '-std=c++20', '-O1', '-w', '-I', ROOT + '/app/src', *more, d + '/t.cpp', '-o', exe], capture_output=True, text=True)
            if r.returncode:
                print(r.stderr[:3000])
                return 1
            r = subprocess.run([exe], capture_output=True, text=True)
            print(name + ': ' + r.stdout.strip())
            said.append(r.returncode == 0)
    print('OK' if all(said) else 'FAILED')
    return 0 if all(said) else 1


if __name__ == '__main__':
    sys.exit(main())
