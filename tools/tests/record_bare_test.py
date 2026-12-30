#!/usr/bin/env python3
"""banjo_renut_record_bare (A/B 4113): a recorded op's five bound surfaces are known not to be on the guest's stack by their addresses together.

The program's own NoTargetHeaders (render/surfaces.h) against the plain rule (CaptureStackHeaders: a surface at 0x7xxxxxxx has a header to keep,
in mode 2; every other mode decides for itself): it may say "none" only where the plain rule finds none, in mode 2 alone, for every place and
every first byte. The other way it may be wrong (the set is then made as before), but not for the addresses a game's surfaces have.
And in the source: NewOp makes the set where it does not say "none".

    python tools/tests/record_bare_test.py        (needs a host C++ compiler; skipped without)
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GPU = ROOT + '/app/src/renut_engine/gpu/'

HEAD = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
using u8 = uint8_t; using u32 = uint32_t;
namespace d3d { constexpr u32 kDeviceOffsetRenderTargets = 32, kDeviceOffsetDepthStencil = 48; }
int8_t g_stack_header_mode = 2;
'''
MAIN = r'''
int main() {
  alignas(16) u8 device[96];
  std::mt19937 rng(7);
  long wrong = 0, none = 0, asked = 0;
  const auto look = [&](bool plain_addresses) {
    bool stack = false;
    for (u32 i = 0; i < 5; ++i) stack |= device[32 + 4 * i] >> 4 == 7;  // big-endian: the first byte has the highest bits
    const bool says = NoTargetHeaders(device);
    wrong += says && (stack || g_stack_header_mode != 2);
    wrong += plain_addresses && !stack && g_stack_header_mode == 2 && !says;
    ++(says ? none : asked);
  };
  for (u32 mode : {2, 2, 0, 1, 3}) {
    g_stack_header_mode = int8_t(mode);
    for (u32 at = 0; at < 5; ++at)
      for (u32 first = 0; first < 256; ++first)
        for (u32 others : {0x00u, 0x40u, 0x82u, 0xA0u}) {
          for (u8 &b : device) b = u8(rng() | 0x70);  // (what lies around the five words is not to be read)
          for (u32 i = 0; i < 5; ++i) device[32 + 4 * i] = u8(others);
          look(others != 0);
          device[32 + 4 * at] = u8(first);
          look(false);
        }
    for (u32 n = 0; n < 200000; ++n) {
      for (u8 &b : device) b = u8(rng());
      look(false);
    }
  }
  std::printf("%ld without a header, %ld asked, %ld wrong\n", none, asked, wrong);
  return wrong != 0 || none < 1000;
}
'''


def main():
    text = open(GPU + 'render/surfaces.h', encoding='utf-8').read().replace('\r\n', '\n')
    at = text.index('[[gnu::always_inline]] inline bool NoTargetHeaders(')
    rule = text[at:text.index('\n}\n', at) + 3]
    src = open(GPU + 'guest/command_buffers.cpp', encoding='utf-8').read().replace('\r\n', '\n')
    new_op = src[src.index('\nOp *NewOp('):]
    new_op = new_op[:new_op.index('\n}\n')]
    ok = 'if (!(bare && NoTargetHeaders(bytes) && ' in new_op and new_op.count('CaptureStackHeaders(bytes, headers);') == 1
    print(('ok    ' if ok else 'WRONG ') + 'the set is made wherever the addresses do not say that there is nothing to keep')
    cxx = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++')
    if not cxx:
        print('no host compiler: the rule itself was not run')
        return 0 if ok else 1
    with tempfile.TemporaryDirectory() as d:
        for what, was, now in (
                ('', '', ''),
                ('the depth surface left out', ' | d) & 0x70)', ') & 0x70)'),
                ('half of the targets left out', 'u32(ab >> 32)', 'u32(ab)'),
                ('any mode', ' && g_stack_header_mode == 2', ''),
                ('the last byte of a word asked', '& 0x70) != 0x70', '& 0x70000000) != 0x70000000'),
                ('one bit asked', '& 0x70) != 0x70', '& 0x80) != 0x80')):
            if what and rule.count(was) != 1:
                print('WRONG the text to break is gone: ' + what)
                ok = False
                continue
            open(d + '/t.cpp', 'w').write(HEAD + (rule.replace(was, now) if what else rule) + MAIN)
            r = subprocess.run([cxx, '-std=c++20', '-O1', '-w', d + '/t.cpp', '-o', d + '/t.exe'], capture_output=True, text=True)
            if r.returncode:
                print(r.stderr[:2000])
                return 1
            r = subprocess.run([d + '/t.exe'], capture_output=True, text=True)
            good = (r.returncode != 0) if what else r.returncode == 0
            print(('ok    ' if good else 'WRONG ') + ('planted, found: ' + what if what else r.stdout.strip()))
            ok = ok and good
    print('OK' if ok else 'FAILED')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
