// banjo-nx (2026-12-30, banjo_gpu1_point_strip, A/B 4324): point sprites without a geometry shader. The Xenos draws a square a point; Renut makes
// it in a geometry shader (shaders/host/point_sprite_gs.hlsl), whose stage costs the Switch some 60 ns a point, a dead one too. Here the draw is
// a strip of four corners with an instance a point: the vertex attributes go on by instance, and the vertex shader (constant 915,
// tools/deko3d_glsl_opt.py pass pointstrip) makes the corner of its vertex's number, with the geometry shader's own arithmetic. The same strips
// in the same order, so the same triangles. Only a pipeline whose vertex variant is in the shader cache already is made this way: nothing is
// compiled for it, and no draw waits. The usual pipeline stays behind it ('usual'): for the A/B's off half, and for a draw this one is not for.
#pragma once
#include <cstdint>
#include <vector>

#include "plume_render_interface_types.h"

namespace plume {
    constexpr uint32_t kPointStripConstant = 915;

    // Deko3DGraphicsPipeline::valid
    enum : uint8_t { kPipelineInvalid = 0, kPipelineValid = 1, kPipelinePointStrip = 2 };

    // A strip pipeline's draw for 'vertexCount' points from 'startVertex'. ok false: not one it can make (the usual pipeline does).
    struct Deko3DPointStripDraw {
        uint32_t vertexCount, instanceCount, startVertex, startInstance;
        bool ok;
        static Deko3DPointStripDraw Of(uint32_t vertexCount, uint32_t instanceCount, uint32_t startVertex, uint32_t startInstance) {
            return {4, vertexCount, 0, startVertex, instanceCount == 1 && startInstance == 0};
        }
    };

    // The strip pipeline's description from the usual one's; the lists are its own.
    struct Deko3DPointStripDesc {
        RenderGraphicsPipelineDesc desc;
        std::vector<RenderInputSlot> slots;
        std::vector<RenderSpecConstant> constants;

        static bool Asked(const RenderGraphicsPipelineDesc &d) {
            for (uint32_t i = 0; i < d.specConstantsCount; ++i)
                if (d.specConstants[i].index == kPointStripConstant && d.specConstants[i].value)
                    return true;
            return false;
        }

        bool Make(const RenderGraphicsPipelineDesc &from) {
            if (from.primitiveTopology != RenderPrimitiveTopology::POINT_LIST || !from.geometryShader || Asked(from))
                return false;
            slots.assign(from.inputSlots, from.inputSlots + from.inputSlotsCount);
            for (RenderInputSlot &s : slots) {
                if (s.classification == RenderInputSlotClassification::PER_INSTANCE_DATA)
                    return false;
                s.classification = RenderInputSlotClassification::PER_INSTANCE_DATA;
            }
            constants.assign(from.specConstants, from.specConstants + from.specConstantsCount);
            constants.emplace_back(kPointStripConstant, 1u);
            desc = from;
            desc.geometryShader = nullptr;
            desc.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_STRIP;
            desc.inputSlots = slots.data();
            desc.specConstants = constants.data();
            desc.specConstantsCount = uint32_t(constants.size());
            return true;
        }
    };
}  // namespace plume
