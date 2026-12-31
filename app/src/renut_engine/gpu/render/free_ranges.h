/**
 * @file    gpu/render/free_ranges.h
 * @brief   Port 2552 (BanhMi93P's watchdogs-nx v1.0.1, 2026-12-15, reworked): the free bytes of one chunk of the stream
 *          cache's pool (render/draw.cpp CopyPool). Checked by tools/tests/free_ranges_test.cpp.
 *
 * First fit in the order of the offsets, as before. New: `most`, a size no free range exceeds, so that a chunk without
 * room is passed over by one compare. Every new copy walked every range of every full chunk before the one it went to:
 * list nodes all over the heap, by the thousand in an open world's first minutes. And a change moves or grows the list's
 * node where it can; before, each copy taken and each given back was an allocation or two and as many frees.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <utility>

namespace renut::gpu {

class FreeRanges {
 public:
  void Clear() {
    ranges_.clear();
    most_ = 0;
  }
  // One range, the whole of what there is.
  void Reset(uint64_t offset, uint64_t size) {
    Clear();
    ranges_.emplace(offset, size);
    most_ = size;
  }

  // The start of the first range that holds `size` bytes, cut off its front; false when none does.
  bool Take(uint64_t size, uint64_t &offset) {
    if (size > most_)
      return false;
    uint64_t seen = 0;
    for (auto it = ranges_.begin(); it != ranges_.end(); ++it) {
      if (it->second < size) {
        seen = it->second > seen ? it->second : seen;
        continue;
      }
      offset = it->first;
      const auto next = std::next(it);
      if (it->second == size) {
        ranges_.erase(it);
      } else {
        auto node = ranges_.extract(it);
        node.key() += size;
        node.mapped() -= size;
        ranges_.insert(next, std::move(node));
      }
      return true;  // (`most_` may now be more than the largest: the next walk that finds nothing puts it right)
    }
    most_ = seen;
    return false;
  }

  // Bytes given back: one range with those it touches.
  void Give(uint64_t offset, uint64_t size) {
    if (size == 0)
      return;
    const auto next = ranges_.lower_bound(offset);
    const bool joins_next = next != ranges_.end() && offset + size == next->first;
    uint64_t whole = size;
    if (next != ranges_.begin()) {
      if (const auto prev = std::prev(next); prev->first + prev->second == offset) {
        whole += prev->second + (joins_next ? next->second : 0);
        prev->second = whole;
        if (joins_next)
          ranges_.erase(next);
        most_ = whole > most_ ? whole : most_;
        return;
      }
    }
    if (joins_next) {
      const auto after = std::next(next);
      auto node = ranges_.extract(next);
      whole += node.mapped();
      node.key() = offset;
      node.mapped() = whole;
      ranges_.insert(after, std::move(node));
    } else {
      ranges_.emplace_hint(next, offset, size);
    }
    most_ = whole > most_ ? whole : most_;
  }

  // Whether it is one range of `size` bytes: with the chunk's own size, nothing is taken.
  bool IsOne(uint64_t size) const { return ranges_.size() == 1 && ranges_.begin()->second == size; }
  uint64_t Bytes() const {
    uint64_t bytes = 0;
    for (const auto &range : ranges_)
      bytes += range.second;
    return bytes;
  }
  const std::map<uint64_t, uint64_t> &ranges() const { return ranges_; }
  uint64_t most() const { return most_; }

 private:
  std::map<uint64_t, uint64_t> ranges_;  // offset -> size, adjacent ranges merged
  uint64_t most_ = 0;                    // no range is larger
};

}  // namespace renut::gpu
