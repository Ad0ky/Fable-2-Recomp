// Ports 1096 and 1098: the draw path's index rules (renut_engine/gpu/render/index_rules.h).
//   clang++ -std=c++20 -O2 -I app/src tools/tests/index_rules_test.cpp -o t && ./t
#include "renut_engine/gpu/render/index_rules.h"

#include <cstdio>
#include <random>

using namespace renut::gpu;

static int failed = 0;
#define CHECK(x) \
  do { \
    if (!(x)) { \
      std::printf("FAIL line %d: %s\n", __LINE__, #x); \
      ++failed; \
    } \
  } while (0)

using V = std::vector<uint32_t>;

static V Fan(const V &in, uint32_t restart) {
  V out(7, 0xDEAD);  // (an old, longer list must not show through)
  ExpandFan(in, restart, out);
  return out;
}
// The same thing said plainly: cut at the markers, each piece its own fan.
static V SlowFan(const V &in, uint32_t restart) {
  V out, piece;
  const auto flush = [&] {
    for (size_t i = 2; i < piece.size(); ++i)
      out.insert(out.end(), {piece[0], piece[i - 1], piece[i]});
    piece.clear();
  };
  for (uint32_t v : in) {
    if (restart != kNoFanRestart && v == restart)
      flush();
    else
      piece.push_back(v);
  }
  flush();
  return out;
}

int main() {
  // 24 bits: the high byte is ignored, all ones stays the marker.
  CHECK(VertexIndex24(5) == 5);
  CHECK(VertexIndex24(0xAB000005u) == 5);
  CHECK(VertexIndex24(0x00FFFFFEu) == 0x00FFFFFEu);
  CHECK(VertexIndex24(0x80FFFFFEu) == 0x00FFFFFEu);
  CHECK(VertexIndex24(0xFFFFFFFFu) == 0xFFFFFFFFu);
  CHECK(VertexIndex24(0x00FFFFFFu) == 0xFFFFFFFFu);
  CHECK(VertexIndex24(0x0000FFFFu) == 0x0000FFFFu);
  V many;
  std::mt19937 rng(7);
  for (int i = 0; i < 1003; ++i)
    many.push_back(i % 13 ? rng() : 0xFFFFFFFFu);
  V masked = many;
  MaskIndices24(masked.data(), masked.size());
  for (size_t i = 0; i < many.size(); ++i)
    CHECK(masked[i] == VertexIndex24(many[i]));

  // Fans.
  CHECK(Fan({}, kNoFanRestart).empty());
  CHECK(Fan({1, 2}, kNoFanRestart).empty());
  CHECK((Fan({1, 2, 3, 4}, kNoFanRestart) == V{1, 2, 3, 1, 3, 4}));
  CHECK((Fan({1, 2, 3, 0xFFFF, 4, 5, 6, 7, 0xFFFF, 8, 9}, 0xFFFF) == V{1, 2, 3, 4, 5, 6, 4, 6, 7}));
  CHECK((Fan({0xFFFF, 0xFFFF, 1, 2, 3, 0xFFFF}, 0xFFFF) == V{1, 2, 3}));
  CHECK((Fan({1, 2, 0xFFFF, 3}, kNoFanRestart) == V{1, 2, 0xFFFF, 1, 0xFFFF, 3}));  // reset off: a vertex like any other
  for (int round = 0; round < 2000; ++round) {
    V in(rng() % 24);
    for (auto &v : in)
      v = rng() % 5;
    const uint32_t restart = round & 1 ? 4u : kNoFanRestart;
    CHECK(Fan(in, restart) == SlowFan(in, restart));
  }

  // The reset index in the width of the draw's indices.
  CHECK(FanRestartOf(false, 0xFFFF, false) == kNoFanRestart);
  CHECK(FanRestartOf(true, 0xFFFF, false) == 0xFFFF);
  CHECK(FanRestartOf(true, 0xFFFFFFFFu, false) == 0xFFFF);
  CHECK(FanRestartOf(true, 0x00FFFFFFu, false) == 0xFFFF);
  CHECK(FanRestartOf(true, 0x12345u, false) == kNoFanRestart);
  CHECK(FanRestartOf(true, 0x12345u, true) == 0x12345u);
  CHECK(FanRestartOf(true, 0xFFFFFFFFu, true) == 0xFFFFFFFFu);
  CHECK(FanRestartOf(true, 0x00FFFFFFu, true) == 0xFFFFFFFFu);

  // Port 2444: a strip's own cut. None where the format's all ones cuts it already, with the reset off, or for a word nobody wrote.
  for (const uint32_t all : {0xFFFFu, 0xFFFFFFFFu, 0x00FFFFFFu}) {
    CHECK(StripRestartOf(true, all, false) == kNoFanRestart);
    CHECK(StripRestartOf(true, all, true) == (all == 0xFFFFu ? 0xFFFFu : kNoFanRestart));
  }
  CHECK(StripRestartOf(false, 0x7FFF, false) == kNoFanRestart && StripRestartOf(false, 0x7FFF, true) == kNoFanRestart);
  CHECK(StripRestartOf(true, 0, false) == kNoFanRestart && StripRestartOf(true, 0xAB000000u, true) == kNoFanRestart);
  CHECK(StripRestartOf(true, 0x7FFF, false) == 0x7FFF && StripRestartOf(true, 0x12345, true) == 0x12345);
  CHECK(StripRestartOf(true, 0x12345, false) == kNoFanRestart);
  // The draw path's loop over a strip with cuts, against the strips cut out by hand and moved to their lowest index: the host cuts at all
  // ones of the width it is given, and at nothing else.
  for (int round = 0; round < 4000; ++round) {
    const bool is32 = round & 1;
    const uint32_t game = round % 5 == 0 ? 0xFFFFFFFFu : is32 ? 0xFFFFu + round % 7 * 0x1000 : 0x100u + round * 13 % 0xFE00;
    const uint32_t own = StripRestartOf(true, game, is32);
    const uint32_t cut = own != kNoFanRestart ? own : is32 ? 0xFFFFFFFFu : 0xFFFFu;
    V in;
    for (int i = 0, n = 3 + round % 40; i < n; ++i) {
      const uint32_t v = uint32_t(rng() % 5 ? rng() % 300 + (round % 3 ? 0 : cut - 150u) : cut) & (is32 ? 0xFFFFFFu : 0xFFFFu);
      in.push_back(is32 && cut == 0xFFFFFFFFu && v == 0xFFFFFFu ? cut : v);
    }
    uint32_t lo = UINT32_MAX, hi = 0, highest = 0;
    for (const uint32_t v : in) {
      highest = v > highest ? v : highest;
      if (v != cut)
        lo = v < lo ? v : lo, hi = v > hi ? v : hi;
    }
    if (lo == UINT32_MAX)
      continue;
    bool cuts = false;
    for (const uint32_t v : in)
      cuts |= v == cut;
    CHECK(!cuts || StripMayHoldCut(own != kNoFanRestart, highest, cut));  // no cut is passed over
    const bool wide = hi - lo > 0xFFFE;
    const uint32_t host = wide ? 0xFFFFFFFFu : 0xFFFFu;
    for (const uint32_t v : in) {
      const uint32_t moved = v == cut ? lo + host : v;
      const uint32_t out = wide ? moved - lo : uint16_t(moved - lo);
      CHECK((out == host) == (v == cut));
      CHECK(v == cut || out == v - lo);
    }
  }

  // The gate: lists that come again keep it open; new lists at every draw close it, and it is tried again.
  UpIndexGate hot;
  int refused = 0;
  for (uint64_t frame = 1; frame < 2000; ++frame)
    for (int i = 0; i < 10; ++i) {
      if (hot.Ask(frame))
        hot.Found();
      else
        ++refused;
    }
  CHECK(refused == 0);
  UpIndexGate cold;
  uint64_t asked = 0, all = 0;
  for (uint64_t frame = 1; frame < 2561; ++frame)
    for (int i = 0; i < 10; ++i, ++all)
      asked += cold.Ask(frame);
  CHECK(asked > 0 && asked < all / 10);
  UpIndexGate few;  // too few draws to judge by: stays open
  refused = 0;
  for (uint64_t frame = 1; frame < 2000; ++frame)
    refused += !few.Ask(frame);
  CHECK(refused == 0);
  // It opens again when a closed game's lists start to repeat.
  int late = 0;
  for (uint64_t frame = 3000; frame < 4000; ++frame)
    for (int i = 0; i < 10; ++i)
      if (cold.Ask(frame)) {
        cold.Found();
        late += frame >= 3500;
      }
  CHECK(late == 5000);

  std::printf(failed ? "%d failed\n" : "index_rules_test: all passed\n", failed);
  return failed != 0;
}
