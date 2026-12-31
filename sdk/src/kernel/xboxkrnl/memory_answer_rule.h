#pragma once
// Port 2314 (TD-nx, ramonDias07, 2026-12-30): what MmQueryStatistics says is free, less what a port keeps back for the renderer's own
// blocks (memory_query_headroom_mb).
#include <cstdint>

namespace rex::kernel::xboxkrnl {

constexpr uint32_t FreePagesTold(uint32_t free_pages, int32_t kept_back_mb) {
  const uint32_t kept = kept_back_mb > 0 ? uint32_t(kept_back_mb < 512 ? kept_back_mb : 512) * 256u : 0u;  // (pages of 4 KB)
  return free_pages > kept ? free_pages - kept : 0u;
}

}  // namespace rex::kernel::xboxkrnl
