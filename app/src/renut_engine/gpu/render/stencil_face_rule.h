// Port 2234 (fh2-recompiled, Gabrick75, its aa46c72b5; 2026-12-30): which of the two faces' stencil state a draw takes.
//
// RB_DEPTHCONTROL bit 7 (D3DRS_TWOSIDEDSTENCILMODE) gives the back faces a test and operations of their own. Only polygons have a back
// face: rectangle lists, points and lines are always "front" to the Xenos (sdk/include/rex/graphics/util/draw.h, IsPrimitivePolygonal).
// The host draws a rectangle, or a point's sprite, as two triangles, and one whose corners run the other way took the back face's
// state: Forza Horizon 2's cockpit view covers the screen with a rectangle where the stencil says "interior", with ALWAYS as the back
// face's test, so the windows were covered too and the world behind them was grey.
//
// The second rule: the back faces have a reference and masks of their own too (RB_STENCILREFMASK_BF), and the host has one set for both.
// Where the front faces are culled only back faces are drawn, so theirs are the right ones (as Xenia's Direct3D 12 back end picks).
// Header-only, no renderer types (tools/tests/stencil_face_rule_test.py).
#pragma once

#include <cstdint>

namespace renut::gpu {

inline constexpr uint32_t kTwoSidedStencil = 0x80u;  // RB_DEPTHCONTROL.backface_enable
inline constexpr uint32_t kStencilFrontOnly = 16u;   // PipelineKey::mode_control bit 4 (older pipeline lists have it clear)

// By the Xenos' primitive type: points 1, lines 2, 3 and 12, rectangles 8.
constexpr bool HasBackFace(uint32_t primitive) {
  return !(primitive == 1u || primitive == 2u || primitive == 3u || primitive == 8u || primitive == 12u);
}

// The key's bit: only for a draw that would otherwise use the back face's state, so every other draw keeps its key.
constexpr uint32_t StencilFrontOnlyBit(uint32_t primitive, uint32_t depth_control) {
  return (depth_control & (kTwoSidedStencil | 1u)) == (kTwoSidedStencil | 1u) && !HasBackFace(primitive) ? kStencilFrontOnly : 0u;
}

// RB_DEPTHCONTROL as the pipeline uses it.
constexpr uint32_t DepthControlForFaces(uint32_t depth_control, uint32_t mode_control) {
  return (mode_control & kStencilFrontOnly) ? depth_control & ~kTwoSidedStencil : depth_control;
}

// The reference and masks (bits 0-7, 8-15 and 16-23 the write mask). 'depth_control' is DepthControlForFaces' answer, 'mode_control' the
// key's: bit 0 the front faces culled, bit 1 the back ones. The renderer tells whether a draw writes the stencil by the front's write mask;
// where that is 0 and the back's is not, the front's words stay: a target taken for read-only is not written.
constexpr uint32_t StencilRefMaskForFaces(uint32_t ref_mask, uint32_t ref_mask_back, uint32_t depth_control, uint32_t mode_control) {
  if (!(depth_control & kTwoSidedStencil) || (mode_control & 3u) != 1u)
    return ref_mask;
  if (!(ref_mask & 0xFF0000u) && (ref_mask_back & 0xFF0000u))
    return ref_mask;
  return ref_mask_back;
}

static_assert(StencilFrontOnlyBit(8, 0x87005F1) == 16u && StencilFrontOnlyBit(4, 0x87005F1) == 0u && StencilFrontOnlyBit(8, 0x8700571) == 0u);
static_assert(DepthControlForFaces(0x87005F1, 16u) == 0x8700571 && DepthControlForFaces(0x87005F1, 3u) == 0x87005F1);
static_assert(StencilRefMaskForFaces(0xFFFF01, 0xFFFF02, 0x81, 1) == 0xFFFF02 && StencilRefMaskForFaces(0xFFFF01, 0xFFFF02, 0x81, 2) == 0xFFFF01);

}  // namespace renut::gpu
