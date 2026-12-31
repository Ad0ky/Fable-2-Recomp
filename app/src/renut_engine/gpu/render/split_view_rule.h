/**
 * @file    gpu/render/split_view_rule.h
 * @brief   Port 2399 (lego-lord-of-the-rings-nx, g-brrzzn, 2026-12-18; reworked): whether a final composite is one view of a split screen,
 *          with another view's still to come. Used by render/draw.cpp (CompositeHooksNowLocked), tested by
 *          tools/tests/split_view_rule_test.cpp.
 *
 * The passes behind the final composite (anti-aliasing, the upscale) end the 3D picture: from there on the frame is drawn into the HUD's
 * target at the display's size. A split screen draws a composite for each view, and behind the first one the second player's whole scene
 * went into the HUD's target. So the passes wait for the last view's, as the frame before had them.
 */
#pragma once

#include <algorithm>
#include <cstdint>

namespace banjo::renut_gpu {

struct ViewArea {
  int32_t left = 0, top = 0, right = 0, bottom = 0;  // pixels of the composite's target
  bool operator==(const ViewArea &) const = default;
  constexpr int64_t Size() const { return right > left && bottom > top ? int64_t(right - left) * (bottom - top) : 0; }
};

// By the areas: two to four views beside each other in one target, of like size (the smallest a quarter of the largest or more: a small
// picture of the HUD drawn with the same shader is no view), half of the target or more between them.
constexpr bool ViewsAreSplit(const ViewArea *v, uint32_t count, int64_t target) {
  if (count < 2 || count > 4 || target <= 0)
    return false;
  int64_t all = 0, least = v[0].Size(), most = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const int64_t size = v[i].Size();
    all += size, least = std::min(least, size), most = std::max(most, size);
    for (uint32_t k = 0; k < i; ++k)
      if (v[i].left < v[k].right && v[k].left < v[i].right && v[i].top < v[k].bottom && v[k].top < v[i].bottom)
        return false;
  }
  return least > 0 && least * 4 >= most && all * 2 >= target;
}

struct SplitViews {
  static constexpr uint32_t kMost = 8;
  struct Frame {
    uint64_t number = ~uint64_t(0);
    const void *target = nullptr;
    bool one_target = true;
    uint32_t count = 0;
    int64_t target_size = 0;
    ViewArea areas[kMost];
  } last, now;
  uint64_t waits = 0;  // composites whose passes waited

  // A final composite was drawn over 'area' of 'target' (target_size pixels) in frame 'number'. True: another view's is expected in this
  // frame. mode 1: by the areas of the frame before (ViewsAreSplit), the same up to here; 2: by its count alone; 0: never.
  bool Take(int32_t mode, uint64_t number, const void *target, int64_t target_size, const ViewArea &area) {
    if (now.number != number) {
      last = now.number + 1 == number ? now : Frame{};
      now = Frame{};
      now.number = number;
      now.target = target;
      now.target_size = target_size;
    }
    now.one_target = now.one_target && now.target == target && now.target_size == target_size;
    if (now.count < kMost)
      now.areas[now.count] = area;
    ++now.count;
    if (mode <= 0 || now.count >= last.count)
      return false;
    if (mode == 1) {
      if (last.count > kMost || !last.one_target || !now.one_target || last.target != target || last.target_size != target_size ||
          !ViewsAreSplit(last.areas, last.count, target_size) || !std::equal(now.areas, now.areas + now.count, last.areas))
        return false;
    }
    ++waits;
    return true;
  }
};

}  // namespace banjo::renut_gpu
