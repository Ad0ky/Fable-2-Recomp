"""pgr4-nx, host slice 5, 2026-12-30 (renut_quick_setters_more, A/B 4901): GatherBools and PlainSetShaderConstantsB of d3d_native_setters.h
(taken out of the header, compiled as they stand) against D3DDevice_Set{Vertex,Pixel}ShaderConstantB one boolean at a time, as the XDK's own
loop has it: every byte of the device after the call, a mark for the line when a word changed and none when nothing did, and which calls are
left to the general way.

    python tools/tests/quick_bools_test.py
"""
import os, re, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
source = open(os.path.join(here, '../../app/src/renut_engine/gpu/d3d/d3d_native_setters.h'), encoding='utf-8').read()
parts = []
for head in (r'^\[\[gnu::always_inline\]\] inline u32 GatherBools\(', r'^template <u32 First>\n\[\[gnu::always_inline\]\] inline bool PlainSetShaderConstantsB\('):
    found = re.search(head + r'.*?^\}', source, re.M | re.S)
    if not found:
        sys.exit('not in d3d_native_setters.h any more: ' + head)
    parts.append(found[0])
program = '''#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
using u8 = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;
template <class T> T LoadRaw(const u8 *at) { T raw; std::memcpy(&raw, at, sizeof(raw)); return raw; }
constexpr u64 TouchBit(u32 offset) { return u64(1) << (((offset >> 6) - 18) & 63); }
u64 g_marks;
u8 g_guest[0x4000];
constexpr u32 kDevice = 0x100, kData = 0x3000;
struct PlainDevice {
  template <class T> const T *Guest(u32 va) const { return reinterpret_cast<const T *>(g_guest + va); }
  u32 &Raw(u32 offset) const { return *reinterpret_cast<u32 *>(g_guest + kDevice + offset); }
  u32 W(u32 offset) const { return __builtin_bswap32(Raw(offset)); }
  void Mark(u64 chunks) const { g_marks |= chunks; }
};
''' + '\n'.join(parts) + '''
template <u32 First>
int Try(std::mt19937 &r, u32 start, u32 count) {
  static u8 before[sizeof(g_guest)], want[sizeof(g_guest)];
  for (u32 k = 0; k < count; ++k) {  // BOOLs: 0 and 1, now and then any word
    const u32 v = __builtin_bswap32(r() % 8 ? r() % 2 : u32(r()));
    std::memcpy(g_guest + kData + 4 * k, &v, 4);
  }
  std::memcpy(before, g_guest, sizeof(before));
  for (u32 k = 0; k < count; ++k) {
    u32 &word = *reinterpret_cast<u32 *>(g_guest + kDevice + First + ((start + k) >> 5) * 4);
    const u32 bit = 1u << ((start + k) & 31);
    word = __builtin_bswap32((__builtin_bswap32(word) & ~bit) | (g_guest[kData + 4 * k + 3] & 1 ? bit : 0));
  }
  std::memcpy(want, g_guest, sizeof(want));
  std::memcpy(g_guest, before, sizeof(before));
  g_marks = 0;
  const bool done = PlainSetShaderConstantsB<First>(PlainDevice{}, start, kData, count);
  const bool usual = count && start < 128 && (start & 31) + count <= 32;
  const bool changed = std::memcmp(before, want, sizeof(want)) != 0;
  if (done != usual || std::memcmp(g_guest, usual ? want : before, sizeof(want)) || g_marks != (usual && changed ? TouchBit(First) : 0)) {
    std::printf("start %u, count %u: wrong\\n", start, count);
    return 1;
  }
  return 0;
}
int main() {
  std::mt19937 r(3);
  for (u8 &b : g_guest)
    b = u8(r());
  int bad = PlainSetShaderConstantsB<0x2780>(PlainDevice{}, 0, 0, 16);  // no data: the general way's
  u32 calls = 0;
  for (u32 round = 0; round < 40 && bad < 10; ++round)
    for (u32 start = 0; start < 130; ++start)
      for (u32 count = 0; count <= 33; ++count, calls += 2)
        bad += Try<0x2780>(r, start, count) + Try<0x2790>(r, start, count);
  std::printf("quick_bools_test: %u calls, %d wrong\\n", calls, bad);
  return bad != 0;
}
'''
with tempfile.TemporaryDirectory() as folder:
    file, binary = os.path.join(folder, 't.cpp'), os.path.join(folder, 't.exe')
    open(file, 'w').write(program)
    subprocess.run(['clang++', '-std=c++20', '-O2', '-fno-strict-aliasing', file, '-o', binary], check=True)
    sys.exit(subprocess.run([binary]).returncode)
