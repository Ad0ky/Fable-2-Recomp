// Port 2433 (fc4-nx, 2026-12-30): the channels of a colour target written since a moment (gpu/render/written_channels_rule.h), against a
// list of all writes: draws of some or all channels, clears, renumbered writes, questions at any time.
//   clang++ -std=c++20 -O1 -I app/src tools/tests/written_channels_rule_test.cpp
#include <cstdio>
#include <random>
#include <vector>

#include "renut_engine/gpu/render/written_channels_rule.h"

using namespace renut::gpu;

struct NoWhole : WrittenChannels {  // planted: a whole write between two partial ones forgotten
  void Partial(uint64_t, uint64_t seq, uint32_t mask) { WrittenChannels::Partial(partial_seq, seq, mask); }
};
struct NoRenumber : WrittenChannels {  // planted
  void Renumbered(uint64_t, uint64_t) {}
};
struct OneRun : WrittenChannels {  // planted: the channels of the whole run, whenever written
  uint32_t run = 0;
  void Partial(uint64_t before, uint64_t seq, uint32_t mask) {
    run = before != partial_seq ? mask : run | mask;
    WrittenChannels::Partial(before, seq, mask);
  }
  uint32_t Since(uint64_t w, uint64_t since) const { return w != partial_seq || whole_seq > since ? kAll : run; }
};

struct Sum { int less = 0, more = 0, exact_partial = 0; };
template <class Rule>
static Sum Run() {
  Sum sum;
  std::mt19937 rng(3);
  for (int round = 0; round < 3000; ++round) {
    Rule rule;
    struct Write { uint64_t seq; uint32_t mask; };
    std::vector<Write> writes;
    uint64_t seq = rng() % 3, write_seq = 0;
    std::vector<uint64_t> moments{0};
    for (int step = 0; step < 24; ++step) {
      seq += rng() % 3;  // other targets' writes
      const uint32_t kind = rng() % 8;
      if (kind < 4) {
        const uint32_t mask = kind < 2 ? 1u : rng() % 14 + 1;
        ++seq;
        rule.Partial(write_seq, seq, mask);
        write_seq = seq;
        writes.push_back({seq, mask});
      } else if (kind == 4) {  // all channels, or a clear: not told
        write_seq = ++seq;
        writes.push_back({seq, 0xF});
      } else if (kind == 5 && write_seq) {
        ++seq;
        rule.Renumbered(write_seq, seq);
        writes.back().seq = write_seq = seq;
      } else if (kind == 6) {
        moments.push_back(seq);
      }
      const uint64_t since = moments[rng() % moments.size()];
      uint32_t want = 0;
      for (const Write &w : writes) want |= w.seq > since ? w.mask : 0;
      if (!want)
        continue;  // (never asked: the target is not newer)
      const uint32_t got = rule.Since(write_seq, since);
      sum.less += (want & ~got) != 0;
      sum.more += (got & ~want) != 0;
      sum.exact_partial += got == want && want != 0xF;
    }
  }
  return sum;
}

int main() {
  int bad = 0;
  const auto check = [&](bool ok, const char *what) { if (!ok) std::printf("WRONG: %s\n", what), ++bad; };
  const Sum s = Run<WrittenChannels>();
  check(s.less == 0 && s.more == 0 && s.exact_partial > 1000, "the channels as the list of writes has them");
  check(Run<NoWhole>().less > 0, "planted: a whole write forgotten");
  const Sum r = Run<NoRenumber>();
  check(r.less + r.more > 0, "planted: a renumbered write not followed");
  check(Run<OneRun>().more > 0, "planted: the whole run's channels");
  check(!RestorePartsOf(1).depth && RestorePartsOf(1).stencil && RestorePartsOf(0xE).depth && !RestorePartsOf(0xE).stencil, "red the stencil, the others the depth");
  for (uint32_t m = 0; m < 16; ++m)
    check(m == 1 || m == 0xE || (RestorePartsOf(m).depth && RestorePartsOf(m).stencil), "a part of the depth's bytes: all, as before");
  std::printf(bad ? "%d checks FAILED\n" : "ALL OK (%d answers of a part)\n", bad ? bad : s.exact_partial);
  return bad != 0;
}
