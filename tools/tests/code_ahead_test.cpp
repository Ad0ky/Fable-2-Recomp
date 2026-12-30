// Port 1720 (speed round, 2026-12-27): the order of the drawing thread's seldom calls (gpu/d3d/code_ahead.h). Frames that
// repeat, change, lose and win passes: is a call's code asked for before the call, how often in vain, and do the places stay
// within the lists whatever comes?
//   clang++ -std=c++20 -O1 -I sdk/include -I app/src (see the includes)
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "../../app/src/renut_engine/gpu/d3d/code_ahead.h"

using renut::gpu::native::CodeOrder;
using Frame = std::vector<uint32_t>;

static int g_bad = 0;
static void Check(bool ok, const char *what) {
  if (!ok) {
    std::printf("WRONG: %s\n", what);
    ++g_bad;
  }
}

struct Count {
  size_t calls = 0, cold = 0, asked = 0, in_time = 0, first = 0;  // first: too early in the frame for anyone to ask
  size_t told = 0, later = 0;  // port 1887: steps past a frame's first that ask, and those of them for the one the step before has named
};
// 'fresh': a call's code is in the cache for so many calls after it ran or was asked for (more than the twelve CodeOrder counts).
static void Play(CodeOrder &o, const Frame &frame, Count &n, bool count) {
  std::vector<int> ready(16, -100), used(16, -100);
  uint32_t then = 0;
  for (int at = 0; at < int(frame.size()); ++at) {
    const uint32_t site = frame[at];
    if (count) {
      ++n.calls;
      if (at - used[site] > 20) {  // it would come from memory
        ++n.cold;
        const bool in_time = at - ready[site] <= 20;
        n.in_time += in_time;
        n.first += !in_time && at == 0;
      }
    }
    used[site] = at;
    bool told = false, any = false;
    const uint32_t behind = o.Step(site, [&](uint32_t next) {
      Check(next > 0 && next < 16, "a site asked for that is none");
      ready[next] = at;
      n.asked += count;
      told |= next == then;
      any = true;
    });
    n.later += count && any && at;
    n.told += count && told && at;
    Check(behind < 16, "the next one's number");
    then = behind;
    Check(o.write < CodeOrder::kFront + (o.fold ? CodeOrder::kCalls : CodeOrder::kCallsBefore) && o.read >= CodeOrder::kFront && o.read + CodeOrder::kAhead < sizeof(o.list[0]),
          "a place past its list");
  }
  o.Frame();
}

// pgr4-nx, host slice 5 (2026-12-30, renut_code_ahead_fold, A/B 4900): a frame whose main pass is drawn in tiles sets the predication (5) at
// every draw. As CodeStep has it: such a call right after another is not noted. How many steps of the frame find their place, and are the
// passes behind the row asked for?
struct Tiled {
  size_t steps = 0, kept = 0, behind = 0, behind_asked = 0, folded = 0;
};
static void PlayTiled(CodeOrder &o, const Frame &frame, size_t row_end, Tiled &n, bool count) {
  uint32_t asked = 0;  // the sites asked for (or run) since the row's end, a bit each
  for (size_t at = 0; at < frame.size(); ++at) {
    const uint32_t site = frame[at];
    if (at == row_end)
      asked = 0;
    if (count && at > row_end) {  // (the one that ends the row could not know)
      ++n.behind;
      n.behind_asked += asked >> site & 1;
    }
    asked |= 1u << site;
    if (site == 5 && o.Again(site)) {
      n.folded += count;
      continue;
    }
    const uint32_t before = o.read;
    o.Step(site, [&](uint32_t next) {
      Check(next > 0 && next < 16, "a site asked for that is none");
      asked |= 1u << next;
    });
    n.steps += count;
    n.kept += count && o.read != before;
    Check(o.write < CodeOrder::kFront + (o.fold ? CodeOrder::kCalls : CodeOrder::kCallsBefore) && o.read >= CodeOrder::kFront &&
              o.read + CodeOrder::kAhead < sizeof(o.list[0]),
          "a place past its list");
  }
  o.Frame();
}

