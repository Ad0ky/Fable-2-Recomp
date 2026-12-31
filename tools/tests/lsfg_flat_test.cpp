// Ports 2281 and 2283: a generated picture with the newest real one's 2D over it (app/src/renut_engine/gpu/backend/lsfg_flat.h) against the same 2D drawn
// over that generated picture, in 8 bits: opaque, see-through, added light, digits that change, over a scene that moves. And that the pixel shader
// (lsfg_flat_light_ps.deko3d.glsl) has the header's numbers.
//   clang++ -std=c++20 -O2 -I app/src tools/tests/lsfg_flat_test.cpp -o t && ./t
#include "renut_engine/gpu/backend/lsfg_flat.h"

#include <cstdio>
#include <random>

using namespace renut::gpu::lsfg_flat;

static int g_bad = 0;
static void Is(const char *what, bool ok) {
  if (!ok)
    ++g_bad, std::printf("WRONG: %s\n", what);
}
static std::mt19937 g_random{11};
static float R01() { return float(g_random() % 256) / 255.0f; }
static float U8(float v) { return std::round(std::clamp(v, 0.0f, 1.0f) * 255.0f) / 255.0f; }
static Colour Any(float most = 1.0f) { return {{U8(R01() * most), U8(R01() * most), U8(R01() * most)}}; }

struct Over {
  Colour colour;
  float alpha = 1;
  bool add = false;
};
static Colour Draw(Colour below, const Over &o, float *t = nullptr) {
  for (int i = 0; i < 3; ++i)
    below.c[i] = U8(o.colour.c[i] * o.alpha + below.c[i] * (o.add ? 1.0f : 1.0f - o.alpha));
  if (t && !o.add)
    *t = U8(*t * (1.0f - o.alpha));
  return below;
}
static float Worst(const Colour &a, const Colour &b) {
  float w = 0;
  for (int i = 0; i < 3; ++i)
    w = std::max(w, std::fabs(a.c[i] - b.c[i]) * 255.0f);
  return w;
}
static Colour Plain(const Colour &g, const Colour &h, const Colour &r, float t) {
  Colour out;
  for (int i = 0; i < 3; ++i)
    out.c[i] = std::clamp(g.c[i] * t + r.c[i] - h.c[i] * t, 0.0f, 1.0f);
  return out;
}

struct Sum {
  double mean = 0, white = 0, plain_white = 0;
  float worst = 0, still = 0;
  uint32_t dark = 0, whites = 0;
};
// 'layers' draws of the 2D over h, and over g. 'top': the brightest scene. 'moved': how far g is from h (1: another picture).
template <class Make> static Sum Run(int layers, float top, bool known, Make &&make, float moved = 1.0f) {
  Sum s;
  constexpr int kPixels = 100000;
  uint32_t counted = 0;
  for (int n = 0; n < kPixels; ++n) {
    const Colour h = Any(top);
    Colour g = Any(top);
    for (int i = 0; i < 3 && moved < 1.0f; ++i)
      g.c[i] = U8(h.c[i] + (R01() * 2.0f - 1.0f) * moved);
    Colour r = h, real = g;
    float t = 1;
    bool white = false;
    for (int l = 0; l < layers; ++l) {
      const Over o = make();
      r = Draw(r, o, &t), real = Draw(real, o);
      for (int i = 0; i < 3; ++i)
        white |= r.c[i] >= kWhite || real.c[i] >= kWhite;
    }
    const Colour out = Pixel(g, h, r, t, known);
    const float w = Worst(out, real);
    s.still = std::max(s.still, Worst(Pixel(h, h, r, t, known), r));
    if (white) {
      const Colour plain = Plain(g, h, r, t);
      s.white += w, s.plain_white += Worst(plain, real), ++s.whites;
      for (int i = 0; i < 3; ++i)  // never darker than the picture below made it
        s.dark += out.c[i] < plain.c[i] - 1.51f / 255;
    } else {
      s.mean += w, ++counted;
      s.worst = std::max(s.worst, w);
    }
  }
  s.mean /= std::max(counted, 1u), s.white /= std::max(s.whites, 1u), s.plain_white /= std::max(s.whites, 1u);
  return s;
}

