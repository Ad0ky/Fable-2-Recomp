// ssasr-nx (2026-11-28, ssasr_oob_triangles; port 394): where an indexed triangle list whose indices run past its vertex
// buffer's fetch range is cut (render/draw.cpp OobTriangleCount). No project headers, so
// tools/tests/oob_triangles_test.cpp builds it alone.
//
// The 360's vertex fetch returns zeros past the fetch constant's size, so a triangle whose vertices lie past it
// collapses to nothing; Renut converts only the vertices the fetch constant covers, and the GPU would read the rest from
// whatever follows them. ssasr-nx's particle batch: 41,040 indices over the live particles' vertices, its dead quads at
// the list's end. The list is cut at its first triangle reading past the range (any of its three vertices), but only
// when every triangle after it reads past the range too (a suffix of dead ones, renut-ultimate's hardening): a list
// with a triangle wholly in range after one that is not is drawn whole, as before (the 360 would draw that triangle).
#pragma once

#include <cstdint>

namespace renut::gpu::oob {

enum class Verdict {
  kWhole,  // no triangle past the range: drawn as it is
  kCut,    // a suffix past the range: drawn up to it
  kKept,   // a triangle in range after one past it: drawn whole, as before
};

// pgr4-nx, host slice 1, 2026-12-30: CutTriangles' question of one triangle, whether any of its three vertices lies past the range, from its least
// and its greatest index and without the division: vertex >= size / stride is (vertex + 1) * stride > size. 'size' and 'stride' in bytes (stride
// not 0, below 2^20).
constexpr bool TrianglePast(uint32_t a, uint32_t b, uint32_t c, int64_t base, uint32_t size, uint32_t stride) {
  const uint32_t low = a < b ? (a < c ? a : c) : (b < c ? b : c), high = a > b ? (a > c ? a : c) : (b > c ? b : c);
  return base + int64_t(low) < 0 || (base + int64_t(high) + 1) * int64_t(stride) > int64_t(size);
}

// Port 2473 (majistic-nx, kelvynzucco, 2026-12-08): whether a draw's indices are its vertices' numbers at all. A shader with a fetch by a number
// of its own (vfetch in its code: Renut's bound fetches and its fetches by address) takes the index apart: Majin and the Forsaken Kingdom
// draws a wall's pieces as one list whose indices go on past the buffer, vertex = index % vertices, piece = index / vertices. The 360 reads
// nothing past the range there, and every piece but the first was cut away (pillars, walls and roofs missing).
constexpr bool IndexIsVertex(bool bound_fetches, uint32_t memory_fetches) { return !bound_fetches && memory_fetches == 0; }

// 'index(i)': the list's i-th index (byte-swapped already); 'base': the draw's base vertex; 'limit': stream 0's vertex
// count by its fetch constant. Returns the triangles to draw.
template <class IndexFn>
uint32_t CutTriangles(uint32_t triangles, int64_t base, uint32_t limit, IndexFn index, Verdict *verdict) {
  *verdict = Verdict::kWhole;
  if (triangles == 0)
    return 0;
  auto past = [&](uint32_t t) {
    for (uint32_t k = 0; k < 3; ++k) {
      const int64_t vertex = base + int64_t(index(t * 3 + k));
      if (vertex < 0 || vertex >= int64_t(limit))
        return true;
    }
    return false;
  };
  // The last triangle first (a dead suffix ends the list): in range, nothing to scan.
  if (!past(triangles - 1))
    return triangles;
  uint32_t first = triangles - 1;
  for (uint32_t t = 0; t < triangles - 1; ++t)
    if (past(t)) {
      first = t;
      break;
    }
  for (uint32_t t = first + 1; t < triangles - 1; ++t)
    if (!past(t)) {
      *verdict = Verdict::kKept;
      return triangles;
    }
  *verdict = Verdict::kCut;
  return first;
}

}  // namespace renut::gpu::oob
