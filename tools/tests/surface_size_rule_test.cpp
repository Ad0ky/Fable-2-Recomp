// Port 2452 (gpu/render/surface_size_rule.h): the sizes a surface header may say, and those that are no render target's.
//   clang++ -std=c++20 -I app/src tools/tests/surface_size_rule_test.cpp -o surface_size_rule_test && ./surface_size_rule_test
#include <cstdio>
#include <random>

#include "renut_engine/gpu/render/surface_size_rule.h"

int main() {
  using renut::gpu::SurfaceSizeIsNoTargets;
  int bad = 0;
  const auto check = [&](bool ok, const char *what, unsigned w, unsigned h, unsigned info) {
    if (!ok && bad++ < 8)
      std::printf("  %s: %ux%u, surface info %08X\n", what, w, h, info);
  };
  // Every size a target can have, with the pitch D3D gives it (tiles of 80 samples: 40 pixels with four samples), MSAA and other bits set.
  for (unsigned align : {80u, 40u, 160u})
    for (unsigned w = 1; w <= 8192; w += w < 64 ? 1 : 37)
      for (unsigned h : {1u, 16u, 256u, 720u, 1080u, 1440u, 2048u, 4096u, 8192u}) {
        const unsigned pitch = (w + align - 1) / align * align, info = pitch | (w % 3) << 16 | 0x40000000u;
        check(!SurfaceSizeIsNoTargets(w, h, info), "a target refused", w, h, info);
      }
  for (unsigned h : {720u, 2048u})
    check(!SurfaceSizeIsNoTargets(4000, h, 0), "one that has no pitch refused", 4000, h, 0);
  check(!SurfaceSizeIsNoTargets(1280, 720, 640), "an ordinary size refused for its pitch", 1280, 720, 640);
  // The peer's three, with the pitch of the frame around them and with any other.
  const unsigned odd[][2] = {{6234, 3213}, {4352, 7292}, {3983, 2622}, {8193, 1}, {1, 8193}};
  for (const auto &s : odd)
    for (unsigned pitch : {80u, 1280u, 1360u, 16000u})
      check(SurfaceSizeIsNoTargets(s[0], s[1], pitch), "taken for a target", s[0], s[1], pitch);
  // Headers of random words: how many still make a target of more than 2 Mi pixels.
  std::mt19937 rng(3);
  unsigned large = 0, before = 0;
  for (int i = 0; i < 1000000; ++i) {
    const unsigned size = rng(), info = rng(), w = (size >> 18 & 0x3FFF) + 1, h = (size >> 3 & 0x7FFF) + 1;
    if (w <= 8192 && h <= 8192 && w * h > 2048 * 1024) {
      ++before;
      large += !SurfaceSizeIsNoTargets(w, h, info);
    }
  }
  std::printf("of %u random headers with a possible size over 2 Mi pixels %u are taken\n", before, large);
  if (before < 50000 || large * 50 > before)
    ++bad;
  std::puts(bad ? "surface_size_rule_test: FAILED" : "surface_size_rule_test: ALL OK");
  return bad != 0;
}
