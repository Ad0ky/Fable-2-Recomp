// Port 2195's rules (app/src/renut_engine/gpu/render/repeat_vertex.h):
//   clang++ -std=c++20 -O2 -I app/src tools/tests/repeat_vertex_test.cpp -o /tmp/t && /tmp/t
#include "renut_engine/gpu/render/repeat_vertex.h"

#include <cstdio>
#include <vector>

using namespace renut::gpu::repeat_vertex;

static int failed = 0;
static void Check(const char *what, bool ok) {
  std::printf("%s %s\n", ok ? "ok   " : "FAIL ", what);
  failed += !ok;
}

int main() {
  bool enough = true, steps = true;
  for (uint32_t range = 0; range < 5000; ++range) {
    const uint32_t n = Copies(range, 16);
    enough &= n >= range && n >= 1 && n < range + kStep + 1;
    steps &= n % kStep == 0;
  }
  Check("a draw has at least as many copies as vertices, and less than a step more", enough);
  Check("whole steps, so draws of about the same size share an upload", steps);
  Check("no stride or one too large: not repeated", !Copies(100, 0) && !Copies(100, kMaxStride + 1) && Copies(100, kMaxStride));
  Check("a range whose bytes do not fit 32 bits: not repeated", !Copies(UINT32_MAX, 4) && !Copies(UINT32_MAX / kMaxStride, 4));
  Check("a full 16-bit range fits", uint64_t(Copies(65536, kMaxStride)) * kMaxStride <= UINT32_MAX && Copies(65536, 4) == 65536);

  bool same = true, inside = true;
  for (uint32_t stride : {1u, 4u, 8u, 12u, 16u, 20u, 48u, 100u, 464u, 512u})
    for (uint32_t copies : {1u, 2u, 3u, 63u, 64u, 256u, 257u, 1000u}) {
      std::vector<uint8_t> one(stride), to(size_t(stride) * copies + 32, 0xCD);
      for (uint32_t i = 0; i < stride; ++i)
        one[i] = uint8_t(i * 7 + 3);
      Write(to.data() + 16, one.data(), stride, copies);
      for (uint32_t c = 0; c < copies; ++c)
        same &= std::memcmp(to.data() + 16 + size_t(c) * stride, one.data(), stride) == 0;
      for (int i = 0; i < 16; ++i)
        inside &= to[i] == 0xCD && to[to.size() - 1 - i] == 0xCD;
    }
  Check("every copy is the vertex, byte for byte", same);
  Check("nothing is written before or behind them", inside);
  std::vector<uint8_t> none(8, 0xCD);
  Write(none.data(), none.data(), 0, 4);
  Write(none.data(), none.data(), kMaxStride + 1, 1);
  Check("no stride or one too large: nothing written", none == std::vector<uint8_t>(8, 0xCD));
  std::printf("%s\n", failed ? "FAILED" : "all ok");
  return failed != 0;
}
