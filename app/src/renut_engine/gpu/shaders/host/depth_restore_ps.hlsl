// sasrt-nx (2026-10-20): the EDRAM depth restore. A game restores a depth for a later pass by drawing the resolved depth words
// (an 8_8_8_8 view of its depth resolve) as colour into the EDRAM where that pass's depth buffer then sits, and binding the same
// EDRAM as depth: on the console the bits are the depth. Sonic Transformed's copy shader swaps the two 40-pixel halves of every
// 80-pixel EDRAM tile column on the way, as a depth tile keeps its halves the other way round from a colour tile; the words then
// land where the depth tile reads them. Renut keeps a host target per surface, so this pass turns the colour target's words into
// the depth target's depth (render/draw.cpp, RestoreDepthFromColorLocked): depth pixel x takes the colour texel at x with its
// halves swapped back. present_vs draws the fullscreen triangle.
//   g_Push.textureIndex : the colour target's slot (its words, least significant byte first: depth_resolve.hlsli)
//   g_Push.param0       : 1 for D24FS8 (20e4 float depth), 0 for D24S8
//   g_Push.param1       : > 0: that depth everywhere (a diagnostic); port 442 (Theft4-NX, renut_restore_stencil): -1 to
//                         -8, the stencil pass of bit -param1 - 1 (discarded where the word's bit is clear; the pipeline
//                         writes that bit, depth writes off)
//   g_Push.scale.x      : port 428 (Theft4-NX, renut_restore_guest_tiles): the depth target's render scale (host pixels a
//                         guest pixel); 1 with the key off
#include "utility.hlsli"
#include "half_tile_swap.hlsli"  // SwapHalfTileAt: ports 428 (Theft4-NX's ReNut R3 fix 00683a5) and 2590

float DecodeFloat20e4(uint value)
{
    const uint exponent = value >> 20;
    const uint mantissa = value & 0xFFFFF;
    if (exponent == 0)
        return float(mantissa) * (1.0 / 17179869184.0); // 2^-34 steps, as EncodeFloat20e4 writes them
    return asfloat(((exponent + 112) << 23) | (mantissa << 3));
}

#ifdef DEPTH_RESTORE_PAIR  // port 2435: depth_restore_pair_ps.hlsl
uint2 main(float4 position : SV_Position) : SV_Target0
{
    const int2 here = int2(position.xy) + int2(g_Push.translate);
    const float4 c = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)].Load(int3(SwapHalfTileAt(here.x, g_Push.scale.x), here.y, 0));
    const uint4 b = uint4(round(saturate(c) * 255.0));
    const uint depth24 = b.y | (b.z << 8) | (b.w << 16);
    float depth;
    if (g_Push.param1 < 0.0)
        depth = g_Textures[NonUniformResourceIndex(uint(-g_Push.param1 - 1.0))].Load(int3(here, 0)).x;
    else
        depth = g_Push.param0 != 0.0 ? DecodeFloat20e4(depth24) : float(depth24) * (1.0 / 16777215.0);
    return uint2(asuint(depth), b.x);
}
#else
float main(float4 position : SV_Position) : SV_Depth
{
    if (g_Push.param1 > 0.0)
        return g_Push.param1;
    int2 texel = int2(position.xy) + int2(g_Push.translate);
    // The other 40-pixel half of the texel's 80-pixel EDRAM tile column (in guest pixels: half_tile_swap.hlsli).
    texel.x = SwapHalfTileAt(texel.x, g_Push.scale.x);
    const float4 c = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)].Load(int3(texel, 0));
    const uint4 b = uint4(round(saturate(c) * 255.0));
    const uint word = b.x | (b.y << 8) | (b.z << 16) | (b.w << 24);
    // Port 442 (2026-11-30; Theft4-NX's U13): the stencil is the word's low byte (depth_resolve.hlsli writes the depth
    // target's stencil there); a pixel shader cannot write the stencil on every back end (deko3d), so one pass a bit.
    // Port 1263 (MPayne3-nx, renut_restore_stencil_adaptive): -9 to -16, the pass that clears bit -param1 - 9 (discarded
    // where the word's bit is set; the pipeline writes 0).
    if (g_Push.param1 < 0.0)
    {
        const uint code = uint(-g_Push.param1 - 1.0);
        const bool set = ((word >> (code & 7u)) & 1u) != 0u;
        if (code < 8u ? !set : set)
            discard;
    }
    const uint depth24 = word >> 8;
    return g_Push.param0 != 0.0 ? DecodeFloat20e4(depth24) : float(depth24) * (1.0 / 16777215.0);
}
#endif
