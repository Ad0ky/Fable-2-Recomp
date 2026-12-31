#pragma once
// Ports 2281 to 2283 (renut_lsfg_keep_2d; the user, 2026-12-30: "can you make lfsg not effect 2D UI elements or movies", "universally"): the renderer's
// half, around the rules of flat_picture_rule.h (where a frame's 2D begins) and flat_cover_rule.h (how much is seen through it). Fed by
// render/flat_notes.inl (draws, clears, resolves), the composite's hook and the Swap; it has the picture without the 2D taken (backend/lsfg_bare.h)
// and says of each frame what it is. All of the render thread, with VideoState::mutex held.
#include <cstdint>

#include "renut_engine/gpu/d3d/d3d.h"
#include "renut_engine/gpu/render/flat_cover_rule.h"
#include "renut_engine/gpu/render/flat_picture_rule.h"

namespace renut::gpu {
struct HostSurface;
}
namespace renut::gpu::flat_frame {

// What of this frame's draws, clears and resolves is looked at. 0 while no frame is generated: that is the one test a draw has.
enum : uint8_t {
  kLookDraws = 1,   // where the 2D begins
  kLookCover = 2,   // the 2D's draws, for the share that is seen through them
  kLookStrips = 4,  // the composite's passes wait for the next draw (g_smaa_strips): they are made before it is looked at
};
extern uint8_t g_look;

// ShaderRecord::view_program and copies_fetch are read here (asked when a shader is made).
constexpr bool RecordsWanted() {
#if defined(RENUT_LSFG)
  return true;
#else
  return false;
#endif
}
// Pictures without the 2D are taken in this frame (render/smaa.cpp: then the scene is smoothed before its 2D as well: port 2081).
bool TakesLocked();

// The game's composite, which its settings name, and the passes behind it are drawn: 'target' holds the finished scene. True: something was recorded.
bool SceneDoneLocked(HostSurface *target);
void SceneWaitsLocked();  // ... the passes come before the next draw

struct Draw {
  HostSurface *target = nullptr;
  flat_picture::Look look;
  bool own_view = false;
  const flat_picture::Note *under = nullptr;  // of the picture a pass reads
  bool copy = false;                          // the pass is a plain copy, nothing blended
  bool samples_cover = false;                 // it samples a picture with the 2D in it otherwise
  flat_cover::Why blend = flat_cover::Why::kNone;
  bool colour = true;                         // it writes some of red, green, blue
};
struct Act {
  bool passed = false;  // passes were recorded: the kept state of the draws is gone
  bool clear = false, on = false;  // Cover::Act
};
Act DrawLocked(const Draw &draw);
// A draw of the scene in a target whose scene goes on: nothing else is asked of it.
bool SceneGoesOnLocked(const HostSurface &target);
// renut_lsfg_keep_2d_check's readout: a draw that nothing is asked of, and why.
void PassedOverLocked(const char *why);
bool CoverBegan();
const flat_picture::Note *TextureLocked(uint64_t page);  // of this frame or an earlier one; null: nothing is known of it
bool OfThisFrame(const flat_picture::Note &note);

void ClearedLocked(const HostSurface *colour, bool whole, bool depth);
// Before a resolve of 'from' into the texture at 'page'. 'whole': of all of it; 'in_place': texel for texel, from the corner. True: a pass was recorded.
bool ResolvedLocked(HostSurface *from, uint64_t page, bool whole, bool in_place);
// One view of the EDRAM gets what another holds.
void CarriedLocked(const HostSurface *from, const HostSurface *to);
// The frame is over; the game shows the texture at 'page' (FlatShownLocked, draw.h).
void ShownLocked(uint64_t page);
bool Idle();  // no frame is generated, and none was
// The 4 KB page a texture lies at, by its header or by 'format': what a resolve wrote is found by it whichever header names it. 0: none.
uint64_t PageOf(uint32_t texture_va, const d3d::TextureFetchConstant *format = nullptr);

}  // namespace renut::gpu::flat_frame
