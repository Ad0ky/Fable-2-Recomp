// Port 2430 (fc4-nx, 2026-12-30): shader programs loaded while the GPU runs others (plume_deko3d_code_gap.h). A made-up GPU keeps the
// lines it reads, up to 1 KiB past the end of a program it runs, and never reads them again: does it ever run a program from lines that
// were read before that program was written? Loads and submissions come in any order, a submission also in the middle of a load.
//   clang++ -std=c++20 -O1 -I app/thirdparty/plume tools/tests/deko3d_code_gap_test.cpp
#include <cstdio>
#include <random>
#include <vector>

#include "plume_deko3d_code_gap.h"

using plume::Deko3DCodeGap;

struct NeverAgain : Deko3DCodeGap {  // planted: a submission during the write is not seen
  bool again(uint32_t, uint32_t, uint64_t, bool) const { return false; }
};
struct ShortGap : Deko3DCodeGap {  // planted: half the gap
  uint32_t place(uint32_t used, uint64_t n, bool on) {
    if (n != submits)
      submits = n, seenEnd = used;
    const uint32_t close = alignUp(used), past = alignUp(seenEnd + ReadAhead / 2);
    return !on || !seenEnd || close > past ? close : past;
  }
};
struct FirstOnly : Deko3DCodeGap {  // planted: the end that ran is noted once a block
  uint32_t place(uint32_t used, uint64_t n, bool on) {
    if (n != submits && !seenEnd)
      submits = n, seenEnd = used;
    const uint32_t close = alignUp(used), past = alignUp(seenEnd + ReadAhead + Align);
    return !on || !seenEnd || close > past ? close : past;
  }
};

struct Result {
  size_t stale = 0, loads = 0, gaps = 0, overlaps = 0, twice = 0;
  uint32_t used = 0;
};
constexpr uint32_t kLine = 32, kBlock = 1u << 20;

template <class Rule>
Result Run(uint32_t seed, bool on, bool submissions) {
  std::mt19937 rng(seed);
  Result r;
  Rule rule;
  std::vector<uint32_t> memory(kBlock / kLine, 0), cache(kBlock / kLine, 0);  // who wrote a line; what the GPU holds of it (0: nothing yet)
  std::vector<bool> held(kBlock / kLine, false);
  struct Program { uint32_t at, end, id; };
  std::vector<Program> all;
  uint32_t used = 0;
  uint64_t submits = 7;
  rule.newBlock(submits);
  const auto submit = [&](size_t known) {  // the programs loaded so far, some of them
    ++submits;
    for (int i = 0; known && i < 4; ++i) {
      const Program &p = i ? all[rng() % known] : all[known - 1];
      for (uint32_t line = p.at / kLine; line < (p.end + Deko3DCodeGap::ReadAhead) / kLine && line < cache.size(); ++line) {
        if (!held[line])
          held[line] = true, cache[line] = memory[line];
        if (line * kLine < p.end && cache[line] != p.id)
          ++r.stale;
      }
    }
  };
  for (uint32_t id = 1; id < 400; ++id) {
    const uint32_t size = 64 + rng() % 1500;
    if (used + Deko3DCodeGap::Most + size > kBlock - Deko3DCodeGap::ReadAhead)
      break;
    uint32_t at = rule.place(used, submits, on);
    if (submissions && rng() % 4 == 0)
      submit(all.size());  // while it is written
    const auto write = [&] {
      for (uint32_t line = at / kLine; line * kLine < at + size; ++line)
        memory[line] = id;
    };
    write();
    if (rule.again(used, at, submits, on)) {
      at = rule.place(used, submits, on);
      write();
      ++r.twice;
    }
    r.overlaps += at < used || at % Deko3DCodeGap::Align != 0 || at > used + Deko3DCodeGap::Most;
    r.gaps += at != Deko3DCodeGap::alignUp(used);
    used = at + size;
    all.push_back({at, used, id});
    ++r.loads;
    if (submissions && rng() % 3 == 0)
      submit(all.size());
  }
  r.used = used;
  return r;
}

template <class Rule>
Result Many(bool on, bool submissions) {
  Result sum;
  for (uint32_t seed = 1; seed <= 200; ++seed) {
    const Result r = Run<Rule>(seed, on, submissions);
    sum.stale += r.stale, sum.loads += r.loads, sum.gaps += r.gaps, sum.overlaps += r.overlaps, sum.twice += r.twice;
  }
  return sum;
}

int main() {
  int bad = 0;
  const auto check = [&](bool ok, const char *what) {
    if (!ok)
      std::printf("WRONG: %s\n", what), ++bad;
  };
  const Result with = Many<Deko3DCodeGap>(true, true), start = Many<Deko3DCodeGap>(true, false), off = Many<Deko3DCodeGap>(false, true);
  check(with.loads > 10000 && with.stale == 0 && with.overlaps == 0, "a program run from lines read before it was written");
  check(with.gaps > 0 && with.gaps < with.loads && with.twice > 0, "gaps only behind code that may have run; a load is placed again");
  check(start.gaps == 0 && start.stale == 0 && start.overlaps == 0, "programs loaded together lie close");
  check(off.gaps == 0 && off.twice == 0 && off.overlaps == 0, "off: close, as before");
  check(off.stale > 0, "the made-up GPU shows the fault without the gap");
  check(Many<NeverAgain>(true, true).stale > 0, "planted: never placed again");
  check(Many<ShortGap>(true, true).stale > 0, "planted: half the gap");
  check(Many<FirstOnly>(true, true).stale > 0, "planted: noted once a block");
  std::printf("%zu loads, %zu gaps, %zu placed again; without the gap %zu stale lines run; %s\n", with.loads, with.gaps, with.twice,
              off.stale, bad ? "NOT OK" : "ALL OK");
  return bad != 0;
}
