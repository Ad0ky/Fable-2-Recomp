#pragma once

#include "me_shader_identity.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace me::native {
enum class VertexFetchSelectionFailure { None, InvalidDeclaredFetch, NoEligibleFetch, Ambiguous };
struct VertexFetchSelection {
  size_t word_offset = SIZE_MAX;
  VertexFetchSelectionFailure failure = VertexFetchSelectionFailure::NoEligibleFetch;
  explicit operator bool() const { return failure == VertexFetchSelectionFailure::None; }
};
inline uint32_t VertexFetchWrittenMask(uint32_t swizzle) {
  uint32_t mask = 0;
  for (uint32_t i = 0; i < 4; ++i)
    if (((swizzle >> (i * 3)) & 7) != 7) mask |= 1u << i;
  return mask;
}

// TEMP registers may be reused at different execution points. Only a complete
// ordered identity proof makes the declaration's own instruction authoritative.
// Otherwise, accept one uniquely eligible declared instruction, never the first
// same-TEMP fetch. This does not prove arbitrary reordered shader execution.
template <class FetchRange, class Projection>
inline VertexFetchSelection SelectVertexFetch(std::span<const uint32_t> original,
                                               std::span<const uint32_t> loaded,
                                               size_t own_instruction, bool ordered_identity,
                                               const FetchRange& declarations,
                                               Projection instruction_index) {
  const auto in_bounds = [](size_t instruction, size_t count) {
    return count >= 3 && instruction <= (count - 3) / 3;
  };
  if (original.size() != loaded.size() || !in_bounds(own_instruction, original.size()))
    return {SIZE_MAX, VertexFetchSelectionFailure::InvalidDeclaredFetch};
  const size_t own = own_instruction * 3;
  if ((original[own] & 31) != 0)
    return {SIZE_MAX, VertexFetchSelectionFailure::InvalidDeclaredFetch};
  const uint32_t target = (original[own] >> 12) & 63, swizzle = original[own + 1] & 4095;
  const auto eligible = [&](size_t word) {
    return (loaded[word] & 31) == 0 && ((loaded[word] >> 12) & 63) == target &&
           VertexFetchWrittenMask(loaded[word + 1] & 4095) == VertexFetchWrittenMask(swizzle) &&
           VertexFetchSwizzleRepresentable(swizzle, loaded[word + 1] & 4095);
  };
  if (ordered_identity)
    return eligible(own) ? VertexFetchSelection{own, VertexFetchSelectionFailure::None}
                         : VertexFetchSelection{SIZE_MAX, VertexFetchSelectionFailure::NoEligibleFetch};
  size_t selected = SIZE_MAX;
  for (const auto& declaration : declarations) {
    const size_t instruction = size_t(instruction_index(declaration));
    if (!in_bounds(instruction, loaded.size()))
      return {SIZE_MAX, VertexFetchSelectionFailure::InvalidDeclaredFetch};
    const size_t word = instruction * 3;
    if (!eligible(word) || word == selected) continue;
    if (selected != SIZE_MAX) return {SIZE_MAX, VertexFetchSelectionFailure::Ambiguous};
    selected = word;
  }
  return selected == SIZE_MAX ? VertexFetchSelection{}
                              : VertexFetchSelection{selected, VertexFetchSelectionFailure::None};
}

// Port 2475 (mirrorsedge-nx, etonedemid, 2026-12-18): Direct3D also puts the declared vertex fetches in another order
// when it binds a declaration (by stream, a full fetch before its vfetch_mini), and VertexShaderIdentityMatches
// compares them place by place: its author counts about a million draws a minute left out in Mirror's Edge with equal
// ALU words. This accepts such a shader when
//   - the declared fetches are one run of instructions with nothing between them,
//   - each library fetch has a loaded fetch of its own (SelectVertexFetch, as the draw picks it) that agrees in the
//     fields the loader leaves alone,
//   - no fetch of the run reads a register that an earlier one of it wrote, in both programs (added here: only then
//     does the order say nothing), and
//   - every other word is equal, but for a stripped export.
template <class FetchRange, class Projection>
inline bool VertexShaderIdentityMatchesPermuted(ShaderIdentityView loaded, ShaderIdentityView selected,
                                                const FetchRange& fetches, Projection instruction_index) {
  if (loaded.stage != ShaderIdentityStage::Vertex || selected.stage != ShaderIdentityStage::Vertex ||
      loaded.words.empty() || loaded.words.size() != selected.words.size()) return false;
  constexpr uint32_t masks[3]{0x0007FFFFu, 0x80000FFFu, 0x80000000u};
  constexpr uint32_t compared[3]{0x0007FFFFu, 0x80000000u, 0x80000000u};
  constexpr size_t kMaxFetches = 64;  // a shader with more takes the ordered way only
  size_t instructions[kMaxFetches], picks[kMaxFetches], count = 0;
  size_t first = SIZE_MAX, last = 0;
  for (const auto& fetch : fetches) {
    const size_t instruction = size_t(instruction_index(fetch));
    const VertexFetchSelection pick =
        SelectVertexFetch(selected.words, loaded.words, instruction, false, fetches, instruction_index);
    if (!pick) return false;
    const size_t start = instruction * 3;
    for (size_t lane = 0; lane < 3; ++lane) {
      if ((selected.words[start + lane] & masks[lane]) != selected.words[start + lane]) return false;
      if ((loaded.words[pick.word_offset + lane] & compared[lane]) != (selected.words[start + lane] & compared[lane]))
        return false;
    }
    bool seen = false;
    for (size_t i = 0; i < count; ++i) {
      if (instructions[i] == instruction) { seen = true; break; }  // one fetch declared for two elements
      if (picks[i] == pick.word_offset) return false;              // two library fetches on one loaded fetch
    }
    if (seen) continue;
    if (count == kMaxFetches) return false;
    instructions[count] = instruction;
    picks[count++] = pick.word_offset;
    first = std::min(first, instruction);
    last = std::max(last, instruction);
  }
  if (count == 0 || last - first + 1 != count) return false;
  for (const std::span<const uint32_t> words : {loaded.words, selected.words}) {
    uint64_t written = 0;
    for (size_t instruction = first; instruction <= last; ++instruction) {
      const uint32_t word = words[instruction * 3];
      if (word & 0x00040800u) return false;  // a register named by the loop counter
      if ((written >> ((word >> 5) & 63)) & 1) return false;
      written |= uint64_t(1) << ((word >> 12) & 63);
    }
  }
  uint32_t tolerance_left = g_vs_identity_alu_tolerance.load(std::memory_order_relaxed);
  for (size_t word = 0; word < loaded.words.size(); ++word) {
    if (loaded.words[word] == selected.words[word] || (word >= first * 3 && word < last * 3 + 3)) continue;
    if (word / 3 * 3 + 3 <= loaded.words.size() &&
        StrippedInterpolatorExport(loaded.words, selected.words, word / 3)) {
      word = word / 3 * 3 + 2;
      continue;
    }
    if (tolerance_left == 0) return false;
    --tolerance_left;
  }
  return true;
}

// Either form.
template <class FetchRange, class Projection>
inline bool VertexShaderIdentityMatchesAnyOrder(ShaderIdentityView loaded, ShaderIdentityView selected,
                                                const FetchRange& fetches, Projection instruction_index) {
  return VertexShaderIdentityMatches(loaded, selected, fetches, instruction_index) ||
         VertexShaderIdentityMatchesPermuted(loaded, selected, fetches, instruction_index);
}
}  // namespace me::native
