// Port 2320 (LP3-nx's lp3_renut_resolve_copies bit 2, DI-nx's di_renut_resolve_copies; ramonDias07, 2026-12-30): when a resolve about to be
// made writes every texel its destination has, so that what the destination held before needs no drawing out first. Header-only, no
// renderer types (tools/tests/overwritten_resolve_test.cpp).
#pragma once

#include <cstdint>

namespace renut::gpu {

struct ResolveCover {
  uint32_t width, height;             // the target
  uint32_t dest_width, dest_height;   // the destination's level 0
  int32_t x1, y1, x2, y2;             // the source rect as the game gave it (none: the destination's size from 0, 0)
  int32_t dest_x, dest_y;             // where it goes
  uint32_t level, slice;              // of the destination
  bool plain;                         // a 2D texture of one level and one slice
  bool written;                       // its own image was written before (should the resolve fail, it shows that, never memory nothing wrote)
  bool possible;                      // the resolve can be drawn into it (ResolveCopyPossible)
};
// The rect is cut to the target and to the destination first (render/draw.cpp ResolveFitLocked): what lies outside is not written.
constexpr bool OverwritesWhole(const ResolveCover &r) {
  if (!r.plain || !r.written || !r.possible || r.level || r.slice || r.dest_x > 0 || r.dest_y > 0 || !r.dest_width || !r.dest_height)
    return false;
  const auto inside = [](int32_t v, uint32_t end) { return v < 0 ? int64_t(0) : v < int64_t(end) ? int64_t(v) : int64_t(end); };
  return inside(r.x2, r.width) - inside(r.x1, r.width) >= int64_t(r.dest_width) &&
         inside(r.y2, r.height) - inside(r.y1, r.height) >= int64_t(r.dest_height);
}

}  // namespace renut::gpu
