/**
 * @file    gpu/render/written_channels_rule.h
 * @brief   Port 2433 (fc4-nx, Steammaker212, 2026-12-30; its banjo_renut_color_to_depth_mask, reworked): which bytes of a depth word a
 *          colour target's draws have written, for the EDRAM depth restore (sasrt_renut_depth_restore, render/draw.cpp). Pure; tested
 *          in tools/tests/written_channels_rule_test.cpp.
 *
 * An 8_8_8_8 colour target over a depth target's EDRAM: red is the stencil, green, blue and alpha are the depth. A game that writes its
 * stencil marks with red alone (Far Cry 4, half resolution) leaves the depth standing on the console; taken whole, the colour target's
 * never written bytes replaced it, and smoke and fire were drawn through every object.
 *
 * Only a draw with a part of the channels is noted (few: the others cost nothing); every other write, a clear too, is one of all four.
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

struct WrittenChannels {
  static constexpr uint32_t kAll = 0xF, kStencil = 0x1, kDepth = 0xE;

  uint64_t whole_seq = 0;    // the last write before the present run of partial ones (of all channels, or taken as such)
  uint64_t partial_seq = 0;  // the last partial write noted
  uint64_t channel_seq[4] = {};

  // A draw of the channels 'mask' (1 to 14) gets the number 'seq'; 'before' is the target's write number until now.
  constexpr void Partial(uint64_t before, uint64_t seq, uint32_t mask) {
    if (before != partial_seq)
      whole_seq = before;
    for (uint32_t i = 0; i < 4; ++i)
      if (mask >> i & 1u)
        channel_seq[i] = seq;
    partial_seq = seq;
  }
  // The target's last write gets a later number.
  constexpr void Renumbered(uint64_t before, uint64_t seq) {
    if (before != partial_seq || !before)
      return;
    for (uint64_t &c : channel_seq)
      c = c == before ? seq : c;
    partial_seq = seq;
  }
  // The channels written after 'since', of a target last written at 'write_seq'.
  constexpr uint32_t Since(uint64_t write_seq, uint64_t since) const {
    if (write_seq != partial_seq || !write_seq || whole_seq > since)
      return kAll;
    uint32_t mask = 0;
    for (uint32_t i = 0; i < 4; ++i)
      mask |= uint32_t(channel_seq[i] > since) << i;
    return mask ? mask : kAll;
  }
};

// What the restore writes for these channels: the depth, the stencil. A part of the depth's bytes alone is no depth: all, as before.
struct RestoreParts {
  bool depth = true, stencil = true;
};
constexpr RestoreParts RestorePartsOf(uint32_t channels) {
  if (channels == WrittenChannels::kStencil)
    return {false, true};
  if (channels == WrittenChannels::kDepth)
    return {true, false};
  return {};
}

}  // namespace renut::gpu
