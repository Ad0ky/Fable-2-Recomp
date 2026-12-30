// Port 2104 (2026-12-29; from sasrt-nx 8ef9f0f1, "Fix the out-of-memory crash in long races"): the memory exports' copies in buffers that stay.
//
// Sonic & All-Stars Racing Transformed closed with an error after 8 to 9 minutes of a race. Not a leak: blocks of a few hundred KB to some MB, made and freed
// again each frame, left the heap in 46,000 free pieces (758 MB of 2,219), until a block that no piece could hold met the GPU's memory at the heap's end. A
// vector for each export window's seed made 356 MB of that growth; the kept exports' buffers, taken from the pool whatever their size and grown there, 20 to
// 35 MB a minute.
//
// HeldBuffers: the kept exports' buffers nothing reads any more, by size.
// ExportSeeds: a frame slot's window seeds (port 408). Port 2147: each in a buffer of a HeldBuffers of their own (they lay one behind the other in one buffer), so a
// window of the same memory in a later frame can have the same seed without a copy.
// Test: tools/tests/export_buffers_test.cpp.
#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace renut::gpu {

class HeldBuffers {
 public:
  using Buffer = std::shared_ptr<std::vector<uint8_t>>;
  static constexpr size_t kLargest = size_t(8) << 20;  // HoldExport's largest export

  // A buffer for `size` bytes, which it holds without growing: a kept one of its size class or the two above, else a new one of the class.
  Buffer Take(size_t size) {
    const size_t least = ClassFor(size);
    for (size_t c = least; c < kClasses && c < least + 3; ++c)
      if (!kept_[c].empty()) {
        Buffer out = std::move(kept_[c].back());
        kept_[c].pop_back();
        bytes_ -= out->capacity();
        --count_;
        return out;
      }
    Buffer out = std::make_shared<std::vector<uint8_t>>();
    out->reserve(least < kClasses ? kSmallest << least : size);
    return out;
  }
  // A buffer that nothing else holds: kept within `most_bytes` and `most_count`, else freed.
  void Give(Buffer&& buffer, size_t most_bytes, size_t most_count) {
    const size_t capacity = buffer->capacity();
    if (capacity < kSmallest || capacity > kLargest || count_ >= most_count || bytes_ + capacity > most_bytes) {
      buffer.reset();
      return;
    }
    const size_t c = std::bit_width(capacity / kSmallest) - 1;  // (the largest class it fills)
    bytes_ += capacity;
    ++count_;
    kept_[c].push_back(std::move(buffer));
  }
  void Clear() {
    for (auto& c : kept_) c.clear();
    bytes_ = count_ = 0;
  }
  size_t bytes() const { return bytes_; }
  size_t count() const { return count_; }

 private:
  static constexpr size_t kSmallest = 4096, kClasses = 12;  // 4 KB to 8 MB, each twice the one before
  static size_t ClassFor(size_t size) { return size <= kSmallest ? 0 : size_t(std::bit_width((size - 1) / kSmallest)); }
  std::array<std::vector<Buffer>, kClasses> kept_;
  size_t bytes_ = 0, count_ = 0;
};

class ExportSeeds {
 public:
  using Buffer = HeldBuffers::Buffer;
  // The limits of the pool behind them: past these a buffer that no window has any more is freed.
  static constexpr size_t kPoolBytes = size_t(16) << 20, kPoolCount = 256;

  // The seed of the window at `offset` of the frame's export buffer, `size` bytes from `now`; nobody else has it yet. The windows of a frame come in the order of
  // their offsets; one that comes again (its draw found no buffer) takes the place of what was there.
  uint8_t* Add(HeldBuffers& pool, uint32_t offset, const uint8_t* now, uint32_t size) {
    Drop(pool, offset);
    Buffer buffer = pool.Take(size);
    buffer->assign(now, now + size);
    windows_.push_back({offset, size, std::move(buffer)});
    return windows_.back().data->data();
  }
  // The same, with the seed of another window (Of): the same bytes, no copy. Nobody writes to a seed that a window has shared.
  void Share(HeldBuffers& pool, uint32_t offset, Buffer seed) {
    Drop(pool, offset);
    const uint32_t size = uint32_t(seed->size());
    windows_.push_back({offset, size, std::move(seed)});
  }
  // No seed for the window at `offset`, nor for what lies behind it.
  void Drop(HeldBuffers& pool, uint32_t offset) {
    while (!windows_.empty() && windows_.back().offset >= offset) {
      Release(pool, windows_.back().data, false);
      windows_.pop_back();
    }
  }
  // The seed of the window at `offset`, or null when there is none of at least `size` bytes.
  const Buffer* Of(uint32_t offset, uint32_t size) const {
    size_t low = 0, high = windows_.size();
    while (low < high) {
      const size_t middle = (low + high) / 2;
      if (windows_[middle].offset < offset)
        low = middle + 1;
      else
        high = middle;
    }
    if (low == windows_.size() || windows_[low].offset != offset || windows_[low].size < size) return nullptr;
    return &windows_[low].data;
  }
  const uint8_t* Find(uint32_t offset, uint32_t size) const {
    const Buffer* const seed = Of(offset, size);
    return seed ? (*seed)->data() : nullptr;
  }
  // The frame is over. The buffers that no other window has go to the pool for the next frames, or are freed with `give_back` (the heap is short).
  void Clear(HeldBuffers& pool, bool give_back) {
    for (Window& w : windows_) Release(pool, w.data, give_back);
    windows_.clear();
    if (give_back) pool.Clear();
  }

 private:
  struct Window {
    uint32_t offset, size;
    Buffer data;
  };
  static void Release(HeldBuffers& pool, Buffer& buffer, bool give_back) {
    if (buffer.use_count() == 1) pool.Give(std::move(buffer), give_back ? 0 : kPoolBytes, kPoolCount);
    buffer.reset();
  }
  std::vector<Window> windows_;
};

}  // namespace renut::gpu
