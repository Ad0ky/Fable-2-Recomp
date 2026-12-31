/**
 * @file    gpu/render/drawn_box_rule.h
 * @brief   banjo-nx (2026-12-30, GPU time; banjo_gpu4_ui_depth_corners): the pixels a draw of a few vertices can touch at most
 *          (render/draw.cpp UiDepthByCornersLocked). Checked by tools/tests/ui_depth_corners_test.py.
 *
 * Every vertex in front of the eye (w above 0, its rounding taken off): what is drawn of the triangles then lies inside the bounds of
 * the corners' places on the screen, in any order they are joined, and clipping only takes away from it. A corner's place is known
 * to within the bounds its position's program gives (render/draw_cover_rule.h); two pixels all around are more than the roundings of the
 * viewport and of the GPU's 1/256 steps.
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "renut_engine/gpu/render/draw_cover_rule.h"

namespace renut::gpu {

// Host pixels: columns x0 to x1 - 1, rows y0 to y1 - 1. None: x1 <= x0 or y1 <= y0.
struct DrawnBox {
  int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// Between which values a / w lies; false: w may be 0 or less, or one of them is not known.
inline bool DrawnQuotient(const CoverValue &a, const CoverValue &w, double &lo, double &hi) {
  if (!std::isfinite(a.v) || !std::isfinite(a.err) || !std::isfinite(w.v) || !std::isfinite(w.err))
    return false;
  const double a0 = double(a.v) - a.err, a1 = double(a.v) + a.err, w0 = double(w.v) - w.err, w1 = double(w.v) + w.err;
  if (!(w0 > 0.0))
    return false;
  lo = std::min(a0 / w0, a0 / w1);
  hi = std::max(a1 / w0, a1 / w1);
  return true;
}

// The box of 'count' vertices (positions as EvalPosition gives them), cut to the view's scissor and target. False: a vertex behind the eye
// or not known.
inline bool DrawnBoxOf(const CoverVertex *v, uint32_t count, const CoverView &view, DrawnBox &box) {
  if (!count || (view.screen_space && (!(view.guest[0] > 0.0f) || !(view.guest[1] > 0.0f))))
    return false;
  double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
  for (uint32_t i = 0; i < count; ++i)
    for (int k = 0; k < 2; ++k) {
      double q0, q1;
      if (!DrawnQuotient(v[i].p[k], v[i].p[3], q0, q1))
        return false;
      // (as CoverHostPixel: the place is 'at' plus 'unit' times the quotient)
      double unit, at;
      if (view.screen_space) {
        const double size = k ? view.height : view.width;
        unit = double(view.scale[k]) * size / view.guest[k];
        at = double(k ? view.y : view.x) + double(view.offset[k]) * size / view.guest[k];
      } else {
        unit = k ? -0.5 * view.height : 0.5 * view.width;
        at = k ? view.y + 0.5 * view.height : view.x + 0.5 * view.width;
      }
      lo[k] = std::min({lo[k], at + unit * q0, at + unit * q1});
      hi[k] = std::max({hi[k], at + unit * q0, at + unit * q1});
    }
  int32_t from[2], to[2];
  for (int k = 0; k < 2; ++k) {
    if (!std::isfinite(lo[k]) || !std::isfinite(hi[k]))
      return false;
    // (far out a float's own steps are larger than a pixel)
    const double first = std::floor(lo[k] - std::fabs(lo[k]) * 1e-5) - 2.0, last = std::ceil(hi[k] + std::fabs(hi[k]) * 1e-5) + 2.0;
    from[k] = int32_t(std::clamp(first, -1e9, 1e9));
    to[k] = int32_t(std::clamp(last, -1e9, 1e9));
  }
  box.x0 = std::max({from[0], view.scissor[0], 0});
  box.y0 = std::max({from[1], view.scissor[1], 0});
  box.x1 = std::min({to[0], view.scissor[2], view.target[0]});
  box.y1 = std::min({to[1], view.scissor[3], view.target[1]});
  return true;
}

}  // namespace renut::gpu
