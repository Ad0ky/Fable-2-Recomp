// Port 2357 (re_tasm2-nx, daitama, 2026-12-14 and 24: tasm_render_rework; reworked): a walk over a hash map's every entry that is to erase some,
// in slices of its buckets, one a frame. The passes over the renderer's kept vertex and index copies (draw.cpp CacheWalkSliceLocked) read every
// node of both caches in one frame: a node is a cache miss, and a city level of that game has 30,000 of them: 5 to 6 ms on the Switch's render
// thread in one frame of sixteen, in 7 % of its frames the difference between on time and late.
// tools/tests/cache_walk_slices_test.cpp.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace renut::gpu::cache_walk {

constexpr size_t kSlices = 16;       // frames a walk takes (as many as lie between two of the replaced ranges' passes)
constexpr size_t kSliceFrom = 4096;  // entries of both caches from which a walk is sliced: fewer are walked at once, as before

struct Cursor {
  size_t at = 0, buckets = 0;
  template <class Map>
  void Start(const Map &map) {
    at = 0;
    buckets = map.bucket_count();
  }
  template <class Map>
  bool Done(const Map &map) const {
    return at >= buckets && buckets == map.bucket_count();
  }
};

// The next slice of the map: the entries 'gone' says go are erased, after the look at them (their keys are kept until then, so the buckets stand).
// A map that has grown since the last slice goes on at the same share of its buckets: an entry may be looked at twice, or not before the next walk.
template <class Map, class Gone>
size_t EraseSlice(Map &map, Cursor &c, Gone gone) {
  const size_t count = map.bucket_count();
  if (count != c.buckets) {
    c.at = c.buckets ? size_t(uint64_t(c.at) * count / c.buckets) : 0;
    c.buckets = count;
  }
  const size_t end = std::min(count, c.at + (count + kSlices - 1) / kSlices);
  static std::vector<typename Map::key_type> keys;
  keys.clear();
  for (; c.at < end; ++c.at)
    for (auto it = map.begin(c.at), last = map.end(c.at); it != last; ++it)
      if (gone(*it))
        keys.push_back(it->first);
  for (const auto &key : keys)
    map.erase(key);
  return keys.size();
}

}  // namespace renut::gpu::cache_walk
