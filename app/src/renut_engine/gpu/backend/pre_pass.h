// Port 2173 (2026-12-30): the depth pre-pass of the few draws that hide much (plume_deko3d_pre_pass.inl): its keys and its report.
#pragma once

namespace plume {
struct RenderFramebuffer;
}

namespace renut::gpu {

const plume::RenderFramebuffer *BoundFramebuffer();  // render/draw.cpp: what the open list draws into

namespace pre_pass {

// plume's options as the keys and the in-run A/B's half say (sasrt_gpu_round.cpp ApplyPlume).
void Apply();
// The frame's last list was submitted, by this thread: that of plume's lists.
void FrameEnds();
// A kick would end the list inside the view that gains the most: its draws behind the kick could hide nothing of those before it.
bool HoldsKick();
void Report();  // a line with the deko3d back end's, every 10 s

}  // namespace pre_pass
}  // namespace renut::gpu
