/**
 * @file    sdk/src/core/split_access_rule.h
 * @brief   Port 2230 (fh2-recompiled-nx, santiagax99, 2026-12-30): an access of a few bytes whose guest pages have their
 *          backing in two places.
 *
 * The exception handler serves a read of a watched page through the shadow, the second mapping of the page's backing. The
 * shadow follows the guest's addresses only inside one chunk of backing (2 MB, or what one commit made), so an access over
 * the edge of two chunks (an LDP of two guest words, an unaligned vector) could not be served, and the read was tried again
 * for ever. A page is never in two chunks, so such an access has two parts, cut at the page's edge. Pure; tested in
 * tools/tests/split_access_test.py.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rex::switch_fault {

struct SplitAccess {
  uint8_t* first = nullptr;
  uint8_t* second = nullptr;
  size_t first_bytes = 0;
  size_t second_bytes = 0;

  void Gather(uint8_t* out) const {
    std::memcpy(out, first, first_bytes);
    std::memcpy(out + first_bytes, second, second_bytes);
  }
  void Scatter(const uint8_t* in) const {
    std::memcpy(first, in, first_bytes);
    std::memcpy(second, in + first_bytes, second_bytes);
  }
};

constexpr size_t kSplitPage = 0x1000;
constexpr size_t kSplitMaxBytes = 32;  // an LDP / STP of two 128-bit registers

/// The two parts of [address, address + bytes): false when it stays inside one page, or when a part has no backing
/// (shadow_for(address) says nullptr), and then nothing may be read or written through `out`.
template <class ShadowFor>
inline bool SplitAt(uint64_t address, size_t bytes, ShadowFor&& shadow_for, SplitAccess* out) {
  const size_t first = kSplitPage - size_t(address & (kSplitPage - 1));
  if (bytes > kSplitMaxBytes || first >= bytes) return false;
  auto* const a = static_cast<uint8_t*>(shadow_for(address));
  auto* const b = static_cast<uint8_t*>(shadow_for(address + first));
  if (!a || !b) return false;
  *out = {a, b, first, bytes - first};
  return true;
}

/// A read that nothing could serve, and whose page has no watch to end: is it the same one over and over? A few such answers in
/// a row can be other threads ending and setting watches in between; the caller retries those, and gives up on the rest.
struct UnservedReads {
  static constexpr uint32_t kTries = 256;
  uint64_t pc = 0;
  uint64_t address = 0;
  uint32_t count = 0;

  bool Stuck(uint64_t at_pc, uint64_t at_address) {
    if (pc != at_pc || address != at_address) {
      pc = at_pc;
      address = at_address;
      count = 0;
    }
    return ++count > kTries;
  }
};

}  // namespace rex::switch_fault
