/**
 * @file    renut_engine/gpu/render/padded_resolve_rule.h
 * @brief   Port 2438 (DRVSF-NX, YottaImoto, 2026-12-22; reworked: the peer compared only format and size): a colour resolve padded
 *          to 8 texels, read through a header of the exact size.
 *
 * The 360 resolves in steps of 8 pixels, so a game with a 68x44 blur level or a 1x1 luminance resolves into a 72x48 or an 8x8 texture
 * and reads the same memory through a second header of the size it wants. The texels are at the same addresses only while everything
 * the address of (x, y) is made of agrees: pitch, tiling, byte order, bytes a texel and the first page. Then the second texture is the
 * first one's top left corner.
 *
 * Fetch words as textures.cpp keeps them (native-endian; texture_layout.h has the bits). Tested by tools/tests/padded_resolve_test.py.
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

// The largest difference of an axis: what a resolve is padded to is 8 texels, a tile 32.
constexpr uint32_t kPaddedMost = 32;

// 'resolve': the destination's words, 'read': the other header's. 'alike': the two formats have the same texels (the caller's tables).
constexpr bool PaddedResolveRead(const uint32_t (&resolve)[6], const uint32_t (&read)[6], bool alike) {
  constexpr uint32_t kPitchTiled = 0xFFC00000u, kPitch = 0x7FC00000u;  // dword 0 bits 22-30, 31
  constexpr uint32_t kFormat = 0x3Fu, kStacked = 1u << 10;             // dword 1 bits 0-5, 10
  constexpr uint32_t kDimension = 0x600u, k2D = 0x200u;                // dword 5 bits 9-10
  constexpr uint32_t kMaxMip = 0x3C0u;                                 // dword 4 bits 6-9
  if (!alike || ((resolve[0] ^ read[0]) & kPitchTiled) || !(read[0] & kPitch) || ((resolve[1] ^ read[1]) & ~kFormat) ||
      (read[1] & kStacked) || (read[5] & kDimension) != k2D || (resolve[5] & kDimension) != k2D ||
      (read[4] & kMaxMip))  // its smaller levels are other memory
    return false;
  // A 2D texture's size word: width - 1 in bits 0-12, height - 1 in 13-25, and nothing above them without slices.
  if ((read[2] | resolve[2]) >> 26)
    return false;
  const uint32_t rw = resolve[2] & 0x1FFFu, rh = resolve[2] >> 13 & 0x1FFFu;
  const uint32_t w = read[2] & 0x1FFFu, h = read[2] >> 13 & 0x1FFFu;
  return (w != rw || h != rh) && rw - w < kPaddedMost && rh - h < kPaddedMost;  // (unsigned: a larger reader is far above)
}

// How many host texels of an axis are copied: what the read texture has, never past either image.
constexpr uint32_t PaddedCopySize(uint32_t wanted, uint32_t image, uint32_t source_image) {
  const uint32_t a = wanted < image ? wanted : image;
  return a < source_image ? a : source_image;
}

}  // namespace renut::gpu
