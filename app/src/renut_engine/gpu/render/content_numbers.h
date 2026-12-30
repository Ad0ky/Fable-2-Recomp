// banjo-nx (2026-12-30, banjo_renut_answers_by_content, A/B 5001): a small number for each content that was met: equal bytes, equal number.
//
// A draw with another pipeline looks for it by its shaders, its state and its spec answers (SpecKeep: 284 bytes). The answers were compared by the keep
// that has them and its number; but a town's states often have different keeps with the same answers, so the entry named another state's keep, and the
// answers were compared word by word: up to ten lines, most of them not in the caches (1 in 28 of FastDrawLocked's samples). Numbered by what they
// are when they are made, which is seldom, they compare in one word, and whoever's they are.
//
// Exact: a content is compared whole before it is given a number that exists. 0: none (the table is full, no memory): compared as before.
// One thread at a time (State().mutex). No other header of the project, so that tools/tests/answers_by_content_test.py runs this file.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

namespace renut::gpu {

template <size_t kBytes, uint32_t kMost = 4096>
class ContentNumbers {
public:
  static_assert((kMost & (kMost - 1)) == 0 && kMost >= 256);
  // 'hash': of the bytes, any function's.
  uint32_t Of(const void *bytes, uint64_t hash) {
    if (!slots_ && !(slots_.reset(new (std::nothrow) uint32_t[kSlots]()), slots_))
      return 0;
    for (uint32_t i = uint32_t(hash) & (kSlots - 1);; i = (i + 1) & (kSlots - 1)) {  // (never full: twice as many slots as contents)
      const uint32_t no = slots_[i];
      if (!no) {
        if (count_ == kMost || !Room(count_))
          return 0;
        std::memcpy(At(count_), bytes, kBytes);
        return slots_[i] = ++count_;
      }
      if (std::memcmp(At(no - 1), bytes, kBytes) == 0)
        return no;
    }
  }
  uint32_t Count() const { return count_; }

private:
  static constexpr uint32_t kSlots = kMost * 2, kBlock = 128;
  bool Room(uint32_t index) {
    std::unique_ptr<uint8_t[]> &block = blocks_[index / kBlock];
    if (!block)
      block.reset(new (std::nothrow) uint8_t[kBlock * kBytes]);
    return block != nullptr;
  }
  uint8_t *At(uint32_t index) { return &blocks_[index / kBlock][index % kBlock * kBytes]; }

  std::unique_ptr<uint32_t[]> slots_;  // a content's number, 0: empty
  std::unique_ptr<uint8_t[]> blocks_[kMost / kBlock];
  uint32_t count_ = 0;
};

} // namespace renut::gpu
