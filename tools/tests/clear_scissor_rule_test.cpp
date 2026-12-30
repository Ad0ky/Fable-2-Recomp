// Port 2178 (naughty-bear-nx 4680d612, 2026-12-20): a clear keeps to the scissor rect while the scissor test is on
// (render/clear_scissor_rule.h), against D3D's own arithmetic (native::Clear, d3d_native_state.cpp: each word truncated,
// the box cut to the viewport, then to the scissor) and through what ClearTargetsLocked makes of the four floats.
//
// Build: clang++ -std=c++20 -O2 -static -I app/src tools/tests/clear_scissor_rule_test.cpp -o csr && ./csr (exit 0: all pass)
#include "renut_engine/gpu/render/clear_scissor_rule.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>

using renut::gpu::CutToScissor;

namespace {
int failures = 0;
void Check(bool ok, const char *what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++failures;
  }
}
struct Box {
  int32_t x1, y1, x2, y2;
  bool operator==(const Box &) const = default;
};
Box Kept(Box b) { return b.x2 <= b.x1 || b.y2 <= b.y1 ? Box{0, 0, 0, 0} : b; }
// ClearTargetsLocked's reading of a clear's viewport, for a target of its own size.
Box Cleared(const float (&v)[4], int32_t width, int32_t height) {
  Box b{0, 0, width, height};
  if (v[2] > 0.0f && v[3] > 0.0f) {
    b.x1 = std::max(b.x1, int32_t(v[0]));
    b.y1 = std::max(b.y1, int32_t(v[1]));
    b.x2 = std::min(b.x2, int32_t(v[0] + v[2]));
    b.y2 = std::min(b.y2, int32_t(v[1] + v[3]));
  }
  return Kept(b);
}
bool Same(const float (&a)[4], const float (&b)[4]) { return !std::memcmp(a, b, sizeof(a)); }
}  // namespace

int main() {
  {  // Naughty Bear's TV: the whole viewport, the scissor on the TV
    float v[4] = {0, 0, 1280, 720};
    const int32_t s[4] = {928, 48, 1216, 210};
    Check(CutToScissor(v, s) && Cleared(v, 1280, 720) == Box{928, 48, 1216, 210}, "the scissor inside the viewport: the scissor");
  }
  {
    float v[4] = {0, 0, 1280, 720};
    const float was[4] = {0, 0, 1280, 720};
    const int32_t same[4] = {0, 0, 1280, 720}, wide[4] = {0, 0, 0xFFFF, 0xFFFF}, minus[4] = {-5, -5, 1280, 720};
    Check(!CutToScissor(v, same) && !CutToScissor(v, wide) && !CutToScissor(v, minus) && Same(v, was), "a scissor that cuts nothing: untouched");
  }
  {
    float v[4] = {0.5f, 0.25f, 99.75f, 50.5f};
    const float was[4] = {0.5f, 0.25f, 99.75f, 50.5f};
    const int32_t s[4] = {0, 0, 100, 50};
    Check(!CutToScissor(v, s) && Same(v, was), "parts of a pixel stay as they were where nothing is cut");
  }
  {
    float v[4] = {0, 0, 640, 720};
    const int32_t right[4] = {640, 0, 1280, 720}, empty[4] = {10, 10, 10, 20}, turned[4] = {100, 100, 50, 50};
    float a[4] = {0, 0, 640, 720}, b[4] = {0, 0, 640, 720};
    Check(CutToScissor(v, right) && Cleared(v, 1280, 720) == Box{0, 0, 0, 0}, "nothing in common: nothing is cleared, not everything");
    Check(CutToScissor(a, empty) && Cleared(a, 1280, 720) == Box{0, 0, 0, 0}, "an empty scissor: nothing");
    Check(CutToScissor(b, turned) && Cleared(b, 1280, 720) == Box{0, 0, 0, 0}, "a scissor turned round: nothing");
  }
  {  // no viewport: left alone (ClearTargetsLocked takes the whole target, as before)
    const float inf = std::numeric_limits<float>::infinity(), nan = std::nanf("");
    const float none[][4] = {{0, 0, 0, 0}, {0, 0, -1, 5}, {0, 0, nan, 5}, {nan, 0, 5, 5}, {0, 0, inf, 5}, {-inf, 0, 5, 5}, {0, 1e30f, 5, 5}};
    const int32_t s[4] = {1, 1, 2, 2};
    bool alone = true;
    for (const auto &n : none) {
      float v[4];
      std::memcpy(v, n, sizeof(v));
      alone = alone && !CutToScissor(v, s) && Same(v, n);
    }
    Check(alone, "a viewport that is none: left alone");
  }
  {  // any words in the rect: no overflow, never more than the viewport
    float v[4] = {10, 10, 20, 20};
    const int32_t s[4] = {std::numeric_limits<int32_t>::min(), 12, std::numeric_limits<int32_t>::max(), 14};
    Check(CutToScissor(v, s) && Cleared(v, 1280, 720) == Box{10, 12, 30, 14}, "the smallest and the largest number in the rect");
  }
  std::mt19937 random(2178);
  const auto pick = [&](int from, int to) { return from + int32_t(random() % uint32_t(to - from + 1)); };
  bool like_d3d = true, told = true;
  for (int i = 0; i < 2000000; ++i) {
    float v[4] = {float(pick(-64, 1300)), float(pick(-64, 740)), float(pick(1, 1400)), float(pick(1, 800))};
    if (i & 1)  // parts of a pixel, exact in a float
      for (float &f : v)
        f += float(pick(0, 3)) * 0.25f;
    const int32_t s[4] = {pick(-32, 1400), pick(-32, 800), pick(-32, 1400), pick(-32, 800)};
    float cut[4];
    std::memcpy(cut, v, sizeof(cut));
    const bool said = CutToScissor(cut, s);
    // The viewport's end as ClearTargetsLocked has it (the sum truncated), then the scissor.
    Box d3d{std::max(0, int32_t(v[0])), std::max(0, int32_t(v[1])), std::min(1280, int32_t(v[0] + v[2])), std::min(720, int32_t(v[1] + v[3]))};
    d3d = Kept({std::max(d3d.x1, s[0]), std::max(d3d.y1, s[1]), std::min(d3d.x2, s[2]), std::min(d3d.y2, s[3])});
    like_d3d = like_d3d && Cleared(cut, 1280, 720) == d3d;
    told = told && said == !Same(cut, v);
  }
  Check(like_d3d, "two million boxes: the same pixels as D3D's");
  Check(told, "'cut' is told exactly when the box changed");
  if (failures) {
    std::printf("clear_scissor_rule: %d failed\n", failures);
    return 1;
  }
  std::printf("clear_scissor_rule: all pass\n");
  return 0;
}
