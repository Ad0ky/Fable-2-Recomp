/**
 * @file    renut_engine/gpu/render/read_streams.h
 * @brief   Port 2447 (fc4-nx, Steammaker212, 2026-12-30; its banjo_renut_unread_streams, reworked): which vertex streams of a
 *          declaration a vertex shader reads, and the declaration without the others.
 *
 * A game's declaration names more than each of its shaders reads: a shadow pass that takes the position alone out of three streams, or
 * instance data that the shader fetches itself by an index it works out (Far Cry 4: 467 draws a frame in its first village). Such a
 * stream was converted or copied, proven unwritten and bound at every draw all the same, and when the game had just rewritten it, it
 * kept the streams that are read from their whole-buffer copies too.
 *
 * Pure rules, no device: tools/tests/read_streams_test.py.
 */
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>

namespace renut::gpu::read_streams {

// The input locations a program's text reads, a bit each; every bit where that is not known. A text without a list has no input at all or is
// of a tool that made none: 'by_address' (the shader's own table: every input it has is fetched by an index of its own, or it has none)
// decides.
inline uint64_t InputsRead(const uint32_t *locations, size_t count, bool by_address) {
  if (!count)
    return by_address ? 0 : ~uint64_t(0);
  uint64_t inputs = 0;
  for (size_t i = 0; i < count; ++i)
    if (locations[i] < 64)  // (a stream with an element past them is never left out)
      inputs |= uint64_t(1) << locations[i];
  return inputs;
}

// The used streams of 'layout' of which no element is among 'inputs'. One without elements, or with a location past the mask, counts as read.
template <typename Layout>
uint32_t LeftOut(const Layout &layout, uint64_t inputs) {
  uint32_t out = 0;
  for (uint32_t left = layout.used_mask; left; left &= left - 1) {
    const uint32_t stream = uint32_t(std::countr_zero(left));
    const auto &elements = layout.streams[stream].elements;
    bool read = elements.empty();
    for (const auto &e : elements)
      read = read || e.location >= 64 || ((inputs >> e.location) & 1);
    if (!read)
      out |= 1u << stream;
  }
  return out;
}

// 'layout' without the streams 'out'. Its elements, its strides and the slot of its missing inputs stay: the pipeline is made of 'whole',
// the same for every shader, and what is left out is only not looked at by a draw.
template <typename Layout>
void Narrow(Layout &layout, uint32_t out, const Layout *whole) {
  out &= layout.used_mask;
  for (uint32_t left = out; left; left &= left - 1)
    layout.streams[std::countr_zero(left)].used = false;
  layout.used_mask &= ~out;
  layout.left_out = out;
  layout.whole = whole;
}

} // namespace renut::gpu::read_streams
