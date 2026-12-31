// Port 2435 (fc4-nx, Steammaker212, 2026-12-30; its color_to_zs_ps.hlsl, renut_restore_stencil_copy): the EDRAM depth restore's depth and
// all eight stencil bits in one pass, as the two words a pixel of a 32-bit float depth and stencil image is made of (deko3d's
// ZF32_X24S8). A raw copy then puts them into the depth target (render/draw.cpp, RestorePairByCopyLocked): one draw and one copy instead
// of the depth's pass and a full-screen pass a stencil bit, as no pixel shader can write the stencil there. The words are read, the
// halves swapped and the depth made as in depth_restore_ps.hlsl, whose text this is.
//   g_Push.param1 : 0: the depth from the words; below 0: the depth target's own, which stays (port 2433), from slot -param1 - 1
#define DEPTH_RESTORE_PAIR
#include "depth_restore_ps.hlsl"
