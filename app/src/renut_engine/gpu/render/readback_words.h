/**
 * @file    renut_engine/gpu/render/readback_words.h
 * @brief   banjo-nx (2026-12-29): what the GPU made written into guest memory at a frame's end (draw.cpp CompleteMemExportsLocked and
 *          CompleteLevelReadbacksLocked), each byte read once.
 *
 * tools/tests/readback_words_test.py compares both with the word at a time forms.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#include "renut_engine/gpu/render/untile_row.h"

namespace renut::gpu {

// A memory export's window: the words that the GPU changed from the window's seed 'was' written to 'guest', the others left as the CPU has them now
// (port 408), and with kKeep all of the GPU's bytes written to 'held' as well. Answers the bytes written to 'guest'.
template <bool kKeep>
inline uint32_t WriteChangedWords(uint8_t *guest, const uint8_t *gpu, const uint8_t *was, uint8_t *held, uint32_t size) {
  uint32_t written = 0;
#if defined(__aarch64__)
  for (; size >= 64; size -= 64, guest += 64, gpu += 64, was += 64) {
    const uint32x4_t g0 = vld1q_u32(reinterpret_cast<const uint32_t *>(gpu)), g1 = vld1q_u32(reinterpret_cast<const uint32_t *>(gpu + 16)),
                     g2 = vld1q_u32(reinterpret_cast<const uint32_t *>(gpu + 32)), g3 = vld1q_u32(reinterpret_cast<const uint32_t *>(gpu + 48));
    const uint32x4_t s0 = vceqq_u32(g0, vld1q_u32(reinterpret_cast<const uint32_t *>(was))),
                     s1 = vceqq_u32(g1, vld1q_u32(reinterpret_cast<const uint32_t *>(was + 16))),
                     s2 = vceqq_u32(g2, vld1q_u32(reinterpret_cast<const uint32_t *>(was + 32))),
                     s3 = vceqq_u32(g3, vld1q_u32(reinterpret_cast<const uint32_t *>(was + 48)));
    const auto put = [&](uint8_t *to) {
      vst1q_u32(reinterpret_cast<uint32_t *>(to), g0);
      vst1q_u32(reinterpret_cast<uint32_t *>(to + 16), g1);
      vst1q_u32(reinterpret_cast<uint32_t *>(to + 32), g2);
      vst1q_u32(reinterpret_cast<uint32_t *>(to + 48), g3);
    };
    if constexpr (kKeep) {
      put(held);
      held += 64;
    }
    if (!vmaxvq_u32(vorrq_u32(vorrq_u32(s0, s1), vorrq_u32(s2, s3)))) [[likely]] {  // every word another
      put(guest);
      written += 64;
    } else if (!vminvq_u32(vandq_u32(vandq_u32(s0, s1), vandq_u32(s2, s3)))) {
      uint32_t same[16];
      vst1q_u32(same, s0);
      vst1q_u32(same + 4, s1);
      vst1q_u32(same + 8, s2);
      vst1q_u32(same + 12, s3);
      for (uint32_t w = 0; w < 16; ++w) {
        if (!same[w]) {
          std::memcpy(guest + w * 4, gpu + w * 4, 4);
          written += 4;
        }
      }
    }
  }
#endif
  if constexpr (kKeep)
    std::memcpy(held, gpu, size);
  for (uint32_t at = 0; at < size; at += 4) {  // (the last bytes, when they are no whole word, together)
    const uint32_t len = size - at < 4 ? size - at : 4;
    if (std::memcmp(gpu + at, was + at, len) != 0) {
      std::memcpy(guest + at, gpu + at, len);
      written += len;
    }
  }
  return written;
}

// A resolved level of 4-byte texels, as large on the host as the guest's: byte i of four guest texels is byte from[i] of the GPU's four.
struct TexelBytes {
  uint8_t from[16];
  TexelBytes(bool swap_red_blue, uint32_t endian) {
    for (uint32_t i = 0; i < 16; ++i) {
      uint32_t c = i & 3;
      c = endian == 1 ? c ^ 1 : endian == 2 ? 3 - c : endian == 3 ? c ^ 2 : c;  // 8in16, 8in32, 16in32
      if (swap_red_blue && !(c & 1))
        c ^= 2;
      from[i] = uint8_t((i & ~3u) + c);
    }
  }
};
// A row of it: 'width' texels from 'src' to (x, y) of the level at 'guest' ('pitch' texels, 'guest_bytes' of storage: a texel past it is not
// written). Answers how many were not. Four texels from a multiple of four lie together in a tiled level (TiledRunBlocks).
inline uint32_t WriteTexelRow(uint8_t *guest, uint64_t guest_bytes, bool tiled, uint32_t pitch, uint32_t x, uint32_t y, const uint8_t *src,
                              uint32_t width, const TexelBytes &bytes) {
  const TiledRow2D row(pitch, y, 2);
  uint32_t outside = 0;
#if defined(__aarch64__)
  const uint8x16_t order = vld1q_u8(bytes.from);
#endif
  for (uint32_t done = 0; done < width;) {
    const uint32_t gx = x + done;
    const uint64_t at = tiled ? row.Offset(gx) : (uint64_t(y) * pitch + gx) * 4u;
    uint32_t n = 4 - (gx & 3);
    n = n < width - done ? n : width - done;
#if defined(__aarch64__)
    if (n == 4 && at + 16 <= guest_bytes) [[likely]] {
      vst1q_u8(guest + at, vqtbl1q_u8(vld1q_u8(src + done * 4), order));
      done += 4;
      continue;
    }
#endif
    for (uint32_t i = 0; i < n; ++i) {
      if (at + i * 4 + 4 > guest_bytes) {
        ++outside;
        continue;
      }
      for (uint32_t b = 0; b < 4; ++b)
        guest[at + i * 4 + b] = src[(done + i) * 4 + bytes.from[b]];
    }
    done += n;
  }
  return outside;
}

}  // namespace renut::gpu
