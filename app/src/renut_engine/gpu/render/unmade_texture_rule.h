/**
 * @file    renut_engine/gpu/render/unmade_texture_rule.h
 * @brief   Port 2442 (after farcry3-nx, markaurel13, 2026-11-26, which evicts and asks once more in place): the textures whose
 *          image could not be made (no memory, no place in the bindless table), and when each is tried again.
 *
 * Such a texture's entry stays, without an image, so that it is not tried again at every draw. It went only "once idle", and the idle
 * ones go only while memory is short: with memory there again the texture stayed missing for as long as the game used it.
 *
 * Tested by tools/tests/unmade_texture_test.py.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace renut::gpu {

class UnmadeTextures {
 public:
  static constexpr uint32_t kFirstWait = 4, kLongestWait = 256;  // frames
  static constexpr size_t kMost = 1024;                          // more than that: not kept (their entries wait as before)
  static constexpr uint64_t kForget = 1024;                      // frames without a failure after it was tried again

  bool Empty() const { return entries_.empty(); }
  size_t Size() const { return entries_.size(); }

  // The texture at 'key' could not be made in 'frame'.
  void Failed(uint32_t key, uint64_t frame) {
    for (Entry &e : entries_) {
      if (e.key != key)
        continue;
      if (!e.waiting)  // (again: its next wait is twice as long)
        e.wait = e.wait < kLongestWait ? e.wait * 2 : kLongestWait, e.waiting = true, e.at = frame + e.wait;
      return;
    }
    if (entries_.size() < kMost)
      entries_.push_back({key, kFirstWait, frame + kFirstWait, true});
  }
  // try_again(key) for each whose wait is over, at most 'most' of them; the rest at the next frames.
  template <class F>
  uint32_t Due(uint64_t frame, uint32_t most, F &&try_again) {
    uint32_t count = 0;
    for (size_t i = 0; i < entries_.size();) {
      Entry &e = entries_[i];
      if (e.waiting && frame >= e.at && count < most) {
        e.waiting = false, e.at = frame, ++count;
        try_again(e.key);
      } else if (!e.waiting && frame - e.at >= kForget) {
        e = entries_.back();
        entries_.pop_back();
        continue;
      }
      ++i;
    }
    return count;
  }

 private:
  struct Entry {
    uint32_t key, wait;
    uint64_t at;  // waiting: when it is tried again; else when it was
    bool waiting;
  };
  std::vector<Entry> entries_;
};

}  // namespace renut::gpu
