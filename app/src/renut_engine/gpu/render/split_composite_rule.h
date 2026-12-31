/**
 * @file    gpu/render/split_composite_rule.h
 * @brief   Port 2272 (clos2-nx, jetstrike94, 2026-12-27; hardened): a final composite drawn in two halves by the stencil
 *          (render/draw.cpp CompositeHalfLocked). Checked by tools/tests/split_composite_rule_test.cpp.
 *
 * Lords of Shadow 2's menu book: the composite (pixel shader 2704783DB3104059) draws where stencil bit 7 is clear (EQUAL, reference 0,
 * read mask 0x80), and a plain copy right behind it draws the pages, where the bit is set (NOTEQUAL, the same reference and mask).
 */
#pragma once

#include <cstdint>

namespace banjo::renut_gpu {

// RB_DEPTHCONTROL: bit 0 the stencil test, bit 7 another one for back faces, bits 8-10 its function (0 never, 1 less, 2 equal, 3 less or
// equal, 4 greater, 5 not equal, 6 greater or equal, 7 always): function 7 - f passes exactly where f does not. RB_STENCILREFMASK: the
// reference in bits 0-7, the read mask in bits 8-15 (the write mask above them does not matter to the test).
constexpr uint32_t StencilFunc(uint32_t depth_control) { return (depth_control >> 8) & 7u; }

// Whether a draw covers only what its stencil test lets through. (Another test for back faces: left alone, no composite needs one.)
constexpr bool StencilHalf(uint32_t depth_control, uint32_t ref_mask) {
  return (depth_control & 0x81u) == 1u && StencilFunc(depth_control) != 0 && StencilFunc(depth_control) != 7 && (ref_mask & 0xFF00u) != 0;
}

// Whether the second draw's stencil test passes exactly where the first's did not.
constexpr bool StencilOtherHalf(uint32_t first_control, uint32_t first_ref_mask, uint32_t second_control, uint32_t second_ref_mask) {
  return StencilHalf(first_control, first_ref_mask) && StencilHalf(second_control, second_ref_mask) &&
         StencilFunc(second_control) == 7u - StencilFunc(first_control) && ((first_ref_mask ^ second_ref_mask) & 0xFFFFu) == 0;
}

}  // namespace banjo::renut_gpu
