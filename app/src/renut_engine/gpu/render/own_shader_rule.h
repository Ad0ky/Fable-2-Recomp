/**
 * @file    gpu/render/own_shader_rule.h
 * @brief   Port 2322 (TD-nx, ramonDias07, 2026-12-30; reworked): a shader object the game laid out in its own memory, without
 *          XGRegisterVertexShader or XGRegisterPixelShader. Checked by tools/tests/own_shader_rule_test.cpp;
 *          d3d/hooks/shader.cpp calls it.
 *
 * The Darkness writes the header of a pixel shader itself (Common 7, one reference, the address of the part with the
 * microcode at +0x18, the container's other part from +0x28 on: what XGRegisterPixelShader leaves), or loads such objects
 * ready-made with its data. No hook sees that, so no pixel shader was known and every picture was black.
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

// The three first words of a shader container: its kind (vertex shaders have bit 0) and its two parts' sizes.
constexpr bool ShaderContainerFits(uint32_t flags, uint32_t virtual_size, uint32_t physical_size, bool pixel, uint32_t least) {
  const uint32_t maker = flags & 0xFFFFFF00u;
  return (maker == 0x102A1100u || maker == 0x102A0E00u || maker == 0x102A1000u) &&  // kameo-nx; culdcept-nx: 0x10
         ((flags & 1) != 0) != pixel && virtual_size >= least && virtual_size <= 0x10000 && physical_size != 0 &&
         physical_size <= 0x100000;
}

struct OwnShaderLayout {
  uint32_t type;       // Common's low bits
  uint32_t physical;   // where the address of the container's physical part is
  uint32_t container;  // where its virtual part begins
};
// The bytes of an object OwnShaderPhysical reads.
constexpr uint32_t OwnShaderBytes(const OwnShaderLayout &layout) { return layout.container + 12; }

// The address of the part with the microcode; 0: no such object.
inline uint32_t OwnShaderPhysical(const uint8_t *object, const OwnShaderLayout &layout, bool pixel, uint32_t least) {
  const auto word = [object](uint32_t at) {
    return uint32_t(object[at]) << 24 | uint32_t(object[at + 1]) << 16 | uint32_t(object[at + 2]) << 8 | object[at + 3];
  };
  if ((word(0) & 0xF) != layout.type)
    return 0;
  const uint32_t physical = word(layout.physical);
  if (!physical || (physical & 3) != 0 ||
      !ShaderContainerFits(word(layout.container), word(layout.container + 4), word(layout.container + 8), pixel, least))
    return 0;
  return physical;
}

} // namespace renut::gpu
