// banjo-nx (2026-12-29, banjo_renut_fetch_kept): the guest bytes a fetch constant's buffer is copied with, for the short way to the fetch
// cache's kept copy: the same range as UploadVertexFetchData gathers (the 256 bytes before the buffer with it, where they can be read), which
// is what the kept copy is found by. A pure rule: tools/tests/fetch_kept_test.py compares it with that function's own text.
#pragma once

#include <cstdint>

namespace renut::gpu::fetch_kept {

constexpr uint32_t kLeadBytes = 256;

struct Range {
  uint32_t guest = 0;  // the buffer itself
  uint32_t size = 0;   // with the lead
  uint32_t lead = 0;   // bytes before the buffer copied with it
};

// 'readable()': whether the 256 bytes before the buffer can be read; asked only when they lie in the page before.
template <typename Readable>
[[gnu::always_inline]] inline Range RangeOf(uint32_t w0, uint32_t w1, bool lead, bool guard, uint32_t most, Readable &&readable) {
  Range r{w0 & ~3u, w1 & 0x3FFFFFCu, 0};
  if (r.size > most)
    r.size = most;
  if (lead && r.size && r.guest >= kLeadBytes && r.size + kLeadBytes <= most &&
      (!guard || (r.guest & 0xFFFu) >= kLeadBytes || readable())) {
    r.size += kLeadBytes;
    r.lead = kLeadBytes;
  }
  return r;
}

}  // namespace renut::gpu::fetch_kept
