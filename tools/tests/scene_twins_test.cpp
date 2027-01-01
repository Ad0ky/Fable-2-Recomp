// fable2-nx (2027-01-01): plume_deko3d_scene_twins_rules.h against a small GPU that runs a scene's draws in order, three frames behind the CPU.
//   g++ -std=c++20 -Iapp/thirdparty/plume tools/tests/scene_twins_test.cpp -o t && ./t
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <deque>
#include <random>
#include <vector>
#include "plume_deko3d_scene_twins_rules.h"
using T = plume::Deko3DSceneTwins;
int main() {
  std::mt19937 rng(7);
  std::vector<uint64_t> mem(T::kScenes * T::kCounts * 2);
  T::unwritten(mem.data(), T::kScenes * T::kCounts);
  T t;
  std::deque<std::vector<std::function<void()>>> gpu;
  uint64_t samples = 0, left_out = 0, could = 0, wrong = 0, alone = 0;
  for (uint32_t frame = 0; frame < 4000; ++frame) {
    std::vector<std::function<void()>> list;
    const uint32_t scene = frame % 255 + 1, n = frame % 97 == 0 ? T::kMax + 50 : rng() % 300;
    std::vector<uint32_t> shows(n);
    uint64_t drawn = 0, last = ~uint64_t(0);
    const bool no_depth = rng() % 40 == 0;
    for (uint32_t k = 0; k < n && !no_depth; ++k) {
      shows[k] = rng() % 3 ? 0 : rng() % 1000;
      if (rng() % 8 == 0) {  // something else between two
        const uint32_t more = rng() % 50;
        ++drawn;
        list.push_back([&, more] { samples += more; });
      }
      if (rng() % 200 == 0)  // not told of
        continue;
      const uint32_t parts = rng() % 50 == 0 ? 2 : 1, tag = T::Tag(scene, false, k + 1);
      for (uint32_t part = 0; part < parts; ++part) {
        if (t.begin(tag)) {
          T::unwritten(&mem[t.place(0) / 8], t.used[t.row]);
          t.used[t.row] = 0;
          last = ~uint64_t(0);
        }
        ++drawn;
        bool take = true;
        const int32_t first = t.depth(tag, last + 1 == drawn, take);
        const uint32_t s = part == 0 && parts == 2 ? 0 : shows[k];  // (its second part shows something, maybe)
        if (first >= 0) {
          uint64_t *const a = &mem[t.place(uint32_t(first)) / 8], *const b = &mem[t.place(uint32_t(first) + 1) / 8];
          if (take)
            list.push_back([&, a] { *a = samples; });
          list.push_back([&, b, s] { samples += s; *b = samples; });
          last = drawn;
        } else {
          list.push_back([&, s] { samples += s; });
        }
      }
    }
    for (uint32_t k = 0; k < n; ++k) {
      const int32_t first = t.picture(T::Tag(scene, true, k + 1));
      const uint32_t s = shows[k];
      if (first < 0) {
        ++alone;
        continue;
      }
      const uint64_t *const a = &mem[t.place(uint32_t(first)) / 8];
      list.push_back([&, a, s] {
        const bool draw = a[0] != a[2];
        could += !s;
        left_out += !draw;
        wrong += !draw && s;
        samples += draw ? s : 0;
      });
    }
    gpu.push_back(std::move(list));
    if (gpu.size() > 3) {
      for (auto &f : gpu.front()) f();
      gpu.pop_front();
    }
  }
  std::printf("left out %llu of %llu that show nothing, wrong %llu, without counts %llu\n", (unsigned long long)left_out, (unsigned long long)could,
              (unsigned long long)wrong, (unsigned long long)alone);
  return wrong || left_out * 100 < could * 99;
}
