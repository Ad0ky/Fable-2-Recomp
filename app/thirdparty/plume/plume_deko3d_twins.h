// banjo-nx (2026-12-30, banjo_gpu1_other_cache, A/B 4320): two compilers' code for the same shaders in one run. A second DKSH cache is read
// beside the first; every variant the device loads gets its twin from there (the same GLSL text, so the same picture), and a pipeline's bind
// takes the twins while g_deko3dTwins says so. The choice is the bind's alone, at the moment the command list is made: no pipeline, key or
// recorded draw knows of it.
#pragma once
#include <cstdint>

namespace plume {
    enum class Deko3DTwin : uint8_t {
        None,     // no second cache
        Other,    // other code: the twin is loaded
        Same,     // the second cache has the same bytes: no twin, this one is right for both
        Missing,  // not in the second cache (or it did not load): this one in both halves
    };

    // g_deko3dTwins' bits: the second cache's code (A/B 4320); and a pipeline's usual shaders in place of its own short ones, where it has such
    // (Deko3DSetUsualShader): the geometry shader with the vertex shader that writes all its inputs (A/B 4321), or that vertex shader alone (4322).
    // kTwinOwnCode: 4320's off half. It goes the on half's way through a bind and keeps each shader's own code: the look at the twins (a cache line of every
    // stage at every setPipeline, 0.55 ms a frame of Nuts & Bolts' main thread, 2026-12-30) is the measurement's own and belongs in both halves.
    enum Deko3DTwinWhich : uint32_t { kTwinOtherCode = 1, kTwinUsualGeometry = 2, kTwinUsualVertex = 4, kTwinOwnCode = 8,
                                     kTwinUsualPoints = 16 /* a point strip's usual pipeline (A/B 4324, plume_deko3d_point_strip.h) */ };

    // want: a pipeline's shaders by stage. Returns whether one gave way to its usual form.
    template <class Shader, class VariantOf>
    inline bool Deko3DTakeUsual(const Shader *(&want)[3], uint32_t which, VariantOf variantOf) {
        bool taken = false;
        for (int stage = 0; stage < 2; ++stage) {
            if (!want[stage] || !(which & (stage ? uint32_t(kTwinUsualGeometry) : uint32_t(kTwinUsualGeometry | kTwinUsualVertex))))
                continue;
            if (const auto *const usual = __atomic_load_n(&variantOf(want[stage])->usual, __ATOMIC_ACQUIRE)) {
                want[stage] = &usual->shader;
                taken = true;
            }
        }
        return taken;
    }

    // want: a pipeline's shaders by stage (null: none). Each that has a twin gives way to it ('take' off: is looked at as if it did). Returns which of
    // the three the pipeline is.
    template <class Shader, class VariantOf>
    inline Deko3DTwin Deko3DTakeTwins(const Shader *(&want)[3], VariantOf variantOf, bool take = true) {
        uint32_t kinds = 0;
        for (const Shader *&s : want) {
            if (!s)
                continue;
            const auto *const v = variantOf(s);
            kinds |= 1u << uint32_t(v->twinKind);
            if (v->twinKind == Deko3DTwin::Other && take)
                s = &v->twin->shader;
        }
        return kinds & (1u << uint32_t(Deko3DTwin::Missing) | 1u << uint32_t(Deko3DTwin::None)) ? Deko3DTwin::Missing
               : kinds & 1u << uint32_t(Deko3DTwin::Other)                                       ? Deko3DTwin::Other
                                                                                                 : Deko3DTwin::Same;
    }
}  // namespace plume
