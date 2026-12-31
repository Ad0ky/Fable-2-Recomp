// Port 2279: plume_deko3d_own_depth.h against a GPU with Zcull data: a tile of four pixels, whose data (the nearest and the farthest depth the rasteriser
// saw) follows clears and rasterised depth alone, and which leaves a draw out that by them no pixel of can pass. What the console showed is in it: a draw
// whose pixel shader gives the depth, with a test that lets everything through, was held against that data the way the draws before it were.
//   clang++ -std=c++20 -O2 -I app/thirdparty/plume tools/tests/own_depth_zcull_test.cpp
#include <algorithm>
#include <cstdio>
#include <random>

#include "plume_deko3d_own_depth.h"

enum Test { kLess, kGreater, kAlways };
struct Tile {
  float depth[4] = {}, near = 0, far = 0;
  bool data = false;   // the GPU has Zcull data for it
  Test way = kLess;    // the direction the data was last used in
  int left_out = 0;

  static bool Passes(Test t, float now, float was) { return t == kAlways || (t == kLess ? now < was : now > was); }
  void Clear(float v, unsigned mask) {
    for (int i = 0; i < 4; ++i)
      if (mask >> i & 1) depth[i] = v;
    if (mask == 15) near = far = v, data = true;
    else near = std::min(near, v), far = std::max(far, v);
  }
  // 'own': the pixel shader's depths instead of the rasterised one.
  void Draw(Test t, float z, unsigned mask, bool write, const float *own) {
    if (t != kAlways) way = t;
    const Test held = own ? (t == kAlways ? way : kAlways) : t;  // (its test with the shader's depth cannot be held against the data)
    if (data && ((held == kLess && z >= far) || (held == kGreater && z <= near))) {
      ++left_out;
      return;
    }
    for (int i = 0; i < 4; ++i)
      if ((mask >> i & 1) && Passes(t, own ? own[i] : z, depth[i]) && write) depth[i] = own ? own[i] : z;
    if (write) near = std::min(near, z), far = std::max(far, z);
    if (write && mask == 15 && t == kAlways) near = far = z, data = true;  // (every pixel's: new data)
  }
};

int main() {
  std::mt19937 rng(2279);
  const auto z = [&] { return float(rng() % 9) / 8.0f; };
  int wrong = 0, without = 0, drops = 0, draws = 0, left_out = 0, left_out_right = 0, needless = 0;
  for (int run = 0; run < 40000; ++run) {
    Tile gpu[2], bare[2], right[2];  // two depth images: with the rule, without it, and without any Zcull data
    int on = 0;                     // the one bound
    plume::Deko3DOwnDepth rule;
    for (int step = 0; step < 24; ++step) {
      if (const int to = rng() % 7; to < 3) {  // other targets: none with a depth, or an image; another one's data goes
        rule.Targets(to < 2 ? &gpu[to] : nullptr);
        if (to < 2 && to != on) gpu[to].data = bare[to].data = false, on = to;
      }
      if (rng() % 8 == 0) {
        const float v = z();
        const unsigned mask = rng() % 4 ? 15 : rng() % 16;
        for (Tile *t : {&gpu[on], &bare[on], &right[on]}) t->Clear(v, mask);
        if (mask == 15) rule.Cleared();
      } else {
        const Test test = Test(rng() % 3);
        const float at = z(), own[4] = {z(), z(), z(), z()};
        const bool gives = rng() % 5 == 0, write = rng() % 4 != 0;
        const unsigned mask = rng() % 3 ? 15 : rng() % 16;
        const bool had = gpu[on].data;
        if (rule.Draw(gives && write, test == kAlways, &gpu[on])) {
          gpu[on].data = false;
          ++drops;
          needless += !had;
        }
        // (one that gives its depth and writes none has a pipeline like any other's to the rule: its test is late, by the shader's depth)
        const bool held = gives && !write && test == kAlways;
        for (Tile *t : {&gpu[on], &bare[on], &right[on]})
          if (!held) t->Draw(test, at, mask, write, gives ? own : nullptr);
        ++draws;
      }
      right[on].data = false;
      const float *const r = right[on].depth;
      wrong += !std::equal(gpu[on].depth, gpu[on].depth + 4, r);
      without += !std::equal(bare[on].depth, bare[on].depth + 4, r);
      std::copy(r, r + 4, gpu[on].depth);
      std::copy(r, r + 4, bare[on].depth);
    }
    left_out += gpu[0].left_out + gpu[1].left_out;
    left_out_right += bare[0].left_out + bare[1].left_out;
  }
  std::printf("%d draws, the data dropped %d times (%d of them with none there); wrong after a step: %d, without the rule %d; hidden tiles left out %d (%d)\n",
              draws, drops, needless, wrong, without, left_out, left_out_right);
  const bool ok = !wrong && without > 1000 && left_out > left_out_right * 6 / 10 && needless * 100ll < drops * 53ll;  // (and no more goes than has to)
  std::puts(ok ? "own_depth_zcull_test: ok" : "own_depth_zcull_test: FAILED");
  return !ok;
}
