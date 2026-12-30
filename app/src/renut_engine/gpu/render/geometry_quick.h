// banjo-nx (2026-12-29; banjo_renut_geometry_quick, A/B 4250): the small rules of a replayed draw's short way to its whole buffers
// (render/draw.cpp GeometryObjectsQuick). A pure header: tools/tests/geometry_quick_test.py.
#pragma once

#include <cstdint>

#include "renut_engine/gpu/render/pending_export_rule.h"

namespace renut::gpu::geometry_quick {

// The pieces of memory (pending_export_rule.h) that the pages of 'word' lie in (mesh_pages.h: the first page in 17 bits, how many follow above).
// All of them for a word of 0, which says nothing: each range is asked then.
[[gnu::always_inline]] inline uint64_t PiecesOfPages(uint32_t word) {
  return word ? pending_export::PiecesOf((word & 0x1FFFFu) << 12, ((word >> 17) + 1u) << 12) : ~uint64_t(0);
}

// The kick interval whose low 32 bits an answer keeps, whole: the newest one with them that is not after 'now'.
constexpr uint64_t Interval(uint32_t low, uint64_t now) { return now - uint32_t(uint32_t(now) - low); }

}  // namespace renut::gpu::geometry_quick
