/**
 * @file    gpu/render/freed_memory_rule.h
 * @brief   Port 2557 (watchdogs-nx, BanhMi93P, 2026-12-30; reworked): host textures go with the guest memory they were made for. The
 *          game's frees are noted on the thread that makes them (FreedMemory::Note) and looked at once every kFreedPassFrames
 *          frames under the renderer's lock (textures.cpp ReleaseFreedTexturesLocked).
 *
 * What goes: a texture whose bytes lay in a range freed kFreedWaitFrames ago or more, last bound or resolved into in a frame before
 * that of the free. One the game made at the same address after the free was used in that frame or a later one: it
 * stays, whichever of the two comes first here. A texture in use all along stays too (the 360's GPU goes on reading memory that was
 * freed). What is not found out stays, as everything did before: the idle and cold releases are there for that.
 * tools/tests/freed_memory_rule_test.cpp checks it against a plain model.
 */
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace renut::gpu {

constexpr uint32_t kPhysicalPages = 0x20000;   // 512 MB of 4 KB pages
constexpr uint64_t kFreedWaitFrames = 8;       // as the cold release's kColdFramesUrgent: more than the frames in flight
constexpr uint64_t kFreedPassFrames = 32;

struct FreedRange {
  uint32_t first = 0, end = 0;  // physical pages [first, end)
  uint64_t frame = 0;           // the texture frame of the free
};

constexpr FreedRange FreedRangeOf(uint32_t physical, uint32_t size, uint64_t frame) {
  const uint64_t at = physical & 0x1FFFFFFFu;
  return {uint32_t(at >> 12), uint32_t(std::min<uint64_t>((at + size + 0xFFFu) >> 12, kPhysicalPages)), frame};
}

// 'freed': the frame of the newest free of the texture's memory (0: none), kFreedWaitFrames ago or more (FreedMemory::TakeOld).
constexpr bool FreedTextureGoes(uint64_t used_frame, uint64_t freed) { return used_frame < freed; }

// The 64 KB pieces of physical memory that textures were made for since the last pass, a bit each. A free outside all of them (a
// sound, a model, a script) is not noted at all. Set under the renderer's lock, read by any thread. A bit too many costs a look; one
// too few leaves a texture where it was.
class TextureGranules {
public:
  void Note(uint32_t page) {
    if (page >= kPhysicalPages)
      return;
    std::atomic<uint64_t> &w = words_[page >> 10];
    const uint64_t bit = uint64_t(1) << ((page >> 4) & 63);
    if (const uint64_t was = w.load(std::memory_order_relaxed); !(was & bit))
      w.store(was | bit, std::memory_order_relaxed);  // (one writer at a time)
  }
  bool Touches(uint32_t first, uint32_t end) const {
    end = std::min(end, kPhysicalPages);
    if (first >= end)
      return false;
    const uint32_t from = first >> 4, to = (end - 1) >> 4;
    for (uint32_t w = from >> 6; w <= to >> 6; ++w) {
      uint64_t mask = ~uint64_t(0);
      if (w == from >> 6)
        mask &= ~uint64_t(0) << (from & 63);
      if (w == to >> 6)
        mask &= ~uint64_t(0) >> (63 - (to & 63));
      if (words_[w].load(std::memory_order_relaxed) & mask)
        return true;
    }
    return false;
  }
  void Clear() {
    for (std::atomic<uint64_t> &w : words_)
      w.store(0, std::memory_order_relaxed);
  }

private:
  std::array<std::atomic<uint64_t>, (kPhysicalPages >> 10)> words_{};
};

// The frees that wait to be looked at. (No memory of its own to give back: a thread may free after the program's end began.)
class FreedMemory {
public:
  static constexpr uint32_t kMost = 4096;

  void Frame(uint64_t frame) { frame_.store(frame, std::memory_order_relaxed); }
  // Any thread. A full list keeps what it has.
  void Note(uint32_t physical, uint32_t size) {
    const FreedRange r = FreedRangeOf(physical, size, frame_.load(std::memory_order_relaxed));
    if (!size || !granules.Touches(r.first, r.end))
      return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (count_ < kMost)
      ranges_[count_++] = r;
    any_.store(true, std::memory_order_relaxed);
  }
  bool Any() const { return any_.load(std::memory_order_relaxed); }
  // Those freed kFreedWaitFrames ago or more into 'out'; the others stay.
  void TakeOld(uint64_t frame, std::vector<FreedRange> &out) {
    out.clear();
    std::lock_guard<std::mutex> lock(mutex_);
    uint32_t kept = 0;
    for (uint32_t i = 0; i < count_; ++i) {
      if (frame >= ranges_[i].frame + kFreedWaitFrames)
        out.push_back(ranges_[i]);
      else
        ranges_[kept++] = ranges_[i];
    }
    count_ = kept;
    any_.store(kept != 0, std::memory_order_relaxed);
  }

  TextureGranules granules;

private:
  std::mutex mutex_;
  std::atomic<bool> any_{false};
  std::atomic<uint64_t> frame_{0};
  uint32_t count_ = 0;
  FreedRange ranges_[kMost];
};

// The frame of the newest free of a page, over ranges that may overlap (the same memory freed twice).
class FreedPages {
public:
  // Sorts 'ranges' and reads them until the next Set.
  void Set(std::vector<FreedRange> &ranges) {
    std::sort(ranges.begin(), ranges.end(), [](const FreedRange &a, const FreedRange &b) { return a.first < b.first; });
    ranges_ = &ranges;
    furthest_.resize(ranges.size());
    uint32_t end = 0;
    for (size_t i = 0; i < ranges.size(); ++i)
      furthest_[i] = end = std::max(end, ranges[i].end);
  }
  uint64_t NewestAt(uint32_t page) const {
    uint64_t newest = 0;
    size_t i = size_t(std::upper_bound(ranges_->begin(), ranges_->end(), page,
                                       [](uint32_t p, const FreedRange &r) { return p < r.first; }) - ranges_->begin());
    for (; i > 0 && furthest_[i - 1] > page; --i)  // none before this one reaches the page otherwise
      if ((*ranges_)[i - 1].end > page)
        newest = std::max(newest, (*ranges_)[i - 1].frame);
    return newest;
  }

private:
  const std::vector<FreedRange> *ranges_ = nullptr;
  std::vector<uint32_t> furthest_;  // the furthest end of the ranges up to and with this one
};

}  // namespace renut::gpu
