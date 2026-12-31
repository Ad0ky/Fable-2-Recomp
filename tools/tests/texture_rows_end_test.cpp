// fable2-nx (2026-12-31): LinearTextureRowsEnd (render/texture_layout.cpp, fable2_export_texture_rows): never past the pages
// GetTextureDataSizes counts, never short of the last texel's block, 0 for every texture that is not linear, 2D, of one level.
//   clang++ -std=c++23 -O2 -I app/src -I app/thirdparty/plume -I sdk/include tools/tests/texture_rows_end_test.cpp -o t && ./t
#include <cstdio>

#include "../../app/src/renut_engine/gpu/render/texture_layout.cpp"

int main() {
  using namespace renut::gpu;
  uint64_t cases = 0, bad = 0;
  const auto make = [](u32 format, u32 w, u32 h, u32 flags) {
    u32 bw, bh;
    FormatBlockSize(GpuTextureFormat(format), bw, bh);
    const u32 bpp = FormatBitsPerPixel(GpuTextureFormat(format));
    u32 pitch = AlignMask(w, 32);  // texels, a row a multiple of 256 bytes
    while (((pitch * bh * bpp) >> 3) & 255)
      pitch += 32;
    TextureFetch f;
    f.dword[0] = 2 | (pitch >> 5) << 22 | (flags & 1) << 31;
    f.dword[1] = format | 0x12345000u;
    f.dword[2] = (w - 1) | (h - 1) << 13;
    f.dword[4] = (flags >> 1 & 1) << 6;
    f.dword[5] = 1u << 9 | (flags >> 2 & 1) << 11;
    return f;
  };
  for (u32 format = 1; format < 64; ++format) {
    const u32 bpp = FormatBitsPerPixel(GpuTextureFormat(format));
    if (bpp < 4)
      continue;
    for (u32 w = 1; w <= 300; w += 1 + w / 9)
      for (u32 h = 1; h <= 300; h += 1 + h / 9)
        for (u32 flags = 0; flags < 8; ++flags) {
          const TextureFetch f = make(format, w, h, flags);
          const u32 end = LinearTextureRowsEnd(f);
          u32 base, mips, bw, bh;
          GetTextureDataSizes(f, base, mips);
          FormatBlockSize(f.Format(), bw, bh);
          ++cases;
          if (flags & 3) {
            bad += end != 0;
            continue;
          }
          const TextureLevelLayout l = GetTextureLevelLayout(f, 0);
          const u32 block = (bpp * bw * bh) >> 3, row = (l.pitch_texels * bh * bpp) >> 3;
          const u32 last = (l.tail_y_blocks + (h - 1) / bh) * row + (l.tail_x_blocks + (w - 1) / bw + 1) * block;
          if (!end || end < last || (Align4K(end) > base && bpp != 96)) {  // (96 bits: rounded up to 256, too long is safe)
            if (++bad <= 8)
              std::printf("format %u %ux%u flags %u: end %u, last %u, base %u\n", format, w, h, flags, end, last, base);
          }
        }
  }
  // The console's two: behind them lie the exports at +0x640 and +0x900.
  const u32 a = LinearTextureRowsEnd(make(24, 68, 6, 0)), b = LinearTextureRowsEnd(make(24, 102, 4, 0));
  std::printf("%llu cases, %llu bad; 68x6: %u, 102x4: %u\n", (unsigned long long)cases, (unsigned long long)bad, a, b);
  return bad || a > 0x640 || b > 0x900;
}