int main() {
  const auto opaque = [] { return Over{Any(), 1.0f}; };
  const auto glass = [] { return Over{Any(), U8(R01())}; };
  const auto light = [] { return Over{Any(0.2f), U8(R01()), true}; };
  const auto mixed = [&] { return g_random() % 3 == 0 ? light() : g_random() % 4 == 0 ? opaque() : glass(); };
  Sum s = Run(1, 0.7f, true, opaque);
  Is("opaque: the 2D itself", s.worst < 0.01f && s.still < 0.01f);
  s = Run(1, 0.7f, true, glass);
  std::printf("see-through: mean %.3f, worst %.2f of 255\n", s.mean, s.worst);
  Is("see-through", s.mean < 0.6 && s.worst <= 2 && s.still <= 1.51f);
  s = Run(3, 0.4f, true, mixed);
  std::printf("three layers: mean %.3f, worst %.2f of 255\n", s.mean, s.worst);
  Is("three layers of all kinds", s.mean < 0.8 && s.worst <= 3 && s.still <= 1.51f);
  // Added light that runs into white: nearer to the truth than the formula alone. Where the scene stands still it is the real picture.
  for (const bool grey : {true, false})
    for (const float moved : {0.1f, 0.3f}) {
      s = Run(1, 1.0f, true, [&] {
        Over o{Any(), U8(R01()), true};
        if (grey)
          o.colour.c[1] = o.colour.c[2] = o.colour.c[0];
        return o;
      }, moved);
      std::printf("%s light into white, the scene moved by %.1f: mean %.1f of 255 in %u of 100000 pixels, by the formula alone %.1f; over itself %.2f\n",
                  grey ? "grey" : "any", moved, s.white, s.whites, s.plain_white, s.still);
      Is("light into white: better than the formula alone", s.white < s.plain_white * (grey ? 0.6 : 0.75));
      Is("light into white: the scene that stands still", s.still < 0.01f);
      Is("light into white: hardly darker", s.dark < 100);
    }

  // Nothing over the pixel: the generated one, also over a white sky.
  const Colour h{{1.0f, 1.0f, 0.98f}}, w{{0.2f, 0.4f, 0.1f}};
  Colour r = h;
  Is("nothing over a white sky", Worst(Pixel(w, h, r, 1, true), w) < 0.51f && Worst(Pixel(w, h, r, 1, false), w) == 0);
  r.c[2] += 1.0f / 255;
  Is("a rounding", Worst(Pixel(w, {{0.5f, 0.5f, 0.5f}}, {{0.5f, 0.5f, 128.5f / 255}}, 1, true), w) <= 1.51f && Worst(Pixel(w, h, r, 1, false), w) == 0);
  // An opaque panel of the very colour below: nothing that moves is seen through it.
  Is("a panel of the scene's colour", Worst(Pixel(w, h, h, 0.0f, true), h) < 0.51f);
  // A black scene, half dark: what comes there is seen.
  Is("black behind glass", Worst(Pixel(w, {{1.0f / 255, 0, 2.0f / 255}}, {{0, 0, 1.0f / 255}}, U8(0.5f), true), {{0.1f, 0.2f, 0.05f}}) <= 1.01f);
  // t is of 8 bits: a dark 2D over a bright scene gives no light below 0.
  const Colour bright{{0.9f, 0.9f, 0.9f}}, darkened{{U8(0.9f * 0.5f), U8(0.9f * 0.5f), U8(0.9f * 0.5f)}};
  Is("half dark", Worst(Pixel(w, bright, darkened, U8(0.5f), true), {{0.1f, 0.2f, 0.05f}}) <= 1.01f);

  // t not known: the real picture wherever something lies over it.
  s = Run(1, 0.7f, false, opaque);
  Is("t not known, the scene that stands still", s.still <= 1.51f);
  for (int n = 0; n < 10000 && !g_bad; ++n) {
    const Colour a = Any(), b = Any(), c = Any();
    const Colour out = Pixel(a, b, c, R01(), false);
    Is("t not known: one of the two", Worst(out, c) == 0 || (Worst(out, a) == 0 && Worst(b, c) <= 1.51f));
  }
  // Digits that change: nothing of the frame before is asked, so what is over the picture now is what is drawn.
  const Colour digit{{0.9f, 0.9f, 0.2f}};
  Is("a digit", Worst(Pixel(w, h, digit, 0, true), digit) < 0.01f && Worst(Pixel(w, h, digit, 0, false), digit) == 0);
  // renut_lsfg_keep_2d_check's count: a scene pixel, an opaque one, half dark glass, light alone; red and blue the other way round in 'real' and 'over'.
  {
    using renut::gpu::lsfg_flat::Count;
    const uint8_t scene[16] = {200, 100, 40, 255, 200, 100, 40, 0, 200, 100, 40, 128, 200, 100, 40, 255};
    uint8_t real[16] = {40, 100, 200, 255, 9, 9, 9, 255, 20, 50, 100, 255, 60, 120, 220, 255}, over[16];
    std::copy(real, real + 16, over);
    auto n = Count(real, scene, over, 4, 4, true, true);
    Is("the check: all is well", !n.differ && !n.darker && n.opaque == 1 && n.through == 1 && n.light == 1);
    over[5] += 2;
    n = Count(real, scene, over, 4, 4, true, true);
    Is("the check: a wrong pixel", n.differ == 1 && n.worst == 2);
    over[5] -= 2;
    real[2] = over[2] = 150;  // darker than the scene, and the share says that all of the scene is seen
    n = Count(real, scene, over, 4, 4, true, true);
    Is("the check: a share that cannot be", !n.differ && n.darker == 1 && n.darkest == 50);
    real[3] = 190;  // ... and Renut's own 2D says so
    n = Count(real, scene, over, 4, 4, true, true);
    Is("the check: both shares count", !n.darker && n.through == 2);
    n = Count(real, scene, over, 4, 4, false, false);
    Is("the check: by the difference", !n.differ && !n.darker && n.opaque == 4);
    over[1] += 1;
    Is("the check: by the difference, a level apart", !Count(real, scene, over, 4, 4, false, false).differ);
    over[1] += 1;
    Is("the check: by the difference, two", Count(real, scene, over, 4, 4, false, false).differ == 1);
    {  // a line that the smoothing made darker is none of the 2D's; a square is
      std::vector<uint8_t> h(16 * 8 * 4, 255), r = h;
      for (int x = 2; x < 14; ++x)
        for (int y = 3; y < 5; ++y)
          r[size_t(y * 16 + x) * 4] = 40;
      auto lines = Count(r.data(), h.data(), r.data(), 16 * 8, 16, true, true);
      Is("the check: a line darker", lines.darker == 24 && !lines.areas);
      for (int x = 13; x < 16; ++x)
        r[size_t(5 * 16 + x) * 4] = 40;
      lines = Count(r.data(), h.data(), r.data(), 16 * 8, 16, true, true);
      Is("the check: two pixels' width in the third row", lines.darker == 27 && !lines.areas);
      r[size_t(5 * 16 + 12) * 4] = r[size_t(5 * 16 + 11) * 4] = 40;
      lines = Count(r.data(), h.data(), r.data(), 16 * 8, 16, true, true);
      Is("the check: a square darker", lines.darker == 29 && lines.areas == 1);
    }
    Is("the check: by the difference, the same picture", !Count(scene, scene, scene, 4, 4, false, false).opaque);
  }
  std::printf(g_bad ? "%d wrong\n" : "lsfg_flat_test: ok\n", g_bad);
  return g_bad != 0;
}
