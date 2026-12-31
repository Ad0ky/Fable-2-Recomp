#pragma once
// Ports 2281 and 2283 (the user, 2026-12-30): a generated picture with the 2D of the newest real one over it, as arithmetic. The pixel shader
// (shaders/host/lsfg_flat_light_ps.deko3d.glsl) does the same, line for line; tools/tests/lsfg_flat_test.cpp holds this against the 2D drawn over the
// generated picture itself. The rule for white is the one measured in Sonic Unleashed's frame generation the same day (its lsfg_ui_ps.glsl).
//
//   g  the generated picture, made from pictures without the 2D
//   h  the newest real one without its 2D    r  with it (and with Renut's own menu and counter)
//   t  how much of the picture below is seen through the 2D (render/flat_cover_rule.h), where that is known
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace renut::gpu::lsfg_flat {

struct Colour {
  float c[3];
};
inline constexpr float kSame = 1.5f / 255.0f;      // t not known: r and h so close: nothing lies over this pixel
inline constexpr float kWhite = 254.5f / 255.0f;   // a colour that was cut off, or may have been

inline Colour Pixel(const Colour &g, const Colour &h, const Colour &r, float t, bool t_known) {
  Colour out;
  if (!t_known) {
    float most = 0.0f;
    for (int i = 0; i < 3; ++i)
      most = std::max(most, std::fabs(r.c[i] - h.c[i]));
    return most <= kSame ? g : r;
  }
  // What the 2D added. (t is of 8 bits: a little less than nothing, now and then. It is not cut off: over a dark scene that would take all of g's part.)
  float light[3], most = 0.0f;
  for (int i = 0; i < 3; ++i) {
    light[i] = r.c[i] - h.c[i] * t;
    most = std::max(most, light[i]);
  }
  // White: more may have been added than is left to see of it. The more of it is seen, the likelier it is white over the other picture too.
  const float covers = std::min(most * 4.0f, 1.0f);
  for (int i = 0; i < 3; ++i) {
    const bool cut = r.c[i] >= kWhite;
    const float added = cut ? most + (1.0f - most) * covers + std::min(most, 2.0f / 255.0f) : light[i];
    out.c[i] = std::clamp(added + g.c[i] * t * (cut ? 1.0f - covers : 1.0f), 0.0f, 1.0f);
  }
  return out;
}

// renut_lsfg_keep_2d_check: three pictures of a frame, four bytes a pixel. 'real': with the 2D (its alpha: what is seen through Renut's own 2D; 'bgr': red
// and blue the other way round, 'over' too); 'bare': without it (its alpha: what is seen through the game's); 'over': the 2D laid over 'bare'.
struct Counted {
  uint64_t differ = 0;  // pixels of 'over' that are not those of 'real'
  uint64_t darker = 0;  // ... of 'real' with less in them than what is said to be seen of 'bare'
  uint64_t areas = 0;   // ... in squares of three by three and more: the share is wrong there. (Lines are the smoothing's, done again over the 2D.)
  uint64_t opaque = 0, through = 0, light = 0;  // what lies over the scene, by the share: nothing of it seen, a part, all of it (light alone)
  uint32_t worst = 0, darkest = 0;
  uint64_t sum = 1469598103934665603ull;  // of the real picture's colours: one still frame has one sum, whatever is done to alphas
};
inline Counted Count(const uint8_t *real, const uint8_t *bare, const uint8_t *over, size_t texels, size_t width, bool bgr, bool seen) {
  constexpr uint32_t kRoundings = 4;  // of a few layers, each rounded to 8 bits, as the shares are
  Counted n;
  std::vector<uint32_t> above(width);  // how many darker ones end here, downwards
  uint32_t beside = 0;                 // ... and how many columns of three, to the right
  for (size_t i = 0; i < texels; ++i, real += 4, bare += 4, over += 4) {
    uint32_t off = 0, most = 0, less = 0;
    const uint32_t share = seen ? (uint32_t(real[3]) * bare[3] + 127) / 255 : 255;
    for (uint32_t c = 0; c < 3; ++c) {
      const uint32_t r = real[c], h = bare[bgr ? 2 - c : c];
      off = std::max(off, uint32_t(std::abs(int(r) - int(over[c]))));
      most = std::max(most, uint32_t(std::abs(int(r) - int(h))));
      const uint32_t left = (h * share + 127) / 255;
      less = std::max(less, left > r ? left - r : 0u);
      n.sum = (n.sum ^ r) * 1099511628211ull;
    }
    // (Cut out: pixels as close as kSame are the generated picture's, a level apart at the most.)
    n.differ += off > (seen ? 0u : 1u), n.worst = std::max(n.worst, off);
    if (seen) {
      const bool darker = less > kRoundings;
      uint32_t &down = above[i % width];
      down = darker ? down + 1 : 0;
      beside = down >= 3 ? (i % width ? beside : 0) + 1 : 0;
      n.darker += darker, n.areas += beside >= 3, n.darkest = std::max(n.darkest, less);
      n.opaque += share == 0, n.through += share != 0 && share != 255, n.light += share == 255 && most > 0;
    } else {
      n.opaque += most > 1;  // (kSame)
    }
  }
  return n;
}

}  // namespace renut::gpu::lsfg_flat
