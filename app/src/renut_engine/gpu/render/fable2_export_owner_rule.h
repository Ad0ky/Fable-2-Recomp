// fable2-nx (2026-12-31, the meshes that went wild on the console): which part of a memory export's window is the exported buffer's own.
// Fable 2's stream constant says 86,740 bytes for a buffer whose heap block holds 2 to 64 KB; the shader writes all of them, every frame. What
// lies past the block is other memory: vertices, textures, heap headers. The write-back stops at the block's end (fable2_export_heap_clip), but
// the renderer went on taking the whole window for the export: another mesh in that part was read from the window, and the exported object itself,
// its kept results differing from guest memory past the block, from guest memory: other data's bytes as positions.
// The block's header lies 24 bytes before the buffer: ABCDABCD, then the bytes from the buffer to the next header (0xF80, 0x840, 0x4D40: the
// places where the logs' write-backs stopped).
#pragma once

#include <cstdint>

namespace fable2::export_owner {

inline constexpr uint32_t kHeaderBefore = 24;
inline constexpr uint32_t kMarker = 0xABCDABCDu;

// The window's own bytes: 'marker' and 'block' are the header's first two words (host order).
inline uint32_t Owned(uint32_t size, uint32_t marker, uint32_t block) {
  return marker == kMarker && block && block < size ? block : size;
}
// Whether a read of [base, base + size) is of other memory than the window's buffer: it begins past the buffer's block. One that ends
// where the window ends is a part of the same stream.
inline bool Foreign(uint32_t window, uint32_t window_size, uint32_t owned, uint32_t base, uint32_t size) {
  return owned < window_size && base >= window + owned && base - window + size != window_size;
}
// Whether it reads what the window holds.
inline bool Reads(uint32_t window, uint32_t window_size, uint32_t owned, uint32_t base, uint32_t size) {
  return base < window + window_size && window < base + size && !Foreign(window, window_size, owned, base, size);
}

}  // namespace fable2::export_owner
