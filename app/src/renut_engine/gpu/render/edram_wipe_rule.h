/**
 * @file    gpu/render/edram_wipe_rule.h
 * @brief   The EDRAM tiles of a colour target, and which targets a clear wipes whole (render/surfaces.cpp
 *          ColorEdramWipedLocked; blur-nx's keys 218 and 220, port 76). In a header of its own since port 1439 (host code
 *          round, 2026-12-27): tools/tests/edram_wipe_rule_test.cpp compares both rules with the forms they replace.
 *          Port 2270 (devilmc-nx, 2026-12-30): the clears made last, for a target that takes one later (EdramClear, below).
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

// The EDRAM tiles of a colour target, exactly. A tile is 80x16 samples of 32 bits (40x16 of the 64-bit formats:
// 16_16_16_16, 16_16_16_16_FLOAT, 32_32_FLOAT); a pixel's samples are 2x2 at 4x and 1x2 at 2x (the SDK's EDRAM layout); a
// surface's tiles run row by row from its base tile, 'columns' a row (its pitch's), modulo the 2048 tiles.
struct EdramSpan {
  uint32_t base = 0, columns = 0, rows = 0, samples_x = 1, samples_y = 1, tile_samples_x = 80;
  constexpr uint32_t count() const { return columns * rows; }
};
// 'info' and 'color_info': RB_SURFACE_INFO and RB_COLOR_INFO; 'height': the target's, in pixels.
constexpr EdramSpan EdramSpanFor(uint32_t info, uint32_t color_info, uint32_t height) {
  EdramSpan e;
  const uint32_t msaa = (info >> 16) & 3;
  e.samples_x = msaa >= 2 ? 2 : 1;
  e.samples_y = msaa >= 1 ? 2 : 1;
  const uint32_t format = (color_info >> 16) & 0xF;
  const bool wide = format == 5 || format == 7 || format == 15;
  e.tile_samples_x = wide ? 40 : 80;
  e.base = color_info & 0xFFF;
  // (x / 80 is x / 40 / 2: one division by a constant for the two)
  e.columns = ((info & 0x3FFF) * e.samples_x + e.tile_samples_x - 1) / 40 >> (wide ? 0 : 1);
  e.rows = (height * e.samples_y + 15) / 16;
  return e;
}
constexpr bool EdramSpansIntersect(const EdramSpan &a, const EdramSpan &b) {
  return a.count() && b.count() && (((b.base - a.base) & 2047u) < a.count() || ((a.base - b.base) & 2047u) < b.count());
}
// Whether every tile of 't' is one of tile columns c0..c1 (not c1) and rows r0..r1 of 'c' (c0 < c1 <= c.columns, r0 < r1).
// By runs of tiles in a row of 'c' (rows filled whole: by the whole rows), where each tile was asked with a division.
constexpr bool EdramTilesInside(const EdramSpan &c, const EdramSpan &t, uint32_t c0, uint32_t c1, uint32_t r0, uint32_t r1) {
  const bool whole_rows = c0 == 0 && c1 == c.columns;
  uint32_t offset = (t.base - c.base) & 2047u;
  for (uint32_t left = t.count(); left;) {
    uint32_t run;
    if (whole_rows) {
      if (offset < r0 * c.columns || offset >= r1 * c.columns)
        return false;
      run = r1 * c.columns - offset;
    } else {
      const uint32_t row = offset / c.columns, column = offset - row * c.columns;
      if (row < r0 || row >= r1 || column < c0 || column >= c1)
        return false;
      run = c1 - column;
    }
    if (run > 2048u - offset)
      run = 2048u - offset;
    if (run >= left)
      return true;
    left -= run;
    offset = (offset + run) & 2047u;
  }
  return true;
}

// Port 2270 (devilmc-nx, jetstrike94; its dmc4_edram_wipe_late_targets of 2026-12-19): the clears made last, so that a target which is
// not there yet at the clear, or takes it later, finds what its EDRAM holds.
// A surface as the game made it: its tiles, and how many samples of them it shows from its corner. ('width' and 'height': the D3D
// surface's in pixels, not the host target's, which covers every tile of a tiled frame.)
struct EdramView {
  EdramSpan span;
  uint32_t samples_width = 0, samples_height = 0, pitch_samples = 0;
};
constexpr EdramView EdramViewFor(uint32_t info, uint32_t color_info, uint32_t width, uint32_t height) {
  EdramView v;
  v.span = EdramSpanFor(info, color_info, height);
  v.samples_width = width * v.span.samples_x;
  v.samples_height = height * v.span.samples_y;
  v.pitch_samples = (info & 0x3FFF) * v.span.samples_x;
  return v;
}
// A clear of 'width' x 'height' samples of 'view' from its corner, of every bit of them; 0 x 0: one that is not so (off the corner, or of
// the depth without the stencil), which only says that something was written.
struct EdramClear {
  uint64_t seq = 0;  // its place in the order of the writes (0: none)
  EdramView view;
  uint32_t width = 0, height = 0;
  uint32_t format = 0;  // RB_COLOR_INFO, or a depth surface's D3D format
  bool depth = false;
  float value[4] = {};  // the colour, or depth and stencil
};
// Whether it may have written any of the EDRAM of 't' (a tile it reaches in part counts).
constexpr bool EdramClearMeets(const EdramClear &c, const EdramSpan &t) {
  EdramSpan written = c.view.span;
  if (const uint32_t rows = (c.height + 15) / 16; c.height && rows < written.rows)
    written.rows = rows;
  return written.count() > 2048 || t.count() > 2048 || EdramSpansIntersect(written, t);
}
// Whether every sample that 't' shows is one it cleared.
constexpr bool EdramClearFills(const EdramClear &c, const EdramView &t) {
  const EdramSpan &s = c.view.span;
  if (!c.width || !c.height || !s.columns || !t.span.count() || s.count() > 2048 || t.span.count() > 2048)
    return false;
  const uint32_t across = s.columns * s.tile_samples_x, down = s.rows * 16;
  const uint32_t width = c.width < across ? c.width : across, height = c.height < down ? c.height : down;
  const uint32_t offset = (t.span.base - s.base) & 2047u;
  // The same rows of tiles: sample for sample (a surface 1024 wide leaves 16 of its last tile unused, and so does the other).
  if (t.span.columns == s.columns && t.span.tile_samples_x == s.tile_samples_x && offset % s.columns == 0)
    return t.samples_width <= width && offset / s.columns * 16 + t.samples_height <= height;
  const uint32_t c1 = width >= c.view.pitch_samples ? s.columns : width / s.tile_samples_x, r1 = height / 16;
  return c1 && r1 && EdramTilesInside(s, t.span, 0, c1, 0, r1);
}
// The clear that all of the EDRAM of 't' holds, of 'count' kept in a ring whose next place is 'next', if no write but these clears came
// since: the last one that reached any of it, when it filled it. Null: none, or not known.
constexpr const EdramClear *EdramClearHeldIn(const EdramClear *ring, uint32_t count, uint32_t next, const EdramView &t) {
  for (uint32_t i = 1; i <= count; ++i) {
    const EdramClear &c = ring[(next + count - i) % count];
    if (!c.seq)
      return nullptr;
    if (EdramClearMeets(c, t.span))
      return EdramClearFills(c, t) ? &c : nullptr;
  }
  return nullptr;
}

}  // namespace renut::gpu
