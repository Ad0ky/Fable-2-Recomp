// One host level of a scaled resolve destination (textures.cpp,
// UpdateResolveMipsLocked): each texel is the average of the 2x2 texels of
// the level above it covers (level 0, or the previous level's target; a level
// of one texel is its own neighbour). present_vs draws the fullscreen
// triangle; the scissor limits it to the resolved area.
// Port 2519 (FNV-NX, CypherNoodle, 2026-12-30): param1 not 0, one filtered sample where the four texels meet (the linear
// filter's weights are 1/4 each there); scale is 2 / the source's size, so position (x + 0.5) * scale is that corner. Else the
// four texels are read with Load, for the formats the filter cannot mean as the shader does; translate is the source's last
// texel. (There was a loop over a box from the constants, always 2x2, and a query of the source's size.)
#include "utility.hlsli"

float4 main(float4 position : SV_Position) : SV_Target0
{
    Texture2D<float4> source = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)];
    [branch]
    if (g_Push.param1 != 0.0)
        return source.SampleLevel(g_Samplers[NonUniformResourceIndex(g_Push.samplerIndex)], position.xy * g_Push.scale, 0.0);
    const int2 near = int2(position.xy) * 2;
    const int2 far = min(near + 1, int2(g_Push.translate));
    float4 sum = source.Load(int3(near, 0));
    sum += source.Load(int3(far.x, near.y, 0));
    sum += source.Load(int3(near.x, far.y, 0));
    sum += source.Load(int3(far, 0));
    return sum * 0.25;
}
