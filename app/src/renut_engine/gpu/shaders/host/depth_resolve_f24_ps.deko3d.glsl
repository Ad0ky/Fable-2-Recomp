#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// banjo-nx (2026-12-30, banjo_gpu1_depth_resolve_short, A/B 4323): depth_resolve_ps for what the scene's resolves are: a D24FS8 target (its 20e4 word)
// whose stencil goes into the word. The same two values bit for bit (tools/tests/depth_resolve_short_test.py), 27 instructions in place of 51:
//   - the pixel's whole coordinate is the low bits of its position + 2^23 - 0.5 (exact below 2^23), the offset with those bits taken off comes as an int;
//   - the word's exponent, (e - 112) & 15, is e & 15: the float's bits shifted by 3, of which three bytes are taken, whatever is above them;
//   - depths under 2^-14 (and one that is no number) by the other form, picked, not branched to.
#extension GL_ARB_bindless_texture : require
layout(std140, binding = 5) uniform UtilityPush
{
    ivec2 offset;  // the source texel less the pixel, less 0x4B000000 (UtilityPush::scale's bits, which nothing here reads as floats)
    vec2 translate;
    uint textureIndex;
    uint samplerIndex;
    float param0;
    float param1;
} g_Push;
layout(location = 0) out float out_depth;
layout(location = 1) out vec4 out_words;

void main()
{
    ivec2 texel = floatBitsToInt(gl_FragCoord.xy + 8388607.5) + g_Push.offset;
    float depth = texelFetch(sampler2D(uvec2(g_Push.textureIndex, 0u)), texel, 0).x;
    uint stencil = texelFetch(usampler2D(uvec2(g_Push.samplerIndex, 0u)), texel, 0).x;
    uint word = depth >= 6.103515625e-05 ? floatBitsToUint(min(depth, 1.99999988079071044921875)) >> 3u : uint(depth * 17179869184.0);
    out_depth = depth;
    out_words = vec4(float(stencil & 255u), float(word & 255u), float((word >> 8u) & 255u), float((word >> 16u) & 255u)) * 0.0039215688593685626983642578125;
}
