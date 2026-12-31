#!/usr/bin/env python3
"""Port 2553 (after itsv1eds's watchdogs-nx, 2026-12-25): a call or a tail call of a function the tree has no body of (an import thunk
that a jump reaches, a function left out of the build) no longer ends tools/leaf_dead_stores.py, dead_ctx_defs.py and reg_liveness.py
with a KeyError: what is live at its return is everything. A made-up tree of three functions through all three tools, and what is
live at the returns of the three is the same with and without the missing one.

    python tools/tests/liveness_missing_body_test.py
"""
import collections
import contextlib
import io
import os
import struct
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))

BASE, CODE = 0x82000000, 0x82F31000
MISSING = 0x82F31F00


def body(addr, lines):
    return 'DEFINE_REX_FUNC(sub_%08X) {\n\tREX_FUNC_PROLOGUE();\n%s}\n' % (addr, ''.join('\t%s\n' % l for l in lines))


def tree(folder, missing):
    """Three functions, one calling the next; with `missing` the last calls, and jumps to, a function without a body."""
    call = ['// bl 0x%08x' % MISSING, '__imp__sub_%08X(ctx, base);' % MISSING] if missing else []
    jump = ['// b 0x%08x' % MISSING, '__imp__sub_%08X(ctx, base);' % MISSING, 'return;'] if missing else ['// blr ', 'return;']
    functions = [
        body(CODE, ['// li r3,1', 'ctx.r3.s64 = 1;', '// bl 0x%08x' % (CODE + 0x100), '__imp__sub_%08X(ctx, base);' % (CODE + 0x100),
                    '// add r3,r3,r4', 'ctx.r3.u64 = ctx.r3.u64 + ctx.r4.u64;', '// li r5,0', 'ctx.r5.s64 = 0;', '// blr ', 'return;']),
        body(CODE + 0x100, ['// li r4,2', 'ctx.r4.s64 = 2;', '// li r5,3', 'ctx.r5.s64 = 3;',
                            '// bl 0x%08x' % (CODE + 0x200), '__imp__sub_%08X(ctx, base);' % (CODE + 0x200), '// blr ', 'return;']),
        body(CODE + 0x200, ['// li r6,4', 'ctx.r6.s64 = 4;'] + call + ['// li r7,5', 'ctx.r7.s64 = 5;'] + jump)]
    os.makedirs(folder)
    write = lambda name, text: open(os.path.join(folder, name), 'w', encoding='utf-8', newline='\n').write(text)
    write('x_recomp.0.cpp', '#include "x_init.h"\n\n' + '\n'.join(functions))
    write('x_pch.h', '#define REX_IMAGE_BASE 0x%Xu\n#define REX_CODE_BASE 0x%Xu\n#define REX_CODE_SIZE 0x1000u\n' % (BASE, CODE))
    write('x_config.h', '')
    write('x_init.h', '#define REX_IMAGE_BASE 0x%Xu\n' % BASE)
    write('x_init.cpp', ''.join('\t{ 0x%08X, sub_%08X },\n' % (CODE + 0x100 * k, CODE + 0x100 * k) for k in range(3)))


def image(path):
    """The least of a PE: a header and one section of zeros in front of the code."""
    img = bytearray(0xF32000)
    struct.pack_into('<I', img, 0x3C, 0x80)
    img[0x80:0x84] = b'PE\0\0'
    struct.pack_into('<HHIIIHH', img, 0x84, 0x1F2, 1, 0, 0, 0, 0xE0, 0)
    struct.pack_into('<I', img, 0x80 + 24 + 16, CODE - BASE)  # the entry point: the first function
    struct.pack_into('<8sIIII', img, 0x80 + 24 + 0xE0, b'.rdata', 0x1000, 0x1000, 0x1000, 0x1000)
    open(path, 'wb').write(img)


def main():
    import dead_ctx_defs as dcd
    import leaf_dead_stores as lds
    import reg_liveness as rl
    # (Not the scans of the port's sources, for addresses and for names: none of these is in them, and they take most of a minute.)
    lds.address_taken = lambda gen, image, starts, bodies: collections.defaultdict(set)
    dcd.hooked_names = lambda names: set()
    failed, live = [], []
    with tempfile.TemporaryDirectory() as d:
        img = os.path.join(d, 'image.bin')
        image(img)
        for missing in (False, True):
            gen = os.path.join(d, 'gen%d' % missing)
            tree(gen, missing)
            assert MISSING not in lds.functions(gen)
            for name, run in (('leaf_dead_stores.py', lds.main), ('reg_liveness.py', rl.main)):
                sys.argv = [name, '--gen', gen, '--image', img, '--check']
                try:
                    with contextlib.redirect_stdout(io.StringIO()):
                        run()
                except KeyError as e:
                    failed.append('%s, %s: KeyError %s' % (name, 'a body missing' if missing else 'all bodies there', e))
            try:
                live.append(dcd.analysis(gen, img)[3])
            except KeyError as e:
                failed.append('dead_ctx_defs.py: KeyError %s' % e)
    if len(live) == 2:
        if live[0] != live[1] or sorted(live[1]) != [CODE, CODE + 0x100, CODE + 0x200]:
            failed.append('live at the returns: %s without, %s with the call' % tuple(live))
        # (the first function reads r4 after its call of the second, which reaches the third's return)
        if not live[1][CODE + 0x100] & lds.R(4) or live[1][CODE + 0x100] & lds.R(5):
            failed.append('live at the second one\'s return: r4 is, r5 is not')
    for f in failed:
        print('FAIL:', f)
    print('liveness_missing_body_test:', 'FAILED' if failed else 'OK')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
