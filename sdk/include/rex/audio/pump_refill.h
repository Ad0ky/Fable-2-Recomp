/**
 * @file    rex/audio/pump_refill.h
 * @brief   Port 2351 (re_tasm2-nx, daitama, 2026-12-24): the sound queue fills back to its cushion.
 *
 * The output's pump asks the game for as many frames as the device plays. While the game does not answer, no more than
 * audio_maxqframes requests wait for it (8): the ones above are lost, and with each a frame of the queue, for good. The pump made
 * up for it only below two frames (11 ms), whatever audio_switch_frames_in_queue asked for: after one long frame the next short
 * one was heard (62 to 246 requests without data in 4 to 6 minutes on its author's console).
 *
 * Now, while the queue is short of the cushion even just after a buffer was filled from it, every so many ticks asks for one frame
 * more: with 8, a frame in 43 ms. The game's mixer runs at 9/8 of its rate for that while; what is heard is the same samples.
 *
 * Tested by tools/tests/audio_pump_refill_test.cpp.
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace rex::audio {

class PumpRefill {
 public:
  // every: audio_switch_refill_ticks (0: never). least: below it the pump asks for one more at each tick by itself.
  void Set(uint32_t every, size_t per_buffer, size_t cushion, size_t least) {
    every_ = every, per_buffer_ = per_buffer, cushion_ = cushion, least_ = least, count_ = 0;
  }
  // Once a tick with the frames queued before it asked for its own: whether to ask for one more.
  bool Tick(size_t queued) {
    if (!every_ || queued + per_buffer_ > cushion_) return false;
    if (queued < least_) {
      count_ = 0;
      return false;
    }
    if (++count_ < every_) return false;
    count_ = 0;
    return true;
  }

 private:
  uint32_t every_ = 0, count_ = 0;
  size_t per_buffer_ = 0, cushion_ = 0, least_ = 0;
};

}  // namespace rex::audio
