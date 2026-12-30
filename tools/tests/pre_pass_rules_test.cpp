// Port 2173: plume_deko3d_pre_pass_rules.h against a small software depth buffer.
//   clang++ -std=c++20 -O2 -I app/thirdparty/plume tools/tests/pre_pass_rules_test.cpp -static -o t && t [SCENES]
// Random lists of draws over a few samples, with random masks, comparisons, blending, equal depths, killed samples, stencil, early tests,
// stores, clears and reads in between. Each is drawn as it stands, and once more with random ones of the draws that may join in front of
// their group: depth, stencil, all channels, what was stored and what was read must be the same. Every joined draw must pass no more
// samples in its place than in front, and none at all when its group is asked again behind it with the strict test (renut_pre_pass_check
// looks for these two on the console). Then one mistake for each rule: every one must be seen.
#include "plume_deko3d_pre_pass_rules.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

using namespace plume;
using Group = Deko3DPrePassGroup;
using Choice = Deko3DPrePassChoice;

static constexpr int kSamples = 4, kMost = 12;
enum Op { kNever = 1, kLessThan, kEqual, kLessEqual, kGreaterThan, kNotEqual, kGreaterEqual, kAlways };
enum Mistake {
  kNone, kStrictJoins, kBlendCovers, kProgramMask, kDrawMask, kEarlyKill, kKilledJoins, kDepthOutJoins, kStencilInside, kStoresInside,
  kOtherWay, kNoWay, kReadInside, kClearInside, kLateConstants, kMistakes
};
static const char *const kNames[kMistakes] = {
    "none", "a strict comparison joins", "blending taken for opaque", "the program's own outputs not looked at",
    "a draw that writes fewer channels stays inside", "early tests before a kill not looked at", "a killing draw joins", "a program's own depth joins",
    "a stencil write stays inside", "a store stays inside", "the other direction stays inside", "a write without a direction stays inside",
    "a read of the target stays inside", "a clear stays inside",
    "the draw in front with other vertices"};

struct Random {
  uint64_t s;
  uint32_t operator()() { s ^= s << 13, s ^= s >> 7, s ^= s << 17; return uint32_t(s >> 21); }
  bool one(uint32_t in) { return (*this)() % in == 0; }
};

struct Item {
  enum Kind : uint8_t { kDraw, kRead, kClearDepth, kClearColour } kind;
  uint8_t op, mask, outputs;  // a bit a channel
  bool test, write, blend, early, kills, depth_out, stencil, stencil_write, stores, large;
  uint8_t covered, killed;    // a bit a sample
  uint8_t z[kSamples], own_z[kSamples], late_z[kSamples];
  uint64_t colour;
};
struct Picture {
  uint8_t depth[kSamples], stencil[kSamples];
  uint64_t colour[kSamples], stored = 0, read = 0;
  bool operator==(const Picture &o) const {
    return !std::memcmp(depth, o.depth, sizeof(depth)) && !std::memcmp(stencil, o.stencil, sizeof(stencil)) &&
           !std::memcmp(colour, o.colour, sizeof(colour)) && stored == o.stored && read == o.read;
  }
};

static uint32_t g_channels = 0xFF;  // those the targets have: nothing is kept in another one
static uint64_t Wide(uint32_t mask) {
  uint64_t w = 0;
  for (int i = 0; i < 8; ++i)
    w |= mask >> i & 1 ? 0xFFull << (8 * i) : 0;
  return w;
}
static bool Passes(uint32_t op, uint32_t z, uint32_t depth) {
  switch (op) {
    case kNever: return false;
    case kLessThan: return z < depth;
    case kEqual: return z == depth;
    case kLessEqual: return z <= depth;
    case kGreaterThan: return z > depth;
    case kNotEqual: return z != depth;
    case kGreaterEqual: return z >= depth;
    default: return true;
  }
}

