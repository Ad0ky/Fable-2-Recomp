// Port 2338 (Sonic Unleashed's deko3d port, 2026-12-30; renut_smaa_both_ends): smaa_weights_ps.hlsl with an edge's two ends looked for at once.
// SMAA walks along an edge to its left end, then to its right one (or up, then down): up to 8 reads each, one waiting for the other. Here
// a turn of one loop reads a place of each, so a pixel waits for the texture unit half as often. A search that has stopped reads its last
// place again until the other has stopped too, and says the same. Every number is made by SMAA.hlsl's own steps in their order: the same
// weights, bit for bit (tools/tests/aa_fast_forms_test.py). The high preset (smaa_weights_high_both_ps.hlsl) likewise: its diagonals and
// corners are SMAA.hlsl's functions as they are.
#ifndef SMAA_PRESET_HIGH
#define SMAA_PRESET_MEDIUM
#endif
#include "smaa.hlsli"

// SMAASearchXLeft and SMAASearchXRight, or YUp and YDown, together. AT(x): the place x along the line; ALONG: its edges, the searched
// line's second (.rg along x, .gr along y). size: a pixel along the line. ends: SMAA's furthest places.
#define SMAA_BOTH_ENDS(back, forth, AT, ALONG, size, ends, result) \
    { \
        float backNext, forthNext; \
        float2 eBack, eForth; \
        bool more, moreForth; \
        [loop] \
        do \
        { \
            eBack = SMAASampleLevelZero(edgesTex, AT(back)).ALONG; \
            eForth = SMAASampleLevelZero(edgesTex, AT(forth)).ALONG; \
            backNext = mad(-2.0, size, back); \
            forthNext = mad(2.0, size, forth); \
            more = and(and(backNext > ends.x, eBack.y > 0.8281), eBack.x == 0.0); \
            moreForth = and(and(forthNext < ends.y, eForth.y > 0.8281), eForth.x == 0.0); \
            back = select(more, backNext, back); \
            forth = select(moreForth, forthNext, forth); \
        } while (or(more, moreForth)); \
        result.x = mad(size, mad(-(255.0 / 127.0), SMAASearchLength(SMAATexturePass2D(searchTex), eBack, 0.0), 3.25), backNext); \
        result.y = mad(-size, mad(-(255.0 / 127.0), SMAASearchLength(SMAATexturePass2D(searchTex), eForth, 0.5), 3.25), forthNext); \
    }

float4 Weights(float2 texcoord, float2 pixcoord, float4 offset[3], SMAATexture2D(edgesTex), SMAATexture2D(areaTex), SMAATexture2D(searchTex))
{
    float4 weights = float4(0.0, 0.0, 0.0, 0.0);
    float2 e = SMAASample(edgesTex, texcoord).rg;

    SMAA_BRANCH
    if (e.g > 0.0) // An edge above.
    {
#if !defined(SMAA_DISABLE_DIAG_DETECTION)
        weights.rg = SMAACalculateDiagWeights(SMAATexturePass2D(edgesTex), SMAATexturePass2D(areaTex), texcoord, e, float4(0.0, 0.0, 0.0, 0.0));
        SMAA_BRANCH
        if (weights.r == -weights.g)
        {
#endif
        float back = offset[0].x, forth = offset[0].z;
        float2 ends;
#define SMAA_AT_X(x) float2(x, offset[0].y)
        SMAA_BOTH_ENDS(back, forth, SMAA_AT_X, rg, SMAA_RT_METRICS.x, offset[2].xy, ends)
        const float2 d = abs(round(mad(SMAA_RT_METRICS.zz, ends, -pixcoord.xx)));
        const float e1 = SMAASampleLevelZero(edgesTex, float2(ends.x, offset[1].y)).r;
        const float e2 = SMAASampleLevelZeroOffset(edgesTex, float2(ends.y, offset[1].y), int2(1, 0)).r;
        weights.rg = SMAAArea(SMAATexturePass2D(areaTex), sqrt(d), e1, e2, 0.0);
        SMAADetectHorizontalCornerPattern(SMAATexturePass2D(edgesTex), weights.rg, float4(ends.x, texcoord.y, ends.y, texcoord.y), d);
#if !defined(SMAA_DISABLE_DIAG_DETECTION)
        }
        else
            e.r = 0.0;
#endif
    }

    SMAA_BRANCH
    if (e.r > 0.0) // An edge at the left.
    {
        float back = offset[1].y, forth = offset[1].w;
        float2 ends;
#define SMAA_AT_Y(y) float2(offset[1].x, y)
        SMAA_BOTH_ENDS(back, forth, SMAA_AT_Y, gr, SMAA_RT_METRICS.y, offset[2].zw, ends)
        const float2 d = abs(round(mad(SMAA_RT_METRICS.ww, ends, -pixcoord.yy)));
        const float e1 = SMAASampleLevelZero(edgesTex, float2(offset[0].x, ends.x)).g;
        const float e2 = SMAASampleLevelZeroOffset(edgesTex, float2(offset[0].x, ends.y), int2(0, 1)).g;
        weights.ba = SMAAArea(SMAATexturePass2D(areaTex), sqrt(d), e1, e2, 0.0);
        SMAADetectVerticalCornerPattern(SMAATexturePass2D(edgesTex), weights.ba, float4(texcoord.x, ends.x, texcoord.x, ends.y), d);
    }
    return weights;
}

// (only the pixels with an edge pass the depth mask, as in smaa_weights_ps.hlsl)
[earlydepthstencil]
float4 main(SmaaPSInput input) : SV_Target0
{
    float2 pixcoord;
    float4 offset[3];
    SMAABlendingWeightCalculationVS(input.uv, pixcoord, offset);
    return Weights(input.uv, pixcoord, offset, SmaaTexture(g_Push.textureIndex), SmaaTexture(asuint(g_Push.param0)), SmaaTexture(asuint(g_Push.param1)));
}
