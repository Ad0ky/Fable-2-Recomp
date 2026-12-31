// Port 2339 (Sonic Unleashed's deko3d port, 2026-12-30; renut_smaa_edges_short): smaa_edge_quad_rows_ps.hlsl (three samples a pixel, the two steps
// inside the 2x2 quad from the fine derivatives: its notes and smaa_edge_quad_ps.hlsl's say why they are SMAA's own subtractions) with one
// question first: is any of the four steps an edge? Nearly everywhere none is, and nothing more is worked out there. The same edges, copy and
// mask, bit for bit (tools/tests/aa_fast_forms_test.py; on the console banjo_renut_diag_smaa_compare_s). Needs uam patch 17 on deko3d.
//   translate    TWICE the target's size (render/smaa.cpp), for the neighbours outside the quad
//   scale, textureIndex, samplerIndex (point, clamped), param0 (the threshold): as in the other forms
#define SMAA_POINT_FROM_PUSH 1
#include "smaa.hlsli"

struct EdgeInput
{
    float4 position : SV_Position;
    noperspective float2 uv : TEXCOORD0;  // (the triangle has w = 1 all over: a division less)
};

struct EdgeOutput
{
    float2 edges : SV_Target0;
    float4 color : SV_Target1;
    float depth : SV_Depth;
};

float Luma(float2 at)
{
    return dot(SMAASamplePoint(SmaaTexture(g_Push.textureIndex), at).rgb, float3(0.2126, 0.7152, 0.0722));
}

EdgeOutput main(EdgeInput input)
{
    const float2 uv = input.uv, texel = g_Push.scale;
    // The neighbours outside the pixel's quad: left of an even column and right of an odd one, above an even row and below an odd one. They
    // lie as far from the border between the two quads as the pixel does, on its other side. The double of the pixel's place, 2x + 1, is
    // rounded to a multiple of 4 (a float of this size has no finer steps): the double of that border's place, in pixels.
    const float whole = 50331648.0;  // 1.5 * 2^25
    precise float2 border = mad(uv, g_Push.translate, whole) - whole;
    precise float2 outside = mad(border, texel, -uv);

    EdgeOutput output;
    output.color = SMAASamplePoint(SmaaTexture(g_Push.textureIndex), uv);
    const float L = dot(output.color.rgb, float3(0.2126, 0.7152, 0.0722));
    const float inX = ddx_fine(L), inY = ddy_fine(L);
    const float outX = L - Luma(float2(outside.x, uv.y)), outY = L - Luma(float2(uv.x, outside.y));
    float most = max(max(abs(inX), abs(outX)), max(abs(inY), abs(outY)));
    output.edges = float2(0.0, 0.0);
    output.depth = 0.0;

    [branch]
    if (most >= g_Push.param0)
    {
        const bool oddX = outside.x > uv.x, oddY = outside.y > uv.y;
        const float2 before = abs(float2(select(oddX, inX, outX), select(oddY, inY, outY)));  // SMAA's delta.xy: from the left one, from the one above
        const float2 after = abs(float2(select(oddX, outX, inX), select(oddY, outY, inY)));   // and its delta.zw
        float2 edges = step(g_Push.param0, before);
        output.depth = 0.5;  // (no edge of its own, then: one of the two others is its neighbour's)
        [branch]
        if (edges.x + edges.y != 0.0)
        {
            // No edge beside one with more than twice its contrast.
            const float left = Luma(float2(uv.x - texel.x, uv.y)), leftleft = Luma(float2(mad(-2.0, texel.x, uv.x), uv.y));
            const float top = Luma(float2(uv.x, uv.y - texel.y)), toptop = Luma(float2(uv.x, mad(-2.0, texel.y, uv.y)));
            most = max(most, max(abs(left - leftleft), abs(top - toptop)));
            edges *= step(most, SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR * before);
            output.depth = select(edges.x + edges.y != 0.0, 1.0, select(max(after.x, after.y) >= g_Push.param0, 0.5, 0.0));
        }
        output.edges = edges;
    }
    return output;
}
