// banjo-nx (2026-12-29): whether a draw reads anything that a pending memory export will write. In this game some export is pending at every
// draw (skinned meshes and particles, about ten a frame, written back frames later), and the short ways of a draw refused all of them for it:
// this says which draws it concerns. A pure rule: tools/tests/pending_export_test.py.
//
// The 512 MB of physical memory in 64 pieces of 8 MB, a bit each. The pending exports' pieces are kept in one word (draw.cpp,
// g_export_summary); a draw puts the pieces of all it reads together and compares once. No piece in common: it reads nothing of any of them.
// Otherwise each range is asked by itself (PendingExportSlotsMemo: the 64 KB granules, then the windows).
#pragma once

#include <cstdint>

namespace renut::gpu::pending_export {

constexpr uint32_t kPieceShift = 23;

// The pieces of [physical, physical + size); none for an empty range.
constexpr uint64_t PiecesOf(uint32_t physical, uint32_t size) {
  if (!size)
    return 0;
  const uint32_t base = physical & 0x1FFFFFFFu;
  const uint32_t first = base >> kPieceShift, end = uint32_t((uint64_t(base) + size - 1) >> kPieceShift), last = end < 63 ? end : 63;
  return (~uint64_t(0) << first) & (~uint64_t(0) >> (63 - last));
}

// A kept "it reads nothing of any of them": right while the pending exports are the ones it was found with ('generation' moves with every
// change of them) and what the draw reads is the same.
constexpr bool Stands(uint64_t kept_generation, uint64_t generation, bool kept, bool inputs_changed) {
  return kept && !inputs_changed && kept_generation == generation;
}

}  // namespace renut::gpu::pending_export
