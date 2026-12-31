// Port 2136 (pgr4-nx's find, 2026-12-30): what the in-run A/B's half is called in the names of kept things (the spec answers, the pipelines'
// entries, the state objects). A number whose key can change what such a thing holds has to be in its name, or the off half would draw by the on
// half's answers. Every other number is 0 there: with it in the name all of them were made again behind each change of halves, in both halves,
// and drove the other half's out of their tables. Which numbers change none is listed here; one that is missing costs that, a wrong one
// spoils the measurement: a number belongs in the list only if its key reaches neither MakeKey, a specialisation word nor GetPipelineLocked.
// AbApply (banjo_renut_tuning.cpp) puts the answer beside the word: a draw reads it and compares nothing.
#pragma once
namespace banjo::renut_gpu {
struct AbNumbers {
  int first, last;
};
inline constexpr AbNumbers kAbNamesNothing[] = {
    {1100, 1100},     // renut_steady_draw: which way a draw goes
    {1220, 1220},     // renut_state_objects: likewise
    {1310, 1310},     // renut_view_cull: whether a draw is made (port 2166)
    {1311, 1311},     // renut_pre_pass: whether a draw is made in front of the view as well (port 2173)
    {2337, 2339},     // which of their shaders the passes of CMAA2 and SMAA take
    {2435, 2435},     // renut_restore_stencil_copy: how the EDRAM depth restore writes the stencil
    {2471, 2471},     // renut_stage_texel_memo: where a texel step's size comes from (port 2471)
    {3202, 3202},     // renut_records_outside_plain: how a count is read (port 2169)
    {3300, 3302},     // the fetch section the short way, two asks ahead (port 2129)
    {3400, 3405},     // texture slots, the ring's gate, the unlock notes (port 2127)
    {3449, 3449},     // ... all of them
    {4100, 4100},     // the lean replay loop (port 2130)
    {4102, 4103},     // a shader's record asked an op ahead; the straight way of a replayed draw
    {4110, 4111},     // where a draw is asked whether the view sees it; a recorded op's objects by their place in the last recording
    {4113, 4113},     // a recorded op's targets on the guest's stack
    {4160, 4163},     // the usual replayed draw in a short form of its own: which way a draw goes; which of its pipeline's two places is asked first; the
                      // names of the slots left empty; which way a draw with other words of the state goes
    {4200, 4203},     // constants read where they stand (port 2134); what the shaders exported, in one pass (2147); small levels by rows (2140)
    {4250, 4251},     // a replayed draw's buffers (port 2132); a draw's kept fetch copies found directly (2159)
    {4253, 4255},     // a recorded op's chunks gone over once, its slot words; the short fetch section with the cache's copies
    {4257, 4258},     // a recorded draw's bind, the recording devices' setters (2161, 2162)
    {4260, 4261},     // a replayed draw's texture slots by the names of their objects; its float constants' own way
    {4300, 4301},     // a replayed draw's texture slots (port 2133); the length of the shaders' list
    {4310, 4311},     // a replayed draw's shader records from its op; its spec answers and its pipeline by their name in the order of the last frame
    {4320, 4322},     // which code a pipeline's bind takes (banjo_gpu1_other_cache; banjo_gpu1_point_gs, _vs)
    {4324, 4324},     // ... and whether a point sprite's is the strip one (banjo_gpu1_point_strip)
    {4340, 4341},     // draws of a mesh's copies, and of vertices on bones, left out when all of them lie outside the view
    {4342, 4343},     // depth alone: other indices for the same triangles, and their order
    {4344, 4344},     // which draws the recording threads ask whether the view sees them
    {4345, 4346},     // whether a resolve left in a target's image is copied out before a pass over all of it, or a clear of the depth beside it
    {4420, 4422},     // the images, copies and conversions behind the scene and between the passes
    {4424, 4425},     // ... (4424: that draw's own pipeline is under a key of its own content)
    {4450, 4450},     // the words an indexed draw is written with
    {4454, 4456},     // draws made in parts: which triangles of the same draw
    {4304, 4304},     // one declaration for all shaders that bring the same (2160): its layout's hash is the shader's own
    {4500, 4502},     // broken triangles cut before the short ways (renut_oob_first): which way a draw is asked
    {4600, 4601},     // the chunks every draw looks at, compared where a held draw is queued
    {4700, 4701},     // a mesh object for every part of its buffers
    {5100, 5103},     // the slots that stand since the last fill, stacked ones, another sampler, the epoch's buckets
    {5149, 5149},     // ... all four of them
    {5200, 5200},     // the words that changed in a recorded op
    {5202, 5202},     // a draw that skins once a frame the fast way
    {5210, 5210},     // kept answers looked for where the last frame had them
    {4900, 4903},     // a row of predication calls; the boolean constants and six more states in their hooks; two of the setters' (port 2168)
    {5220, 5222},     // what a draw is told about pending exports instead of asking; buffers read by address bound by short ways
    {3900, 3901},     // a fast draw's kept headers in one pass, its lines asked for (port 2205)
    {6000, 6001},     // the pass over the slots a fill may keep (port 2204)
    {6049, 6049},     // ... both of them
    {6100, 6101},     // the vertex fetch section's lookups and marks (port 2207)
    {6200, 6203},     // a draw's float constants and the shared block's lines (port 2206)
    {6299, 6299},     // ... all of them
    {100000, 1000000},  // Table Tennis' own (TtAbOn)
};
constexpr int AbNameOf(int off) {
  for (const AbNumbers &n : kAbNamesNothing)
    if (off >= n.first && off <= n.last)
      return 0;
  return off;
}
// Port 2146 (rr6-nx's find, 2026-12-30): the memory predictor's numbers are 0 for the renderer (g_ab_off, g_ab_off_plain, g_ab_off_kept).
// In a measurement build (RENUT_PREFETCH_AB) 623 to 639 are the groups of its rules and nothing else: 630 to 636 are the numbers of graphics keys as
// well (630 of renut_deko3d_sunk_stencil), and an A/B of rule group 1 had that key's work in it. The helper threads' own numbers (AbApply's
// rex_runahead_ab_off_) reach no code of the renderer; under their names every kept answer was made again behind each change of halves.
constexpr int AbRendererOf(int target, bool prefetch_build) {
  if (prefetch_build && target >= 623 && target <= 639)
    return 0;
  if (target == 614 || target == 615 || target == 660 || (target >= 676 && target <= 679) || target == 688 || target == 689 || (target >= 1300 && target <= 1304))
    return 0;
  return target;
}
#if defined(RENUT_PREFETCH_AB)
inline constexpr bool kPrefetchAbBuild = true;
#else
inline constexpr bool kPrefetchAbBuild = false;
#endif
}  // namespace banjo::renut_gpu
