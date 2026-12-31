/**
 * @file    gpu/occlusion_box_history.h
 * @brief   Port 2474 (remember-me-nx, mcmxi, 2026-12-17, after masseffect-nx and lp3-nx; reworked): what an occlusion query's box was
 *          answered in the frames before, for a query whose count is not in when the game asks (renut_occlusion_box_history,
 *          d3d/hooks/state.cpp). No project headers: tools/tests/occlusion_box_history_test.cpp builds it alone.
 *
 * Unreal asks with a pool of query objects, so the object says nothing about the thing it asks for (renut_occlusion_last_known); the box
 * drawn in the query does. A box is told by its middle and its size, rounded: remember-me-nx saw the same box's middle drift by some
 * thousandths a frame, and all of them move with the camera where the game draws them relative to it (Unreal's PreViewTranslation, which its
 * shaders have in a register: taken off here).
 */
#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace renut::gpu {

// Three floats of a vertex as the GPU's fetch swaps them (endian 0-3 of a fetch constant; 2 for vertices handed over with the call); false: one of
// them is no place in a scene (not a number, or farther than 1e7).
inline bool OcclusionBoxFloats(const uint8_t *at, uint32_t endian, float out[3]) {
  for (uint32_t c = 0; c < 3; ++c) {
    uint32_t v;
    std::memcpy(&v, at + 4 * c, 4);
    if (endian == 1 || endian == 2)
      v = (v & 0x00FF00FFu) << 8 | (v >> 8 & 0x00FF00FFu);
    if (endian == 2 || endian == 3)
      v = v << 16 | v >> 16;
    out[c] = std::bit_cast<float>(v);
    if (!(std::fabs(out[c]) < 1e7f))
      return false;
  }
  return true;
}

// Where vertex 'index' of a stream has its three floats, in bytes from the stream's begin ('base', 'size': the fetch constant's). False: not
// inside the vertex, the stream or the 512 MB of memory.
constexpr bool OcclusionBoxPlace(uint32_t base, uint32_t size, uint32_t stride, uint32_t offset, uint32_t index, uint64_t &at) {
  at = uint64_t(index) * stride + offset;
  return base && stride && (offset & 3) == 0 && offset + 12 <= stride && at + 12 <= size && uint64_t(base & 0x1FFFFFFFu) + at + 12 <= 0x20000000ull;
}

// What the boxes of one query come to in one word.
class OcclusionBoxKey {
 public:
  // 'camera': what the places are relative to (added to every one by the game), or zeros.
  void AddBox(const float middle[3], const float size[3], const float camera[3]) {
    float place[3];
    for (uint32_t c = 0; c < 3; ++c) {
      place[c] = middle[c] - camera[c];
      if (!(std::fabs(place[c]) < 1e8f) || !(std::fabs(size[c]) < 1e8f))
        return Spoil();
    }
    for (uint32_t c = 0; c < 3; ++c)
      Mix(uint64_t(Round(place[c], 0.25f)));
    for (uint32_t c = 0; c < 3; ++c)
      Mix(uint64_t(Round(std::fabs(size[c]), 0.5f)));
    ++boxes_;
  }
  // The box around 'count' vertices whose first three floats are their places.
  void AddVertices(const uint8_t *vertices, uint32_t count, uint32_t stride, const float camera[3]) {
    if (!vertices || !count || count > kMostVertices || stride < 12)
      return Spoil();
    float low[3], high[3];
    for (uint32_t i = 0; i < count; ++i) {
      float p[3];
      if (!OcclusionBoxFloats(vertices + size_t(i) * stride, 2, p))
        return Spoil();
      for (uint32_t c = 0; c < 3; ++c) {
        low[c] = i && low[c] < p[c] ? low[c] : p[c];
        high[c] = i && high[c] > p[c] ? high[c] : p[c];
      }
    }
    float middle[3], size[3];
    for (uint32_t c = 0; c < 3; ++c)
      middle[c] = (low[c] + high[c]) * 0.5f, size[c] = (high[c] - low[c]) * 0.5f;
    AddBox(middle, size, camera);
  }
  // A draw that shows no box: the query has no key.
  void Spoil() { spoiled_ = true; }
  // 0: none (no draw, or one that is no box).
  uint64_t Value() const { return spoiled_ || !boxes_ ? 0 : hash_ | 1; }

