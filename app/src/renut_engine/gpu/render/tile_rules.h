/**
 * @file    gpu/render/tile_rules.h
 * @brief   Port 546 (fnxf_xiii-2, 2026-11-10; hardened): which one-tile draws keep screen coordinates
 *          (render/draw.cpp ComputeViewportSlow), and port 2273's which resolves are in a tile's coordinates (hooks/draw.cpp).
 *          Checked by tools/tests/tile_rules_test.cpp.
 *
 * A draw predicated to one tile is moved by its tile's corner when it is in the tile's own coordinates (N&B's per-tile
 * command buffers). With the viewport transform off altogether (PA_CL_VTE_CNTL bits 0-3 all 0) its positions are window
 * coordinates, which the 360 GPU's per-tile window offset already places: it is never moved.
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

// The draw's positions are window (screen) coordinates by the transform being off: one tile, not already taken as
// screen-wide, the key on, and VTE's x / y scale and offset bits all clear (other VTE bits do not matter).
constexpr bool TileWindowCoords(bool one_tile, bool screen_wide, bool key_on, uint32_t vte) {
  return one_tile && !screen_wide && key_on && (vte & 0x0Fu) == 0;
}

// Port 2273 (devilmc-nx, jetstrike94, 2026-12-30): whose coordinates a resolve's source rect is in, between BeginTiling and EndTiling.
// D3D's Resolve compares the bound targets with those BeginTiling saw (an unbound one counts as the same). The same: screen coordinates, and
// the tile's place is taken off per tile. Others (a game's own view of the EDRAM, made with XGSetSurfaceHeader): the EDRAM's, which are the
// one tile's own. Our targets hold the whole picture, so that rect has to be moved to the tile. The tile's number, or -1: nothing to move.
constexpr int32_t TileOfLocalResolve(bool tiling, bool tiling_surfaces, uint32_t predication, uint32_t tiles) {
  if (!tiling || tiling_surfaces || tiles < 2)
    return -1;
  for (uint32_t i = 0; i < tiles && i < 15; ++i)  // (a device has room for 15)
    if (predication == 3u << (i * 2))
      return int32_t(i);
  return -1;  // none, or more than one tile
}

}  // namespace renut::gpu
