// Port 2270: the 32-bit words of the EDRAM's formats (render/edram_word.h): every value a word can hold comes back as that word, a colour of
// one format read through another, and the depth's two formats.
//   clang++ -std=c++20 -O2 -I app/src tools/tests/edram_word_test.cpp -o t && ./t
#include "renut_engine/gpu/render/edram_word.h"

#include <cstdio>
#include <cstring>

using namespace renut::gpu;

static int g_bad = 0;
static void Expect(bool ok, const char *what) {
  if (!ok) {
    std::printf("wrong: %s\n", what);
    ++g_bad;
  }
}

int main() {
  static const int kKinds[16] = {0, 0, 2, 3, -1, -1, -1, -1, -1, -1, 2, -1, 3, -1, -1, -1};
  for (uint32_t f = 0; f < 16; ++f)
    Expect(Edram32KindOf(f << 16 | 0xFFF00FFFu) == kKinds[f], "the format's layout");
  // Every channel value of every layout, the other channels at either end.
  for (int kind : {0, 2, 3})
    for (uint32_t v = 0; v < (kind ? 1024u : 256u); ++v)
      for (uint32_t rest : {0u, 0xFFFFFFFFu})
        for (int channel = 0; channel < 4; ++channel) {
          const uint32_t bits = kind ? (channel == 3 ? 2u : 10u) : 8u, shift = uint32_t(channel) * (kind ? 10u : 8u);
          const uint32_t mask = ((1u << bits) - 1u) << shift, word = (rest & ~mask) | (v << shift & mask);
          float c[4];
          UnpackEdram32(kind, word, c);
          Expect(PackEdram32(kind, c) == word, "a colour word through its values and back");
        }
  float white[4] = {1, 1, 1, 1}, read[4];
  UnpackEdram32(3, PackEdram32(0, white), read);
  Expect(read[0] == 31.875f && read[1] == 31.875f && read[3] == 1.0f, "8_8_8_8's white read as 7e3 is its largest value");
  UnpackEdram32(2, PackEdram32(0, white), read);
  Expect(read[0] == 1.0f && read[2] == 1.0f && read[3] == 1.0f, "8_8_8_8's white read as 2_10_10_10 is white");
  Expect(PackEdram32(3, white) == 0xD8060180u, "7e3's one");
  // The depths: each of the 2^24 words of either format.
  uint32_t lost[2] = {};
  float before[2] = {-1.0f, -1.0f};
  bool rises[2] = {true, true};
  for (uint32_t w = 0; w <= 0xFFFFFFu; ++w)
    for (int is_float = 0; is_float < 2; ++is_float) {
      const float d = UnpackEdramDepth24(is_float != 0, w);
      lost[is_float] += PackEdramDepth24(is_float != 0, d) != w;
      rises[is_float] = rises[is_float] && (d > before[is_float] || (!is_float && d >= before[is_float]));
      before[is_float] = d;
    }
  Expect(lost[0] == 0, "a D24S8 depth through its value and back");
  Expect(lost[1] == 0, "a D24FS8 depth through its value and back");
  Expect(rises[0] && rises[1], "a greater word is a greater depth");
  Expect(UnpackEdramDepth24(false, 0xFFFFFFu) == 1.0f && UnpackEdramDepth24(false, 0) == 0.0f, "D24S8's ends");
  Expect(UnpackEdramDepth24(true, 0xF00000u) == 1.0f && PackEdramDepth24(true, 1.0f) == 0xF00000u, "D24FS8's one");
  Expect(PackEdramDepth24(true, -1.0f) == 0 && PackEdramDepth24(true, 9.0f) == 0xFFFFFFu, "D24FS8: out of range");
  std::printf("edram_word_test: %s\n", g_bad ? "FAILED" : "ok");
  return g_bad != 0;
}
