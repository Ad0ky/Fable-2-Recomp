/**
 * @file    renut_engine/gpu/render/depth_samples_rule.h
 * @brief   Port 2631 (fnxf_xiii-2, recomp-nx, its fnxf_xiii_2_msaa_depth_view of 2026-11-20; reworked 2026-12-30): a single-sampled depth view
 *          whose pixels are the samples of a multisampled depth target over the same EDRAM.
 *
 * The console keeps a pixel's samples side by side in the EDRAM: at 2x one above the other, at 4x two by two. So a surface without
 * multisampling at the same base tile, with as many tiles a row, reads them as pixels: Final Fantasy XIII-2 draws its scene at 2x into 640x720
 * and resolves the depth through a 640x1440 view that it never draws into, for its linear depth. Here every view has a target of its own; that
 * one was empty, and the effects' depth tests, the depth of field and the bloom read nothing (the peer's console).
 *
 * The rules alone, without a project header: tools/tests/depth_samples_rule_test.py checks them, and the shader's own text, against a model of
 * the EDRAM's tiles.
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

// 'msaa' of RB_SURFACE_INFO: 1 is 2x (1 by 2 samples a pixel), 2 is 4x (2 by 2).
constexpr uint32_t SamplesAcross(uint32_t msaa) { return msaa == 2 ? 2u : 1u; }

// Whether a view without multisampling ('view_pitch' pixels a row) has the tiles of a target of 'msaa' where its samples lie: the same base, as many
// tiles of 80 samples a row. (A base past the EDRAM's 2,048 tiles or a pitch of 0 is no view.)
constexpr bool DepthViewOverSamples(uint32_t view_base, uint32_t view_pitch, uint32_t base, uint32_t pitch, uint32_t msaa) {
  return (msaa == 1 || msaa == 2) && view_base == base && base < 2048 && view_pitch != 0 && pitch != 0 && view_pitch <= 0x3FFF &&
         pitch <= 0x3FFF && (view_pitch + 79) / 80 == (pitch * SamplesAcross(msaa) + 79) / 80;
}

// Whether a rectangle of the view (its pixels) lies within the samples of a target of 'width' x 'height' pixels.
constexpr bool SamplesHoldRect(int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t width, uint32_t height, uint32_t msaa) {
  return x1 >= 0 && y1 >= 0 && x2 > x1 && y2 > y1 && uint64_t(uint32_t(x2)) <= uint64_t(width) * SamplesAcross(msaa) &&
         uint64_t(uint32_t(y2)) <= uint64_t(height) * 2;
}

// Whether the EDRAM holds the target's pixels and not the view's: written at all, and later than anything written through the view.
// 'writes': how many, 'order': the last one's place among all targets' writes.
constexpr bool SamplesAreNewer(uint64_t view_writes, uint64_t view_order, uint64_t writes, uint64_t order) {
  return writes != 0 && (view_writes == 0 || order > view_order);
}

}  // namespace renut::gpu
