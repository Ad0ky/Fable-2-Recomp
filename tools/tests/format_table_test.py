# Port 2443 (d3d/format_table.h; d3d_native_state.cpp CheckedFormatTable, hooks/resource.cpp): D3D's table of texture formats.
#   python tools/tests/format_table_test.py
# The bits a texel against render/texture_layout.cpp's table; what the check takes for the table and what not (a table with one wrong
# entry, code, text, zeros); no other reader of the game's table in the sources; planted mistakes.
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = os.path.join(ROOT, 'app/src/renut_engine/gpu')
CLANG = os.environ.get('CLANGXX', 'clang++')


def read(path):
    return open(os.path.join(GPU, path), encoding='utf-8').read().replace('\r\n', '\n')


LAYOUT = re.search(r'kBitsPerPixel\[64\] = \{(.*?)\};', read('render/texture_layout.cpp'), re.S).group(1)
MAIN = r'''
#include <cstdio>
#include <cstring>
#include <random>
#include "format_table.h"
using namespace renut::gpu::d3d;
static uint8_t g_memory[128];
static const void *g_answer = nullptr;
static int g_asked = 0;
namespace renut::gpu::d3d {
const void *CheckedFormatTable(uint32_t) { ++g_asked; return g_answer; }
}
static int bad = 0;
static void Check(bool ok, const char *what) { if (!ok && bad++ < 6) std::printf("  %s\n", what); }
int main() {
  static const int layout[64] = {LAYOUT};
  uint16_t good[64];
  for (uint32_t i = 0; i < 64; ++i) {
    Check((FormatEntry(i) & 0xFF) == layout[i], "bits a texel");
    good[i] = uint16_t(FormatEntry(i) | (i * 7 % 4) << 12);  // (what the libraries keep in the top four bits is not read)
  }
  // The two depth formats, and a colour format's EDRAM number where the formats' names give it.
  Check((FormatEntry(22) & 0xF00) == 0 && (FormatEntry(23) & 0xF00) != 0, "float depth");
  Check(FormatEntry(6) >> 8 == 0 && FormatEntry(62) >> 8 == 1 && FormatEntry(7) >> 8 == 2 && FormatEntry(63) >> 8 == 3 && FormatEntry(13) >> 8 == 4 &&
        FormatEntry(21) >> 8 == 5 && FormatEntry(31) >> 8 == 6 && FormatEntry(32) >> 8 == 7 && FormatEntry(36) >> 8 == 14 && FormatEntry(37) >> 8 == 15 &&
        FormatEntry(25) >> 8 == 0 && FormatEntry(26) >> 8 == 0, "EDRAM format");
  Check(FormatEntry(0x1A200186) == FormatEntry(6), "a whole D3DFORMAT");
  const auto is = [](const uint16_t *t) { return IsFormatTable([&](uint32_t i) { return uint32_t(t[i]); }); };
  Check(is(good), "the table is not taken for one");
  for (uint32_t i = 0; i < 64; ++i) {
    uint16_t t[64];
    std::memcpy(t, good, sizeof(t));
    t[i] ^= 0x10;
    Check(!is(t), "one wrong entry is taken");
  }
  for (const uint32_t depth : {22u, 23u}) {
    uint16_t t[64];
    std::memcpy(t, good, sizeof(t));
    t[depth] ^= 0x100;
    Check(!is(t), "depth formats the wrong way round are taken");
  }
  std::mt19937 rng(5);
  for (int k = 0; k < 100000; ++k) {
    uint16_t t[64];
    for (auto &w : t) w = uint16_t(k ? rng() : 0);
    Check(!is(t), "noise is taken");
  }
  // The table's own words (big endian) while there is one, FormatEntry's otherwise; looked at once an address.
  for (uint32_t i = 0; i < 64; ++i) { g_memory[2 * i] = uint8_t(good[i] >> 8); g_memory[2 * i + 1] = uint8_t(good[i]); }
  for (uint32_t i = 0; i < 200; ++i) Check(FormatEntryAt<1>(i) == FormatEntry(i), "without a table");
  g_answer = g_memory;
  for (uint32_t i = 0; i < 200; ++i) Check(FormatEntryAt<2>(i) == good[i & 0x3F], "the table's words");
  Check(g_asked == 2, "looked at more than once");
  return bad ? 1 : 0;
}
'''.replace('LAYOUT', LAYOUT.replace('//', ' //'))


def run(rule):
    with tempfile.TemporaryDirectory() as tmp:
        open(os.path.join(tmp, 'format_table.h'), 'w', encoding='utf-8').write(rule)
        open(os.path.join(tmp, 'main.cpp'), 'w', encoding='utf-8').write(MAIN)
        exe = os.path.join(tmp, 'a.exe')
        subprocess.run([CLANG, '-std=c++20', '-O1', '-static', '-o', exe, os.path.join(tmp, 'main.cpp')], check=True)
        return subprocess.run([exe], capture_output=True, text=True)


rule = read('d3d/format_table.h')
r = run(rule)
print('the rule:', 'ok' if r.returncode == 0 else 'WRONG\n' + r.stdout)
ok = r.returncode == 0
PLANTED = [
    ('an entry of the bits', '32, 8,  32, 4,', '32, 8,  32, 8,'),
    ('16_16 with a number of its own', 'case 13: return 4;', 'case 25: return 4;'),
    ('float depth is not said', 'case 23: return 1;', 'case 22: return 1;'),
    ('the bits are not looked at', '!= kFormatBits[i])', '> 128)'),
    ('the depth formats are not looked at', 'return (uint32_t(word(22)) >> 8 & 0xF) == 0 && ', 'return '),
    ('the words of the wrong byte order', 'uint32_t(word[0]) << 8 | word[1]', 'uint32_t(word[1]) << 8 | word[0]'),
    ('a whole D3DFORMAT runs past the table', 'table + (format & 0x3F) * 2', 'table + (format & 0x7F) * 2'),
]
for what, old, new in PLANTED:
    assert rule.count(old) == 1, what
    found = run(rule.replace(old, new)).returncode != 0
    print('  planted (%s): %s' % (what, 'found' if found else 'NOT FOUND'))
    ok &= found

# Every reader goes through the check.
for path in ('d3d/hooks/resource.cpp', 'd3d/d3d_native_state.cpp'):
    text = re.sub(r'//[^\n]*', '', read(path))
    uses = [m for m in re.findall(r'[^\n]*\bkFormatTable\b[^\n]*', text) if 'constexpr u32 kFormatTable' not in m]
    if not uses or any('FormatEntryAt<kFormatTable>' not in u for u in uses):
        print('  %s reads the game\'s table past the check' % path)
        ok = False
print('ALL OK' if ok else 'FAILED')
sys.exit(0 if ok else 1)
