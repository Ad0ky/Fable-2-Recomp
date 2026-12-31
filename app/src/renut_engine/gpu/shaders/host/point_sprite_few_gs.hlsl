// banjo-nx (2026-12-30, banjo_gpu1_point_gs): point_sprite_gs.hlsl writing only what a pixel shader takes that reads nothing but
// TEXCOORD0, TEXCOORD1, COLOR0 and the point coordinate.
#define RENUT_GS_FEW 1
#include "point_sprite_gs.hlsl"
