// Port 2515 (FNV-NX, CypherNoodle, 36901d72f; 2026-12-30): audio_switch_fade_gaps. When the game has not made its sound in time the
// output plays silence in the hole. The step from the last sample to 0 and the one back are two clicks, louder than the hole itself.
// The hole now begins with the last sample faded out over 32 (0.7 ms at 48 kHz) and the sound after it is faded in over as many. No
// sample outside a hole and the 32 behind it changes. Theirs faded each render client before the mix; this works on the buffer's
// samples, so nothing is done for a block that has its sound but to remember its last pair.
//
// Tested by tools/tests/audio_gap_fade_test.py.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rex::audio {

class GapFade {
 public:
  static constexpr size_t kPairs = 256;  // one guest block (SwitchAudioDriver::kChannelSamples)
  static constexpr size_t kFade = 32;
  // A hole longer than this (256 ms) is no late mix: the game stopped and began again, and its first sound is left as it is.
  static constexpr uint32_t kLongest = 48;

  // The block at pcm (kPairs stereo pairs) has no sound of the game: silence, after the fade of what was heard last.
  void Hole(int16_t* pcm) {
    std::memset(pcm, 0, kPairs * 2 * sizeof(int16_t));
    if (missing_++ == 0) {
      for (size_t i = 0; i < kFade; ++i) {
        const int32_t part = int32_t(kFade - 1 - i);
        pcm[2 * i] = int16_t(last_[0] * part / int32_t(kFade));
        pcm[2 * i + 1] = int16_t(last_[1] * part / int32_t(kFade));
      }
      last_[0] = last_[1] = 0;
    }
    if (missing_ > kLongest) missing_ = kLongest + 1;  // (never around to 0)
  }

  // The block at pcm is the game's.
  void Sound(int16_t* pcm) {
    if (missing_) [[unlikely]] {
      for (size_t i = 0; missing_ <= kLongest && i < kFade; ++i) {
        pcm[2 * i] = int16_t(pcm[2 * i] * int32_t(i + 1) / int32_t(kFade + 1));
        pcm[2 * i + 1] = int16_t(pcm[2 * i + 1] * int32_t(i + 1) / int32_t(kFade + 1));
      }
      missing_ = 0;
    }
    last_[0] = pcm[2 * kPairs - 2];
    last_[1] = pcm[2 * kPairs - 1];
  }

 private:
  int32_t last_[2] = {};
  uint32_t missing_ = 0;  // blocks of the hole so far
};

}  // namespace rex::audio
