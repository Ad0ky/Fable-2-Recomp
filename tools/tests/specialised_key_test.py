#!/usr/bin/env python3
"""Port 2324: a pipeline's key and its generic form (render/pipeline.cpp). The generic pipeline a draw takes while its own is built has some
fields of the key at 0; Specialised() must say so of a key with any bit of those fields set, else that draw waits for a compile on the render
thread. The real Specialised() and the real lines that clear, on the real PipelineKey, one bit at a time; a loop that ends early (as it did,
at 20 words) must be found.
Run: python tools/tests/specialised_key_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
RENDER = ROOT + '/app/src/renut_engine/gpu/render/'
cxx = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++'), shutil.which('g++')) if c and os.path.isfile(c)), None)
if not cxx:
    print('specialised_key_test: no compiler: not run')
    sys.exit(0)


def take(text, start):
    at = text.index(start)
    depth, i = 0, text.index('{', at)
    while True:
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        i += 1
        if not depth:
            return text[at:i]


source = open(RENDER + 'pipeline.cpp', encoding='utf-8').read()
key = take(open(RENDER + 'pipeline.h', encoding='utf-8').read(), 'struct PipelineKey {') + ';'
specialised = take(source, 'bool Specialised(const PipelineKey &key) {')
at = source.index('PipelineKey generic = key;')
clears = source[at:source.index('plume::RenderPipeline *pipeline = GetPipelineLocked(generic, inputs);', at)]
header = open(RENDER + 'early_z_rule.h', encoding='utf-8').read()
words = {n: re.search(r'\b' + n + r'\s*=\s*([^;,]+)[;,]', header) for n in ('kDepthTestWord', 'kLateDepthTestBit')}
if not all(words.values()):
    print('specialised_key_test: early_z_rule.h has other names now')
    sys.exit(1)

PROGRAM = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <type_traits>
using u32 = uint32_t;
namespace plume { enum class RenderPrimitiveTopology : uint32_t { A }; enum class RenderFormat : uint32_t { UNKNOWN }; }
namespace d3d { constexpr u32 kMaxRenderTargets = 4; }
constexpr u32 kDepthTestWord = %s, kLateDepthTestBit = %s;
static u32 AsuraGenericKeptWord7() { return %s; }
%s
%s
static PipelineKey Generic(const PipelineKey &key) {
%s
  return generic;
}
int main() {
  int missed = 0, cleared = 0;
  const u32 kept = AsuraGenericKeptWord7();
  for (size_t bit = 0; bit < sizeof(PipelineKey) * 8; ++bit) {
    PipelineKey k;
    std::memset(static_cast<void *>(&k), 0, sizeof k);
    reinterpret_cast<unsigned char *>(&k)[bit / 8] = 1u << (bit %% 8);
    const PipelineKey g = Generic(k);
    const bool other = std::memcmp(&g, &k, sizeof k) != 0;
    // (bool_values without its mask is no key a draw makes)
    if (bit / 8 >= offsetof(PipelineKey, bool_values) && bit / 8 < offsetof(PipelineKey, bool_values) + sizeof k.bool_values) continue;
    cleared += other;
    missed += other != Specialised(k);
  }
  std::printf("%%d %%d\n", missed, cleared);
}
'''


def run(function, kept):
    with tempfile.TemporaryDirectory() as d:
        open(d + '/t.cpp', 'w', encoding='utf-8').write(
            '#include <cstddef>\n' + PROGRAM % (words['kDepthTestWord'].group(1), words['kLateDepthTestBit'].group(1), kept, key, function, clears))
        env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
        p = subprocess.run([cxx, '-std=c++20', '-w', '-static', '-o', d + '/t.exe', d + '/t.cpp'], capture_output=True, text=True, env=env)
        if p.returncode:
            print(p.stderr[:3000])
            return (-1, 0)
        return tuple(int(v) for v in subprocess.run([d + '/t.exe'], capture_output=True, text=True, env=env).stdout.split())


fails = []
for kept in ('0u', '0xF0010000u'):
    missed, cleared = run(specialised, kept)
    if missed or cleared < 1000:
        fails.append(f'kept {kept}: {missed} bits of the key differ from its generic form unseen ({cleared} cleared)')
early = specialised.replace('i < std::size(key.sasrt_words)', 'i < 20')
if early == specialised or run(early, '0u')[0] <= 0:
    fails.append('planted: a loop that ends at 20 words was not found')
print('specialised_key_test:', '; '.join(fails) or 'ok')
sys.exit(1 if fails else 0)
