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
#include <vector>

using namespace renut::gpu::recorded_view;
static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++g_failed; } } while (0)

static void Readables() {  // the bones' memory (banjo_gpu3_bone_cull): what is taken for readable was asked for in this generation, whole
  std::mt19937 random(7);
  Readable kept;
  uint64_t generation = 1;
  std::vector<bool> page(64, true);  // of 4 KB, 256 KB in all
  int asked = 0, taken = 0;
  for (int i = 0; i < 200000; ++i) {
    if (random() % 50 == 0) {  // a page loses its access, or gets it back (only the first raises the generation)
      const uint32_t p = random() % 64;
      generation += page[p];
      page[p] = !page[p];
    }
    const uint64_t from = random() % (60 * 4096), bytes = 1 + random() % 9000;
    const auto all = [&](uint64_t p, uint64_t n) {
      for (uint64_t k = p / 4096; k <= (p + n - 1) / 4096; ++k)
        if (k >= 64 || !page[k])
          return false;
      return true;
    };
    const bool has = kept.Has(from, bytes, generation, [&](uint64_t p, uint64_t n) {
      ++asked;
      return all(p, n);
    });
    taken += has;
    CHECK(has == all(from, bytes));
  }
  CHECK(taken > 10000 && asked > 10000);
}
static void Words() {
  std::mt19937 rng(1);
  for (int i = 0; i < 100000; ++i) {
    const uint32_t box = rng() & ((1u << kBoxBits) - 1), version = rng();
    const uint32_t view = Outside(box, version);
    CHECK(view > kDrawn && view != kAsk);
    CHECK(BoxOf(view) == box);
    CHECK(SameVersion(view, version));
    CHECK(!SameVersion(view, version + 1 + rng() % kVersionMask));
    CHECK(IsOutside(view) && !IsTwin(view));
    const uint32_t twin = Twin(box, version);  // banjo_gpu3_depth_twins
    CHECK(twin != view && twin > kDrawn && IsTwin(twin) && !IsOutside(twin) && BoxOf(twin) == box && SameVersion(twin, version));
    CHECK(!SameVersion(twin, version + 1 + rng() % kVersionMask));
  }
  CHECK(Outside(0, 0) > kDrawn && Twin(0, 0) > kDrawn);
  for (const uint32_t view : {kAsk, kDrawn})
    CHECK(!IsOutside(view) && !IsTwin(view));
}

static void Passes() {
  // Three in ten outside: every draw is looked at. One in forty: one in sixteen is. The same with large ones: every draw.
  const auto looks = [](uint32_t one_in, uint32_t count, int draws, bool every = false) {
    Pass pass;
    int looked = 0;
    for (int i = 0; i < draws; ++i)
      if (!pass.Rests(77)) {
        ++looked;
        pass.Looked(looked % one_in == 0, count, every);
      }
    return looked;
  };
  // banjo_gpu3_view_every: one in 200 is enough to be looked for; none at all: every second one is. And in heaps, as a town's streets have them:
  // passes of 1,600 draws, 400 of them outside in one piece at the end. All but a rest's are found; the rule before finds few.
  CHECK(looks(200, 100, 40960, true) == 40960);
  CHECK(looks(1 << 30, 100, 40960, true) == 40960 / 2);
  for (const bool every : {false, true}) {
    Pass pass;
    int found = 0, looked = 0, all = 0;
    for (int frame = 0; frame < 200; ++frame)
      for (int i = 0; i < 1600; ++i) {
        const bool outside = i >= 1200;
        all += outside;
        if (pass.Rests(5))
          continue;
        ++looked;
        found += outside;
        pass.Looked(outside, 60, every);
      }
    CHECK(every ? found * 100 > all * 80 && looked < 200 * 1600 * 9 / 10 : found * 100 < all * 40);
  }
  CHECK(looks(3, 100, 40960) == 40960);
  CHECK(looks(15, 100, 40960) == 40960);
  CHECK(looks(40, 100, 40960) == 40960 / 16);
  CHECK(looks(40, 6000, 40960) == 40960);
  // Another pass on the same place begins anew.
  Pass pass;
  for (uint32_t i = 0; i < Pass::kLooks; ++i) {
    CHECK(!pass.Rests(1));
    pass.Looked(false, 3, false);
  }
  CHECK(pass.Rests(1) && !pass.Rests(2) && !pass.Rests(1));
}

