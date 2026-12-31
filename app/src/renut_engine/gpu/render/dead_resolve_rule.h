/**
 * @file    gpu/render/dead_resolve_rule.h
 * @brief   Port 2275 (devilmc-nx, jetstrike94, 2026-12-19; reworked): when a resolve destination of the host is one the game has freed
 *          (render/textures.cpp LookForDeadResolvesLocked). Checked by tools/tests/dead_resolve_rule_test.cpp.
 *
 * A game that makes its texture headers itself, in memory of its own heap, frees them there: D3D is not told, no memory goes back to the
 * system, and what only the GPU has is kept (banjo_renut_keep_gpu_written). So the destinations of every stage stayed: Devil May Cry 4's
 * went from 31 (74 MB) to 408 (515 MB) in 24 minutes, until a target of 32 MB could not be made (the peer's console).
 * One is dead when nothing used it for kDeadIdleFrames, its header describes something else, and its memory is another's: written by the
 * CPU since the header was last seen to stand, or resolved into since through another destination. The console's memory does not hold what
 * it held, so no read can want it.
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace renut::gpu {

constexpr uint64_t kDeadIdleFrames = 600;

// The pages a destination's memory is made of ('page' the first one, 'bytes' behind it), of its base level and of its other levels.
struct DeadPages {
  uint32_t first[2] = {}, count[2] = {};
};
constexpr DeadPages AllPages(const uint32_t (&page)[2], const uint32_t (&bytes)[2]) {
  DeadPages p;
  for (int i = 0; i < 2; ++i)
    if (page[i] && bytes[i])
      p.first[i] = page[i], p.count[i] = uint32_t((uint64_t(bytes[i]) + 0xFFFu) >> 12);
  return p;
}
// Those no other allocation of the game's shares: not the first of each range (a look at a page's card takes the one before it in), nor
// a last part of a page. None for less than two pages: such a one is never found dead.
constexpr DeadPages InnerPages(const uint32_t (&page)[2], const uint32_t (&bytes)[2]) {
  DeadPages p;
  for (int i = 0; i < 2; ++i)
    if (page[i] && (bytes[i] >> 12) >= 2)
      p.first[i] = page[i] + 1, p.count[i] = (bytes[i] >> 12) - 1;
  return p;
}
constexpr bool PagesMeet(const DeadPages &a, const DeadPages &b) {
  for (int i = 0; i < 2; ++i)
    for (int k = 0; k < 2; ++k)
      if (a.count[i] && b.count[k] && a.first[i] < b.first[k] + b.count[k] && b.first[k] < a.first[i] + a.count[i])
        return true;
  return false;
}

// A destination in the list that is gone through, as it was at the last look at it.
struct ListedResolve {
  uint32_t va = 0;
  DeadPages pages;
  uint64_t resolved = 0;  // the frame of its last resolve
};
// Whether one of them was resolved into in a later frame than 'resolved' and reaches the inner pages 'inner'. (One resolved again since it
// was looked at is only found at the next look.)
constexpr bool ResolvedOver(const ListedResolve *list, size_t count, const DeadPages &inner, uint64_t resolved) {
  for (size_t i = 0; i < count; ++i)
    if (list[i].resolved > resolved && PagesMeet(inner, list[i].pages))
      return true;
  return false;
}

enum class DeadStep { Stands, Wait, Look };
// 'first': not looked at before, or resolved into since the last look (a write found now may be from before that resolve). Stands: what is written from here on counts. Look: it is dead if its memory is another's.
constexpr DeadStep NextDeadStep(bool first, bool header_stands, uint64_t frame, uint64_t used) {
  if (first || header_stands)
    return DeadStep::Stands;
  return frame - used >= kDeadIdleFrames ? DeadStep::Look : DeadStep::Wait;
}

}  // namespace renut::gpu
