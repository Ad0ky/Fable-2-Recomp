// Port 2283 (the user, 2026-12-30: see-through parts of the HUD show the moving scene behind them): the alpha of a target that the 2D was drawn into, which
// is the share of the picture below that is still seen (render/flat_cover_rule.h), multiplied onto the alpha of the picture that was taken without the 2D
// (the pipeline blends by zero and the source's alpha, and writes the alpha alone). Placed as the scan-out places the picture (present_ps.hlsl).
#include "utility.hlsli"

struct PSInput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float4 main(PSInput input) : SV_Target0
{
    float seen;
    [branch] if (g_Push.samplerIndex >= 0xFFFFFFFEu)
        seen = g_Textures[NonUniformResourceIndex(g_Push.textureIndex)].Load(int3(int2(input.position.xy), 0)).a;
    else
        seen = SampleBindless(g_Push.textureIndex, g_Push.samplerIndex, input.uv).a;
    return float4(0.0, 0.0, 0.0, seen);
}
