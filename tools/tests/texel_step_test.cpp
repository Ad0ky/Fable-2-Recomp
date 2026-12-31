// Port 2471 (saintsrow-nx, 2026-12-30): the texel step's size (app/thirdparty/plume/plume_deko3d_texel_step.h) with the reciprocal's neighbours
// as bits gives what it gave with std::nextafter, and a command list's kept answers are the same as fresh ones.
//   clang++ -std=c++20 -O2 -static -I app/thirdparty/plume tools/tests/texel_step_test.cpp -o texel_step_test && ./texel_step_test
#include "plume_deko3d_texel_step.h"

#include <cfloat>
#include <cstdio>
#include <random>

namespace {
int g_bad = 0;
void Bad(const char *what, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0) {
  if (++g_bad <= 10)
    printf("FAIL: %s (%u %u %u %08X)\n", what, a, b, c, d);
}
float Of(uint32_t b) {
  float f;
  memcpy(&f, &b, 4);
  return f;
}
uint32_t Bits(float f) {
  uint32_t b;
  memcpy(&b, &f, 4);
  return b;
}
// The base's text before port 2471 (ssasr-nx, 2026-12-01).
bool Before(uint32_t width, uint32_t height, uint32_t code, uint32_t heights, uint32_t out[2]) {
  out[0] = width;
  out[1] = height;
  if (width == 0 || height == 0 || width > (1u << 20) || height > (1u << 20))
    return false;
  if ((code & 7u) == 0)
    return true;
  volatile float c720 = float(1.0 / double(720.0f));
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
  const float r0 = float(1.0 / double(factor));
  const uint32_t dims[2] = {width, height};
  for (uint32_t c = 0; c < 2; ++c) {
    uint32_t first = 0;
    float r = r0;
    for (int k = 0; k < 8; ++k)
      r = std::nextafter(r, 0.0f);
    for (int k = -8; k <= 8; ++k) {
      volatile float v = float(dims[c]) * r;
      const float n = std::nearbyint(v);
      if (!(n >= 1.0f) || n > 16777216.0f)
        return false;
      const uint32_t u = uint32_t(n);
      if (k == -8)
        first = u;
      else if (u != first)
        return false;
      r = std::nextafter(r, INFINITY);
    }
    out[c] = first;
  }
  return true;
}
int g_made = 0;
void Same(uint32_t w, uint32_t h, uint32_t code, uint32_t heights, uint32_t &known) {
  uint32_t a[2] = {1, 2}, b[2] = {3, 4};
  const bool x = Before(w, h, code, heights, a), y = plume::Deko3DTexelStepSizeMake(w, h, code, heights, b);
  known += y;
  if (x != y || a[0] != b[0] || a[1] != b[1])
    Bad("another size", w, h, code, heights);
}
}  // namespace

int main() {
  using namespace plume;
  std::mt19937 rng(2471);
  // The neighbours: every edge, and a million numbers of any kind that is not negative.
  for (uint32_t b : {0u, 1u, 0x007FFFFFu, 0x00800000u, 0x00800001u, 0x3F800000u, 0x7F7FFFFEu, 0x7F7FFFFFu, 0x7F800000u})
    if (Bits(Deko3DNextDown(Of(b))) != Bits(std::nextafter(Of(b), 0.0f)) || Bits(Deko3DNextUp(Of(b))) != Bits(std::nextafter(Of(b), INFINITY)))
      Bad("a neighbour at an edge", b);
  for (int i = 0; i < 1000000; ++i) {
    const uint32_t b = rng() % 0x7F800000u;
    if (Bits(Deko3DNextDown(Of(b))) != Bits(std::nextafter(Of(b), 0.0f)) || Bits(Deko3DNextUp(Of(b))) != Bits(std::nextafter(Of(b), INFINITY)))
      Bad("a neighbour", b);
  }
  // The sizes: all up to 2048 at every code with the heights of a console's targets, then any.
  uint32_t known = 0, asked = 0;
  for (uint32_t code = 0; code < 8; ++code)
    for (uint32_t heights : {720u | 720u << 16, 1080u | 540u << 16, 480u | 900u << 16, 0u, 1u | 65535u << 16})
      for (uint32_t n = 0; n <= 2048; ++n, ++asked)
        Same(n, 2049 - n, code, heights, known);
  for (int i = 0; i < 300000; ++i, ++asked)
    Same(rng() % (i & 1 ? 8192 : 1u << 21), rng() % (i & 1 ? 8192 : 1u << 21), rng(), rng() % 4 ? (rng() % 2160) | (rng() % 2160) << 16 : rng(), known);
  if (known < asked / 4 || known > asked - asked / 100)
    Bad("the sizes asked prove little", known, asked);
  // The kept answers: a few sizes again and again, among them ones with the same place, and what was not to be known.
  static Deko3DTexelStepMemo memo;
  const auto make = [](uint32_t w, uint32_t h, uint32_t c, uint32_t hs, uint32_t out[2]) {
    ++g_made;
    return Deko3DTexelStepSizeMake(w, h, c, hs, out);
  };
  uint32_t sizes[64][4];
  for (auto &s : sizes)
    s[0] = rng() % 5 ? 1 + rng() % 4096 : 0, s[1] = rng() % 5 ? 1 + rng() % 4096 : 0, s[2] = rng() % 8, s[3] = (rng() % 3) * 360 | (rng() % 3) * 540 << 16;
  for (int k = 0; k < 4; ++k)  // one number of the four differs
    for (int j = 0; j < 4; ++j)
      sizes[k + 1][j] = sizes[0][j] + (j == k);
  int gets = 0;
  for (int i = 0; i < 400000; ++i, ++gets) {
    const uint32_t *s = sizes[(i >> 12) % 2 ? rng() % 64 : rng() % 6];
    uint32_t a[2], b[2] = {9, 9};
    Before(s[0], s[1], s[2], s[3], a);
    memo.get(s[0], s[1], s[2], s[3], b, make);
    if (a[0] != b[0] || a[1] != b[1])
      Bad("a kept size", s[0], s[1], s[2], s[3]);
  }
  if (g_made > gets / 2 || !g_made)
    Bad("little is kept", g_made, gets);
  g_made = 0;
  uint32_t out[2];
  for (int i = 0; i < 100; ++i)
    memo.get(1280, 720, 1, 0, out, make);
  if (g_made != 1)
    Bad("one size is made more than once", g_made);
  g_made = 0;
  memo.get(1280, 720, 9, 0, out, make);  // (the code's three bits)
  if (g_made)
    Bad("a code's upper bits make another entry", g_made);
  printf("texel_step_test: %s (%u of %u sizes known; %d of %d made)\n", g_bad ? "FAILED" : "OK", known, asked, g_made, gets);
  return g_bad ? 1 : 0;
}