// One draw as the hardware does it. Returns the samples that passed.
static uint32_t Draw(Picture &p, const Item &d) {
  uint32_t passed = 0;
  const uint64_t mask = Wide(d.mask & d.outputs & g_channels);
  for (int i = 0; i < kSamples; ++i) {
    if (!(d.covered >> i & 1))
      continue;
    const bool killed = d.kills && (d.killed >> i & 1);
    if (killed && !d.early)
      continue;
    const uint32_t z = d.depth_out && !d.early ? d.own_z[i] : d.z[i];
    if (d.stencil && (p.stencil[i] & 1))
      continue;
    if (d.test && !Passes(d.op, z, p.depth[i])) {
      if (d.stencil_write)
        p.stencil[i] ^= 2;
      continue;
    }
    if (d.stencil_write)
      p.stencil[i] ^= 1;
    if (d.test && d.write)
      p.depth[i] = uint8_t(z);
    ++passed;
    if (d.stores)
      p.stored = p.stored * 31 + d.colour;
    if (killed)
      continue;
    const uint64_t c = d.blend ? (p.colour[i] ^ p.colour[i] >> 3) * 0x9E3779B97F4A7C15ull + d.colour : d.colour * (i + 1);
    p.colour[i] = (p.colour[i] & ~mask) | (c & mask);
  }
  return passed;
}
static void Do(Picture &p, const Item &d) {
  switch (d.kind) {
    case Item::kDraw: Draw(p, d); break;
    case Item::kRead:
      for (int i = 0; i < kSamples; ++i)
        p.read = p.read * 1099511628211ull + (p.colour[i] ^ p.depth[i]);
      break;
    case Item::kClearDepth:
      std::memset(p.depth, int(d.colour & 3), kSamples);
      break;
    case Item::kClearColour:
      for (uint64_t &c : p.colour)
        c = (c & ~Wide(d.mask & g_channels)) | (d.colour & Wide(d.mask & g_channels));
      break;
  }
}
// The draw in front: the vertex program alone, no colour, and no stencil.
static uint32_t DrawInFront(Picture &p, const Item &d, uint32_t op, bool write, bool late) {
  Item f = d;
  f.op = uint8_t(op), f.write = write, f.mask = 0;
  f.kills = f.depth_out = f.stencil = f.stencil_write = f.stores = f.early = false;
  if (late)
    std::memcpy(f.z, d.late_z, sizeof(f.z));
  return Draw(p, f);
}

static uint32_t FactsOf(const Item &d) {
  uint32_t f = 0;
  if (d.test && d.write)
    f |= Group::kWrites;
  if (d.op == kGreaterThan || d.op == kGreaterEqual)
    f |= Group::kGreater;
  if (d.op == kLessThan || d.op == kLessEqual)
    f |= Group::kLess;
  if (d.op == kGreaterEqual || d.op == kLessEqual)
    f |= Group::kEqualPasses;
  if (d.op == kEqual)
    f |= Group::kEqualOnly;
  f |= d.blend ? Group::kNotOpaque : 0;
  f |= d.kills ? Group::kKills : 0;
  f |= d.early ? Group::kEarlyTests : 0;
  f |= d.stencil_write ? Group::kStencilWrites : 0;
  f |= d.stores ? Group::kStores : 0;
  f |= d.depth_out || d.stencil ? Group::kNoJoin : 0;
  return f;
}

struct Totals { uint64_t scenes = 0, groups = 0, joined = 0, more = 0, behind = 0, hidden = 0; };

// The scene with random draws in front.
static Picture WithFront(const Picture &start, const Item *list, int n, Mistake m, Random &r, Totals &t) {
  Picture p = start;
  int at = 0;
  while (at < n) {
    Group g;
    int cut = -1, joined[kMost], count = 0, end = at;
    const int first = at;
    for (; end < n; ++end) {
      const Item &d = list[end];
      if (d.kind != Item::kDraw) {
        if ((d.kind == Item::kRead && m == kReadInside) || (d.kind != Item::kRead && m == kClearInside))
          continue;
        break;
      }
      uint32_t facts = FactsOf(d), mask = d.mask & g_channels, covers = mask & d.outputs;
      // The mistakes are lies to the rules.
      switch (m) {
        case kStrictJoins: if (facts & (Group::kGreater | Group::kLess)) facts |= Group::kEqualPasses; break;
        case kBlendCovers: facts &= ~Group::kNotOpaque; break;
        case kProgramMask: covers = mask; break;
        case kDrawMask: covers = mask ? 0xFF : 0; break;
        case kEarlyKill: facts &= ~Group::kEarlyTests; break;
        case kKilledJoins: facts &= ~Group::kKills; break;
        case kDepthOutJoins: if (d.depth_out && !d.stencil) facts &= ~Group::kNoJoin; break;
        case kStencilInside: facts &= ~Group::kStencilWrites; break;
        case kStoresInside: facts &= ~Group::kStores; break;
        case kOtherWay: g.way = 0; break;
        case kNoWay: if (!(facts & (Group::kGreater | Group::kLess | Group::kEqualOnly))) facts &= ~Group::kWrites; break;
        default: break;
      }
      if (Group::Outside(facts))
        break;
      if (g.Breaks(facts, covers))
        break;
      const bool may = g.MayJoin(facts, covers);
      const bool joins = may && !r.one(3);
      if (cut < 0 && (joins || d.large))
        cut = end;
      if (joins)
        joined[count++] = end;
      g.Add(facts, mask);
    }
    // Everything up to the cut, the draws in front, then the rest of the group.
    for (; at < (cut < 0 ? end : cut); ++at)
      Do(p, list[at]);
    uint32_t front[kMost] = {};
    if (count) {
      ++t.groups, t.joined += count;
      for (int k = 0; k < count; ++k)
        front[k] = DrawInFront(p, list[joined[k]], list[joined[k]].op, true, m == kLateConstants);
    }
    for (int k = 0; at < end; ++at) {
      if (k < count && joined[k] == at) {
        const uint32_t passed = Draw(p, list[at]);
        t.more += passed > front[k];
        t.hidden += front[k] - passed;
        ++k;
      } else {
        Do(p, list[at]);
      }
    }
    for (int k = 0; k < count; ++k)
      t.behind += DrawInFront(p, list[joined[k]], list[joined[k]].op == kGreaterEqual ? kGreaterThan : kLessThan, false, m == kLateConstants);
    // What ended it: a draw of no group and anything else is done alone; the first of the next group begins there.
    if (at < n) {
      const Item &d = list[at];
      if (d.kind != Item::kDraw || Group::Outside(FactsOf(d)))
        Do(p, list[at++]);
      else if (at == first)
        std::abort();  // (a draw always fits an empty group)
    }
  }
  return p;
}

