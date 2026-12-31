/**
 * @file    renut_engine/gpu/render/present_source_rule.h
 * @brief   Port 2517 (FNV-NX, CypherNoodle, its FrontBufferImageLocked; 2026-12-30): how many host pixels of the front buffer's image are shown.
 *
 * An image is made at its scale code's ratio, and dynamic resolution gives a code another ratio later (render/surfaces.cpp
 * CodeForHeightLocked: it makes the code's render targets again, not the resolve destinations, which are made again when something is
 * resolved into them). A front buffer shown on without a new resolve, as a loading screen does, was then measured with the new ratio:
 * the picture jumped to a part of itself, or got a border. The image's own size tells. tools/tests/present_source_rule_test.py.
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

// The host pixels of 'edge' guest pixels of a front buffer that is 'guest' pixels wide (or high). 'image': the host image's own size;
// 'padded': it may be larger than the picture (a texture the game wrote, made of whole blocks). 'scaled_edge', 'scaled_guest': edge and
// guest at the ratio the code has now, right whenever the image was made with it.
constexpr uint32_t PresentSourceSize(uint32_t edge, uint32_t guest, uint32_t image, bool padded, uint32_t scaled_edge, uint32_t scaled_guest) {
  if (padded || !guest || !image || image == scaled_guest)
    return scaled_edge;
  if (edge >= guest)
    return image;
  const uint32_t size = uint32_t((uint64_t(edge) * image + guest / 2) / guest);  // to the nearest, as RenderScale::Coord
  return size ? size : 1u;
}

}  // namespace renut::gpu
