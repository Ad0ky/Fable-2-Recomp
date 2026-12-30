// Port 2195 (from chaves-kart-nx 0.0.3's black grass, 2026-12-30): a vertex stream with a stride of 0 gives every index the same
// vertex (Unreal Engine 3 binds one white vertex so where a mesh has no colours of its own). Neither back end takes a stride from the
// draw: deko3d and Vulkan both step by the pipeline's, so every vertex but the first read past the one that was there and came out as
// zeros. Here that one vertex is written as many times as the draw's range has vertices.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace renut::gpu::repeat_vertex {

constexpr uint32_t kMaxStride = 512;  // >= the largest HostVertexStream::host_stride (29 * 16 = 464)
constexpr uint32_t kStep = 256;       // copies are made in steps of this many: draws of about the same size share one upload

// How many copies a draw of 'range' vertices takes; 0: the stream is not repeated (no stride, one too large, or a range no draw has).
constexpr uint32_t Copies(uint32_t range, uint32_t host_stride) {
  if (!host_stride || host_stride > kMaxStride || range > UINT32_MAX / kMaxStride - kStep)
    return 0;
  return (std::max<uint32_t>(range, 1) + kStep - 1) / kStep * kStep;
}

// 'one' (host_stride bytes) written 'copies' times from 'to' on. 'to' may be memory the CPU does not cache: it is only written, in order.
inline void Write(uint8_t *to, const uint8_t *one, uint32_t host_stride, uint32_t copies) {
  alignas(16) uint8_t block[2 * kMaxStride];
  if (!host_stride || host_stride > kMaxStride)
    return;
  const uint32_t in_block = std::min<uint32_t>(uint32_t(sizeof(block)) / host_stride, copies);
  for (uint32_t i = 0; i < in_block; ++i)
    std::memcpy(block + size_t(i) * host_stride, one, host_stride);
  while (copies) {
    const uint32_t n = std::min(copies, in_block);
    std::memcpy(to, block, size_t(n) * host_stride);
    to += size_t(n) * host_stride;
    copies -= n;
  }
}

}  // namespace renut::gpu::repeat_vertex
