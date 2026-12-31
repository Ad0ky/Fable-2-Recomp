// Port 2274 (devilmc-nx): d3d.h's SurfaceWidth / SurfaceHeight, a guest surface's sides out of its size word. Every side a surface can have
// comes back, and one of 0, whose field the "- 1" fills, counts as 1 (also where the height's borrow has run into the width's field).
//   clang++ -std=c++23 -O2 -static -I app/src -I sdk/include tools/tests/surface_size_test.cpp -o t && ./t
#include "renut_engine/gpu/d3d/d3d.h"

#include <cstdio>

using renut::gpu::d3d::SurfaceHeight;
using renut::gpu::d3d::SurfaceWidth;

static uint32_t Word(uint32_t width, uint32_t height) { return ((height - 1) & 0x7FFF) << 3 | ((width - 1) & 0x3FFF) << 18; }

int main() {
  int bad = 0;
  for (uint32_t side = 1; side <= 8192; ++side)
    for (uint32_t other : {1u, 720u, 8192u})
      bad += SurfaceWidth(Word(side, other)) != side || SurfaceHeight(Word(side, other)) != other || SurfaceWidth(Word(other, side)) != other ||
             SurfaceHeight(Word(other, side)) != side;
  bad += SurfaceWidth(Word(128, 0)) != 128 || SurfaceHeight(Word(128, 0)) != 1;
  bad += SurfaceWidth(Word(0, 64)) != 1 || SurfaceHeight(Word(0, 64)) != 64;
  const uint32_t borrowed = (0u - 1u) << 3 | (128u - 1u) << 18;  // no mask: the height's borrow fills the width's field as well
  bad += SurfaceWidth(borrowed) != 1 || SurfaceHeight(borrowed) != 1;
  std::printf("surface_size_test: %s\n", bad ? "FAILED" : "ok");
  return bad != 0;
}
