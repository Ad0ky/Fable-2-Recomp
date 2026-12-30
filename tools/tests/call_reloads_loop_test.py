#!/usr/bin/env python3
"""Port 2101 (found by the Sonic Unleashed session, 2026-12-29): tools/call_reloads.py sees that a loop writes a register back.
tools/loop_locals.py runs in front of it and ends a call-free loop with `REX_LOOP_OUT(ll_r4, ctx.r4);`. That line was no assignment for the tool: a function that moves its r4 on in a loop and then stores
through it counted as one that stores at the r4 it was handed, so a caller kept the old value of what the loop had written over.
Made-up functions: the store behind the loop, the argument handed on behind the loop, a record whose base the loop moves; and the same without a loop, which must still be carried over.
  python tools/tests/call_reloads_loop_test.py"""
import os
import re
import subprocess
import sys
import tempfile

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def fn(name, *body):
    return ['DEFINE_REX_FUNC(%s) {' % name, '\tREX_FUNC_PROLOGUE();'] + [l if l.endswith(':') else '\t' + l for l in body] + ['}', '']


LOOP = ('REX_LOOP_LOCAL(PPCRegister, ll_r4, ctx.r4);', 'REX_LOOP_IN(ll_r4, ctx.r4);', 'loc_8FF10010:', 'll_r4.s64 = ll_r4.s64 + 4;', 'if (!ctx.cr0.eq) goto loc_8FF10010;', 'REX_LOOP_OUT(ll_r4, ctx.r4);')
LOAD = 'r%d.u64 = REX_LOAD_D_U32(r31.u32, %d);'
CALL = ('r31.u64 = ctx.r3.u64;', LOAD % (11, 16), 'ctx.r4.u64 = r31.u64;')
TREE = (fn('sub_8FF10000', *LOOP, 'REX_STORE_D_U32(ctx.r4.u32, 0, ctx.r5.u32);')
        + fn('sub_8FF20000', 'REX_STORE_D_U32(ctx.r4.u32, 0, ctx.r5.u32);')
        + fn('sub_8FF30000', *LOOP, 'sub_8FF20000(ctx, base);', 'return;')
        + fn('sub_8FF40000', *CALL, 'sub_8FF10000(ctx, base);', LOAD % (10, 16))   # the loop may have moved r4 to r31 + 16
        + fn('sub_8FF50000', *CALL, 'sub_8FF20000(ctx, base);', LOAD % (10, 16))   # stores at r31 + 0: the load may go
        + fn('sub_8FF60000', *CALL, 'sub_8FF30000(ctx, base);', LOAD % (10, 16)))  # the loop, then handed on


def main():
    with tempfile.TemporaryDirectory() as d:
        with open(os.path.join(d, 'x_recomp.0.cpp'), 'w', newline='\n') as f:
            f.write('\n'.join(TREE))
        with open(os.path.join(d, 'x_pch.h'), 'w', newline='\n') as f:
            f.write('#pragma once\n')
        r = subprocess.run([sys.executable, os.environ.get('CALL_RELOADS') or os.path.join(TOOLS, 'call_reloads.py'), '--gen', d], capture_output=True, text=True)
        text = open(os.path.join(d, 'x_recomp.0.cpp')).read()
    got = {m.group(1): 'REX_CALL_FWD_U32' in m.group(2) for m in re.finditer(r'DEFINE_REX_FUNC\((\w+)\) \{(.*?)\n\}', text, re.S)}
    bad = r.returncode != 0
    for name, want, what in (('sub_8FF40000', False, 'the callee stores through an r4 that its loop moved: the load stays'), ('sub_8FF50000', True, 'a store beside the word: the load goes'),
                             ('sub_8FF60000', False, 'the moved r4 handed on to the function that stores: the load stays')):
        ok = got.get(name) is want
        bad |= not ok
        print('%-80s %s' % (what, 'ok' if ok else 'WRONG'))
    print('call_reloads_loop_test: ' + ('all ok' if not bad else 'FAILED ' + r.stderr[-300:]))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
