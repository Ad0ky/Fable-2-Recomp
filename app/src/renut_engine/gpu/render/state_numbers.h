// banjo-nx (2026-12-30; banjo_renut_named_answers, A/B 4311): numbers for contents of so many words. The same words, the same number, as long as they
// are among the 256 that were asked for last; two contents never have the same number until 'again' says that all begin from 1 again.
//
// For what changes from state to state and comes back in every frame in the same order: the content behind the last one is where the last frame had it, so
// that nearly every ask is two comparisons. No other header of the project: tools/tests/named_answers_test.py runs this file.
#pragma once
#include <cstdint>

namespace renut::gpu {

template <uint32_t kWords, uint32_t kMostNumber>
class StateNumbers {
  static_assert(kWords % 2 == 0);

public:
  static constexpr uint32_t kPlaces = 256;

  // 'frame': two of the same number in a row keep what they ask for (a content that comes back in every frame is not written over by one that does not).
  uint32_t Of(const uint32_t (&words)[kWords], uint16_t frame, bool &again) {
    if (Same(last_, words))
      return Take(last_, frame);
    const uint32_t behind = behind_[last_];
    if (Same(behind, words)) {
      last_ = behind;
      return Take(behind, frame);
    }
    const uint32_t hash = Hash(words);
    uint32_t place = kPlaces;
    if (const uint32_t p = found_[hash % kPlaces]; hash_[p] == hash && Same(p, words))
      place = p;
    for (uint32_t p = 0; p < kPlaces && place == kPlaces; ++p)
      if (hash_[p] == hash && Same(p, words))
        place = p;
    if (place == kPlaces)
      place = Make(words, hash, frame, again);
    found_[hash % kPlaces] = behind_[last_] = uint8_t(place);
    last_ = place;
    return Take(place, frame);
  }
  uint32_t Made() const { return made_; }  // so many contents have been given a number

private:
  uint32_t Take(uint32_t place, uint16_t frame) {
    used_[place] = frame;
    return number_[place];
  }
  bool Same(uint32_t place, const uint32_t (&words)[kWords]) const {
    const uint32_t *const kept = words_[place];
    uint32_t d = 0;
    for (uint32_t i = 0; i < kWords; ++i)
      d |= kept[i] ^ words[i];
    return d == 0 && number_[place] != 0;
  }
  static uint32_t Hash(const uint32_t (&words)[kWords]) {
    uint64_t h = 0;
    for (uint32_t i = 0; i < kWords; i += 2) {
      h = (h ^ (uint64_t(words[i + 1]) << 32 | words[i])) * 0x9E3779B97F4A7C15ull;
      h ^= h >> 32;
    }
    return uint32_t(h);
  }
  [[gnu::noinline]] uint32_t Make(const uint32_t (&words)[kWords], uint32_t hash, uint16_t frame, bool &again) {
    uint32_t place = next_;
    for (uint32_t i = 0; i < kPlaces; ++i) {
      const uint32_t p = (next_ + i) % kPlaces;
      if (!number_[p] || uint16_t(frame - used_[p]) > 1) {
        place = p;
        break;
      }
    }
    next_ = (place + 1) % kPlaces;
    if (given_ == kMostNumber) {
      again = true;
      given_ = 0;
      for (uint32_t &n : number_)
        n = 0;
    }
    for (uint32_t i = 0; i < kWords; ++i)
      words_[place][i] = words[i];
    hash_[place] = hash;
    number_[place] = ++given_;
    ++made_;
    return place;
  }

  alignas(64) uint32_t words_[kPlaces][kWords] = {};
  uint32_t number_[kPlaces] = {}, hash_[kPlaces] = {};  // number 0: nothing there
  uint16_t used_[kPlaces] = {};
  uint8_t behind_[kPlaces] = {}, found_[kPlaces] = {};  // what came behind it last; where a hash was found last
  uint32_t last_ = 0, next_ = 0, given_ = 0, made_ = 0;
};

}  // namespace renut::gpu