static int Scene(Random &r, Item *list, Picture &start) {
  const int n = 2 + int(r() % (kMost - 1));
  const bool greater = r.one(2), both = r.one(8);  // (both: as many of the other direction)
  const uint32_t rare = r.one(2) ? 1 : 6;  // (every other scene is more like a game's: mostly plain draws)
  // A game's passes write few kinds of masks.
  const uint32_t masks[3] = {0xFF, uint32_t(r.one(2) ? 0x77 : 0x0F), r() & 0xFF};
  g_channels = r.one(3) ? 0x77 : r.one(3) ? 0x0F : 0xFF;
  for (int i = 0; i < n; ++i) {
    Item &d = list[i];
    d = Item{};
    d.kind = r.one(24 * rare) ? Item::Kind(1 + r() % 3) : Item::kDraw;
    d.op = uint8_t(r.one(8 * rare) ? 1 + r() % 8 : r.one(5) ? (greater ? kGreaterThan : kLessThan) : greater ? kGreaterEqual : kLessEqual);
    if (both && r.one(2))
      d.op = uint8_t(d.op == kLessThan || d.op == kGreaterThan ? kLessThan + kGreaterThan - d.op : d.op == kLessEqual || d.op == kGreaterEqual ? kLessEqual + kGreaterEqual - d.op : d.op);
    d.test = !r.one(24 * rare);
    d.write = !r.one(5);
    d.mask = uint8_t(masks[r.one(3) ? r() % 3 : 0]);
    d.outputs = uint8_t(r.one(8 * rare) ? r() : 0xFF);
    d.blend = r.one(6 * rare);
    d.kills = r.one(6 * rare);
    d.early = r.one(8 * rare);
    d.depth_out = r.one(12 * rare);
    d.stencil = r.one(12 * rare);
    d.stencil_write = r.one(20 * rare);
    d.stores = r.one(24 * rare);
    d.large = r.one(4);
    d.covered = uint8_t(r() | r());
    d.killed = uint8_t(r());
    d.colour = uint64_t(r()) << 32 ^ r() * 0x10001ull;
    for (int k = 0; k < kSamples; ++k)
      d.z[k] = uint8_t(r() % 4), d.own_z[k] = uint8_t(r() % 4), d.late_z[k] = uint8_t(r() % 4);
  }
  for (int k = 0; k < kSamples; ++k) {
    start.depth[k] = uint8_t(greater ? r() % 2 : 3 - r() % 2);
    start.stencil[k] = uint8_t(r() & 3);
    start.colour[k] = r() & Wide(g_channels);
  }
  return n;
}

// A mistake shows in the picture; stale constants have to show in the check as well. Both directions in one group is the odd one: the picture
// stays right (whatever passes one way only lies between the two depths), but the check would see samples it must not.
static bool Seen(Mistake m, uint64_t wrong, const Totals &t) {
  const bool check = t.more || t.behind;
  return m == kOtherWay ? check : m == kLateConstants ? wrong && check : wrong != 0;
}

