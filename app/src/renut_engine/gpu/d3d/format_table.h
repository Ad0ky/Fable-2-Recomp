/**
 * @file    renut_engine/gpu/d3d/format_table.h
 * @brief   Port 2443 (gh3_nx, markaurel13, 2026-12-01, reworked: the game's table where it is one): D3D's table of the texture formats.
 *
 * The D3D library of a game has a table of 64 half words, one a GPU texture format: bits a texel in the low byte, and in bits 8-11 what
 * a surface of the format is in EDRAM (a depth format: 1 for float depth; a colour one: RB_COLOR_INFO's format). The hooks read it at an
 * address each port has to find. Where that is not the table (Guitar Hero III's XDK 2.0.6132 has none in reach) every size came out
 * wrong: 74 and 168 bits a texel, a depth surface of 22 MB that found no memory, sheared 1280x720 targets, and float depth cleared as
 * 24-bit integers. The same table is written out here for that case.
 *
 * Tested by tools/tests/format_table_test.py (the low bytes against render/texture_layout.cpp's table).
 */
#pragma once

#include <cstdint>

namespace renut::gpu::d3d {

constexpr uint8_t kFormatBits[64] = {
    1,  1,  8,  16, 16, 16, 32, 32, 8,  8,  16, 16, 16, 32, 32, 16,  // 0-15
    32, 32, 4,  8,  8,  64, 32, 32, 16, 32, 64, 16, 32, 64, 16, 32,  // 16-31
    64, 32, 64, 128, 32, 64, 128, 8, 16, 16, 32, 8, 8, 16, 16, 16,  // 32-47
    32, 8,  32, 4,  8,  8,  32, 32, 32, 96, 4,  4,  4,  4,  32, 32,  // 48-63
};

// What a surface of the format is in EDRAM: the numbers of the 5632 library's own table (gh3_nx's switch gave 16_16 and 16_16_16_16 one too,
// which D3D keeps for the EDRAM formats 13 and 21).
constexpr uint32_t FormatEdramWord(uint32_t format) {
  switch (format & 0x3F) {
  case 23: return 1;           // 24_8_FLOAT: float depth (24_8 is 0)
  case 62: return 1;           // 8_8_8_8_GAMMA
  case 7: case 54: return 2;   // 2_10_10_10 (54: read as 16_16_16_16)
  case 63: return 3;           // 2_10_10_10_FLOAT
  case 13: return 4;           // 16_16_EDRAM
  case 21: return 5;           // 16_16_16_16_EDRAM
  case 31: return 6;           // 16_16_FLOAT
  case 32: return 7;           // 16_16_16_16_FLOAT
  case 36: return 14;          // 32_FLOAT
  case 37: return 15;          // 32_32_FLOAT
  default: return 0;           // 8_8_8_8 and what is no target
  }
}
constexpr uint16_t FormatEntry(uint32_t format) {
  return uint16_t(FormatEdramWord(format) << 8 | kFormatBits[format & 0x3F]);
}

// Whether the 64 half words at the port's address are that table: every format's bits, and the two depth formats' word. word(i): the
// i-th, in the host's byte order.
template <class Word>
constexpr bool IsFormatTable(Word &&word) {
  for (uint32_t i = 0; i < 64; ++i)
    if ((uint32_t(word(i)) & 0xFF) != kFormatBits[i])
      return false;
  return (uint32_t(word(22)) >> 8 & 0xF) == 0 && (uint32_t(word(23)) >> 8 & 0xF) == 1;
}

// The 64 half words at a port's address where they are that table, or null: FormatEntry's then (d3d_native_state.cpp; the log says it).
const void *CheckedFormatTable(uint32_t address);
// The entry of a format, for a port's address of the table: looked at once.
template <uint32_t kAddress>
uint32_t FormatEntryAt(uint32_t format) {
  static const auto *const table = static_cast<const uint8_t *>(CheckedFormatTable(kAddress));
  if (!table)
    return FormatEntry(format);
  const uint8_t *const word = table + (format & 0x3F) * 2;
  return uint32_t(word[0]) << 8 | word[1];
}

}  // namespace renut::gpu::d3d
