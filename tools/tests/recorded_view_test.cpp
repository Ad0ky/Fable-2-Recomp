// banjo-nx (2026-12-30, banjo_renut_view_cull_recorded, A/B 4110): render/recorded_view_rule.h as it is.
//   clang++ -std=c++20 -O2 -I app/src tools/tests/recorded_view_test.cpp -static -o t && t
// The word in the op; the pass that is hardly looked at; the shaders that cannot be read; and two threads on one set of boxes: one changes them all
// the time, the other reads them as a recording thread does. Whatever the changing thread takes for good (the word's version is the box's still)
// must have been read whole, and from the contents the box has now. With the version raised before the change instead of behind it, or read
// behind the box, the same test has to find boxes read half written.
#include "renut_engine/gpu/render/recorded_view_rule.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <set>
#include <thread>

using namespace renut::gpu::recorded_view;
static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++g_failed; } } while (0)

static void Words() {
  std::mt19937 rng(1);
  for (int i = 0; i < 100000; ++i) {
    const uint32_t box = rng() & ((1u << kBoxBits) - 1), version = rng();
    const uint32_t view = Outside(box, version);
    CHECK(view > kDrawn && view != kAsk);
    CHECK(BoxOf(view) == box);
    CHECK(SameVersion(view, version));
    CHECK(!SameVersion(view, version + 1 + rng() % kVersionMask));
  }
  CHECK(Outside(0, 0) > kDrawn);
}

static void Passes() {
  // Three in ten outside: every draw is looked at. One in forty: one in sixteen is. The same with large ones: every draw.
  const auto looks = [](uint32_t one_in, uint32_t count, int draws) {
    Pass pass;
    int looked = 0;
    for (int i = 0; i < draws; ++i)
      if (!pass.Rests(77)) {
        ++looked;
        pass.Looked(looked % one_in == 0, count);
      }
    return looked;
  };
  CHECK(looks(3, 100, 40960) == 40960);
  CHECK(looks(15, 100, 40960) == 40960);
  CHECK(looks(40, 100, 40960) == 40960 / 16);
  CHECK(looks(40, 6000, 40960) == 40960);
  // Another pass on the same place begins anew.
  Pass pass;
  for (uint32_t i = 0; i < Pass::kLooks; ++i) {
    CHECK(!pass.Rests(1));
    pass.Looked(false, 3);
  }
  CHECK(pass.Rests(1) && !pass.Rests(2) && !pass.Rests(1));
}

static void Shaders() {
  static Unread unread;
  std::mt19937 rng(2);
  std::set<uint32_t> noted;
  while (noted.size() < 1500)
    noted.insert((rng() % 2000000) * 2 + 2);
  for (const uint32_t s : noted)
    unread.Note(s, 5);
  int has = 0;
  for (const uint32_t s : noted)
    has += unread.Has(s, 5);
  CHECK(has > 1450);  // (few find no place)
  for (int i = 0; i < 100000; ++i)
    if (const uint32_t s = (rng() % 2000000) * 2 + 2; !noted.count(s))
      CHECK(!unread.Has(s, 5));
  for (const uint32_t s : noted)
    CHECK(!unread.Has(s, 6));
  for (const uint32_t s : noted)  // (a new generation takes the old one's places)
    unread.Note(s, 6);
  has = 0;
  for (const uint32_t s : noted)
    has += unread.Has(s, 6);
  CHECK(has > 1450);
}

// The boxes: 'name' says what the numbers have to be.
struct alignas(64) Box {
  uint32_t name[12];
  uint32_t version;
  alignas(64) uint32_t numbers[16];
};
static uint32_t Number(uint32_t name, uint32_t i) { return name * 2654435761u + i; }
constexpr uint32_t kBoxes = 8;
struct Found {
  std::atomic<uint64_t> word{0};  // the view, and the name it was found for; 0: taken
};
enum Broken { kAsItIs, kRaisedBefore, kReadLast };
// Returns the views that were taken for good and wrong.
static int Threads(Broken broken, int rounds, int &good, int &refused) {
  auto boxes = std::make_unique<Box[]>(kBoxes);
  for (uint32_t b = 0; b < kBoxes; ++b) {
    for (uint32_t &n : boxes[b].name)
      n = b;
    for (uint32_t i = 0; i < 16; ++i)
      boxes[b].numbers[i] = Number(b, i);
  }
  static Found found[256];
  static std::atomic<uint32_t> wrong_reads;
  wrong_reads = 0;
  for (Found &f : found)
    f.word = 0;
  std::atomic<bool> stop{false};
  std::thread recorder([&] {
    std::mt19937 rng(3);
    uint32_t place = 0;
    while (!stop.load(std::memory_order_relaxed)) {
      const uint32_t b = rng() % kBoxes;
      const volatile Box &box = boxes[b];
      uint32_t version = __atomic_load_n(&boxes[b].version, __ATOMIC_ACQUIRE);
      const uint32_t name = box.name[0];
      bool whole = true;
      for (uint32_t i = 0; i < 12; ++i)
        whole &= box.name[i] == name;
      for (uint32_t i = 0; i < 16; ++i)
        whole &= box.numbers[i] == Number(name, i);
      if (broken == kReadLast)
        version = __atomic_load_n(&boxes[b].version, __ATOMIC_ACQUIRE);
      // (A recording thread cannot know that it was not whole: the word says so here only for the check.)
      Found &f = found[place++ & 255];
      if (f.word.load(std::memory_order_acquire) == 0)
        f.word.store(uint64_t(Outside(b, version)) << 32 | (name & 0x7FFFFFFF) << 1 | uint32_t(!whole), std::memory_order_release);
    }
  });
  int wrong = 0;
  std::mt19937 rng(4);
  good = refused = 0;
  for (int r = 0; r < rounds; ++r) {
    Box &box = boxes[rng() % kBoxes];
    const uint32_t name = rng() & 0x7FFFFFFF;
    if (broken == kRaisedBefore)
      Changed(box.version);
    volatile Box &to = box;
    for (uint32_t i = 0; i < 12; ++i)
      to.name[i] = name;
    for (uint32_t i = 0; i < 16; ++i)
      to.numbers[i] = Number(name, i);
    if (broken != kRaisedBefore)
      Changed(box.version);
    for (uint32_t k = 0; k < 4; ++k) {
      Found &f = found[rng() & 255];
      const uint64_t word = f.word.load(std::memory_order_acquire);
      if (!word)
        continue;
      const uint32_t view = uint32_t(word >> 32);
      const Box &now = boxes[BoxOf(view)];
      if (!SameVersion(view, now.version)) {
        ++refused;
      } else {
        ++good;
        wrong += (word & 1) || uint32_t(word) >> 1 != now.name[0];
      }
      f.word.store(0, std::memory_order_release);
    }
  }
  stop = true;
  recorder.join();
  return wrong;
}

int main() {
  Words();
  Passes();
  Shaders();
  int good = 0, refused = 0;
  const int wrong = Threads(kAsItIs, 3000000, good, refused);
  std::printf("two threads: %d words taken, %d refused, %d wrong\n", good, refused, wrong);
  CHECK(wrong == 0 && good > 1000 && refused > 1000);
  for (const Broken b : {kRaisedBefore, kReadLast}) {
    const int found = Threads(b, 3000000, good, refused);
    std::printf("broken on purpose (%s): %d words taken, %d wrong\n", b == kRaisedBefore ? "raised before the change" : "read behind the box", good, found);
    CHECK(found > 0);
  }
  std::printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
  return g_failed != 0;
}
