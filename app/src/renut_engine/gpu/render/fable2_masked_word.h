// fable2-nx (2026-12-31): a Copy32Masked element (vertex_format.cpp PackedFormat: a 10:10:10:2 word whose top two bits the bound swizzle gives) as
// stream_convert_cs.hlsl takes it: bit 22 of the element's first word says so, bits 23-24 are the word's top two bits.
// Tested: tools/tests/fable2_masked_word_test.py (against the shader's own line).
#pragma once

#include <cstdint>

namespace fable2::masked_word {

inline constexpr uint32_t kKept = 0x3FFFFFFFu;  // the only mask PackedFormat makes

// False: not one the shader can make (or the key is off): the caller's old way.
inline bool Encode(uint32_t word_and, uint32_t word_or, uint32_t host_size, bool on, uint32_t &bits) {
  if (!on || word_and != kKept || (word_or & kKept) != 0 || host_size != 4)
    return false;
  bits = 1u << 22 | (word_or >> 30) << 23;
  return true;
}

}  // namespace fable2::masked_word
