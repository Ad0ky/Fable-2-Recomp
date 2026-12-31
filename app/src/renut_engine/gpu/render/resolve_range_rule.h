// Port 2335 (td-nx, ramonDias07, 2026-12-30; its td_resolve_unorm_saturate and td_resolve_7e3_biased_clamp of 2026-12-12): what a resolve of
// a 2_10_10_10_FLOAT (7e3) target must do to the values that the console's EDRAM or its texture could not have held. The host target and the
// resolved image are RGBA16F: they keep more. The one place of the rule: render/draw.cpp draws by it, tools/tests/resolve_range_test.py checks it.
#pragma once

#include <cmath>
#include <cstdint>

namespace renut::gpu {

// A texture format (the fetch constant's) whose texels are unsigned fractions: the console's resolve stores 0 to 1 there.
constexpr bool UnsignedFractionTexture(uint32_t guest_format) {
  switch (guest_format) {
    case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 9: case 10: case 14: case 15: case 16: case 17: case 50: case 54: case 55: case 56:
      return true;
    default:
      return false;  // (62, the 7e3 texture itself, and the 16- and 32-bit ones among them)
  }
}

// What s4ep2_resolve_7e3_ps multiplies by after the clamp to 7e3's range (its param1): negative: and holds to 0 to 1 then. 0: this resolve
// does not need the draw (nothing past what the texture holds as far as the rule knows, or no 7e3 target).
inline float Resolve7e3After(bool is_7e3, uint32_t guest_format, int32_t exp_bias) {
  if (!is_7e3 || exp_bias < -32 || exp_bias > 31)
    return 0.0f;
  const float scale = std::ldexp(1.0f, exp_bias);
  return UnsignedFractionTexture(guest_format) ? -scale : exp_bias != 0 ? scale : 0.0f;
}

}  // namespace renut::gpu
