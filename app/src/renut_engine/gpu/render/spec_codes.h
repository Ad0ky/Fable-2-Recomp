// banjo-nx (2026-12-29; renut_spec_by_codes, A/B 4302): what the spec answers read of a texture slot's four words in one word, its code, and a
// table that is asked by the codes of a draw's slots. Equal codes, equal answers: which textures they are does not matter. render/draw.cpp
// SpecByCodes has the rest of the key (the shaders, the targets, the scalars, the byte orders). Tests: tools/tests/spec_codes_test.py.
#pragma once
#include <bit>
#include <cstdint>
#include <cstring>

namespace renut::gpu::spec_codes {

// The code does not say all that is read (a volume or stacked texture: its size; a scaled one: its size and the internal heights): the words
// have to be compared as well.
constexpr uint32_t kByWords = 1u << 31;
constexpr uint32_t kMost = 10;  // the codes that a keep has a place for; a draw with more slots is compared by its words

// a, b, c, sampler: the slot's 2D, 3D and cube word and its sampler's. none_3d: the 3D word of no texture. fits: whether the 2D word's slot
// has a fit size (SlotSizeOk); none_fits: whether none_3d's has one. Made of what is read and nothing else: a slot whose code was not made again
// (SlotWordsChanged's 'read' says when it has to be) has the one that its words give.
[[gnu::always_inline]] inline uint32_t Code(uint32_t a, uint32_t b, uint32_t c, uint32_t sampler, uint32_t none_3d, uint32_t fits,
                                            uint32_t none_fits) {
  const uint32_t rest = (sampler >> 5 & 0x7FFFu) << 10 | fits << 25 | none_fits << 26;    // (kSpecSamplerBits)
  const uint32_t of_2d = a >> 20 & 0x3FFu, of_cube = c >> 20 & 0x3FFu;                    // (kSpecTextureBits)
  if (b != none_3d) [[unlikely]]
    return kByWords | rest | (b >> 20 & 0x3FFu);
  if (of_cube)
    return (of_2d ? kByWords : 0u) | 1u << 27 | rest | of_cube;
  return (a >> 26 & 7u ? kByWords : 0u) | rest | of_2d;
}

// The key's parts one after the other into one number, whose upper half depends on all of them.
[[gnu::always_inline]] inline uint64_t Mix(uint64_t h, uint64_t part) { return (h ^ part) * 0x9E3779B97F4A7C15ull; }
[[gnu::always_inline]] inline uint64_t Turn(uint64_t h) { return h ^ h >> 32; }  // (behind a part whose upper bits say something)
inline uint32_t OfWords(const uint32_t *w, uint32_t count) {
  uint64_t h = count;
  for (uint32_t i = 0; i < count; ++i)
    h = Turn(Mix(h, w[i]));
  return uint32_t(h);
}

// The table's names: 128 sets of eight, a set in half a line.
constexpr uint32_t kSets = 128, kWays = 8;
struct Tags {
  alignas(64) uint32_t tag[kSets][kWays] = {};  // 0: nothing there
};
[[gnu::always_inline]] inline uint32_t SetOf(uint64_t h) { return uint32_t(h >> 57); }
[[gnu::always_inline]] inline uint32_t TagOf(uint64_t h) { return uint32_t(h >> 25) | 1u; }
static_assert(kSets == 1u << (64 - 57));
// Which of a set's eight have the name: eight bits each, the first lowest.
[[gnu::always_inline]] inline uint64_t Ways(const uint32_t set[kWays], uint32_t tag) {
  typedef uint32_t V4 __attribute__((vector_size(16)));
  typedef uint16_t V8 __attribute__((vector_size(16)));
  typedef uint8_t V16 __attribute__((vector_size(16)));
  V4 a, b;
  std::memcpy(&a, set, 16);
  std::memcpy(&b, set + 4, 16);
  const V4 t{tag, tag, tag, tag};
  const V8 h = __builtin_shufflevector(V8(a == t), V8(b == t), 0, 2, 4, 6, 8, 10, 12, 14);
  const V16 n = __builtin_shufflevector(V16(h), V16(h), 0, 2, 4, 6, 8, 10, 12, 14, 0, 2, 4, 6, 8, 10, 12, 14);
  uint64_t out;
  std::memcpy(&out, &n, 8);
  return out;
}

}  // namespace renut::gpu::spec_codes
