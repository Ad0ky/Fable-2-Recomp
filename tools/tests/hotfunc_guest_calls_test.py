#!/usr/bin/env python3
"""fable2-nx (2026-12-30, the sync to 76053388): the hand-written hot functions (app/src/fable2/hotfunc) call the game's code with the
PPCContext in x27 (game-code idea 267, rex/ppc/fixed_ctx.h). They are host code, so a game function declared extern "C" there is called
with whatever the compiler keeps in x27: the sync's first console run stopped at its first guest thread that way, and the PC, which has no
such register, showed nothing. Each file: no extern "C" declaration of a (PPCContext&, uint8_t*) function, hotfunc/guest_calls.h behind
renut_pch.h (its REX_CALL_INDIRECT_FUNC), and no call through a pointer but by rex::ppc::CallGuest. The linked program: fixed_ctx_check.py.

    python tools/tests/hotfunc_guest_calls_test.py
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FOLDER = os.path.join(ROOT, 'app', 'src', 'fable2', 'hotfunc')
DECLARED = re.compile(r'extern\s+"C"\s+void\s+(\w+)\s*\(\s*PPCContext\s*&[^)]*\)\s*;')
POINTER = re.compile(r'\b\w+(?:\.|->)\w+\s*\(\s*ctx\s*,\s*base\s*\)')


def faults(text):
    code = re.sub(r'//[^\n]*', '', text)
    out = ['%s declared extern "C" (REX_EXTERN)' % n for n in DECLARED.findall(code)]
    pch, own = code.find('#include "renut_pch.h"'), code.find('guest_calls.h"')
    if re.search(r'\bREX_(?:EXTERN|CALL_INDIRECT_FUNC)\(', code) and not 0 <= pch < own:
        out.append('no guest_calls.h behind renut_pch.h')
    return out + ['a plain call through a pointer: ' + c for c in POINTER.findall(code)]


def main():
    bad, files = 0, sorted(glob.glob(os.path.join(FOLDER, '**', '*.cpp'), recursive=True))
    for p in files:
        for f in faults(open(p, encoding='utf-8').read()):
            print('%s: %s' % (os.path.relpath(p, ROOT), f))
            bad += 1
    head = open(os.path.join(FOLDER, 'guest_calls.h'), encoding='utf-8').read()
    if not re.search(r'#undef REX_CALL_INDIRECT_FUNC\n#define REX_CALL_INDIRECT_FUNC\(x\).*rex::ppc::CallGuest\(', head, re.S):
        print('guest_calls.h: REX_CALL_INDIRECT_FUNC does not go through CallGuest')
        bad += 1
    # the check itself
    for broken in ('#include "renut_pch.h"\n#include "../guest_calls.h"\nextern "C" void sub_82000000(PPCContext& ctx, uint8_t* base);\n',
                   '#include "renut_pch.h"\nREX_EXTERN(sub_82000000);\n', '#include "renut_pch.h"\nz.reset(ctx, base);\n'):
        if len(faults(broken)) != 1:
            print('a broken file is not noticed:', broken.split('\n')[-2])
            bad += 1
    print('hotfunc_guest_calls_test: %s (%d files)' % ('%d WRONG' % bad if bad else 'ok', len(files)))
    return 1 if bad or len(files) < 20 else 0


if __name__ == '__main__':
    sys.exit(main())
