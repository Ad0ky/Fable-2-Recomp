#!/usr/bin/env python3
"""fable2-nx (2026-12-30, the sync to the base's 76053388): tools/batch9/y.py's i1790r finds the jump back of a loop whose stores
idea 1790 moved behind it also when idea 1760 (after 1790 in batch9/order.txt) has put what it takes out of the loop between the
jump and those stores, with an empty statement (or other straight code: none of it a label, a jump or a block, none that
touches the slot). In Fable 2's f_sub_82A89DA0 it raised "no jump back in front of the store" and
codegen_batch9 took i1790r back for the whole tree (and with it i5485, which needs i1790r's REX_STACK_WORD_R). A word of the
moved vector read inside the loop is still made a word of the register; a label, a jump or a read of the slot in front of the
stores stops it as before.

    python tools/tests/batch9_1790r_behind_1760_test.py
"""
import glob
import importlib.util
import os
import re
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
Y = os.path.join(ROOT, 'tools', 'batch9', 'y.py')

PCH = '''#pragma once
#define REX_STACK_VEC_EA(r, d, old) ((u32)((r) + (d)))
'''

FN = '''REX_FUNC void f_sub_82000000(PPCContext& __restrict ctx, uint8_t* base) {
\tPPCRegister l_r1, l_r9, r11, l_r6;
\tPPCVRegister l_v2;
loc_82000010:
\tl_r6.u64 = REX_STACK_WORD(l_v2, 1, REX_LOAD_D_U32(l_r1.u32, -316));
\tl_r9.s64 = l_r9.s64 + -1;
\tcr0.compare<int32_t>(l_r9.s32, 0, xer);
\tif (!cr0.eq) goto loc_82000010;
@BETWEEN@
\tif (s.Note((u32)(l_r1.u32) + (-320), 16)) simde_mm_store_si128((simde__m128i*)REX_STACK_VEC(REX_R1Z(l_r1), -320, (u32)(l_r1.u32) + (-320)), REX_BSWAP128_BY(rex_scr200_320, rex_swt));  // batch 10, idea 1790
\treturn;
}
'''


def run(between):
    d = tempfile.mkdtemp()
    os.makedirs(os.path.join(d, 'app', 'generated', 'hot'))
    hot = os.path.join(d, 'app', 'generated', 'hot', 'n_82000000.h')
    open(hot, 'w', newline='').write(FN.replace('@BETWEEN@\n', between + '\n' if between else ''))
    open(os.path.join(d, 'app', 'generated', 'renut_pch.h'), 'w', newline='').write(PCH)
    spec = importlib.util.spec_from_file_location('batch9_y_test', Y)
    m = importlib.util.module_from_spec(spec)
    files = lambda root: sorted(glob.glob(os.path.join(root, 'app', 'generated', 'hot', '*.h')))
    m.HOT, m.EVERY, m.IDEAS, m.IMAGE_PATH = files, files, {}, None
    spec.loader.exec_module(m)
    m.HOT = files
    try:
        m.IDEAS['i1790r_words_of_a_moved_vector_from_its_register'](d)
    except RuntimeError as e:
        return None, str(e)
    return open(hot).read(), open(os.path.join(d, 'app', 'generated', 'renut_pch.h')).read()


def main():
    bad = 0
    tail = '\tl_r6.s64 = int64_t(r11.u64 - uint64_t(int64_t(128))) + 48;  // (idea 1760: out of the loop)\n\t;'
    for name, between, ok in (('right behind the jump back', '', True), ('behind idea 1760\'s lines', tail, True),
                              ('behind another straight line', '\tl_r6.s64 = l_r6.s64 + 1;\n\t;', True),
                              ('behind a line that reads the slot', '\tl_r6.u64 = REX_LOAD_D_U32(l_r1.u32, -316);', False),
                              ('behind a jump forward', '\tif (cr0.lt) goto loc_82000099;\n\tl_r6.s64 = l_r6.s64 + 1;', False),
                              ('behind a label', 'loc_82000040:\n\tl_r6.s64 = l_r6.s64 + 1;', False)):
        code, pch = run(between)
        if code is None:
            print('%-40s %s' % (name, 'stopped' if not ok else 'WRONG: ' + pch))
            bad += ok
            continue
        got = 'REX_STACK_WORD_R(l_v2, 1, ' in code and '#define REX_STACK_WORD_R(v, n, old)' in pch
        print('%-40s %s' % (name, 'ok' if got and ok else 'WRONG'))
        bad += not (got and ok)
    print('batch9_1790r_behind_1760_test:', 'ok' if not bad else '%d WRONG' % bad)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
