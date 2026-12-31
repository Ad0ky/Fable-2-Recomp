// Port 2283 (the user, 2026-12-30: see-through parts of the HUD show the moving scene behind them): a target's alpha channel as the share of what lay
// below that is still seen. From a point in the frame on, a pipeline is bound with its colour blending as it is and its alpha factors replaced: the
// target's alpha times what the draw's blending does to the target's colour. The blend state is no part of a program: nothing is compiled for it.
// Which draws that is right for: renut_engine/gpu/render/flat_cover_rule.h. Pure: tools/tests/flat_cover_rule_test.cpp.
#pragma once

#include <cstdint>

namespace plume {

    struct Deko3DCover {
        // kGame: the pipelines that Deko3DTakesCover was said of; kAll: every one.
        enum Mode : uint32_t { kOff, kGame, kAll };
        // DkBlendFactor's numbers (plume_deko3d_commands.cpp holds them against deko3d's).
        static constexpr uint32_t kZero = 1, kOne = 2, kSrcAlpha = 5, kInvSrcAlpha = 6, kConstAlpha = 0x23, kInvConstAlpha = 0x24;

        struct Alpha {
            uint32_t target = kOne;  // the alpha's own destination factor; the source's is zero, the operation an addition
            uint32_t mask = 0;       // the channels written
        };
        // 'blends': the pipeline blends its first target, whose colour's destination factor is 'factor'; 'mask': the channels it writes. (One that
        // does not blend is to blend now, with one and zero: the same colours.)
        static constexpr Alpha Of(bool blends, uint32_t factor, uint32_t mask) {
            if (!(mask & 7u))
                return {kOne, 0};
            if (!blends)
                return {kZero, mask | 8u};
            switch (factor) {
            case kZero: case kSrcAlpha: case kInvSrcAlpha: case kConstAlpha: case kInvConstAlpha: return {factor, mask | 8u};
            default: return {kOne, mask | 8u};
            }
        }
    };

}
