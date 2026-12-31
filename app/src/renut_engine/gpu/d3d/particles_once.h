/**
 * @file    gpu/d3d/particles_once.h
 * @brief   The game's particles drawn once over all tiles instead of once per tile (banjo_gpu2_particles_once, A/B 4330).
 *
 * sub_821F9DC8 draws a particle system's points (the ring buffer's two parts, A and B) once for every tile while the scene is
 * tiled: for each tile the pixel shader's constant c194 is set to (0, the tile's first row, 0, 0), the draws are predicated to the
 * tile, A and B are drawn. The host's target holds all tiles, so each point goes through the vertex and the geometry shader once
 * per tile (two in N&B) and its pixels are cut to one of them.
 *
 * Why one draw with all tiles' predication leaves the same picture:
 *  - Nothing but c194 and the predication changes between the loop's turns (the _verify key compares the device's words).
 *  - A draw in one tile whose viewport is larger than the tile-sized surface keeps its viewport and its scissor is cut to the
 *    tile's rect (render/draw.cpp ComputeViewportSlow, "screen_wide"); one in all tiles has the same viewport and the uncut
 *    scissor. The tiles are apart and cover the target, and rects that share an edge share it in host pixels (RenderScale::Coord):
 *    every pixel is drawn by exactly one of the per-tile copies, and by the one draw.
 *  - A pixel gets A and then B either way: nothing else is drawn between them, and the other tile's copies do not reach it.
 *  - The one input of the shaders that differs is the pixel shader's place in the tile (gl_FragCoord less the tile's corner) and
 *    c194. A shader of the list below reads neither ('place' false), or only as abs(place) + c194 ('place' true): the pixel's place
 *    in the screen, either as place + 0 or as (place - row) + row. Both are the same float: place is at least 'row' in a pixel of
 *    that tile, both are multiples of place's last bit, so the difference is exact and so is the sum. That holds only when the
 *    tile's first row is a whole host row and the scale is at most 1 (else the place of the first row's centre, (k + 0.5) / scale
 *    - 0.5, is above the tile's corner and abs() folds it), and, for the derivatives over 2x2 pixels, when that host row is even.
 *    No vertex shader reads the corner.
 * tools/tests/particles_once_test.py runs these rules against a model of the per-tile way, and reads the listed shaders' text.
 */
#pragma once

#include <cstdint>
#include <string>

namespace renut::gpu::particles_once {

struct PixelShader {
  uint64_t hash;
  bool place;  // reads its place in the tile, as abs(place) + c194 and in no other way
};
// Every pixel shader of the game that reads the point coordinate and either has no gl_FragCoord and no c194 in it or has both in that
// one form (of 4,916 shaders; 2,114 others read the point coordinate beside gl_FragCoord for something else). Ascending.
inline constexpr PixelShader kPixelShaders[] = {
    {0x14739CBD05CE00F9ull, false}, {0x1F0C645547B69DA0ull, true},  {0x259A13A4BD596E4Dull, true},  {0x266DFE5A3729A920ull, true},
    {0x273D8D62E37F654Eull, false}, {0x2D06D48B239EB5ACull, true},  {0x3F57C422D8E421B2ull, false}, {0x6B64DE9F4E84A08Eull, false},
    {0x88F28749ACFFE238ull, false}, {0x92D9896E135CB977ull, false}, {0x9C2332CDFFD1E258ull, true},  {0x9E4E0281B1699DAAull, false},
    {0xB15CD74F00505880ull, true},  {0xB3D05D7DC001C3FDull, false}, {0xBB9AD95927F2F08Dull, true},  {0xBCCF4C70ED637E58ull, false},
    {0xC9E0B166326A86C7ull, true},  {0xD6B4E8659C9D8E72ull, false}, {0xFBCBA717256780B2ull, true},
};
inline const PixelShader *Find(uint64_t hash) {
  for (const PixelShader &s : kPixelShaders)
    if (s.hash == hash)
      return &s;
  return nullptr;
}

struct Rect {
  int32_t x1, y1, x2, y2;
};
constexpr uint32_t kMostTiles = 8;
constexpr uint32_t AllTiles(uint32_t count) { return (1u << (2 * count)) - 1; }  // (at most kMostTiles)

// The game's own number of tiles (sub_821F99C0), which its loop runs to: from its two words.
constexpr uint32_t GameTiles(uint32_t kind, uint32_t samples) {
  if (samples != 1 && samples != 2)
    return 1;
  return samples == 2 && kind >= 2 && kind <= 4 ? 4 : 2;
}

enum Why : uint32_t {
  kOnce = 0,
  kOff,          // the A/B's off half
  kRecording,    // into a command buffer: a run may be replayed per tile
  kNotTiled,
  kOtherLoop,    // the game's loop has another number of turns than the device has tiles
  kTiles,        // the tiles are not apart, or do not cover the target
  kViewport,     // the viewport is the tile's own
  kShader,       // not of the list
  kRows,         // a shader that reads its place, and rows that do not fit it
  kFirstPart,    // the first part was drawn per tile
  kWhyCount
};

struct Ask {
  bool recording, tiling;
  uint32_t count, game_tiles;     // the device's tiles; the turns of the game's loop
  Rect tiles[kMostTiles];
  uint32_t surface_width, surface_height;  // the bound (tile-sized) surface
  uint32_t vte;                   // PA_CL_VTE_CNTL
  float x_scale, y_scale;         // the viewport's
  const PixelShader *shader;
  int32_t game_rows[kMostTiles];  // the rows the game writes into c194
  bool first_zero;                // c194 is zero in the first turn
  uint32_t numerator, denominator;  // host pixels per guest pixel
};

// The tiles are apart, begin at (0, 0) and cover everything up to their far corner.
inline bool Cover(const Rect *tiles, uint32_t count, int32_t &width, int32_t &height) {
  int64_t area = 0;
  width = height = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const Rect &r = tiles[i];
    if (r.x1 < 0 || r.y1 < 0 || r.x2 <= r.x1 || r.y2 <= r.y1)
      return false;
    for (uint32_t j = 0; j < i; ++j)
      if (r.x1 < tiles[j].x2 && tiles[j].x1 < r.x2 && r.y1 < tiles[j].y2 && tiles[j].y1 < r.y2)
        return false;
    width = width > r.x2 ? width : r.x2;
    height = height > r.y2 ? height : r.y2;
    area += int64_t(r.x2 - r.x1) * (r.y2 - r.y1);
  }
  return area == int64_t(width) * height;
}

