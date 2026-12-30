// sub_8215A1F0 - an effect ends: the render and sampler states its passes set go back to the game's defaults.
//
//   r3 = the effect's state (the fields: n_82159148.h). Which states: a bit each, collected at +320 and +384 by the passes.
//
// draw::EndEffect (draw_state.h) is the work, most of it the renderer's (TtPassDefaults); sub_820F0C20's native has it inline.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// the renderer's setters left out, the mean of four calls 383 cycles against 220 (57 %), of another session 298 against 173
// (58 %). Nothing to put back: 12 against 14.
//
// It never declines and returns nothing.
#pragma once
#include "cpu/hot/natives/draw_state.h"

namespace tt::native {

inline bool n_8215A1F0(PPCContext& ctx, uint8_t* base) {
  const uint32_t r1 = ctx.r1.u32;
  ctx.r1.u64 = r1 - 176;
  draw::EndEffect(ctx, base, ctx.r3.u32);
  ctx.r1.u64 = r1;
  return true;
}

}  // namespace tt::native
