#version 460
// banjo-dk ubo=0x1 ssbo=0x0 tex=5
// Ports 2281 and 2283 (the user, 2026-12-30: "make lfsg not effect 2D UI elements"; "we blend the UI over the generated picture, so see-through parts
// of the HUD show the moving scene behind them"): lsfg_light_ps's generated picture, made from pictures without the 2D, and the newest real one's 2D
// over it, in the same pass and without blending. backend/lsfg_flat.h is the same arithmetic, with its test.

layout(binding = 0) uniform sampler2D before;
layout(binding = 1) uniform sampler2D now;
layout(binding = 2) uniform sampler2D motion;
layout(binding = 3) uniform sampler2D bare;   // the newest real picture without its 2D; its alpha: how much of it the 2D leaves to be seen
layout(binding = 4) uniform sampler2D whole;  // the same with it; its alpha: the same of Renut's own menu and counter
layout(std140, binding = 0) uniform Constants
{
    vec4 k;  // 1 / the target's size, the motion's unit over the generator's size
    vec4 w;  // the weights of the frame before and the new one; z: not 0, the alphas say nothing (the 2D is cut out where the two pictures differ)
};

layout(location = 0) out vec4 o;

void main()
{
    vec2 p = gl_FragCoord.xy * k.xy;
    vec4 m = textureLod(motion, p, 0.0) * k.zwzw + p.xyxy;
    vec3 g = textureLod(before, m.xy, 0.0).rgb * w.x + textureLod(now, m.zw, 0.0).rgb * w.y;
    vec4 h = texelFetch(bare, ivec2(gl_FragCoord.xy), 0);
    vec4 r = texelFetch(whole, ivec2(gl_FragCoord.xy), 0);
    vec3 d = abs(r.rgb - h.rgb);
    vec3 cut_out = max(d.r, max(d.g, d.b)) <= 1.5 / 255.0 ? g : r.rgb;
    float left = h.a * r.a;
    vec3 light = r.rgb - h.rgb * left;
    float most = max(max(light.r, 0.0), max(light.g, light.b));
    float covers = min(most * 4.0, 1.0);
    bvec3 cut = greaterThanEqual(r.rgb, vec3(254.5 / 255.0));
    vec3 added = mix(light, vec3(mix(most, 1.0, covers) + min(most, 2.0 / 255.0)), cut);
    vec3 kept = mix(vec3(left), vec3(left * (1.0 - covers)), cut);
    // (One end, no 'return' before it: uam makes a jump of that which Ryujinx does not follow.)
    o = vec4(w.z != 0.0 ? cut_out : clamp(added + g * kept, 0.0, 1.0), 1.0);
}
