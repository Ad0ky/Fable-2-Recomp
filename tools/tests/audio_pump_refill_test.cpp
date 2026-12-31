// Port 2351 (re_tasm2-nx, daitama): rex/audio/pump_refill.h in the output's pump (switch_audio_system.cpp PumpTick), with a device that
// takes four frames at a time and a game that stalls: the cushion comes back, and the queue never grows past it.
//   clang++ -std=c++20 -O2 -static -I sdk/include tools/tests/audio_pump_refill_test.cpp -o t && ./t
#include <algorithm>
#include <cstdio>
#include <random>

#include <rex/audio/pump_refill.h>

static int failed = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

struct Run {
  int queued = 0, waiting = 0, missing = 0, most = 0;
  long asked = 0;
};
// 'ticks' of the pump; the game serves nothing while stalled(tick). The device takes 4 frames every 4 ticks.
template <class Stalled>
Run Play(Run r, uint32_t every, int cushion, int ticks, Stalled stalled) {
  constexpr int kLeast = 2, kBuffer = 4, kMost = 8;  // kMinQueuedFrames, kFramesPerBuffer, audio_maxqframes
  rex::audio::PumpRefill refill;
  refill.Set(every, kBuffer, size_t(cushion), kLeast);
  const auto ask = [&] { ++r.asked, r.waiting = std::min(r.waiting + 1, kMost); };
  for (int t = 0; t < ticks; ++t) {
    if (t % 4 == 3) {
      const int got = std::min(r.queued, kBuffer);
      r.queued -= got, r.missing += kBuffer - got;
    }
    const int at = r.queued;
    if (at <= cushion) ask();
    if (at < kLeast) ask();
    if (refill.Tick(size_t(at))) ask();
    if (!stalled(t)) r.queued += r.waiting, r.waiting = 0;
    r.most = std::max(r.most, r.queued);
  }
  return r;
}

int main() {
  Run start;
  start.queued = 10;
  for (int cushion : {6, 10, 16, 32}) {
    start.queued = cushion;
    // One stall of 200 ms, then two seconds without: the queue is back, without the port it is not.
    const auto once = [](int t) { return t >= 40 && t < 78; };
    const Run with = Play(start, 8, cushion, 600, once), without = Play(start, 0, cushion, 600, once);
    CHECK(with.queued >= cushion - 4 && with.most <= std::max(cushion + 8, start.queued + 8));
    if (cushion >= 16) CHECK(without.queued <= 8);
    // A second stall as long as the cushion lasts is not heard any more.
    const auto twice = [&](int t) { return once(t) || (t >= 520 && t < 520 + cushion - 6); };
    const Run two = Play(start, 8, cushion, 600, twice), two_without = Play(start, 0, cushion, 600, twice);
    CHECK(two.missing == with.missing);
    if (cushion >= 16) CHECK(two_without.missing > without.missing);
  }
  // Undisturbed: not one request more than the device plays.
  start.queued = 10;
  const Run calm = Play(start, 8, 10, 4000, [](int) { return false; }), calm_without = Play(start, 0, 10, 4000, [](int) { return false; });
  CHECK(calm.asked == calm_without.asked && calm.missing == 0 && calm.queued == calm_without.queued);
  // Stalls at random: fewer frames missing, and the queue stays bounded.
  std::mt19937 rng(7);
  long missing = 0, missing_without = 0;
  for (int run = 0; run < 300; ++run) {
    bool still[2000];
    int left = 0;
    for (bool &s : still) {
      if (!left && rng() % 100 == 0) left = 1 + int(rng() % 24);
      s = left > 0;
      left -= s;
    }
    const auto stalled = [&](int t) { return still[t]; };
    const Run a = Play(start, 8, 10, 2000, stalled), b = Play(start, 0, 10, 2000, stalled);
    missing += a.missing, missing_without += b.missing;
    CHECK(a.most <= 10 + 8 + 2);
  }
  CHECK(missing < missing_without);
  std::printf("frames missing in 300 runs with stalls: %ld, without the port %ld\n", missing, missing_without);
  // The rule itself: off, above the cushion, below the least.
  rex::audio::PumpRefill r;
  CHECK(!r.Tick(3));
  r.Set(2, 4, 10, 2);
  CHECK(!r.Tick(3) && r.Tick(3) && !r.Tick(3) && !r.Tick(7) && r.Tick(6) && !r.Tick(6) && !r.Tick(1) && !r.Tick(6) && r.Tick(6));
  if (failed) return std::printf("%d FAILED\n", failed), 1;
  std::puts("all checks passed");
}
