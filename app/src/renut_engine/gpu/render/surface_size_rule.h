// Port 2452 (fc4-nx, Steammaker212, 2026-12-30): sizes that are no render target's. A header read after its memory was used for something else
// says anything: Far Cry 4 bound 6234x3213, 4352x7292 and 3983x2622 as a level began, and on the console a target of 562 MB was made of one, so
// that the game's own memory could not be had any more. (tools/tests/surface_size_rule_test.cpp)
#pragma once
#include <cstdint>

namespace renut::gpu {

// 'surface_info': RB_SURFACE_INFO, the pitch in bits 0-13, in pixels: the width, up to the next EDRAM tile (80 samples).
constexpr bool SurfaceSizeIsNoTargets(uint32_t width, uint32_t height, uint32_t surface_info) {
  if (width > 8192 || height > 8192)  // blur-nx (2026-11-10, port 76): wider or taller than any
    return true;
  // The peer refuses all over 4 Mi samples; a game whose tiles the renderer draws as one picture has those (1600x900 with four samples). So: more
  // pixels than the EDRAM holds at 32 bits with room to spare, and a pitch that belongs to another width.
  if (uint64_t(width) * height <= 2048u * 1024u)
    return false;
  const uint32_t pitch = surface_info & 0x3FFF;
  return pitch && (pitch < width || pitch > width + 160);
}

}  // namespace renut::gpu
