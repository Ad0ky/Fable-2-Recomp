// Port 1094: a tiled texture's content check with the store cards on (renut_engine/gpu/render/texture_whole_rule.h).
//   clang++ -std=c++20 -O2 -I app/src tools/tests/texture_whole_rule_test.cpp -o t && ./t
// A model of render/textures.cpp's check: guest bytes, a sampled hash that reads a few of them, the uploaded copy. After
// every check the copy must equal the guest bytes, whatever was written before it.
#include "renut_engine/gpu/render/texture_whole_rule.h"

#include <cstdio>
#include <random>
#include <vector>

using namespace renut::gpu;

struct Texture {
  std::vector<uint8_t> guest = std::vector<uint8_t>(256), copy = std::vector<uint8_t>(256, 0xEE);
  uint64_t content_hash = 0, whole_hash = 0, last_hash = 0;
  bool uploaded = false, whole_known = false, dirty = true;
  int uploads = 0, wholes = 0;

  static uint64_t Hash(const uint8_t *p, size_t n, size_t step) {
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; i += step)
      h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
  }
  void Check(bool rule) {
    uint64_t hash = last_hash;
    if (dirty) {
      dirty = false;
      hash = Hash(guest.data(), guest.size(), 32);
      if (rule)
        hash = WholeCheckedHash(hash, uploaded, content_hash, whole_hash, whole_known, [&] {
          ++wholes;
          return Hash(guest.data(), guest.size(), 1);
        }, [] { return false; });
      last_hash = hash;
    }
    if (!uploaded || hash != content_hash) {
      content_hash = hash;
      copy = guest;
      uploaded = true;
      ++uploads;
    }
  }
};

// The same with the cards' intervals (renut_texture_whole_at_load): a write is found by the check behind it and counts as written for
// that whole interval, since its card may be seen before its bytes. 'late': bytes whose card was seen and that land after the check,
// 'between': bytes that land between the hash and the upload's own read.
struct CardTexture {
  static constexpr uint32_t kNever = UINT32_MAX;
  std::vector<uint8_t> guest = std::vector<uint8_t>(256), copy = std::vector<uint8_t>(256, 0xEE);
  uint64_t content_hash = 0, whole_hash = 0, last_hash = 0;
  bool uploaded = false, whole_known = false, marked = true;
  uint32_t found = 0, proven = kNever;
  int uploads = 0, wholes = 0;

  enum class Fault { kNone, kHashBehindUpload, kHashSaysNothing };
  template <typename Between>
  void Check(uint32_t now, bool at_load, Fault fault, Between &&between) {
    if (marked)
      found = now, marked = false;
    uint64_t hash = last_hash;
    if (proven == kNever || found >= proven) {
      const auto whole = [&] {
        ++wholes;
        if (fault == Fault::kHashBehindUpload)
          between();
        return fault == Fault::kHashSaysNothing ? 0 : Texture::Hash(guest.data(), guest.size(), 1);
      };
      const std::vector<uint8_t> before = guest;
      hash = WholeCheckedHash(Texture::Hash(guest.data(), guest.size(), 32), uploaded, content_hash, whole_hash, whole_known, whole,
                              [&] { return at_load && found == now; });
      if (fault == Fault::kHashBehindUpload && (!uploaded || hash != content_hash)) {
        content_hash = last_hash = hash, copy = before, uploaded = true, proven = now, ++uploads;
        return;
      }
    }
    last_hash = hash;
    proven = now;
    if (!uploaded || hash != content_hash) {
      content_hash = hash;
      between();
      copy = guest;
      uploaded = true;
      ++uploads;
    }
  }
};

