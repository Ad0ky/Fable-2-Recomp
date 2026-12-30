/**
 * @file    gpu/d3d/hooks/pgr3_bind_rules.h
 * @brief   What PGR3's setters' short way (pgr3_bindings.h) works out for sub_823D8E08's float constants, without other dependencies, so
 *          tools/tests/pgr3_bind_rules_test.cpp holds it against the general hook's own loop and test on the PC.
 *
 * pgr3-nx round 3, slice 5 (2026-12-30; the Main XThread's host code without a render thread).
 */
#pragma once

#include <cstdint>

namespace renut::gpu::native::p3 {

// The float constants' groups (m_Pending words 0 and 1: group g, registers 4g to 4g + 3, is bit 63 - g) that 'count' registers from
// 'first' (0-255) fall in, as Pgr3BeginShaderConstantF4_hook's loop sets them one by one; for 1 <= count <= 256 - first.
constexpr uint64_t ConstantGroups(uint32_t first, uint32_t count) {
  return (~uint64_t(0) >> (first >> 2)) & ~(~uint64_t(0) >> ((first + count - 1) >> 2) >> 1);
}
// Whether the short way takes such a call: any other (no register, or past the last) is the general hook's, which warns.
constexpr bool ConstantsInRange(uint32_t first, uint32_t count) { return count - 1 <= 255 - first; }

}  // namespace renut::gpu::native::p3
