#version 460
// banjo-dk ubo=0x0 ssbo=0x0 tex=0
// Port 2337 (CMAA2; from Sonic Unleashed's deko3d port, 2026-12-30): cmaa2_edges_shared_cs's bits (port 2068), in two other ways:
//  - the group's pixels are gathered, four at a time and a colour after the other: 15 gathers a thread for 25 reads, and none of a pixel that no block asks for;
//  - the steps between pixels are made row by row, so that a thread keeps two rows of them and not all six: 30 registers for 76, and more groups
//    at work while others wait for the texture unit. (With the old reads that alone was slower: port 2066.)
// A gather's place is the corner between its four pixels, half a pixel from every place where it would take others. (It gives the bits that a read
// gives from 8-bit and 16-bit float pictures; not from 10-bit ones: render/cmaa2.cpp leaves those to port 2068's pass.)
#define CMAA2_AT 0
//#include "cmaa2_common.glsli"
layout(local_size_x = 8, local_size_y = 4, local_size_z = 1) in;
layout(binding = 0) uniform sampler2D t_colour;  // clamped
layout(binding = 0, r32ui) uniform writeonly uimage2D u_edges;
layout(binding = 0, std430) writeonly buffer Cmaa2Found { uint head[8]; uint found[]; };
#define ACROSS_GROUP 34
shared float bright[20 * ACROSS_GROUP];  // the group's pixels, from one to the left of its first block and one above it on
void main()
{
    if (gl_GlobalInvocationID.x + gl_GlobalInvocationID.y == 0u)  // the two draws of what will be found (DkDrawIndirectData), and how many middles of Zs
    {
        head[0] = 0u; head[1] = 1u; head[2] = 0u; head[3] = 0u;
        head[4] = 0u; head[5] = 1u; head[6] = 0u; head[7] = 0u;
        found[most.w] = 0u;
    }
    // 17 x 9 times 2 x 2 pixels, one of them a thread, five times (the seven too many go below the last row, where nothing reads)
    int i = int(gl_LocalInvocationIndex);
    vec2 origin = vec2(ivec2(gl_WorkGroupID.xy) * ivec2(32, 16) - 4);
#define READ(n) \
    { \
        int four = i + n * 32, y = four * 241 >> 12, x = four - y * 17; /* (y: four / 17) */ \
        vec2 at = (origin + vec2(float(x), float(y)) * 2.0) * pic.zw; \
        vec4 g = textureGather(t_colour, at, 1), r = textureGather(t_colour, at, 0), b = textureGather(t_colour, at, 2); \
        vec4 c = g * 0.587 + r * 0.299 + b * 0.114; \
        int to = (y * ACROSS_GROUP + x) * 2; \
        bright[to] = c.w; bright[to + 1] = c.z; bright[to + ACROSS_GROUP] = c.x; bright[to + ACROSS_GROUP + 1] = c.y; \
    }
    READ(0) READ(1) READ(2) READ(3) READ(4)
    memoryBarrierShared();
    barrier();
    // the pixels -1 to 4 across and down of the thread's block, a row n of them after the other; m: the row above n
    int from = int(gl_LocalInvocationID.y) * 4 * ACROSS_GROUP + int(gl_LocalInvocationID.x) * 4;
    float m0, m1, m2, m3, m4, m5, n0, n1, n2, n3, n4, n5;
    float h1, h2, h3, h4, h5, g1, g2, g3, g4, g5;  // the steps from m down to n, and from the row above m to m
    float v0, v1, v2, v3, v4;                      // from a pixel of n to the one at its right
    float w1, w2, w3, w4;                          // (m's)
    float p1, p2, p3, p4, p5;                      // the greater of the two steps down that meet at a pixel of m
    float q1, q2, q3, q4, r1, r2, r3, r4;          // of the two across, at a pixel of n and at one of m
    float right = 0.0, below = 0.0;
#define LOAD(at) n0 = bright[from + at * ACROSS_GROUP + 0]; n1 = bright[from + at * ACROSS_GROUP + 1]; n2 = bright[from + at * ACROSS_GROUP + 2]; n3 = bright[from + at * ACROSS_GROUP + 3]; n4 = bright[from + at * ACROSS_GROUP + 4]; n5 = bright[from + at * ACROSS_GROUP + 5];
#define NEXT m0 = n0; m1 = n1; m2 = n2; m3 = n3; m4 = n4; m5 = n5; g1 = h1; g2 = h2; g3 = h3; g4 = h4; g5 = h5; r1 = q1; r2 = q2; r3 = q3; r4 = q4; w1 = v1; w2 = v2; w3 = v3; w4 = v4;
#define STEPS_DOWN h1 = abs(n1 - m1); h2 = abs(n2 - m2); h3 = abs(n3 - m3); h4 = abs(n4 - m4); h5 = abs(n5 - m5);
#define STEPS_ACROSS v0 = abs(n1 - n0); v1 = abs(n2 - n1); v2 = abs(n3 - n2); v3 = abs(n4 - n3); v4 = abs(n5 - n4); q1 = max(v0, v1); q2 = max(v1, v2); q3 = max(v2, v3); q4 = max(v3, v4);
    // no edge: 1, times the bit's number
#define NONE(step, a, b, bit) float(step <= max(a, b) * edg.w + edg.z) * bit
#define RIGHT(bit) p1 = max(g1, h1); p2 = max(g2, h2); p3 = max(g3, h3); p4 = max(g4, h4); p5 = max(g5, h5); right += NONE(w1, p1, p2, bit) + NONE(w2, p2, p3, (bit * 2.0)) + NONE(w3, p3, p4, (bit * 4.0)) + NONE(w4, p4, p5, (bit * 8.0));
#define BELOW(bit) below += NONE(h1, r1, q1, bit) + NONE(h2, r2, q2, (bit * 2.0)) + NONE(h3, r3, q3, (bit * 4.0)) + NONE(h4, r4, q4, (bit * 8.0));
    LOAD(0) m1 = n1; m2 = n2; m3 = n3; m4 = n4; m5 = n5;
    LOAD(1) STEPS_DOWN STEPS_ACROSS
    NEXT LOAD(2) STEPS_DOWN RIGHT(1.0) STEPS_ACROSS BELOW(1.0)
    NEXT LOAD(3) STEPS_DOWN RIGHT(16.0) STEPS_ACROSS BELOW(16.0)
    NEXT LOAD(4) STEPS_DOWN RIGHT(256.0) STEPS_ACROSS BELOW(256.0)
    NEXT LOAD(5) STEPS_DOWN RIGHT(4096.0) STEPS_ACROSS BELOW(4096.0)
    vec2 block = vec2(gl_GlobalInvocationID.xy) + 0.5;
    uint edges = ~(uint(right) | uint(below) << 16);
    if (block.x > end.x)
        edges &= rest.x;
    if (block.y > end.y)
        edges &= rest.y;
    // (nothing outside of the picture; rest.zw: as many cells as blocks, and one)
    if (any(equal(gl_GlobalInvocationID.xy, uvec2(0u))) || any(greaterThanEqual(gl_GlobalInvocationID.xy, rest.zw)))
        edges = 0u;
    imageStore(u_edges, ivec2(gl_GlobalInvocationID.xy), uvec4(edges));
}