inline Why Judge(const Ask &a) {
  if (a.recording)
    return kRecording;
  if (!a.tiling || a.count < 2 || a.count > kMostTiles)
    return kNotTiled;
  if (a.game_tiles != a.count)
    return kOtherLoop;
  int32_t width, height;
  if (!Cover(a.tiles, a.count, width, height) || int64_t(a.surface_width) > width || int64_t(a.surface_height) > height)
    return kTiles;
  // ComputeViewportSlow's 'screen_wide'.
  if ((a.vte & 0x0F) != 0x0F || !a.surface_width || !a.surface_height ||
      !(2.0f * a.x_scale > float(a.surface_width) + 0.5f || -2.0f * a.y_scale > float(a.surface_height) + 0.5f))
    return kViewport;
  if (!a.shader)
    return kShader;
  if (a.shader->place) {
    if (!a.first_zero || !a.numerator || a.numerator > a.denominator)
      return kRows;
    for (uint32_t i = 0; i < a.count; ++i) {
      const Rect &r = a.tiles[i];
      const uint64_t row = uint64_t(r.y1) * a.numerator;
      // (the game's constant moves the place down only, so every tile begins at the left edge)
      if (r.x1 != 0 || r.y1 != a.game_rows[i] || row % (2 * uint64_t(a.denominator)) != 0)
        return kRows;
    }
  }
  return kOnce;
}

// What one call of sub_821F9DC8 has decided. The first turn (predicated to tile 0) decides for each part, the later ones leave out
// the parts it took; the second part goes with the first, so that a pixel gets the first part first in either way.
struct Parts {
  bool taken[2] = {false, false};
  bool apart = false;  // the first part was drawn per tile
  uint32_t all = 0;    // the predication the first part was given
};
enum class Step : uint32_t {
  kDraw,   // as the game asks
  kTake,   // draw with 'all' tiles' predication
  kGoesOn, // draw: the first part has set it already
  kLeave,  // drawn already
};
// 'judge' is asked only for a part that may be taken.
template <class JudgeNow>
inline Step Next(Parts &p, uint32_t part, uint32_t predication, uint32_t all, JudgeNow &&judge) {
  if (predication == 3) {  // the loop's first turn
    const bool may = part == 0 || !p.apart;
    const bool take = may && judge();
    p.apart = part == 0 && !take;
    if (part == 0)
      p.taken[1] = false;
    p.taken[part] = take;
    p.all = all;
    return take ? Step::kTake : Step::kDraw;
  }
  if (part == 1 && p.taken[0] && predication == p.all) {  // the first turn, behind a first part that was taken
    p.taken[1] = true;
    return Step::kGoesOn;
  }
  return p.taken[part] ? Step::kLeave : Step::kDraw;
}

}  // namespace renut::gpu::particles_once

namespace renut::gpu {
// Before each DrawVertices of the game's per-tile loop (hooks.cpp disable_particles_draw0 and _draw1): true leaves the draw out.
bool ParticlesOnce(uint32_t part);
std::string ParticlesOnceReport();  // the 10 s report's line, empty when there were none
}  // namespace renut::gpu
