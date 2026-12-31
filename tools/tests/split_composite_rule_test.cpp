// Port 2272: render/split_composite_rule.h (renut_split_composite): the two halves of a composite drawn by the stencil (clos2-nx's test).
//
// Build: clang++ -std=c++20 -O2 -static -I app/src tools/tests/split_composite_rule_test.cpp -o sct && ./sct
#include "renut_engine/gpu/render/split_composite_rule.h"

#include <cstdio>

using namespace banjo::renut_gpu;

static bool Passes(uint32_t dc, uint32_t ref_mask, uint32_t stencil) {
  if (!(dc & 1)) return true;
  const uint32_t mask = (ref_mask >> 8) & 0xFF, ref = ref_mask & mask, s = stencil & mask;
  switch ((dc >> 8) & 7) {
    case 0: return false;
    case 1: return ref < s;
    case 2: return ref == s;
    case 3: return ref <= s;
    case 4: return ref > s;
    case 5: return ref != s;
    case 6: return ref >= s;
    default: return true;
  }
}

int main() {
  int failures = 0;
  auto check = [&](bool ok, const char* what) { if (!ok) { std::printf("FAIL: %s\n", what); ++failures; } };
  // the book's two draws (draw log of 2026-12-27, frame 2383) and the title screen's composite
  check(StencilHalf(0x00700271, 0x008000) && StencilHalf(0x00700571, 0x008000), "the book's composite and copy are halves");
  check(StencilOtherHalf(0x00700271, 0x008000, 0x00700571, 0x008000), "the copy is the composite's other half");
  check(!StencilHalf(0x00700570, 0x008000), "the title's composite has no stencil test: whole");
  check(!StencilOtherHalf(0x00700271, 0x008000, 0x00700572, 0x008000), "the HUD's draws (no stencil test) are not");
  check(!StencilOtherHalf(0x00700271, 0x008000, 0x00700571, 0x004000), "another mask is not");
  check(!StencilOtherHalf(0x00700271, 0x008000, 0x00700271, 0x008000), "the same half again is not");
  check(StencilOtherHalf(0x00700271, 0x008000, 0x00700571, 0xFF8000), "the write mask does not matter");
  check(!StencilHalf(0x00700271, 0xFF0000), "a read mask of 0 parts nothing");
  check(!StencilHalf(0x007002F1, 0x008000), "another test for back faces: left alone");
  int others = 0;
  // every function, reference and mask: 'other half' only when the two tests part the stencil values exactly
  const uint32_t masks[] = {0x80, 0x7F, 0xFF, 0x01, 0x0F};
  for (uint32_t f1 = 0; f1 < 8; ++f1)
    for (uint32_t f2 = 0; f2 < 8; ++f2)
      for (uint32_t mask : masks)
        for (uint32_t ref = 0; ref < 256; ref += 5) {
          const uint32_t a = 1 | f1 << 8, b = 1 | f2 << 8, rm = mask << 8 | ref;
          if (!StencilOtherHalf(a, rm, b, rm)) continue;
          ++others;
          for (uint32_t s = 0; s < 256; ++s)
            if (Passes(a, rm, s) == Passes(b, rm, s)) { check(false, "the halves overlap or leave a gap"); goto done; }
        }
  check(others == 6 * 5 * 52, "every pair of opposite tests is one");
done:
  if (failures == 0) std::printf("split_composite_rule_test: ok\n");
  return failures ? 1 : 0;
}
