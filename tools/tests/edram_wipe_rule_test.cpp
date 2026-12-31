// Port 1439: the EDRAM spans of render/surfaces.cpp (renut_engine/gpu/render/edram_wipe_rule.h) against the forms they
// replace: the span of every pitch, sample count and format, and the tiles of one target inside a clear, tile by tile.
// Port 2270: the clears kept (EdramClearHeldIn), against an EDRAM kept sample by sample: what it says a surface holds, it holds.
//   clang++ -std=c++20 -O2 -I app/src tools/tests/edram_wipe_rule_test.cpp -o t && ./t
#include "renut_engine/gpu/render/edram_wipe_rule.h"

#include <cstdio>
#include <random>
#include <vector>

using namespace renut::gpu;
using u32 = uint32_t;

static EdramSpan OldSpan(u32 info, u32 color_info, u32 height) {
  EdramSpan e;
  const u32 msaa = (info >> 16) & 3;
  e.samples_x = msaa >= 2 ? 2 : 1;
  e.samples_y = msaa >= 1 ? 2 : 1;
  const u32 format = (color_info >> 16) & 0xF;
  e.tile_samples_x = (format == 5 || format == 7 || format == 15) ? 40 : 80;
  e.base = color_info & 0xFFF;
  e.columns = ((info & 0x3FFF) * e.samples_x + e.tile_samples_x - 1) / e.tile_samples_x;
  e.rows = (height * e.samples_y + 15) / 16;
  return e;
}
static bool OldInside(const EdramSpan &c, const EdramSpan &t, u32 c0, u32 c1, u32 r0, u32 r1) {
  const auto filled = [&](u32 tile) {
    const u32 offset = (tile - c.base) & 2047u;
    const u32 row = offset / c.columns, column = offset % c.columns;
    return row >= r0 && row < r1 && column >= c0 && column < c1;
  };
  bool all = true;
  for (u32 i = 0; i < t.count() && all; ++i)
    all = filled((t.base + i) & 2047u);
  return all;
}

// The memory: 2048 tiles of 10 x 4 blocks (8 x 4 samples of 32 bits each), and in each block the write that was there last.
constexpr u32 kAcross = 10, kDown = 4;
static u32 g_memory[2048][kAcross * kDown];
struct Surface {
  u32 info, color, width, height;
  EdramView view() const { return EdramViewFor(info, color, width, height); }
  u32 across() const { return width * ((info >> 16 & 3) >= 2 ? 2 : 1); }
  u32 down() const { return height * ((info >> 16 & 3) >= 1 ? 2 : 1); }
};
// Each block of 'width' x 'height' samples from (x, y) of the surface, by its layout; f false: it ends there.
template <class F> static bool Blocks(const Surface &s, u32 x, u32 y, u32 width, u32 height, F &&f) {
  const EdramSpan e = s.view().span;
  const u32 step_x = 8 * e.tile_samples_x / 80;  // (a sample of a 64-bit format is two words wide)
  for (u32 by = y; by < y + height; by += 4)
    for (u32 bx = x; bx < x + width; bx += step_x) {
      const u32 tile = (e.base + by / 16 * e.columns + bx / e.tile_samples_x) & 2047u;
      if (!f(g_memory[tile][by % 16 / 4 * kAcross + bx % e.tile_samples_x / step_x]))
        return false;
    }
  return true;
}
static int KeptClears() {
  std::mt19937 rng(2270);
  int wrong = 0, missed = 0;
  size_t held = 0, asked = 0, same_grid = 0, parts = 0;
  for (int run = 0; run < 400; ++run) {
    for (auto &tile : g_memory)
      for (u32 &w : tile)
        w = 0;
    EdramClear ring[16];
    u32 next = 0;
    std::vector<Surface> surfaces;
    static const u32 kWidths[] = {1280, 640, 320, 1024, 512, 256, 1280, 640}, kHeights[] = {720, 360, 180, 1024, 512, 256, 384, 192};
    for (int i = 0; i < 6; ++i) {
      const u32 k = rng() % 8, msaa = rng() % 3, wide = rng() % 5 == 0;
      Surface s{0, 0, kWidths[k], kHeights[k]};
      const u32 across = (msaa == 2 ? 2 : 1) * (wide ? 2 : 1), pitch = (s.width * across + 79) / 80 * 80 / across;
      s.info = pitch | msaa << 16;
      s.color = (wide ? 7u : 0u) << 16 | (rng() % 3 ? 0 : rng() % 4 * 256);
      if (s.view().span.count() > 2048)
        continue;
      surfaces.push_back(s);
    }
    if (surfaces.empty())
      continue;
    for (u32 seq = 1; seq < 60; ++seq) {
      const Surface &s = surfaces[rng() % surfaces.size()];
      const EdramView v = s.view();
      u32 width = s.across(), height = s.down();
      const u32 kind = rng() % 6;
      if (kind == 0)
        height = 4 * (1 + rng() % (height / 4));  // the upper rows
      else if (kind == 1)
        width = 16 * (1 + rng() % (width / 16));  // the left columns
      const bool all = kind != 2;  // 2: not from the corner, or not of every bit
      Blocks(s, 0, 0, all ? width : width / 2, height, [&](u32 &w) { w = seq; return true; });
      EdramClear &c = ring[next];
      next = (next + 1) % 16;
      c = EdramClear{};
      c.seq = seq, c.view = v, c.width = all ? width : 0, c.height = all ? height : 0;
      parts += kind < 3;
      for (const Surface &t : surfaces) {
        const EdramView tv = t.view();
        const EdramClear *const said = EdramClearHeldIn(ring, 16, next, tv);
        u32 first = 0;
        const bool one = Blocks(t, 0, 0, t.across(), t.down(), [&](u32 &w) { first = first ? first : w; return w && w == first; });
        ++asked;
        held += said != nullptr;
        same_grid += said && tv.span.columns == said->view.span.columns && tv.span.count() != said->view.span.count();
        wrong += said && (!one || first != said->seq);
        // (one write over all of it that is still in the ring and was a clear is found, but where only its last tile, unused, was reached since)
        missed += !said && one && seq - first < 16;
      }
    }
  }
  std::printf("clears kept: %zu asked, %zu held (%zu of another size in the same rows of tiles, %zu clears of a part), %d wrong, %d not found\n", asked, held,
              same_grid, parts, wrong, missed);
  return wrong || held < 20000 || same_grid < 500 || missed * 20 > int(held);
}

