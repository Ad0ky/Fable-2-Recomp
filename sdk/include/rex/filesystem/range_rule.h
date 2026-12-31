// Port 2437 (F3NX, YottaImoto, 2026-12-30, from FNV-NX, CypherNoodle; their fnv_io_range_subreads): where a read lies in a kept range of its
// file (host_path_file.cpp's range cache). The one place the condition stands in; tools/tests/range_inside_test.py.
#pragma once

#include <cstdint>

namespace rex::filesystem {

constexpr uint64_t kNotInside = ~uint64_t(0);

// The place of the read [at, at + length) in the `kept` bytes from `start`, when it lies in them whole; kNotInside otherwise. A
// read that goes past the kept bytes is never cut short: only the disk knows whether the file ends there.
constexpr uint64_t PlaceInRange(uint64_t start, uint64_t kept, uint64_t at, uint64_t length) {
  if (!length || at < start) return kNotInside;
  const uint64_t skip = at - start;
  return skip < kept && length <= kept - skip ? skip : kNotInside;
}

}  // namespace rex::filesystem
