// Port 2317 (DI-nx): a texture's bytes with one walk over its levels (render/texture_layout.cpp GetTextureDataSizes) against the loop that
// asked for every level in turn, over all formats, kinds, flags and last levels, for the sizes around each power of two and random ones.
//   clang++ -std=c++23 -O2 -static -I app/src -I app/thirdparty/plume -I sdk/include tools/tests/texture_sizes_test.cpp -o t && ./t
#include <cstdio>
#include <random>

#include "../../app/src/renut_engine/gpu/render/texture_layout.cpp"

namespace renut::gpu {
// The loop as it was.
void Before(const TextureFetch &fetch, u32 &base_bytes, u32 &mip_bytes, bool planted) {
  const u32 bpp = FormatBitsPerPixel(fetch.Format());
  const TextureDimension dimension = fetch.Dimension();
  const u32 slices = StoredSlices(fetch);
  const TextureLevelLayout base = GetTextureLevelLayout(fetch, 0);
  mip_bytes = 0;
  if (base.in_tail) {
    base_bytes = LevelBytes(base, dimension, bpp) * slices;
    return;
  }
  u32 width, height, depth;
  fetch.Size(width, height, depth);
  const bool layered = dimension == TextureDimension::Cube || fetch.Stacked();
  base_bytes = LevelBytes(base, dimension, bpp) * (layered ? depth : 1);
  for (u32 level = 1; level <= fetch.MaxMipLevel(); ++level) {
    const TextureLevelLayout mip = GetTextureLevelLayout(fetch, level);
    mip_bytes = mip.offset + LevelBytes(mip, dimension, bpp) * slices;
    if (mip.in_tail || (planted && level == 3))
      break;
  }
}
} // namespace renut::gpu

int main() {
  using namespace renut::gpu;
  std::mt19937 rng(2317);
  uint64_t cases = 0, bad = 0, planted = 0, tails = 0;
  for (u32 format = 0; format < 64; ++format)
    for (u32 kind = 0; kind < 4; ++kind)
      for (u32 flags = 0; flags < 16; ++flags)
        for (u32 last = 0; last < 16; ++last)
          for (u32 n = 0; n < 24; ++n) {
            TextureFetch f;
            const auto side = [&](u32 bits) {
              const u32 power = 1u << rng() % bits, by = rng() % 5;
              return (by == 0 ? power : by == 1 ? power - 1 : by == 2 ? power + 1 : by == 3 ? power / 2 : rng()) & ((1u << bits) - 1);
            };
            const bool border = flags & 8;
            f.dword[0] = 2 | (rng() & 0x1FF) << 22 | (flags & 1) << 31;
            f.dword[1] = format | (flags >> 1 & 1) << 10 | 0x12345000u;
            if (kind == 0) f.dword[2] = side(12);
            else if (kind == 2) f.dword[2] = side(11) | side(11) << 11 | side(10) << 22;
            else f.dword[2] = side(13) | side(13) << 13 | (kind == 3 ? 5u : (flags & 2) ? side(6) : 0u) << 26;
            f.dword[3] = u32(border) << 31;
            f.dword[4] = last << 6;
            f.dword[5] = kind << 9 | (flags >> 2 & 1) << 11 | 0x23456000u;
            u32 a = 0, b = 0, c = 0, d = 0, e = 0, g = 0;
            GetTextureDataSizes(f, a, b);
            Before(f, c, d, false);
            Before(f, e, g, true);
            ++cases;
            tails += last && GetTextureLevelLayout(f, last).in_tail;
            bad += a != c || b != d;
            planted += b != g;
          }
  std::printf("%llu textures (%llu with a packed tail): %llu differ; a loop that stops at level 3: %llu differ\n", (unsigned long long)cases,
              (unsigned long long)tails, (unsigned long long)bad, (unsigned long long)planted);
  return bad || !planted || !tails;
}
