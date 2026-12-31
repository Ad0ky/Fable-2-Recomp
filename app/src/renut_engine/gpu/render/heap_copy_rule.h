/**
 * @file    gpu/render/heap_copy_rule.h
 * @brief   Port 2397 (lego-lord-of-the-rings-nx, g-brrzzn, 2026-12-17; legomovie-nx, 16bryxn, 2026-12-22): the bytes a draw of a "heap copy"
 *          vertex shader moves. Used by render/draw.cpp (HeapCopyLocked), tested by tools/tests/heap_copy_rule_test.cpp.
 *
 * TT Games' engine defragments its GPU heap with a vertex shader without a pixel shader: each vertex fetches eight elements through vertex
 * fetch constant 95 and writes them, unchanged, through one memexport stream, at the element 8 x (vertex - c1.x). The pair of byte orders
 * it uses (8-in-32 read, 8-in-16 written, for four 16-bit channels) puts the bytes back as they were: a byte-for-byte move.
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

inline constexpr uint32_t kHeapCopyFetch = 95;        // the vertex fetch constant the shader reads
inline constexpr uint32_t kHeapCopyElements = 8;      // elements a vertex
inline constexpr uint32_t kPhysicalBytes = 0x20000000u;

struct HeapCopyDraw {
  bool plain = false;                // neither indexed nor tessellated, vertices not the draw's own
  uint32_t start = 0, count = 0;     // vertices
  uint32_t fetch0 = 0, fetch1 = 0;   // the fetch constant's words: type 3 and address, endian and size in dwords
  uint32_t out_base = 0, out_size = 0;  // the export stream's bytes, physical
  uint32_t element = 0;              // bytes an element
  float offset = 0.0f;               // c1.x: the vertex the export's first element belongs to
};

struct HeapCopy {
  uint32_t src = 0, dst = 0, bytes = 0;  // physical; bytes 0: not a copy this rule knows (the GPU makes it)
};

// Every byte lies inside both streams and inside physical memory, or there is no copy.
constexpr HeapCopy HeapCopyOf(const HeapCopyDraw &d) {
  if (!d.plain || !d.count || (d.fetch0 & 3u) != 3u || (d.element != 8 && d.element != 16) || (d.out_base & 3u))
    return {};
  const uint32_t src = d.fetch0 & 0x1FFFFFFCu, src_bytes = ((d.fetch1 >> 2) & 0xFFFFFFu) * 4u;
  const uint32_t dst = d.out_base & (kPhysicalBytes - 1);
  const int64_t stride = int64_t(d.element) * kHeapCopyElements, bytes = int64_t(d.count) * stride;
  int64_t from = 0, to = 0;
  // The Lord of the Rings' form: the draw covers both streams, first byte to last.
  if (d.start || bytes != int64_t(src_bytes) || src_bytes != d.out_size) {
    // The LEGO Movie's: vertices start.. of the source, put where c1.x says.
    if (!(d.offset >= 0.0f && d.offset <= 4294967040.0f) || float(int64_t(d.offset)) != d.offset)
      return {};
    from = int64_t(d.start) * stride;
    to = (int64_t(d.start) - int64_t(d.offset)) * stride;
  }
  if (to < 0 || from + bytes > int64_t(src_bytes) || to + bytes > int64_t(d.out_size) || int64_t(src) + from + bytes > int64_t(kPhysicalBytes) ||
      int64_t(dst) + to + bytes > int64_t(kPhysicalBytes))
    return {};
  return {uint32_t(src + from), uint32_t(dst + to), uint32_t(bytes)};
}

}  // namespace renut::gpu
