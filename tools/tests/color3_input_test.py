#!/usr/bin/env python3
"""Port 2334 (di-nx, ramonDias07): shader_common.h's RENUT_VERTEX_INPUT_COLOR3 row. Off (the default): the table as it was. On: COLOR3 at
location 29, no location twice, none past 31, the other rows as they were. On with a set that takes 29: it must not compile.
Run: python tools/tests/color3_input_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
cxx = next((c for c in ('C:/devkitPro/msys2/clang64/bin/clang++.exe', shutil.which('clang++'), shutil.which('g++')) if c and os.path.isfile(c)), None)
if not cxx:
    print('color3_input_test: no C++ compiler: not run')
    sys.exit(0)
SOURCE = r'''
#define SHADER_COMMON_SPEC_CONSTANTS_ONLY
#include "shader_common.h"
#define ROW(u, i, l) RENUTROW u i l;
RENUT_VERTEX_INPUT_LOCATIONS(ROW)
'''
fails = []
env = dict(os.environ, PATH=os.path.dirname(cxx) + os.pathsep + os.environ['PATH'])
with tempfile.TemporaryDirectory() as d:
    open(d + '/t.cpp', 'w').write(SOURCE)

    def rows(*defines):
        run = subprocess.run([cxx, '-std=c++20', '-E', '-P', '-I', ROOT + '/app/thirdparty/reblue-XenosRecomp/XenosRecomp', *('-D' + x for x in defines),
                              d + '/t.cpp'], capture_output=True, text=True, env=env)
        found = [x.strip().split() for x in run.stdout.replace('\n', ' ').split(';')]
        return None if run.returncode else [(x[-3], int(x[-2]), int(x[-1])) for x in found if len(x) >= 4 and x[-4] == 'RENUTROW']

    plain, on = rows(), rows('RENUT_VERTEX_INPUT_COLOR3=1')
    if not plain or not on or len(plain) != 29:
        fails.append(f'the table: {plain}, {on}')
    else:
        if on != plain + [('Color', 3, 29)]:
            fails.append(f'on: {on}')
        if ('Color', 3) in [r[:2] for r in plain] or rows('RENUT_VERTEX_INPUT_COLOR3=0') != plain:
            fails.append('off: the table as it was')
        if len({r[2] for r in on}) != len(on) or max(r[2] for r in on) > 31:
            fails.append('a location twice, or past 31')
    for other in ('RENUT_VERTEX_INPUTS_MORPH', 'RENUT_VERTEX_INPUTS_POSITION5_7=1', 'RENUT_VERTEX_INPUT_NORMAL2=1', 'RENUT_VERTEX_INPUTS_COLORS=1',
                  'RENUT_VERTEX_INPUT_PSIZE=1', 'RENUT_VERTEX_INPUT_BLENDINDICES1=1'):
        if rows(other) is None:
            fails.append(f'{other} alone does not compile')
        if rows('RENUT_VERTEX_INPUT_COLOR3=1', other) is not None:
            fails.append(f'with {other}: not refused')
for f in fails:
    print('FAILED:', f)
print('color3_input_test:', 'FAILED' if fails else 'ok')
sys.exit(1 if fails else 0)
