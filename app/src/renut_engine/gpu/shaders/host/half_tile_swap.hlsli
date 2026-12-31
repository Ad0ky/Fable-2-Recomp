// Port 2590 (MPayne3-nx, maafeu, 2026-12-30): the EDRAM depth restore's half-tile swap in one place, for the shader that writes the depth
// (depth_restore_ps.hlsl) and the one that reads the same texels' stencil first (restore_stencil_cs.hlsl).
// In the C++ subset too: tools/tests/half_tile_swap_test.cpp includes this file.
//
// Port 428: an EDRAM tile column is 80 *guest* pixels wide, so the swap of its two halves is made in guest pixels and brought
// back to host pixels; scale: host pixels a guest pixel.
// Port 2590: the guest column is taken from the host pixel's centre. A half's edge is a whole host pixel at most heights (40
// guest pixels are 38 at 684 lines), so host_x / scale is exactly 40, 80, ... there, and a GPU's division (a reciprocal good
// to a step, then a product) came out just under it: that column took the wrong half, a line one pixel wide every 40 guest
// pixels (seen on MPayne3-nx's console at 540 to 702 lines). The centre is far from any edge there. At other heights it is a
// multiple of 1/18 of a host pixel away, and at odd ones it can lie on the edge itself: 1/64 more gives those to the half on
// the right, as the rasterizer gives the game's own rectangle the centre on its left edge. At scale 1 nothing changes.
#ifndef HALF_TILE_SWAP_HLSLI
#define HALF_TILE_SWAP_HLSLI

int SwapHalfTileAt(int host_x, float scale_given)
{
    const float scale = max(scale_given, 1e-3);
    const int guest = int(floor((float(host_x) + 0.515625) / scale));
    const int swapped = (guest % 80) < 40 ? guest + 40 : guest - 40;
    return host_x + int(round(float(swapped - guest) * scale));
}

#endif  // HALF_TILE_SWAP_HLSLI