// Random writes, seen by the texture with and without the new way. Returns how often a copy was wrong when it had to be right.
int CardRounds(CardTexture::Fault fault, int (&uploads)[2]) {
  using Fault = CardTexture::Fault;
  int wrong = 0;
  std::mt19937 rng(4810);
  for (int round = 0; round < 4000; ++round) {
    CardTexture t[2];
    uint32_t now = 1;
    int quiet = 0;
    for (int frame = 0; frame < 80; ++frame) {
      const uint32_t what = rng() % 16, seed = rng();
      const auto write = [&](CardTexture &x, bool mark) {
        std::mt19937 r(seed);
        if (what < 3)  // another texture in its place, its samples sometimes the same
          for (size_t i = 0; i < 256; ++i)
            x.guest[i] = i % 32 ? uint8_t(r() % 5) : uint8_t(what);
        else if (what < 6)
          x.guest[r() % 256] = uint8_t(r() % 3);
        if (what < 7)  // (6: a store beside it, or of the same bytes)
          x.marked |= mark;
      };
      const uint32_t when = seed >> 8 & 3;  // before the check, between hash and upload, after it (its card seen before)
      quiet = what < 7 ? 0 : quiet + 1;
      now += rng() % 3 != 0;
      for (int k = 0; k < 2; ++k) {
        CardTexture &x = t[k];
        if (when < 2)
          write(x, true);
        else
          x.marked |= what < 7;
        bool done = when < 2;
        x.Check(now, k == 1, k == 1 ? fault : Fault::kNone, [&] {
          if (!done && when == 2)
            write(x, false), done = true;
        });
        if (!done)
          write(x, false);
      }
      // every byte is there, and a check in a later interval than the last write's was made: both copies are the guest's bytes
      if (what < 7)
        now += 1;
      if (quiet >= 1)
        for (int k = 0; k < 2; ++k)
          wrong += t[k].copy != t[k].guest;
    }
    for (int k = 0; k < 2; ++k)
      uploads[k] += t[k].uploads;
  }
  return wrong;
}

int main() {
  int bad = 0;
  const auto expect = [&](bool ok, const char *what) {
    if (!ok && ++bad < 20)
      std::printf("FAIL: %s\n", what);
  };
  {  // two textures with the same samples at one address (the track maps)
    Texture before, now;
    for (Texture *t : {&before, &now}) {
      t->Check(t == &now);
      t->guest[33] = 7;
      t->dirty = true;
      t->Check(t == &now);
    }
    expect(before.copy != before.guest, "the samples alone keep the old one");
    expect(now.copy == now.guest && now.uploads == 2, "the whole check does not");
    // written again with the same bytes: no upload
    now.dirty = true;
    now.Check(true);
    expect(now.uploads == 2, "the same bytes again: nothing uploaded");
  }
  {  // loaded once, never written: no whole hash
    Texture t;
    for (int i = 0; i < 100; ++i)
      t.Check(true);
    expect(t.uploads == 1 && t.wholes == 0, "a texture never written again costs nothing more");
  }
  std::mt19937 rng(1094);
  for (int round = 0; round < 2000; ++round) {
    Texture t;
    int changes = 0;
    for (int frame = 0; frame < 60; ++frame) {
      const uint32_t what = rng() % 6;
      if (what < 3) {  // a write: at a sample, between them, or of the same bytes
        const std::vector<uint8_t> was = t.guest;
        const size_t at = what == 0 ? (rng() % 8) * 32 : rng() % 256;
        if (what != 2)
          t.guest[at] = uint8_t(rng() % 3);
        t.dirty = true;
        changes += was != t.guest;
      }
      t.Check(true);
      expect(t.copy == t.guest, "after a check the copy is the guest's bytes");
    }
    // one upload more for each time a sampled change left the whole hash unknown, and the first
    expect(t.uploads <= 2 * changes + 2, "at most one upload more than each change needs");
  }
  // renut_texture_whole_at_load
  for (const bool at_load : {false, true}) {  // loaded, then never written
    CardTexture t;
    for (uint32_t now = 1; now < 50; ++now)
      t.Check(now, at_load, CardTexture::Fault::kNone, [] {});
    expect(t.uploads == (at_load ? 1 : 2), "a loaded texture goes up twice without it, once with it");
    expect(t.wholes == (at_load ? 2 : 1), "for one whole hash more");
  }
  {  // made of bytes found written in an earlier interval: no second look, no hash
    CardTexture t;
    t.marked = false;
    for (uint32_t now = 5; now < 50; ++now)
      t.Check(now, true, CardTexture::Fault::kNone, [] {});
    expect(t.uploads == 1 && t.wholes == 0, "no hash where the next check would not look again");
  }
  int uploads[2] = {}, ignored[2] = {};
  expect(CardRounds(CardTexture::Fault::kNone, uploads) == 0, "the copies are the guest's bytes once a later interval looked");
  expect(uploads[1] < uploads[0], "fewer uploads");
  const int behind = CardRounds(CardTexture::Fault::kHashBehindUpload, ignored);
  const int deaf = CardRounds(CardTexture::Fault::kHashSaysNothing, ignored);
  expect(behind > 0, "a hash of newer bytes than the upload's is noticed here");
  expect(deaf > 0, "so is a whole hash that always says the same");
  std::printf("uploads %d before, %d with the whole hash at a load; the faults: wrong %d and %d times\n", uploads[0], uploads[1],
              behind, deaf);
  std::printf("texture_whole_rule_test: %s\n", bad ? "FAILED" : "OK");
  return bad ? 1 : 0;
}
