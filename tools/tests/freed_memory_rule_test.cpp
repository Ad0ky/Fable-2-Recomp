// Port 2557: app/src/renut_engine/gpu/render/freed_memory_rule.h against a plain model: a made-up game that allocates and frees pieces of
// physical memory, makes textures in them and uses some; every free is kept by the model for good and every texture looked at against all
// of them. The passes let go exactly what the model says, never a texture of memory that was not freed since it was made, and nothing
// made or used in the free's own frame.
//
//   clang++ -O2 -std=c++20 -static -I app/src tools/tests/freed_memory_rule_test.cpp -o freed_memory_rule_test.exe
#include <atomic>
#include <chrono>
#include <cstdio>
#include <map>
#include <memory>
#include <random>
#include <thread>
#include <vector>

#include "renut_engine/gpu/render/freed_memory_rule.h"

using namespace renut::gpu;

static int g_failures = 0;
static void Check(bool ok, const char *what) {
  if (!ok) ++g_failures;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

struct Texture {
  uint32_t base, mip;  // pages (mip 0: none)
  uint64_t used;
  uint32_t region;     // the allocation it was made in, by its number
};

int main() {
  // The ranges and the 64 KB pieces against page by page answers.
  {
    std::mt19937_64 rng(1);
    bool ranges_ok = true, touches_ok = true, newest_ok = true;
    for (int round = 0; round < 400; ++round) {
      const uint32_t physical = uint32_t(rng()) & ((round & 1) ? 0xFFFFFFFFu : 0xFFFFF000u);
      const uint32_t size = round % 7 == 0 ? 0xFFFFFFFFu : uint32_t(rng() % (round % 3 ? 0x40000 : 0x8000000)) + 1;
      const FreedRange r = FreedRangeOf(physical, size, 5);
      const uint64_t from = physical & 0x1FFFFFFFu, last = from + size - 1;
      ranges_ok &= r.first == from >> 12 && r.end == std::min<uint64_t>((last >> 12) + 1, 0x20000) && r.frame == 5;
      auto granules = std::make_unique<TextureGranules>();
      std::vector<bool> pages(kPhysicalPages / 16);
      for (int i = 0; i < round % 40; ++i) {
        const uint32_t page = uint32_t(rng() % (kPhysicalPages + 0x100));
        granules->Note(page);
        if (page < kPhysicalPages) pages[page / 16] = true;
      }
      for (int i = 0; i < 40; ++i) {
        const uint32_t first = uint32_t(rng() % (kPhysicalPages + 64)), end = first + uint32_t(rng() % (i & 1 ? 40 : 40000));
        bool expect = false;
        for (uint32_t p = first; p < end && p < kPhysicalPages && !expect; ++p) expect = pages[p / 16];
        touches_ok &= granules->Touches(first, end) == expect;
      }
      std::vector<FreedRange> list;
      for (int i = 0; i < round % 60; ++i) {
        const uint32_t first = uint32_t(rng() % 500);
        list.push_back({first, first + 1 + uint32_t(rng() % (i % 5 ? 12 : 300)), 1 + rng() % 90});
      }
      const std::vector<FreedRange> plain = list;
      FreedPages freed;
      freed.Set(list);
      for (uint32_t page = 0; page < 820; ++page) {
        uint64_t expect = 0;
        for (const FreedRange &e : plain)
          if (page >= e.first && page < e.end) expect = std::max(expect, e.frame);
        newest_ok &= freed.NewestAt(page) == expect;
      }
    }
    Check(ranges_ok, "a free's pages, cut off at the end of the 512 MB");
    Check(touches_ok, "a free touches a noted 64 KB piece, page by page the same");
    Check(newest_ok, "the newest free of each page over ranges that overlap");
  }

  uint64_t went = 0, made = 0, same_frame = 0, in_use = 0, unfiltered = 0, frees = 0, passes = 0;
  bool same = true, only_freed = true, all_seen = true;
  for (uint32_t seed = 1; seed <= 40; ++seed) {
    std::mt19937_64 rng(seed);
    auto freed_memory = std::make_unique<FreedMemory>();
    FreedPages pages;
    std::vector<FreedRange> taken;
    struct Region { uint32_t first, count; };
    std::map<uint32_t, Region> regions;  // by number
    std::vector<uint8_t> busy(kPhysicalPages);
    std::map<uint32_t, bool> region_freed;
    std::vector<Texture> textures;
    std::vector<FreedRange> history;  // every free there was
    uint32_t next_region = 1;
    uint64_t frame = 1;
    freed_memory->Frame(frame);
    const uint32_t span = seed % 2 ? 4096 : kPhysicalPages;  // a small memory: the same pages again and again
    for (int step = 0; step < 6000; ++step) {
      const uint32_t what = uint32_t(rng() % 100);
      if (what < 25) {
        const uint32_t count = 1 + uint32_t(rng() % 64), first = uint32_t(rng() % (span - count));
        bool room = true;
        for (uint32_t p = first; p < first + count; ++p) room &= !busy[p];
        if (!room) continue;
        for (uint32_t p = first; p < first + count; ++p) busy[p] = 1;
        const uint32_t number = next_region++;
        regions[number] = {first, count};
        region_freed[number] = false;
        if (rng() % 3 == 0) continue;  // no texture in it (a sound)
        for (uint32_t n = uint32_t(rng() % 3) + 1; n; --n) {
          const uint32_t base = first + uint32_t(rng() % count), mip = rng() % 2 ? first + uint32_t(rng() % count) : 0;
          textures.push_back({base, mip, frame, number});
          freed_memory->granules.Note(base);
          if (mip) freed_memory->granules.Note(mip);
          ++made;
          for (const FreedRange &e : history) same_frame += e.frame == frame && base >= e.first && base < e.end;
        }
      } else if (what < 45 && !regions.empty()) {
        auto it = std::next(regions.begin(), std::ptrdiff_t(rng() % regions.size()));
        const Region r = it->second;
        for (uint32_t p = r.first; p < r.first + r.count; ++p) busy[p] = 0;
        freed_memory->Note(r.first << 12, r.count << 12);
        history.push_back({r.first, r.first + r.count, frame});
        region_freed[it->first] = true;
        regions.erase(it);
        ++frees;
        bool texture_there = false;
        for (const Texture &t : textures)
          texture_there |= (t.base >= r.first && t.base < r.first + r.count) || (t.mip && t.mip >= r.first && t.mip < r.first + r.count);
        all_seen &= !texture_there || freed_memory->Any();
        unfiltered += !texture_there;
      } else if (what < 80 && !textures.empty()) {
        Texture &t = textures[rng() % textures.size()];  // also one whose memory is gone: a texture in use all along
        in_use += region_freed[t.region] && t.used + 1 >= frame;
        t.used = frame;
      } else if (what >= 80) {
        ++frame;
        freed_memory->Frame(frame);
        const bool pressure = seed % 5 == 0;
        if (freed_memory->Any() && frame % (pressure ? kFreedWaitFrames : kFreedPassFrames) == 0) {
          ++passes;
          freed_memory->TakeOld(frame, taken);
          pages.Set(taken);
          freed_memory->granules.Clear();
          std::vector<Texture> stay;
          for (const Texture &t : textures) {
            const bool goes = FreedTextureGoes(t.used, std::max(pages.NewestAt(t.base), t.mip ? pages.NewestAt(t.mip) : 0));
            bool model = false;
            for (const FreedRange &e : history) {
              const bool there = (t.base >= e.first && t.base < e.end) || (t.mip && t.mip >= e.first && t.mip < e.end);
              model |= there && t.used < e.frame && e.frame + 8 <= frame;
            }
            same &= goes == model;
            only_freed &= !goes || region_freed[t.region];
            if (goes) {
              ++went;
              continue;
            }
            stay.push_back(t);
            freed_memory->granules.Note(t.base);
            if (t.mip) freed_memory->granules.Note(t.mip);
          }
          textures.swap(stay);
        }
      }
    }
  }
  std::printf("     %llu textures made, %llu let go in %llu passes; %llu frees, %llu of them where no texture was; %llu textures made "
              "where a free of the same frame was, %llu uses of one whose memory was gone\n",
              (unsigned long long)made, (unsigned long long)went, (unsigned long long)passes, (unsigned long long)frees,
              (unsigned long long)unfiltered, (unsigned long long)same_frame, (unsigned long long)in_use);
  Check(same, "the passes let go what the model says");
  Check(only_freed, "never a texture of memory that was not freed since it was made");
  Check(all_seen, "a free where a texture is always waits to be looked at");
  Check(went > 5000 && same_frame > 200 && in_use > 500 && unfiltered > 5000, "every case came up");

  // A full list, and threads that free while a pass takes.
  {
    auto m = std::make_unique<FreedMemory>();
    for (uint32_t p = 0; p < kPhysicalPages; ++p) m->granules.Note(p);
    m->Frame(1);
    for (uint32_t i = 0; i < FreedMemory::kMost + 100; ++i) m->Note(i << 12, 0x1000);
    std::vector<FreedRange> out;
    m->TakeOld(1 + kFreedWaitFrames - 1, out);
    Check(out.empty() && m->Any(), "none taken before its time");
    m->TakeOld(1 + kFreedWaitFrames, out);
    Check(out.size() == FreedMemory::kMost && !m->Any() && out.back().first == FreedMemory::kMost - 1, "a full list keeps what it has");
    m->Note(0x5000, 0);
    Check(!m->Any(), "a free of nothing is none");
    std::atomic<int> running{3};
    std::vector<std::thread> threads;
    for (uint32_t t = 0; t < 3; ++t)
      threads.emplace_back([&, t] {
        for (uint32_t i = 0; i < 20000; ++i) {
          m->Note((t * 40000 + i) << 12, 0x1000);
          if (i % 500 == 499) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        --running;
      });
    std::vector<uint8_t> seen(kPhysicalPages);
    size_t total = 0, twice = 0;
    const auto take = [&] {
      m->TakeOld(100, out);
      for (const FreedRange &r : out) twice += seen[r.first]++ != 0;
      total += out.size();
    };
    while (running) take();
    for (std::thread &t : threads) t.join();
    take();
    Check(total == 60000 && twice == 0, "frees of three threads, each taken once");
  }
  std::printf(g_failures ? "%d FAILED\n" : "ALL OK\n", g_failures);
  return g_failures != 0;
}
