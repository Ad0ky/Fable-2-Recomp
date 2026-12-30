#!/usr/bin/env python3
"""banjo-nx (2026-12-29): app/src/renut_engine/gpu/render/readback_words.h against the forms it replaces, as compiled here and with its NEON
half (SIMDe's arm_neon.h):
 - WriteChangedWords: guest memory gets the words that differ from the seed and no others (what the CPU wrote meanwhile stays), the kept export
   is the GPU's bytes, the count is right, nothing outside is written; all sizes to 300 bytes, blocks all other, all equal, mixed.
 - WriteTexelRow: a level texel by texel as CompleteLevelReadbacksLocked wrote it (tiled and linear, every byte order, red and blue swapped or
   not, any first texel, storage that ends inside), and its count of texels outside.
Exit code 0: all pass."""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
APP = os.path.join(ROOT, 'app', 'src')
SIMDE = os.path.join(ROOT, 'sdk', 'thirdparty', 'simde')

TEST = r'''
#include "renut_engine/gpu/render/readback_words.h"
#include <cstdio>
#include <random>
#include <vector>
using namespace renut::gpu;
static int g_bad = 0;
static void Check(bool ok, const char *what, int round) { if (!ok && g_bad++ < 20) std::printf("FAIL %s, round %d\n", what, round); }
// texture_layout.cpp's TiledOffset2D, as it stands
static uint32_t Tiled(uint32_t x, uint32_t y, uint32_t pitch, uint32_t log2) {
  const uint32_t tiles_per_row = ((pitch + 31u) & ~31u) >> 5, shift = log2 + 6;
  const uint32_t tile = (((x >> 5) + (y >> 5) * tiles_per_row) << shift) & 0x1FFFFFFFu;
  const uint32_t micro = (((x & 7) + ((y << 2) & 0x18)) << shift) >> 6;
  const uint32_t a = 2 * (tile + (micro & ~0xFu)) + (micro & 0xF) + (((y >> 3) & 1) << shift) + ((y & 1) << 4);
  const uint32_t b = ((2 * ((x >> 3) + ((y >> 2) & 2))) & 6) + ((y >> 4) & 1);
  return ((b & 1) << 11) + (((a >> 6) & 7) << 8) + ((b & ~1u) << 5) + ((a & ~0x1FFu) << 3) + (a & 0x3F);
}
int main() {
  std::mt19937 r(7);
  for (int round = 0; round < 60000; ++round) {
    const uint32_t size = round < 1200 ? round / 4 : r() % 700, pad = r() % 4 * 4;
    std::vector<uint8_t> gpu(size + 16), was(size + 16), guest(size + pad + 16), held(size + 16, 0xEE);
    for (auto &b : gpu) b = uint8_t(r());
    const uint32_t how = r() % 4;  // all other / all equal / a word in eight equal / blocks of either
    was = gpu;
    for (uint32_t at = 0; at < size; at += 4)
      if (how == 0 || (how == 2 && r() % 8) || (how == 3 && (at / 64 & 1))) was[at + r() % std::min(4u, size - at)] ^= 0x40;
    for (auto &b : guest) b = uint8_t(r());
    std::vector<uint8_t> want(guest), was_before(was);
    uint32_t written = 0;
    for (uint32_t at = 0; at < size; at += 4) {
      const uint32_t n = std::min(4u, size - at);
      if (std::memcmp(&gpu[at], &was[at], n)) { std::memcpy(&want[pad + at], &gpu[at], n); written += n; }
    }
    const bool keep = round & 1;
    const uint32_t got = keep ? WriteChangedWords<true>(guest.data() + pad, gpu.data(), was.data(), held.data(), size)
                              : WriteChangedWords<false>(guest.data() + pad, gpu.data(), was.data(), nullptr, size);
    Check(guest == want, "guest memory", round);
    Check(got == written, "the bytes written", round);
    Check(was == was_before, "the seed is not touched", round);
    Check(!keep || (!std::memcmp(held.data(), gpu.data(), size) && held[size] == 0xEE), "the kept export", round);
  }
  for (int round = 0; round < 6000; ++round) {
    const uint32_t pitch = 32 * (1 + r() % 5), w = 1 + r() % 100, h = 1 + r() % 50, x = r() % 3 ? 0 : r() % 20, y = r() % 3 ? 0 : r() % 20;
    const bool tiled = r() % 4, swap = r() & 1;
    const uint32_t endian = r() % 4, side = 128;
    const uint64_t whole = uint64_t(pitch) * ((h + y + 31) & ~31u) * 4, bytes = r() % 4 ? whole : whole / 2 + r() % 64;
    std::vector<uint8_t> src(side * h * 4), guest(size_t(whole) * 4 + 4096, 0x5A), want(guest);
    for (auto &b : src) b = uint8_t(r());
    uint32_t outside_want = 0, outside = 0;
    for (uint32_t ty = 0; ty < h; ++ty) {
      for (uint32_t tx = 0; tx < w; ++tx) {
        uint8_t c[4];
        std::memcpy(c, &src[(ty * side + tx) * 4], 4);
        if (swap) std::swap(c[0], c[2]);
        uint32_t v = uint32_t(c[0]) | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16 | uint32_t(c[3]) << 24;
        switch (endian) {
        case 1: v = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu); break;
        case 2: v = __builtin_bswap32(v); break;
        case 3: v = (v << 16) | (v >> 16); break;
        default: break;
        }
        const uint64_t at = tiled ? Tiled(x + tx, y + ty, pitch, 2) : (uint64_t(y + ty) * pitch + x + tx) * 4u;
        if (at + 4 > bytes) { ++outside_want; continue; }
        std::memcpy(&want[at], &v, 4);
      }
    }
    const TexelBytes order(swap, endian);
    for (uint32_t ty = 0; ty < h; ++ty)
      outside += WriteTexelRow(guest.data(), bytes, tiled, pitch, x, y + ty, &src[ty * side * 4], w, order);
    Check(guest == want, "a level's texels", round);
    Check(outside == outside_want, "texels outside", round);
  }
  std::printf("%s: 60000 windows, 6000 levels\n", g_bad ? "FAIL" : "ok");
  return g_bad != 0;
}
'''


def main():
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or \
        next((p for p in (r'C:\devkitPro\msys2\clang64\bin\clang++.exe',) if os.path.exists(p)), None)
    if not cxx:
        print('SKIP: no host C++ compiler')
        return 0
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        neon = os.path.join(d, 'neon', 'renut_engine', 'gpu', 'render')
        os.makedirs(neon)
        text = open(os.path.join(APP, 'renut_engine', 'gpu', 'render', 'readback_words.h'), encoding='utf-8').read()
        open(os.path.join(neon, 'readback_words.h'), 'w', encoding='utf-8').write(text.replace('#if defined(__aarch64__)', '#if 1'))
        open(os.path.join(d, 'neon', 'arm_neon.h'), 'w').write('#define SIMDE_ENABLE_NATIVE_ALIASES\n#include <simde/arm/neon.h>\n')
        src = os.path.join(d, 't.cpp')
        open(src, 'w', encoding='utf-8').write(TEST)
        for name, first in (('plain', []), ('NEON', ['-I', os.path.join(d, 'neon')])):
            exe = os.path.join(d, name + '.exe')
            subprocess.run([cxx, '-std=c++20', '-O1', '-static', '-w', *first, '-I', APP, '-I', SIMDE, src, '-o', exe], check=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            print(name + ':', r.stdout.strip())
            bad |= r.returncode
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
