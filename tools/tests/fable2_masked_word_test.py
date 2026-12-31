#!/usr/bin/env python3
"""fable2-nx (2026-12-31): a packed normal of an exported stream converted on the GPU (fable2_export_convert_masked) is the word that
MaskWords (vertex_format.cpp) makes on the CPU: fable2_masked_word.h's bits read back by stream_convert_cs.hlsl's own expression, over
every top-bit pattern PackedFormat makes, all four endian modes and random words. And what Encode refuses goes the old way."""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu')


def read(*p):
    return open(os.path.join(GPU, *p), encoding='utf-8').read().replace('\r\n', '\n')


CODE = r'''
#include "fable2_masked_word.h"
#include <cstdio>
#include <random>
using uint = unsigned;
SWAP
static uint word_;
static uint LoadSource(uint) { return word_; }
int main() {
  std::mt19937 r(7);
  long n = 0, wrong = 0;
  for (uint top : {0u, 1u << 30, 3u << 30})
    for (uint endian = 0; endian < 4; ++endian)
      for (int i = 0; i < 20000; ++i) {
        word_ = r();
        const uint src = 0;
        uint bits = 0;
        if (!fable2::masked_word::Encode(0x3FFFFFFFu, top, 4, true, bits)) { ++wrong; continue; }
        const uint layout = (r() & 0xFFFF) | endian << 16 | 1u << 19 | bits;
        const uint want = (SwapWord(word_, endian) & 0x3FFFFFFFu) | top;
        ++n;
        wrong += (EXPR) != want || ((layout >> 18) & 1) || ((layout >> 19) & 7) != 1;
      }
  uint bits = 0;
  wrong += fable2::masked_word::Encode(0x3FFFFFFFu, 0, 4, false, bits) + fable2::masked_word::Encode(0xFFFFFFu, 0, 4, true, bits) +
           fable2::masked_word::Encode(0x3FFFFFFFu, 5, 4, true, bits) + fable2::masked_word::Encode(0x3FFFFFFFu, 0, 8, true, bits);
  std::printf("%ld words, %ld wrong\n", n, wrong);
  return wrong != 0;
}
'''


def main():
    shader = read('shaders', 'host', 'stream_convert_cs.hlsl')
    draw, fmt = read('render', 'draw.cpp'), read('render', 'vertex_format.cpp')
    swap = re.search(r'uint SwapWord\(uint value, uint endian\)\n\{.*?\n\}', shader, re.S).group(0)
    expr = re.search(r'if \(\(layout >> 22\) & 1\).*?Store\(dst, (.*?)\);\n', shader, re.S).group(1)
    bad = []
    if fmt.count('host.word_and = ') != 1 or 'host.word_and = 0x3FFFFFFFu;' not in fmt or \
            'host.word_or = type.swizzle[3] == 4 ? 0u : type.is_signed || type.is_integer ? 1u << 30 : 3u << 30;' not in fmt:
        bad.append('PackedFormat makes other masks now')
    if draw.count('fable2::masked_word::Encode(') != 1 or '<< 19 | masked;' not in draw:
        bad.append('FindExportedStream does not hand the bits on')
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++')
    if not cxx:
        print('SKIP: no host C++ compiler')
        return 0
    with tempfile.TemporaryDirectory() as d:
        src, exe = os.path.join(d, 't.cpp'), os.path.join(d, 't.exe')
        with open(src, 'w', encoding='utf-8') as f:
            f.write(CODE.replace('SWAP', swap).replace('EXPR', expr))
        subprocess.run([cxx, '-std=c++20', '-O1', '-I' + os.path.join(GPU, 'render'), src, '-o', exe], check=True)
        out = subprocess.run([exe], capture_output=True, text=True)
        print(out.stdout.strip())
        if out.returncode:
            bad.append("the shader does not make the CPU's word")
    print('\n'.join(bad) + '\nfable2_masked_word_test: FAILED' if bad else 'fable2_masked_word_test: ok')
    return 1 if bad else 0


sys.exit(main())