// banjo_gpu3_bone_cull, banjo_gpu3_copy_cull: one half of an A/B run looks at a pass's draws by rows, the other does not. The plain draws that are found
// must not be fewer for it. As the console had it, 2 of 5 are by rows, one in seven of those outside, in heaps as the plain ones are.
static void PassesWithRows() {
  enum How { kOld, kAsLooks, kNow };  // the rule before; 'every' with those by rows among the 256; as it is
  const auto run = [](How how, bool by_rows, uint32_t seed, long &plain, long &rows) {
    std::mt19937 rng(seed);
    Pass pass;
    plain = rows = 0;
    for (int frame = 0; frame < 300; ++frame) {
      int left[2] = {}, heap[2] = {};  // of each kind: draws to the next heap, and in it
      for (int i = 0; i < 1600; ++i) {
        const bool is_rows = rng() % 5 < 2;
        if (!left[is_rows] && !heap[is_rows])
          left[is_rows] = rng() % (is_rows ? 1200 : 900), heap[is_rows] = 20 + rng() % 120;
        const bool outside = !left[is_rows];
        --(outside ? heap : left)[is_rows];
        if (pass.Rests(9) || (is_rows && !by_rows))
          continue;
        (is_rows ? rows : plain) += outside;
        if (is_rows && how != kAsLooks)
          pass.LookedByRows(outside, 60, how == kNow);
        else
          pass.Looked(outside, 60, how != kOld);
      }
    }
  };
  long sum[3][2] = {}, by_rows[3] = {};
  for (uint32_t seed = 1; seed <= 20; ++seed)
    for (const How how : {kOld, kAsLooks, kNow}) {
      long on, off, rows, none;
      run(how, true, seed, on, rows);
      run(how, false, seed, off, none);
      CHECK(none == 0);
      sum[how][1] += on, sum[how][0] += off, by_rows[how] += rows;
    }
  for (const How how : {kOld, kAsLooks, kNow})
    std::printf("draws by rows, %s: plain draws found %ld without them, %ld with them; and %ld of theirs\n",
                how == kOld ? "the rule before" : how == kAsLooks ? "every, counted as looks" : "every", sum[how][0], sum[how][1], by_rows[how]);
  CHECK(sum[kNow][1] >= sum[kNow][0] && sum[kNow][0] > sum[kOld][0] && by_rows[kNow] >= by_rows[kAsLooks]);
}

// The table as the console had it: some 4,600 names drawn a frame, in 8,192 places. A name is found where it was put, or nowhere; none loses its
// place that was used in the last frames; with four places nearly all have one.
static void PlacesOfNames() {
  struct Of {
    uint64_t name = 0;
    uint32_t used = 0;
  };
  int without[2] = {};
  for (const uint32_t count : {2u, 4u}) {
    std::mt19937_64 rng(11);
    std::vector<uint64_t> names(6000);
    for (uint64_t &n : names)
      n = rng() | 1;
    std::vector<Of> table(1u << kBoxBits);
    for (uint32_t frame = 100; frame < 160; ++frame) {
      const size_t first = (frame - 100) / 20 * 400;  // (the view moves on: other names)
      for (size_t i = first; i < first + 4600; ++i) {
        const Places places(names[i] * 0x9E3779B97F4A7C15ull);
        const uint32_t at = places.Find(count, [&](uint32_t p) { return table[p].name == names[i]; });
        int there = 0;
        for (const Of &o : table)
          there += frame % 20 == 19 && o.name == names[i];
        CHECK(there <= 1 && (there == 0 || at != Places::kNone));
        if (at != Places::kNone) {
          table[at].used = frame;
          continue;
        }
        const uint32_t to = places.ForNew(count, [&](uint32_t p) { return table[p].name ? frame - table[p].used : ~0u; });
        if (to == Places::kNone) {
          without[count / 4] += frame % 20 == 18;
          continue;
        }
        CHECK(to < table.size() && (!table[to].name || frame - table[to].used > 4));
        table[to] = {names[i], frame};
      }
    }
  }
  std::printf("4,600 names in %u places: %d without one, of four %d\n", 1u << kBoxBits, without[0] / 3, without[1] / 3);
  CHECK(without[0] / 3 > 200 && without[1] * 3 < without[0]);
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
  Readables();
  Words();
  Passes();
  PassesWithRows();
  PlacesOfNames();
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
