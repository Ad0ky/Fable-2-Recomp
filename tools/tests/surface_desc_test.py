"""pgr4-nx, host slice 5, 2026-12-30 (renut_surface_desc_short, A/B 4903): LevelWidthHeight of hooks/resource.cpp against the width and
height of LevelLayout, the whole of it, both taken out of the file and compiled as they stand: random texture headers, every level.

    python tools/tests/surface_desc_test.py
"""
import os, re, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
source = open(os.path.join(here, '../../app/src/renut_engine/gpu/d3d/hooks/resource.cpp'), encoding='utf-8').read()


def take(head):
    found = re.search(r'^' + head + r'.*?^\};?$', source, re.M | re.S)
    if not found:
        sys.exit('not in hooks/resource.cpp any more: ' + head)
    return found[0]


parts = [take(h) for h in (r'u32 Shr\(u32 value, u32 shift\)', r'void BlockSize\(u32 format, u32 &width, u32 &height\)', r'u32 AlignTextureDimensions\(u32 &width',
                           r'u32 ResourceType\(u32 resource\)', r'void TextureDimensions\(u32 texture', r'struct LevelSize \{', r'LevelSize LevelLayout\(u32 texture, u32 level\)',
                           r'void LevelWidthHeight\(u32 texture')]
program = '''#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <random>
using u8 = uint8_t;
using u32 = uint32_t;
using i32 = int32_t;
alignas(64) u8 g_guest[0x1000];
struct be_u32 {
  u32 raw;
  operator u32() const { return __builtin_bswap32(raw); }
};
template <class T> T *GuestPtr(u32 va) { return va ? reinterpret_cast<T *>(g_guest + (va & 0xFFF)) : nullptr; }
u32 LoadU32(u32 va) { return va ? u32(*GuestPtr<const be_u32>(va)) : 0; }
u32 Slw(u32 value, u32 shift) { return (shift & 63) >= 32 ? 0 : value << (shift & 63); }
u32 CountLeadingZeros(u32 v) { return v ? __builtin_clz(v) : 32; }
u32 FormatBitsPerPixel(u32 format) { return 4u << (format % 6); }  // (the format's table is the game's; any bits do)
constexpr u32 kCommonTextureLevel = LEVEL_BIT;
namespace native {
u32 Extract(u32 word, u32 shift, u32 width) { return (word >> shift) & ((1u << width) - 1); }
}
'''.replace('LEVEL_BIT', re.search(r'kCommonTextureLevel\s*=\s*([^;]+);', source)[1]) + '\n'.join(parts) + '''
int main() {
  std::mt19937 r(7);
  int bad = 0;
  uint64_t calls = 0;
  for (int round = 0; round < 400000 && bad < 10; ++round) {
    for (int k = 0; k < 64; ++k)
      reinterpret_cast<u32 *>(g_guest)[k] = r();
    const u32 texture = 0x40;
    const u32 common = (r() & ~15u) | (r() % 4 ? 3 : r() % 16);  // most are textures
    reinterpret_cast<u32 *>(g_guest + texture)[0] = __builtin_bswap32(common);
    if (r() % 2)  // a 2D one of usual sizes
      reinterpret_cast<u32 *>(g_guest + texture + 0x24)[0] = __builtin_bswap32(((r() % 2048) << 13) | (r() % 2048)),
      reinterpret_cast<u32 *>(g_guest + texture + 0x30)[0] = __builtin_bswap32((r() & ~0x600u) | 0x200);
    for (u32 level : {0u, 1u, 2u, 3u, 7u, 12u, 31u, 32u, u32(r())}) {
      const LevelSize whole = LevelLayout(texture, level);
      u32 width, height;
      LevelWidthHeight(texture, ResourceType(texture), level, width, height);
      ++calls;
      if (width != whole.width || height != whole.height)
        std::printf("level %u: %u x %u, not %u x %u\\n", level, width, height, whole.width, whole.height), ++bad;
    }
  }
  std::printf("surface_desc_test: %llu descriptions, %d wrong\\n", (unsigned long long)calls, bad);
  return bad != 0;
}
'''
with tempfile.TemporaryDirectory() as folder:
    file, binary = os.path.join(folder, 't.cpp'), os.path.join(folder, 't.exe')
    open(file, 'w').write(program)
    subprocess.run(['clang++', '-std=c++20', '-O1', '-fno-strict-aliasing', file, '-o', binary], check=True)
    sys.exit(subprocess.run([binary]).returncode)
