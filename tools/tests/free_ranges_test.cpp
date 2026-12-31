// Port 2552: app/src/renut_engine/gpu/render/free_ranges.h against the two functions of CopyPool as they were (a plain map, first fit,
// adjacent ranges merged): the same offsets and the same list after every step of long random runs, the bound that lets a full chunk be
// passed over, and what it saves.
//
//   clang++ -O2 -std=c++20 -static -I app/src tools/tests/free_ranges_test.cpp -o free_ranges_test.exe
#include <algorithm>
#include <cstdio>
#include <random>
#include <vector>

#include "renut_engine/gpu/render/free_ranges.h"

using renut::gpu::FreeRanges;

static int g_failures = 0;
static void Check(bool ok, const char *what) {
  if (!ok) ++g_failures;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

// As they stood in draw.cpp before the port.
using Map = std::map<uint64_t, uint64_t>;
static uint64_t g_walked = 0;
static bool OldTake(Map &free, uint64_t size, uint64_t &out) {
  for (auto it = free.begin(); it != free.end(); ++it) {
    ++g_walked;
    if (it->second < size) continue;
    const uint64_t offset = it->first, left = it->second - size;
    free.erase(it);
    if (left) free.emplace(offset + size, left);
    out = offset;
    return true;
  }
  return false;
}
static void OldInsert(Map &free, uint64_t offset, uint64_t size) {
  auto next = free.lower_bound(offset);
  if (next != free.begin()) {
    auto prev = std::prev(next);
    if (prev->first + prev->second == offset) {
      offset = prev->first;
      size += prev->second;
      free.erase(prev);
    }
  }
  if (next != free.end() && offset + size == next->first) {
    size += next->second;
    free.erase(next);
  }
  free.emplace(offset, size);
}

int main() {
  constexpr uint64_t kGuard = 64u << 10, kSize = 32u << 20;
  bool same_answer = true, same_list = true, bound = true, whole = true;
  uint64_t refused = 0, refused_at_once = 0;
  for (uint32_t seed = 1; seed <= 60; ++seed) {
    std::mt19937_64 rng(seed);
    const uint64_t align = seed % 3 ? 256 : 64 << 10, largest = seed % 3 ? 4096 : 32;
    FreeRanges ranges;
    Map old;
    ranges.Reset(kGuard, kSize - kGuard);
    old.emplace(kGuard, kSize - kGuard);
    std::vector<std::pair<uint64_t, uint64_t>> held;
    for (int step = 0; step < 6000; ++step) {
      // Fill up, then drain, in turns; now and then everything goes.
      const bool take = held.empty() || (rng() % 100) < ((step / 1500) % 2 ? 35u : 75u);
      if (take) {
        const uint64_t size = (1 + rng() % largest) * align;
        uint64_t a = 1, b = 2;
        const bool at_once = size > ranges.most();
        const bool got = ranges.Take(size, a), old_got = OldTake(old, size, b);
        same_answer &= got == old_got && (!got || a == b);
        refused += !old_got;
        refused_at_once += at_once;
        if (got) held.emplace_back(a, size);
      } else {
        const size_t k = rng() % held.size();
        ranges.Give(held[k].first, held[k].second);
        OldInsert(old, held[k].first, held[k].second);
        held[k] = held.back();
        held.pop_back();
      }
      same_list &= ranges.ranges() == old;
      uint64_t most = 0, bytes = 0;
      for (const auto &r : old) most = std::max(most, r.second), bytes += r.second;
      bound &= ranges.most() >= most && ranges.Bytes() == bytes;
      whole &= ranges.IsOne(kSize - kGuard) == held.empty();
    }
    std::shuffle(held.begin(), held.end(), rng);
    for (const auto &h : held) ranges.Give(h.first, h.second);
    whole &= ranges.IsOne(kSize - kGuard) && ranges.most() == kSize - kGuard;
    ranges.Clear();
    uint64_t none;
    whole &= !ranges.Take(1, none) && ranges.Bytes() == 0 && !ranges.IsOne(0);
  }
  Check(same_answer, "the same offset for every request, and the same refusals");
  Check(same_list, "the same list after every step");
  Check(bound, "no range is larger than the bound, and the bytes add up");
  Check(whole, "all given back: one range again; cleared: nothing left");
  std::printf("     %llu requests found no room, %llu of them by one compare\n", (unsigned long long)refused,
              (unsigned long long)refused_at_once);
  Check(refused > 1000 && refused_at_once * 10 > refused * 5, "a full chunk is mostly passed over by one compare");

  // Pieces that touch on both sides, on one, on none; nothing at all.
  FreeRanges f;
  f.Give(1000, 0);
  Check(f.ranges().empty(), "nothing given is no range");
  f.Give(1000, 100);
  f.Give(1200, 100);
  Check(f.ranges().size() == 2 && f.most() == 100, "two apart");
  f.Give(1100, 100);
  Check(f.IsOne(300) && f.ranges().begin()->first == 1000 && f.most() == 300, "the piece between joins both");
  f.Give(900, 100);
  Check(f.IsOne(400) && f.ranges().begin()->first == 900, "joined in front");
  f.Give(1300, 50);
  Check(f.IsOne(450), "joined behind");
  std::printf("%s\n", g_failures ? "FAILED" : "ALL OK");
  return g_failures ? 1 : 0;
}
