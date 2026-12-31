// Port 2453 (fc4-nx, Steammaker212, 2026-12-30; its cpu_read_watch of 2026-11-10, reworked), a diagnostic of the PC build, renut_diag_cpu_reads:
// which resolve destinations the game's CPU reads or writes. The renderer keeps a resolve's picture in a host texture and does not write the
// guest memory it is for: a game that reads one there (an auto exposure, a save's picture, a light grid) reads what the CPU last left. The
// fault shows as a white or black scene, and the keys that copy such a resolve back (sasrt_renut_resolve_readback,
// nier_resolve_level_readback, renut_resolve_lock_by_memory) have to be told or need to know which. No other header of the project, so that
// tools/tests/cpu_read_watch_test.cpp runs cpu_read_watch.cpp.
#pragma once
#include <cstddef>
#include <cstdint>

namespace renut::gpu::cpu_read_watch {

struct Destination {
  uint32_t address = 0;  // guest physical
  uint16_t width = 0, height = 0;
  uint32_t format = 0;
  uint32_t bytes = 0;
};
struct Hit {
  Destination destination;
  uint32_t offset = 0;  // from its start; not less than 'bytes': beside it, on one of its pages
  bool write = false;
  uint64_t code = 0;    // the instruction, from the start of its module
  uint32_t thread = 0;
};

// The memory of a destination, in each place the guest reaches it by ('views', its first byte): the first access to each page from here on is
// noted, once. Pages watched already stay so. False: nothing watched (not Windows, no room, nothing given).
bool Watch(const Destination &destination, uint8_t *const *views, size_t view_count);
// The hits since the last call, at most 'room'.
size_t Take(Hit *out, size_t room);

}  // namespace renut::gpu::cpu_read_watch
