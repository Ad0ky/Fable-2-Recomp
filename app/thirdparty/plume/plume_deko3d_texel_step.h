//
// plume
//
// Port 2471 (saintsrow-nx, youlaX, 2026-12-20): the texel step's size at a draw's scale (ssasr-nx, 2026-12-01; plume_deko3d.h,
// Deko3DTexelStepSize), here so that tools/tests/texel_step_test.cpp has the same text. Two changes, both with the same answers: the
// neighbours of the factor's reciprocal are its bits plus or minus one, not 34 calls of std::nextafter (14 % of the render thread in
// Saints Row's emulator profile, by its author), and a command list keeps its last answers (Deko3DTexelStepMemo).

#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace plume {
    // 1/x correctly rounded (double, then single).
    inline float Deko3DRcpRounded(float x) { return float(1.0 / double(x)); }

    // The neighbours of a positive normal number: the bits of positive numbers are in the numbers' order.
    inline float Deko3DNextDown(float r) {
        uint32_t b;
        memcpy(&b, &r, 4);
        if (b <= 0x00800000u || b > 0x7F800000u)
            return std::nextafter(r, 0.0f);
        --b;
        memcpy(&r, &b, 4);
        return r;
    }
    inline float Deko3DNextUp(float r) {
        uint32_t b;
        memcpy(&b, &r, 4);
        if (b < 0x00800000u || b >= 0x7F800000u)
            return std::nextafter(r, INFINITY);
        ++b;
        memcpy(&r, &b, 4);
        return r;
    }

    // Deko3DTexelStepSize's work (its rule is described in plume_deko3d.cpp).
    inline bool Deko3DTexelStepSizeMake(uint32_t width, uint32_t height, uint32_t code, uint32_t heights, uint32_t out[2]) {
        out[0] = width;
        out[1] = height;
        if (width == 0 || height == 0 || width > (1u << 20) || height > (1u << 20))
            return false;
        if ((code & 7u) == 0)
            return true;  // the factor 1.0: the size itself (the GPU's x / 1.0 is x, or rounds back to it)
        volatile float c720 = Deko3DRcpRounded(720.0f);  // the compiler's 1.0 / 720.0
        float factor;
        switch (code & 7u) {
        case 1: factor = 0.666666686534881591796875f; break;
        case 2: factor = 1.5f; break;
        case 3: factor = 2.0f; break;
        case 4: { volatile float h = float(heights & 0xFFFFu); factor = h * c720; break; }
        case 5: factor = 4.0f; break;
        case 6: { volatile float h = float(heights >> 16); factor = h * c720; break; }
        default: factor = 1.33333337306976318359375f; break;
        }
        if (!(factor >= 1.17549435e-38f) || !std::isfinite(factor))
            return false;
        const float r0 = Deko3DRcpRounded(factor);
        const uint32_t dims[2] = {width, height};
        for (uint32_t c = 0; c < 2; ++c) {
            uint32_t first = 0;
            float r = r0;
            for (int k = 0; k < 8; ++k)
                r = Deko3DNextDown(r);
            for (int k = -8; k <= 8; ++k) {
                volatile float v = float(dims[c]) * r;  // the GPU's FMUL (round to nearest; no denormals here)
                const float n = std::nearbyint(v);       // roundEven (the default rounding mode: ties to even)
                if (!(n >= 1.0f) || n > 16777216.0f)
                    return false;
                const uint32_t u = uint32_t(n);
                if (k == -8)
                    first = u;
                else if (u != first)
                    return false;
                r = Deko3DNextUp(r);
            }
            out[c] = first;
        }
        return true;
    }

    // The answers a command list had last: a pure function of its four numbers, asked for each scaled texture at each change of the
    // textures. make(width, height, code, heights, out) on a miss. One thread writes a list, so it needs no lock.
    struct Deko3DTexelStepMemo {
        struct Entry {
            uint64_t size = 0;      // width | height << 32; 0: empty (no texture is 0 by 0: such a one is made each time)
            uint64_t scale = 0;     // heights | code << 32
            uint32_t out[2] = {};
        };
        Entry entries[32];

        template <class Make>
        void get(uint32_t width, uint32_t height, uint32_t code, uint32_t heights, uint32_t out[2], Make make) {
            const uint64_t size = uint64_t(width) | uint64_t(height) << 32, scale = uint64_t(heights) | uint64_t(code & 7u) << 32;
            Entry &e = entries[((size ^ scale * 0xC2B2AE3D27D4EB4Full) * 0x9E3779B97F4A7C15ull) >> 59];
            if (e.size != size || e.scale != scale || size == 0) {
                make(width, height, code, heights, e.out);
                e.size = size;
                e.scale = scale;
            }
            out[0] = e.out[0];
            out[1] = e.out[1];
        }
    };
}
