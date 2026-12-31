// Port 2397: app/src/renut_engine/gpu/render/heap_copy_rule.h, the bytes a heap copy draw moves, against the shader run vertex by vertex;
// and, in render/draw.cpp, that what was recorded before it reads the memory first.
//   clang++ -std=c++20 -O2 -static -I app/src tools/tests/heap_copy_rule_test.cpp -o hcr && ./hcr
#include "renut_engine/gpu/render/heap_copy_rule.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

using namespace renut::gpu;

static int failed = 0;
static void Check(bool ok, const char *what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++failed;
  }
}

static HeapCopyDraw Draw(uint32_t start, uint32_t count, uint32_t src, uint32_t src_bytes, uint32_t dst, uint32_t dst_bytes, float offset, uint32_t element = 8) {
  HeapCopyDraw d;
  d.plain = true;
  d.start = start, d.count = count;
  d.fetch0 = src | 3u;
  d.fetch1 = src_bytes | 2u;  // dwords << 2: the bytes; 8-in-32
  d.out_base = dst, d.out_size = dst_bytes, d.offset = offset, d.element = element;
  return d;
}
static bool Is(const HeapCopy &c, uint32_t src, uint32_t dst, uint32_t bytes) { return c.src == src && c.dst == dst && c.bytes == bytes; }

int main() {
  constexpr uint32_t k512 = 512u << 10;
  Check(Is(HeapCopyOf(Draw(0, 8192, 0x1000000, k512, 0x2000000, k512, 0.0f)), 0x1000000, 0x2000000, k512), "the whole of both streams");
  Check(Is(HeapCopyOf(Draw(0, 8192, 0x1000000, k512, 0x2000000, k512, 77.0f)), 0x1000000, 0x2000000, k512), "whole: c1.x is not asked");
  Check(HeapCopyOf(Draw(1, 8192, 0x1000000, k512, 0x2000000, k512, 1.0f)).bytes == 0, "as many vertices, from the second one");
  Check(Is(HeapCopyOf(Draw(100, 10, 0x1000000, k512, 0x2000000, 640, 100.0f)), 0x1000000 + 6400, 0x2000000, 640), "a part, placed by c1.x");
  Check(Is(HeapCopyOf(Draw(100, 10, 0x1000000, k512, 0x2000000, k512, 90.0f, 16)), 0x1000000 + 12800, 0x2000000 + 1280, 1280), "16-byte elements");
  Check(Is(HeapCopyOf(Draw(0, 1, 0x1FFFFFC0, 64, 0x0, 64, 0.0f)), 0x1FFFFFC0, 0, 64), "physical memory's last bytes");
  const auto none = [](HeapCopyDraw d) { return HeapCopyOf(d).bytes == 0; };
  HeapCopyDraw d = Draw(0, 10, 0x1000, 640, 0x9000, 640, 0.0f);
  d.plain = false;
  Check(none(d), "indexed");
  d = Draw(0, 10, 0x1000, 640, 0x9000, 640, 0.0f);
  d.fetch0 &= ~3u;
  Check(none(d), "no vertex fetch constant");
  Check(none(Draw(0, 0, 0x1000, 640, 0x9000, 640, 0.0f)) && none(Draw(0, 10, 0x1000, 640, 0x9000, 640, 0.0f, 4)) &&
            none(Draw(0, 10, 0x1000, 640, 0x9002, 640, 0.0f)), "no vertices, another element, an odd address");
  Check(none(Draw(0, 11, 0x1000, 640, 0x9000, 704, 0.0f)) && none(Draw(0, 11, 0x1000, 704, 0x9000, 640, 0.0f)), "past either stream's end");
  Check(none(Draw(5, 5, 0x1000, 640, 0x9000, 640, 6.0f)), "in front of the export");
  Check(none(Draw(5, 5, 0x1000, 640, 0x9000, 640, 0.5f)) && none(Draw(5, 5, 0x1000, 640, 0x9000, 640, -1.0f)) &&
            none(Draw(5, 5, 0x1000, 640, 0x9000, 640, __builtin_nanf(""))) && none(Draw(5, 5, 0x1000, 640, 0x9000, 640, __builtin_inff())),
        "c1.x no vertex number");
  Check(none(Draw(0, 2, 0x1FFFFFC0, 128, 0x9000, 128, 0.0f)) && none(Draw(0, 2, 0x9000, 128, 0x1FFFFFC0, 128, 0.0f)), "past physical memory");
  Check(none(Draw(0xFFFFFFFFu, 0xFFFFFFFFu, 0x1000, 640, 0x9000, 640, 0.0f)), "numbers that would wrap");

  // Against the shader: every vertex reads 8 elements and writes them at 8 x (vertex - c1.x), nothing outside the stream.
  std::mt19937 rng(2397);
  std::vector<uint8_t> memory(1 << 16), want, got;
  for (auto &b : memory) b = uint8_t(rng());
  int moved = 0;
  for (int t = 0; t < 20000; ++t) {
    const uint32_t element = rng() & 1 ? 8 : 16, stride = element * 8;
    const uint32_t src = (rng() % 0x4000) & ~3u, dst = 0x8000 + ((rng() % 0x4000) & ~3u);
    const uint32_t src_v = 1 + rng() % 40, dst_v = 1 + rng() % 40, start = rng() % 20, count = 1 + rng() % 30, offset = rng() % 20;
    const HeapCopy c = HeapCopyOf(Draw(start, count, src, src_v * stride, dst, dst_v * stride, float(offset), element));
    if (!c.bytes || (!start && count == src_v && src_v == dst_v && offset))  // (the last: the shader itself would write outside)
      continue;
    ++moved;
    want = got = memory;
    for (uint32_t v = start; v < start + count; ++v) {
      const uint32_t in = src + v * stride, at = dst + (v - offset) * stride;
      Check(v >= offset && at + stride <= dst + dst_v * stride && in + stride <= src + src_v * stride, "inside both streams");
      std::memcpy(&want[at], &memory[in], stride);
    }
    std::memmove(&got[c.dst], &got[c.src], c.bytes);
    Check(want == got, "the shader's bytes");
    if (failed)
      return 1;
  }
  Check(moved > 500, "enough draws moved something");

  // render/draw.cpp: before the bytes change, the exports over them have landed and the draws before it have read them.
  std::ifstream f("app/src/renut_engine/gpu/render/draw.cpp", std::ios::binary);
  const std::string s(std::istreambuf_iterator<char>(f), {});
  const size_t begin = s.find("static bool HeapCopyLocked("), move = s.find("std::memmove(to, from, c.bytes);", begin);
  Check(begin != std::string::npos && move != std::string::npos, "HeapCopyLocked is there");
  for (const char *before : {"WaitForExportsLocked(slots);", "FlushVertexFillsLocked();", "FlushTextureFillsLocked();", "WaitBackgroundReads();", "KickCopiesWait(UINT64_MAX);"})
    Check(s.find(before, begin) < move, before);
  for (const char *after : {"DropHeldExports(c.dst, c.bytes);", "MarkStoreCardsAt(StoreCards(), 0xA0000000u + c.dst, c.bytes);", "NoteTextureLockRange(0, ", "++g_flush_serial;"})
    Check(s.find(after, move) - move < 700, after);

  std::printf("heap_copy_rule_test: %s\n", failed ? "FAILED" : "ok");
  return failed != 0;
}
