"""Port 2472 (remember-me-nx, 2026-12-30): a slice of a volume resolved as a flat picture is copied from its own first row at every render
scale (RenderScale::Offset; Size is 1 at least and put slice 0 one row down), on both ways of CopyStackedResolve.

    python tools/tests/scaled_offset_test.py
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RENDER = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render')
CLANG = 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
CODE = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include "renut_engine/gpu/render/render_scale.h"
int main() {
  using Scale = SCALE;
  int bad = 0;
  for (uint32_t code = 0; code < Scale::kCount; ++code) {
    Scale s;
    s.code = code;
    if (s.Offset(0) != 0 || s.Size(0) != 1) ++bad;
    for (uint32_t stride : {32u, 64u, 96u, 256u}) {
      for (uint32_t z = 0; z < 32; ++z) {  // (a slice begins where the one before it ends, as the resolve's rectangle put it)
        if (s.Offset(z * stride) != uint32_t(s.Coord(int32_t(z * stride)))) ++bad;
        if (z && s.Offset(z * stride) != s.Size(z * stride)) ++bad;
        if (s.Offset((z + 1) * stride) <= s.Offset(z * stride)) ++bad;
      }
    }
  }
  if (bad) printf("FAIL: %d offsets\\n", bad);
  return bad ? 1 : 0;
}
'''


def main():
    bad = []
    header = open(os.path.join(RENDER, 'render_scale.h'), encoding='utf-8').read()
    space = re.search(r'^namespace ([\w:]+)', header, re.M)
    scale = (space.group(1) + '::' if space else '') + 'RenderScale'
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = os.path.join(tmp, 't.cpp'), os.path.join(tmp, 't.exe')
        open(src, 'w', encoding='utf-8').write(CODE)
        for more in ([], ['-DPLUME_DEKO3D']):
            r = subprocess.run([CLANG, '-std=c++23', '-O1', '-static', '-DSCALE=' + scale, *more, '-I', os.path.join(ROOT, 'app', 'src'), src, '-o', exe],
                               capture_output=True, text=True)
            if r.returncode:
                bad.append('does not compile: ' + r.stderr[:1500])
                continue
            r = subprocess.run([exe], capture_output=True, text=True)
            if r.returncode:
                bad.append(r.stdout.strip() or str(r.returncode))
    text = open(os.path.join(RENDER, 'textures.cpp'), encoding='utf-8').read()
    at = text.index('void CopyStackedResolve(HostTexture &t, HostTexture &source) {')
    body = text[at:text.index('\n}\n', at)]
    rows = re.findall(r'src_y = (.*?);', body)
    if rows != ['source.scale.Offset(src_z * slice_stride)'] * 2:
        bad.append('the first rows of the slices: %s' % rows)
    # nothing else of the renderer takes a Size for a place
    for d, _, fs in os.walk(os.path.dirname(RENDER)):
        for f in fs:
            if f.endswith(('.cpp', '.h', '.inl')):
                for line in open(os.path.join(d, f), encoding='utf-8', errors='replace'):
                    if re.search(r'\.Size\([^()]*(?:stride|slice|offset|\btop\b|\bleft\b)[^()]*\)', line):
                        bad.append('%s: a place as a size: %s' % (f, line.strip()))
    for b in bad:
        print('FAIL:', b)
    print('scaled_offset_test:', 'FAILED' if bad else 'OK')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