int main() {
  std::mt19937 r(5);
  // Among: against the plain question
  for (int k = 0; k < 2000000; ++k) {
    const uint64_t recent = (uint64_t(r()) << 32 | r()) & (k & 1 ? ~0ull : 0x7777777777777777ull);
    const uint32_t site = 1 + r() % 15;
    bool there = false;
    for (int j = 0; j < 12; ++j)
      there |= (recent >> (4 * j) & 15) == site;
    if (CodeOrder::Among(recent, site) != there) {
      Check(false, "Among");
      break;
    }
  }
  // a frame of passes: target, viewport, depth, viewport, clear, ... resolve
  auto pass = [&](Frame &f) {
    static const Frame kinds[] = {{1, 4, 2, 4, 6}, {1, 4, 4}, {2, 4, 6}, {1, 4, 2}, {5, 1, 4, 2, 4, 6, 5}};
    const Frame &k = kinds[r() % 5];
    f.insert(f.end(), k.begin(), k.end());
    for (uint32_t n = 1 + r() % 3; n; --n)
      f.push_back(7);
    if (r() % 3 == 0)
      f.push_back(8);
  };
  for (const double change : {0.0, 0.02, 0.1, 0.3}) {
    static CodeOrder o;
    o = {};
    Count n;
    for (int scene = 0; scene < 40; ++scene) {
      std::vector<Frame> passes(4 + r() % 12);
      for (Frame &p : passes)
        pass(p);
      for (int f = 0; f < 60; ++f) {
        Frame frame;
        for (Frame &p : passes) {
          const double x = double(r()) / 4294967296.0;
          if (x < change / 2)
            continue;  // (the pass is left out)
          if (x > 1 - change / 2)
            pass(frame);  // (another before it)
          frame.insert(frame.end(), p.begin(), p.end());
        }
        frame.push_back(9);
        Play(o, frame, n, f > 0);
      }
    }
    std::printf("code_ahead_test: %.1f %% of the code asked for was named by the call before\n", 100.0 * double(n.told) / double(n.later));
    std::printf("code_ahead_test: %2.0f %% of the passes change: %zu calls, %zu with their code gone, %.1f %% of those asked for in time (%.1f %% are a frame's first call); %.2f asks a call\n",
                change * 100, n.calls, n.cold, 100.0 * double(n.in_time) / double(n.cold), 100.0 * double(n.first) / double(n.cold), double(n.asked) / double(n.calls));
    Check(change > 0 || n.told == n.later, "frames that repeat: whose code is asked for was named by the call before");
    Check(change > 0 || n.in_time + n.first == n.cold, "frames that repeat: all in time but the first call");
    Check(change > 0.1 || n.in_time > n.cold * 70 / 100, "frames that change a little: seven of ten in time");
  }
  // host slice 5: tiled frames, the row of another length each frame (what is drawn changes)
  for (const bool fold : {false, true}) {
    static CodeOrder o;
    o = {};
    o.fold = fold;
    Tiled n;
    for (int f = 0; f < 400; ++f) {
      Frame frame = {1, 4, 2, 4, 6, 7, 1, 4, 4, 6, 7, 1, 2, 4, 6};
      frame.insert(frame.end(), 500 + r() % 200, 5);
      const size_t row_end = frame.size();
      for (const uint32_t site : {7, 7, 1, 4, 2, 6, 7, 1, 4, 8, 7, 3, 9})
        frame.push_back(site);
      PlayTiled(o, frame, row_end, n, f > 0);
    }
    std::printf("code_ahead_test: a tiled frame, rows %s: %zu steps, %zu find their place, %zu folded; of %zu calls behind the row %zu asked for\n",
                fold ? "as one call" : "as they come", n.steps, n.kept, n.folded, n.behind, n.behind_asked);
    Check(!fold || (n.kept == n.steps && n.behind_asked == n.behind), "a tiled frame keeps its place, and what follows is asked for");
    Check(fold || (n.folded == 0 && n.kept < n.steps / 2), "the off half is as it was");
  }
  // anything at all: more calls than a list holds, frames without any
  static CodeOrder o;
  Count n;
  for (int f = 0; f < 3000; ++f) {
    Frame frame(r() % 3 ? r() % 40 : r() % 2500);
    o.fold = f / 100 % 3 != 0;  // (the A/B's halves change it between frames)
    for (uint32_t &s : frame)
      s = 1 + r() % 9;
    Play(o, frame, n, false);
  }
  std::printf("code_ahead_test: %s\n", g_bad ? "FAILED" : "OK");
  return g_bad ? 1 : 0;
}