int main() {
  int bad = 0;
  std::mt19937 rng(1439);
  for (u32 pitch = 0; pitch < 0x4000; ++pitch)
    for (u32 msaa = 0; msaa < 4; ++msaa)
      for (u32 format = 0; format < 16; ++format) {
        const u32 info = pitch | msaa << 16 | (rng() & 0xFFF0C000u & ~0x30000u), color = format << 16 | (rng() & 0xFFF00FFFu);
        const u32 height = rng() % 8193;
        const EdramSpan a = OldSpan(info, color, height), b = EdramSpanFor(info, color, height);
        bad += a.base != b.base || a.columns != b.columns || a.rows != b.rows || a.samples_x != b.samples_x ||
               a.samples_y != b.samples_y || a.tile_samples_x != b.tile_samples_x;
      }
  size_t yes = 0;
  for (int i = 0; i < 3000000; ++i) {
    EdramSpan c, t;
    c.columns = 1 + rng() % (i % 4 ? 40 : 220);
    c.rows = 1 + rng() % (i % 5 ? 90 : 600);
    c.base = i % 3 ? rng() % 64 : rng() % 4096;
    t.columns = rng() % (i % 7 ? 24 : 60);
    t.rows = rng() % (i % 7 ? 16 : 80);
    t.base = i % 3 ? c.base + rng() % (c.count() + 1) : rng() % 4096;
    const bool whole = i % 2;
    const u32 c0 = whole ? 0 : rng() % c.columns, c1 = whole ? c.columns : c0 + 1 + rng() % (c.columns - c0);
    const u32 r0 = i % 8 ? 0 : rng() % c.rows, r1 = r0 + 1 + rng() % (c.rows - r0);
    const bool a = OldInside(c, t, c0, c1, r0, r1);
    yes += a;
    bad += a != EdramTilesInside(c, t, c0, c1, r0, r1);
  }
  bad += yes < 100000;  // (both answers are met often)
  bad += KeptClears();
  std::printf("edram_wipe_rule_test: %s (%zu inside)\n", bad ? "FAILED" : "ok", yes);
  return bad != 0;
}
