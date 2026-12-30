// banjo-nx (2026-12-29, banjo_renut_record_one_pass, banjo_renut_record_slot_words): what a recorded op finds out about its device from
// the chunks the setters marked, in one pass: the chunks that changed since the device's previous op, the fields of the mixed chunks'
// changed words, the words that are other than at the buffer's Begin, and the texture slots a word of which changed. The same answers
// as command_buffers.cpp's MixedChunkFields, ChangedChunksMarked and NoteSetWordsOf, which went over the same lines one after the other
// (banjo_renut_record_pass_verify compares in the game, tools/tests/record_pass_test.py on random devices).
// No other header of the project than replay_lean_rule.h (where the chunks are), so that the test compiles this file as it is.
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__aarch64__) || defined(RECORD_PASS_NEON_TEST)  // (the test runs the NEON form on the PC, through simde)
#define RECORD_PASS_NEON 1
#include <arm_neon.h>
#endif

namespace renut::gpu::record_pass {

// Bit w: word w of 'Bytes' bytes differs; the bytes at 'was' become those at 'now' (written only if a word differs).
template <uint32_t Bytes>
[[gnu::always_inline]] inline uint32_t TakeWords(const uint8_t *now, uint8_t *was) {
  static_assert(Bytes % 4 == 0 && Bytes <= 64);
#if defined(RECORD_PASS_NEON)
  if constexpr (Bytes % 16 == 0) {
    // (by name and not in arrays: GCC keeps those in memory at -O2)
    const auto load = [now](uint32_t at) { return at < Bytes ? vld1q_u8(now + at) : vdupq_n_u8(0); };
    const auto same = [was](uint8x16_t a, uint32_t at) {
      return at < Bytes ? vreinterpretq_u16_u32(vceqq_u32(vreinterpretq_u32_u8(a), vreinterpretq_u32_u8(vld1q_u8(was + at))))
                        : vdupq_n_u16(0xFFFF);
    };
    const uint8x16_t a0 = load(0), a1 = load(16), a2 = load(32), a3 = load(48);
    // A byte a word: all ones where the words are the same.
    const uint16x8_t n01 = vuzp1q_u16(same(a0, 0), same(a1, 16)), n23 = vuzp1q_u16(same(a2, 32), same(a3, 48));
    const uint8x16_t n = vuzp1q_u8(vreinterpretq_u8_u16(n01), vreinterpretq_u8_u16(n23));
    if (vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(n), 4)), 0) == ~uint64_t(0))
      return 0;
    vst1q_u8(was, a0);
    if constexpr (Bytes > 16)
      vst1q_u8(was + 16, a1);
    if constexpr (Bytes > 32)
      vst1q_u8(was + 32, a2);
    if constexpr (Bytes > 48)
      vst1q_u8(was + 48, a3);
    static constexpr uint8_t kWeights[16] = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
    const uint8x16_t bits = vbicq_u8(vld1q_u8(kWeights), n);
    return uint32_t(vaddv_u8(vget_low_u8(bits))) | uint32_t(vaddv_u8(vget_high_u8(bits))) << 8;
  }
#endif
  uint32_t mask = 0;
  for (uint32_t w = 0; w * 4 < Bytes; ++w) {
    uint32_t x, y;
    std::memcpy(&x, now + 4 * w, 4);
    std::memcpy(&y, was + 4 * w, 4);
    mask |= uint32_t(x != y) << w;
  }
  if (mask)
    std::memcpy(was, now, Bytes);
  return mask;
}

// The texture slots (six words each, one after another) that words 'words' of fetch chunk 'c' belong to, as bits; those past the
// last texture slot (vertex fetch constants) included.
constexpr uint32_t SlotsOfFetchWords(uint32_t c, uint32_t words) {
  const uint32_t first = c * 8 / 3;                // the slot the chunk's first word is in
  uint32_t t = words << (c * 16 - first * 6);      // from that slot's first word on
  t |= t >> 3;
  t |= t >> 1 | t >> 2;                            // each sixth bit: any of its six
  t &= 0x41041;
  return ((t | t >> 5 | t >> 10 | t >> 15) & 15) << first;
}
// The slots whose address words 'words' of tail chunk 't' holds (the addresses begin at word 'first_word' of the tail).
constexpr uint32_t SlotsOfAddressWords(uint32_t t, uint32_t words, uint32_t first_word) {
  const int32_t by = int32_t(t * 16) - int32_t(first_word);
  return by >= 32 || by <= -16 ? 0u : by >= 0 ? words << by : words >> -by;
}

struct Pass {
  uint64_t changed = 0;  // chunks
  uint32_t fields = 0;   // of the mixed chunks' changed words
  uint32_t slots = 0;    // texture slots with a changed word (their fetch words or their address)
};

// banjo-nx (2026-12-30, banjo_renut_record_words): where the 8-byte words with a changed word are in the device, for the op's record
// (replay_lean::WriteBlocks). More than kMost: the op's chunks go in whole.
struct WordPlaces {
  static constexpr uint32_t kMost = 56;
  uint32_t count = 0;
  uint16_t at[kMost + 8];  // (one chunk more than counts)
  bool all() const { return count <= kMost; }
  [[gnu::always_inline]] void Take(uint32_t chunk_at, uint32_t words) {
    if (count > kMost) [[unlikely]]
      return;
    for (uint32_t pairs = (words | words >> 1) & 0x5555; pairs; pairs &= pairs - 1)
      at[count++] = uint16_t(chunk_at + uint32_t(std::countr_zero(pairs)) * 4);
  }
};

// 'marked': the chunks to look at, the shadow being the device's elsewhere. 'set_words': a bit a device word, set where an op's word
// was other than at the buffer's Begin. A changed word needs no look at the Begin image: if its bit is not set yet, it was Begin's at
// the op before (a buffer's first op looks at every word), so now it is not.
template <class P, uint32_t AddressWord, uint32_t Slots>
[[gnu::always_inline]] inline Pass TakeMarked(const uint8_t *device, uint8_t *shadow, uint32_t *set_words, uint64_t marked,
                                              uint64_t mixed, const uint32_t (*word_fields)[16], WordPlaces &places) {
  static_assert(P::kFetchBegin % 128 == 0 && P::kTailBegin % 128 == 0 && Slots <= 32);
  constexpr uint32_t kFirstAddressChunk = P::kFetchChunks + AddressWord / 16,
                     kLastAddressChunk = P::kFetchChunks + (AddressWord + Slots - 1) / 16;
  Pass out;
  for (; marked; marked &= marked - 1) {
    const uint32_t c = uint32_t(std::countr_zero(marked)), at = P::At(c);
    const bool last = P::kLastBytes != 64 && c == P::kChunks - 1;
    const uint32_t words = last ? TakeWords<P::kLastBytes>(device + at, shadow + at) : TakeWords<64>(device + at, shadow + at);
    if (!words)
      continue;
    out.changed |= uint64_t(1) << c;
    places.Take(at, words);
    set_words[at / 128] |= words << (at / 4 & 16);
    if (c < P::kFetchChunks)
      out.slots |= SlotsOfFetchWords(c, words);
    else if (c - kFirstAddressChunk <= kLastAddressChunk - kFirstAddressChunk)
      out.slots |= SlotsOfAddressWords(c - P::kFetchChunks, words, AddressWord);
    if ((mixed >> c) & 1) {
      for (uint32_t w = words; w; w &= w - 1)
        out.fields |= word_fields[c][std::countr_zero(w)];
    }
  }
  if constexpr (Slots < 32)
    out.slots &= (uint32_t(1) << Slots) - 1;
  return out;
}

} // namespace renut::gpu::record_pass