 private:
  static constexpr uint32_t kMostVertices = 4096;
  static int64_t Round(float v, float grid) { return int64_t(std::floor(v * grid + 0.5f)); }
  void Mix(uint64_t v) {
    hash_ ^= v + 0x9E3779B97F4A7C15ull + (hash_ << 6) + (hash_ >> 2);
    hash_ *= 0xFF51AFD7ED558CCDull;
    hash_ ^= hash_ >> 32;
  }
  uint64_t hash_ = 0x6A09E667F3BCC908ull;
  uint32_t boxes_ = 0;
  bool spoiled_ = false;
};

// The boxes' last results, by key: 4,096 of them, the one not seen for longest given up. Frames are the game's own count and may wrap.
class OcclusionBoxHistory {
 public:
  // The count of a query issued in 'frame'. Of two boxes that look alike in one frame, one in sight keeps both in sight, and
  // two hidden ones are one frame (the peer counted results, so two in one frame were its "two in a row").
  void Fold(uint64_t key, uint32_t frame, uint32_t samples, uint32_t max_age) {
    if (!key)
      return;
    Place &p = Find(key);
    const bool fresh = p.key != key;
    if (!fresh && int32_t(p.frame - frame) > 0)
      return;  // a later one's is known
    if (fresh || frame - p.frame > max_age)
      p = Place{key, frame, 0, false, false};
    else if (p.frame != frame)
      p.frame = frame, p.seen = false, p.counted = false;
    if (samples) {
      p.seen = true;
      p.hidden = 0;
    } else if (!p.seen && !p.counted) {
      p.counted = true;
      p.hidden += p.hidden < UINT32_MAX;
    }
  }
  // Whether a query of the box issued in 'frame' may be answered 0: hidden in the last 'after' frames it was asked in, the last not over
  // 'max_age' frames ago.
  bool Hidden(uint64_t key, uint32_t frame, uint32_t after, uint32_t max_age) const {
    if (!key || !after)
      return false;
    const Place *const set = &places_[Set(key)];
    for (uint32_t i = 0; i < kWays; ++i)
      if (set[i].key == key)
        return set[i].hidden >= after && frame - set[i].frame <= max_age;  // (a later one: far more)
    return false;
  }

 private:
  static constexpr uint32_t kSets = 1024, kWays = 4;
  struct Place {
    uint64_t key = 0;
    uint32_t frame = 0;
    uint32_t hidden = 0;   // frames in a row with no sample
    bool seen = false;     // a sample in 'frame'
    bool counted = false;  // 'frame' is among the hidden ones
  };
  static size_t Set(uint64_t key) { return size_t(key >> 40 & (kSets - 1)) * kWays; }
  Place &Find(uint64_t key) {
    Place *const set = &places_[Set(key)], *oldest = set;
    for (uint32_t i = 0; i < kWays; ++i) {
      if (set[i].key == key || !set[i].key)
        return set[i];
      if (int32_t(set[i].frame - oldest->frame) < 0)
        oldest = &set[i];
    }
    return *oldest;
  }
  std::array<Place, size_t(kSets) * kWays> places_{};
};

// The queries whose counts are still to come, in the order they were issued (the GPU's).
class OcclusionBoxesWaiting {
 public:
  struct Query {
    uint64_t key = 0;
    uint32_t pair = 0, serial = 0, frame = 0;
  };
  static constexpr uint32_t kMost = 2048;
  void Put(const Query &q) {
    if (end_ - begin_ == kMost)
      ++begin_;  // (the oldest: long past)
    ring_[end_++ % kMost] = q;
  }
  // Takes out those whose count is in ('count(query, samples)' true), up to the first that is not. One 'lost' says will never come is left out.
  template <class Count, class Lost, class Take>
  void TakeReady(Count count, Lost lost, Take take) {
    for (; begin_ != end_; ++begin_) {
      const Query &q = ring_[begin_ % kMost];
      if (lost(q))
        continue;
      uint32_t samples = 0;
      if (!count(q, samples))
        break;
      take(q, samples);
    }
  }
  uint32_t Size() const { return end_ - begin_; }

 private:
  std::array<Query, kMost> ring_{};
  uint32_t begin_ = 0, end_ = 0;
};

}  // namespace renut::gpu
