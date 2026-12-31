/**
 * @file    gpu/render/edram_word.h
 * @brief   The 32-bit words of the EDRAM's colour and depth formats, as the CPU makes and reads them: what a clear through one view
 *          of the memory leaves for another. asura-nx's (out of render/draw.cpp with port 2270, 2026-12-30, unchanged), and the
 *          depth's way back. No other header needed but edram_depth_word.h (tools/tests/edram_word_test.cpp).
 */
#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#include "renut_engine/gpu/render/edram_depth_word.h"

namespace renut::gpu {

// RB_COLOR_INFO's format (bits 16-19): which of the 32-bit layouts below it is, -1 none of them.
constexpr int Edram32KindOf(uint32_t color_info) {
  const uint32_t format = (color_info >> 16) & 0xFu;
  if (format == 0u || format == 1u)
    return 0;  // 8_8_8_8 / 8_8_8_8_GAMMA
  if (format == 2u || format == 10u)
    return 2;  // 2_10_10_10 / 2_10_10_10_AS_16_16_16_16
  if (format == 3u || format == 12u)
    return 3;  // 2_10_10_10_FLOAT (7e3) / 2_10_10_10_FLOAT_AS_16_16_16_16
  return -1;
}

inline uint32_t Encode7e3Channel(float value) {
  const float v = std::clamp(value, 0.0f, 31.875f);
  if (!(v >= 0.25f))
    return uint32_t(std::floor(v * 512.0f + 0.5f)) & 0x3FFu;
  const uint32_t u = std::bit_cast<uint32_t>(v);
  return std::min(((u + 0x8000u) - (124u << 23u)) >> 16u, 1023u);
}

inline float Decode7e3Channel(uint32_t f10) {
  const uint32_t e = (f10 >> 7u) & 7u;
  const uint32_t m = f10 & 0x7Fu;
  if (e == 0u)
    return float(m) * (1.0f / 512.0f);
  const uint32_t u = ((e + 124u) << 23u) | (m << 16u);
  return std::bit_cast<float>(u);
}

inline uint32_t PackEdram32(int kind, const float c[4]) {
  if (kind == 0) {
    const uint32_t r =
        uint32_t(std::round(std::clamp(c[0], 0.0f, 1.0f) * 255.0f)) & 0xFFu;
    const uint32_t g =
        uint32_t(std::round(std::clamp(c[1], 0.0f, 1.0f) * 255.0f)) & 0xFFu;
    const uint32_t b =
        uint32_t(std::round(std::clamp(c[2], 0.0f, 1.0f) * 255.0f)) & 0xFFu;
    const uint32_t a =
        uint32_t(std::round(std::clamp(c[3], 0.0f, 1.0f) * 255.0f)) & 0xFFu;
    return r | (g << 8u) | (b << 16u) | (a << 24u);
  }
  if (kind == 2) {
    const uint32_t r =
        uint32_t(std::round(std::clamp(c[0], 0.0f, 1.0f) * 1023.0f)) & 0x3FFu;
    const uint32_t g =
        uint32_t(std::round(std::clamp(c[1], 0.0f, 1.0f) * 1023.0f)) & 0x3FFu;
    const uint32_t b =
        uint32_t(std::round(std::clamp(c[2], 0.0f, 1.0f) * 1023.0f)) & 0x3FFu;
    const uint32_t a =
        uint32_t(std::round(std::clamp(c[3], 0.0f, 1.0f) * 3.0f)) & 3u;
    return r | (g << 10u) | (b << 20u) | (a << 30u);
  }
  const uint32_t r = Encode7e3Channel(c[0]);
  const uint32_t g = Encode7e3Channel(c[1]);
  const uint32_t b = Encode7e3Channel(c[2]);
  const uint32_t a =
      uint32_t(std::round(std::clamp(c[3], 0.0f, 1.0f) * 3.0f)) & 3u;
  return r | (g << 10u) | (b << 20u) | (a << 30u);
}

inline void UnpackEdram32(int kind, uint32_t word, float out[4]) {
  if (kind == 0) {
    out[0] = float(word & 0xFFu) / 255.0f;
    out[1] = float((word >> 8u) & 0xFFu) / 255.0f;
    out[2] = float((word >> 16u) & 0xFFu) / 255.0f;
    out[3] = float((word >> 24u) & 0xFFu) / 255.0f;
  } else if (kind == 2) {
    out[0] = float(word & 0x3FFu) / 1023.0f;
    out[1] = float((word >> 10u) & 0x3FFu) / 1023.0f;
    out[2] = float((word >> 20u) & 0x3FFu) / 1023.0f;
    out[3] = float((word >> 30u) & 3u) / 3.0f;
  } else {
    out[0] = Decode7e3Channel(word & 0x3FFu);
    out[1] = Decode7e3Channel((word >> 10u) & 0x3FFu);
    out[2] = Decode7e3Channel((word >> 20u) & 0x3FFu);
    out[3] = float((word >> 30u) & 3u) / 3.0f;
  }
}

// A depth as the upper 24 bits of its word, D24FS8's (20e4 float) or D24S8's, and back.
inline uint32_t PackEdramDepth24(bool is_float, float depth) {
  if (!is_float)
    return EncodeUnorm24(depth);  // port 1062 (clos2-nx, edram_depth_word.h): 1.0 is 0xFFFFFF, not 2^24
  const float d = std::clamp(depth, 0.0f, 1.99999988f);
  if (d < 6.103515625e-5f)
    return uint32_t(d * 17179869184.0f);
  const uint32_t bits = std::bit_cast<uint32_t>(d);
  return (((bits >> 23u) - 112u) << 20u) | ((bits >> 3u) & 0xFFFFFu);
}
inline float UnpackEdramDepth24(bool is_float, uint32_t depth24) {
  depth24 &= 0xFFFFFFu;
  if (!is_float)
    return float(double(depth24) / 16777215.0);
  const uint32_t exponent = depth24 >> 20u, mantissa = depth24 & 0xFFFFFu;
  if (!exponent)
    return float(mantissa) * (1.0f / 17179869184.0f);
  return std::bit_cast<float>(((exponent + 112u) << 23u) | (mantissa << 3u));
}

}  // namespace renut::gpu
