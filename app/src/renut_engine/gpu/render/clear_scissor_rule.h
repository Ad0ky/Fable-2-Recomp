/**
 * @file    gpu/render/clear_scissor_rule.h
 * @brief   Port 2178 (naughty-bear-nx 4680d612, 2026-12-20; reworked): what a clear covers while the scissor test is on
 *          (render/draw.cpp CutClearToScissor). Checked by tools/tests/clear_scissor_rule_test.cpp.
 *
 * D3DDevice_Clear and ClearF keep a clear within the viewport, and within the scissor rect while D3DRS_SCISSORTESTENABLE
 * is set (the XDK's inner clear, Katamari's sub_824F2BB8; native::Clear, d3d_native_state.cpp). The renderer's clear knew the viewport alone.
 */
#pragma once

#include <algorithm>
#include <cstdint>

namespace renut::gpu {

// The viewport (x, y, width, height) of a clear, cut to the scissor rect. True: it was cut. Whole pixels, the viewport's
// edges as ClearTargetsLocked reads them; a scissor that cuts nothing leaves the four floats bit for bit. Nothing in common: a box
// without a pixel at the corner (0 0 0.5 0.5), which clears nothing (a width of 0 would mean "no viewport", the whole
// target). A viewport that is none (no size, not a number, past any target): left alone, as before.
constexpr bool CutToScissor(float (&viewport)[4], const int32_t (&scissor)[4]) {
  constexpr float kFar = 16777216.0f;  // whole numbers to here are exact in a float; no target is near it
  const float x = viewport[0], y = viewport[1], w = viewport[2], h = viewport[3];
  if (!(w > 0.0f && h > 0.0f && w <= kFar && h <= kFar && x >= -kFar && x <= kFar && y >= -kFar && y <= kFar))
    return false;
  const int32_t left = int32_t(x), top = int32_t(y), right = int32_t(x + w), bottom = int32_t(y + h);
  if (scissor[0] <= left && scissor[1] <= top && scissor[2] >= right && scissor[3] >= bottom)
    return false;
  const int32_t x1 = std::max(left, scissor[0]), y1 = std::max(top, scissor[1]);
  const int32_t x2 = std::min(right, scissor[2]), y2 = std::min(bottom, scissor[3]);
  if (x2 <= x1 || y2 <= y1) {
    viewport[0] = viewport[1] = 0.0f;
    viewport[2] = viewport[3] = 0.5f;
    return true;
  }
  viewport[0] = float(x1);
  viewport[1] = float(y1);
  viewport[2] = float(x2 - x1);
  viewport[3] = float(y2 - y1);
  return true;
}

}  // namespace renut::gpu
