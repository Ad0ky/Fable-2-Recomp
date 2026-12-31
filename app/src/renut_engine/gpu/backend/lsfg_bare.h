#pragma once
// Ports 2281 to 2283 (renut_lsfg_keep_2d; the user, 2026-12-30: "make lfsg not effect 2D UI elements or movies"): between the renderer, which finds where a
// frame's 2D begins (render/flat_frame.cpp), and the present, which hands frames to the generator (present_bare.inl, in present.cpp). All of the render
// thread, with VideoState::mutex held.
#include <cstdint>

#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/render/flat_picture_rule.h"

namespace renut::gpu::lsfg_bare {

struct From {  // a target or a texture, readable through the renderer's table of textures
  plume::RenderTexture *texture = nullptr;
  plume::RenderTextureLayout *layout = nullptr;
  uint32_t slot = kInvalidDescriptor, width = 0, height = 0;
  bool unorm8 = false;
};
struct Shown {  // what the renderer knows of the frame that is presented next
  flat_picture::Verdict verdict = flat_picture::Verdict::kUnknown;
  bool seen = false;          // the picture taken has the share in its alpha
  const char *why = nullptr;  // of kWhole, or of 'seen' false
};
#if defined(RENUT_LSFG)
// Whether frames are to be looked at: the last present went to the generator, the key is on, it is not the off half of A/B 2281.
bool WantedLocked();
bool Checking();          // renut_lsfg_keep_2d_check: a frame's draws are told now and then
bool SeenWantedLocked();  // and the share is to be kept (renut_lsfg_keep_2d_seen_through; not the off half of A/B 2283)
// The picture without its 2D, as 'from' holds it now, taken as the last present put a frame on the screen. false (and why): not in this frame.
bool TakeLocked(const From &from, const char *&why);
// The share of it that is still seen, from the alpha of what the 2D was drawn into, onto the taken picture's alpha.
bool SeenLocked(const From &from);
void ShownLocked(const Shown &shown);
#else
inline bool WantedLocked() { return false; }
inline bool Checking() { return false; }
inline bool SeenWantedLocked() { return false; }
inline bool TakeLocked(const From &, const char *&) { return false; }
inline bool SeenLocked(const From &) { return false; }
inline void ShownLocked(const Shown &) {}
#endif

}  // namespace renut::gpu::lsfg_bare
