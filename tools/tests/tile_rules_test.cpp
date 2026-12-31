// Port 546 (fnxf_xiii-2): app/src/renut_engine/gpu/render/tile_rules.h, a one-tile draw with the transform off.
//  - One tile, the key on, VTE bits 0-3 all 0: screen coordinates (whatever VTE's z or format bits hold).
//  - Any of x / y scale / offset on: not by this rule (the viewport rules decide).
//  - Not one tile, already screen-wide, or the key off: not by this rule.
// Port 2273 (devilmc-nx): TileOfLocalResolve, the tile whose own coordinates a resolve's rect is in.
//
// Build: clang++ -std=c++20 -O2 -static -I app/src tools/tests/tile_rules_test.cpp -o trt && ./trt (exit 0: all pass)
#include "renut_engine/gpu/render/tile_rules.h"

#include <cstdio>
#include <initializer_list>

using renut::gpu::TileOfLocalResolve;
using renut::gpu::TileWindowCoords;

namespace {

int failures = 0;

void Check(bool ok, const char *what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++failures;
  }
}

}  // namespace

int main() {
  Check(TileWindowCoords(true, false, true, 0x00), "transform off: screen coordinates");
  Check(TileWindowCoords(true, false, true, 0x30 | 0x100 | 0x200), "z bits and the format bits do not matter");
  bool any_on = true;
  for (uint32_t bits = 1; bits < 16; ++bits)
    any_on = any_on && !TileWindowCoords(true, false, true, bits);
  Check(any_on, "any of x / y scale or offset on: not by this rule");
  Check(!TileWindowCoords(false, false, true, 0), "not one tile");
  Check(!TileWindowCoords(true, true, true, 0), "already screen-wide");
  Check(!TileWindowCoords(true, false, false, 0), "the key off");
  // Port 2273: a resolve in a tile's own coordinates.
  bool each = true, else_none = true;
  for (uint32_t tiles = 0; tiles < 18; ++tiles)
    for (uint32_t i = 0; i < 16; ++i)
      each = each && TileOfLocalResolve(true, false, 3u << (i * 2), tiles) == (tiles >= 2 && i < tiles && i < 15 ? int32_t(i) : -1);
  Check(each, "one tile's predication: that tile, where there are two or more");
  for (uint32_t mask : {0u, ~0u, 1u, 2u, 0xFu, 0x33u, 6u, 3u << 30 | 3u})
    else_none = else_none && TileOfLocalResolve(true, false, mask, 15) == -1;
  Check(else_none, "none, all, half of one or two tiles: left alone");
  Check(TileOfLocalResolve(true, true, 0xC, 2) == -1, "through BeginTiling's own targets: screen coordinates");
  Check(TileOfLocalResolve(false, false, 0xC, 2) == -1, "not between BeginTiling and EndTiling");
  if (failures) {
    std::printf("tile_rules: %d failed\n", failures);
    return 1;
  }
  std::printf("tile_rules: all pass\n");
  return 0;
}