static Totals Run(uint64_t scenes, Mistake m, uint64_t &wrong, bool stop) {
  Random r{0x2545F4914F6CDD1Dull + uint64_t(m) * 977};
  Totals t;
  wrong = 0;
  for (; t.scenes < scenes; ++t.scenes) {
    Item list[kMost];
    Picture start;
    const int n = Scene(r, list, start);
    Picture plain = start;
    for (int i = 0; i < n; ++i)
      Do(plain, list[i]);
    const Picture front = WithFront(start, list, n, m, r, t);
    const bool differs = !(plain == front);
    wrong += differs;
    if (differs && m == kNone && wrong < 4) {
      std::printf("scene %llu differs\n", static_cast<unsigned long long>(t.scenes));
      for (int i = 0; i < n; ++i)
        std::printf("  kind %d op %d test %d write %d mask %02x outputs %02x blend %d kills %d early %d depth %d stencil %d/%d stores %d\n", list[i].kind, list[i].op,
                    list[i].test, list[i].write, list[i].mask, list[i].outputs, list[i].blend, list[i].kills, list[i].early, list[i].depth_out, list[i].stencil,
                    list[i].stencil_write, list[i].stores);
    }
    if (stop && Seen(m, wrong, t))
      return t;
  }
  return t;
}

// The table: a draw is the same entry in every frame, two of one name in a frame are two, and it is bounded.
static int TheChoice() {
  int wrong = 0;
  const auto c = std::make_unique<Choice>();
  const auto expect = [&](bool is, const char *what) { if (!is) std::printf("the choice: %s\n", what), ++wrong; };
  Choice::Entry *seen[3][600];
  for (uint32_t frame = 5; frame < 8; ++frame)
    for (uint32_t i = 0; i < 600; ++i)
      seen[frame - 5][i] = &c->Find(Choice::Mix(i % 200 + 7), frame);  // (three of each name)
  uint32_t moved = 0, same = 0;
  for (uint32_t i = 0; i < 600; ++i) {
    moved += seen[0][i] != seen[2][i] || seen[1][i] != seen[2][i];
    same += i >= 200 && (seen[2][i] == seen[2][i - 200] || seen[2][i] == seen[2][i % 200]);
  }
  expect(moved == 0, "an entry moved from one frame to the next");
  expect(same == 0, "two draws of one frame share an entry");
  // Counted at once, then once in 32 frames.
  Choice::Entry &e = *seen[2][3];
  expect(c->Due(e, 8), "an unknown draw is not counted");
  Choice::Learn(e, 1000, 100000, Choice::Bar(1.0f, 600));
  expect((e.flags & Choice::kIn) && (e.flags & Choice::kLarge), "a draw above the bar stays out");
  int due = 0;
  for (uint32_t f = 0; f < 320; ++f)
    due += c->Due(e, f);
  expect(due == 10, "a known draw is not counted once in 32 frames");
  Choice::Learn(e, 400, 0, Choice::Bar(1.0f, 600));
  expect(e.flags & Choice::kIn, "one that is in and above half the bar goes out");
  Choice::Learn(e, 300, 1u << 30, Choice::Bar(1.0f, 600));
  expect(!(e.flags & Choice::kIn), "one below half the bar stays in");
  Choice::Learn(e, 5000, 10, Choice::Bar(1.0f, 600));
  expect(!(e.flags & Choice::kIn) && (e.flags & Choice::kLarge), "a large draw with nothing before it goes in");
  // More names than there is room: old ones go, none is written outside.
  for (uint32_t i = 0; i < 100000; ++i)
    c->Find(i * 0x123456789ull, 9 + i / 4000);
  return wrong;
}

int main(int argc, char **argv) {
  const uint64_t scenes = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 3000000;
  int failed = TheChoice();
  uint64_t wrong = 0;
  const Totals t = Run(scenes, kNone, wrong, false);
  std::printf("%llu scenes, %llu groups with draws in front, %llu draws there, %llu samples hidden: %llu pictures differ, %llu draws pass more than in front, %llu samples behind\n",
              (unsigned long long)t.scenes, (unsigned long long)t.groups, (unsigned long long)t.joined, (unsigned long long)t.hidden, (unsigned long long)wrong,
              (unsigned long long)t.more, (unsigned long long)t.behind);
  failed += wrong || t.more || t.behind || t.hidden < scenes / 10;
  for (int m = kNone + 1; m < kMistakes; ++m) {
    const Totals k = Run(scenes / 4, Mistake(m), wrong, true);
    const bool seen = Seen(Mistake(m), wrong, k);
    std::printf("%-54s %s after %llu scenes\n", kNames[m], seen ? "seen" : "NOT SEEN", (unsigned long long)k.scenes + 1);
    failed += !seen;
  }
  std::printf(failed ? "FAILED\n" : "all right\n");
  return failed ? 1 : 0;
}
