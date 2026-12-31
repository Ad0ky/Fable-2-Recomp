// Port 2590 (MPayne3-nx, 2026-12-30): the EDRAM depth restore's half-tile swap. shaders/host/half_tile_swap.hlsli itself
// (included here as C++), with a division as a GPU makes it (a reciprocal wrong by up to two steps either way, then a product),
// at every render height from 360 to 2160 lines and every host column of a picture 1280 guest pixels wide:
//  - the column's half is the one the integers give, for every error of the reciprocal (a centre on an edge: the right half);
//  - the old way (the column's left edge) goes wrong, so that this test sees the fault;
//  - where 40 guest pixels are whole host pixels, swapping twice gives the column back, and a column moves by exactly that;
//  - at scale 1 both ways are the plain swap;
//  - both shaders use the header and keep no swap of their own.
//
// Build: clang++ -std=c++20 -O2 -static -I app/src tools/tests/half_tile_swap_test.cpp -o hts && ./hts (exit 0: all pass; from the
// repo's root, for the shader files)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace {

int g_steps = 0;  // the reciprocal's error, in steps of a float

// A float whose division is a GPU's: a / b = a * (1 / b, some steps off).
struct GpuFloat {
  float v;
  GpuFloat(double x) : v(float(x)) {}
  GpuFloat(float x) : v(x) {}
  GpuFloat(int x) : v(float(x)) {}
  explicit operator int() const { return int(v); }
};
GpuFloat operator+(GpuFloat a, GpuFloat b) { return a.v + b.v; }
GpuFloat operator*(GpuFloat a, GpuFloat b) { return a.v * b.v; }
GpuFloat operator/(GpuFloat a, GpuFloat b) {
  float r = 1.0f / b.v;
  for (int i = 0; i < std::abs(g_steps); ++i)
    r = std::nextafterf(r, g_steps < 0 ? 0.0f : 1e30f);
  return a.v * r;
}
GpuFloat floor(GpuFloat a) { return std::floor(a.v); }
GpuFloat round(GpuFloat a) { return std::round(a.v); }
GpuFloat max(GpuFloat a, GpuFloat b) { return std::max(a.v, b.v); }

namespace shader {
#define float GpuFloat
#include "renut_engine/gpu/shaders/host/half_tile_swap.hlsli"
// What was there before port 2590.
int OldSwap(int host_x, float scale) {
  const int guest = int(floor(float(host_x) / scale));
  const int swapped = (guest % 80) < 40 ? guest + 40 : guest - 40;
  return host_x + int(round(float(swapped - guest) * scale));
}
#undef float
}  // namespace shader

long failures = 0;
void Check(bool ok, const char *what, int a = 0, int b = 0) {
  if (!ok && ++failures <= 20)
    std::printf("FAIL: %s (%d, %d)\n", what, a, b);
}

std::string Read(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

}  // namespace

int main() {
  long columns = 0, old_wrong = 0;
  int old_heights = 0, ties = 0;
  for (int lines = 360; lines <= 2160; ++lines) {
    const float scale = float(lines) / 720.0f;
    const int width = 1280 * lines / 720;
    const int move = int(std::round(40.0f * scale));
    long old_here = 0;
    for (g_steps = -2; g_steps <= 2; ++g_steps) {
      for (int x = 0; x < width; ++x) {
        ++columns;
        // The guest column under the host pixel's centre: (x + 1/2) * 720 / lines, in integers.
        const int guest = int((int64_t(2 * x + 1) * 720) / (2 * int64_t(lines)));
        ties += g_steps == 0 && (int64_t(2 * x + 1) * 720) % (2 * int64_t(lines) * 40) == 0;  // the centre on a half's edge
        const int want = (guest % 80) < 40 ? x + move : x - move;
        const int got = shader::SwapHalfTileAt(x, scale);
        Check(got == want, "the column of the other half", lines, x);
        if (lines % 18 == 0) {  // 40 guest pixels are whole host pixels
          Check(move * 18 == lines, "whole", lines, x);
          Check(shader::SwapHalfTileAt(got, scale) == x, "swapped twice", lines, x);
          old_here += shader::OldSwap(x, scale) != want;
        }
        if (lines == 720) {
          Check(got == ((x % 80) < 40 ? x + 40 : x - 40), "scale 1", lines, x);
          if (g_steps == 0)
            Check(got == shader::OldSwap(x, scale), "scale 1, as before", lines, x);
        }
      }
    }
    old_wrong += old_here;
    old_heights += old_here != 0;
  }
  g_steps = 0;
  Check(ties > 0, "no centre on an edge was seen");
  Check(old_wrong > 0, "the old way shows no fault here: this test would not see it");
  // A scale of nothing (a push constant not set) stays finite.
  Check(shader::SwapHalfTileAt(0, 0.0f) == 0, "scale 0");

  const std::string host = "app/src/renut_engine/gpu/shaders/host/";
  for (const char *file : {"depth_restore_ps.hlsl", "restore_stencil_cs.hlsl"}) {
    const std::string text = Read(host + file);
    Check(text.find("#include \"half_tile_swap.hlsli\"") != std::string::npos, file);
    Check(text.find("SwapHalfTileAt(") != std::string::npos, file);
    Check(text.find("% 80") == std::string::npos, "a swap of its own");
  }
  std::printf("%ld columns; before: %ld wrong, at %d heights; %d centres on an edge; %ld failures\n", columns, old_wrong, old_heights, ties, failures);
  return failures ? 1 : 0;
}
