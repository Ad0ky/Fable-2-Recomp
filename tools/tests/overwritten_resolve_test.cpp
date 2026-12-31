// Port 2320 (app/src/renut_engine/gpu/render/overwritten_resolve_rule.h): when a resolve writes every texel of its destination. Every rect and
// place in small targets and textures, trimmed as render/draw.cpp's ResolveFitLocked trims them, drawn into a grid: the rule says yes exactly
// when no texel is left over (and never for a level, a slice, a texture nothing wrote, or one the resolve cannot be drawn into).
//   clang++ -std=c++20 -O2 -static -I app/src/renut_engine/gpu tools/tests/overwritten_resolve_test.cpp -o t && ./t
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "render/overwritten_resolve_rule.h"

using namespace renut::gpu;

// The texels a resolve writes, its rect cut as ResolveFitLocked does it.
static bool Covered(const ResolveCover &r) {
  const int sw = int(r.width), sh = int(r.height), dw = int(r.dest_width), dh = int(r.dest_height);
  const int x1 = std::clamp(r.x1, 0, sw), y1 = std::clamp(r.y1, 0, sh);
  int x2 = std::clamp(r.x2, x1, sw), y2 = std::clamp(r.y2, y1, sh);
  const int dx = std::clamp(r.dest_x, 0, dw), dy = std::clamp(r.dest_y, 0, dh);
  x2 = std::min(x2, x1 + dw - dx), y2 = std::min(y2, y1 + dh - dy);
  std::vector<bool> texel(size_t(dw) * dh, false);
  for (int y = y1; y < y2; ++y)
    for (int x = x1; x < x2; ++x)
      texel[size_t(dy + y - y1) * dw + size_t(dx + x - x1)] = true;
  return std::find(texel.begin(), texel.end(), false) == texel.end();
}

int main() {
  uint64_t cases = 0, whole = 0, wrong = 0, planted = 0;
  for (int sw = 1; sw <= 4; ++sw)
    for (int sh = 1; sh <= 3; ++sh)
      for (int dw = 1; dw <= 4; ++dw)
        for (int dh = 1; dh <= 3; ++dh)
          for (int x1 = -1; x1 <= 3; ++x1)
            for (int y1 = -1; y1 <= 2; ++y1)
              for (int x2 = x1 + 1; x2 <= 5; ++x2)
                for (int y2 = y1 + 1; y2 <= 4; ++y2)
                  for (int dx = -1; dx <= 2; ++dx)
                    for (int dy = -1; dy <= 1; ++dy) {
                      const ResolveCover r{uint32_t(sw), uint32_t(sh), uint32_t(dw), uint32_t(dh), x1, y1, x2, y2, dx, dy, 0, 0, true, true, true};
                      const bool covered = Covered(r);
                      ++cases;
                      whole += covered;
                      wrong += OverwritesWhole(r) != covered;
                      planted += (x2 - x1 >= dw && y2 - y1 >= dh && dx <= 0 && dy <= 0) != covered;  // a rule that does not cut the rect
                      ResolveCover n = r;
                      n.level = 1, wrong += OverwritesWhole(n), n = r;
                      n.slice = 1, wrong += OverwritesWhole(n), n = r;
                      n.plain = false, wrong += OverwritesWhole(n), n = r;
                      n.written = false, wrong += OverwritesWhole(n), n = r;
                      n.possible = false, wrong += OverwritesWhole(n);
                    }
  std::printf("%llu resolves, %llu of them whole: %llu wrong; a rule that does not cut the rect: %llu wrong\n", (unsigned long long)cases,
              (unsigned long long)whole, (unsigned long long)wrong, (unsigned long long)planted);
  return wrong || !planted || !whole;
}
