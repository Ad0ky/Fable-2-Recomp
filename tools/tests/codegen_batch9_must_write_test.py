#!/usr/bin/env python3
"""Port 2118: batch 9's "what a copy's function writes on every way through" (tools/batch9/w.py must_write) where a member stands there in two versions of one name (batch 10's
idea 1832): what both write, and it ends. Until 29 December 2026 it went from one version's answer to the other's for ever; Katamari's finished tree has such members, and
tools/copy_writeback_check.py asks this of a tree where it names a copy.

    python tools/tests/codegen_batch9_must_write_test.py
"""
import importlib.util, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__)); TOOLS = os.path.join(HERE, '..', 'batch9')
HEAD = 'template <class S>\n[[gnu::always_inline]] static inline void f_sub_%s(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s, PPCRegister& l_r3%s) {\n%s}\n'
CALL = '\tf_sub_82000100(ctx, base, s, l_r3);\n'


def answers():
    sys.path.insert(0, TOOLS); sp = importlib.util.spec_from_file_location('w9', os.path.join(TOOLS, 'w.py')); w = importlib.util.module_from_spec(sp); sp.loader.exec_module(w)
    names = lambda v: {x for x in ('r3', 'r4', 'r5', 'r6') if v & w._RB[x]}
    get = lambda t, sure=0: {k: names(v) for k, v in w.must_write(w.functions(t), lambda c, k: sure).items()}
    one = '\tctx.r3 = l_r3;\n\tctx.r4 = l_r3;\n'; two = '\tctx.r3 = l_r3;\n\tctx.r5 = l_r3;\n\tctx.r6 = l_r3;\n\tl_r3.s64 = 1;\n'
    root = HEAD % ('82000000', '', CALL + '\tctx.r6 = l_r3;\n')
    assert get(root + HEAD % ('82000100', '', one)) == {'sub_82000000': {'r3', 'r4', 'r6'}, 'sub_82000100': {'r3', 'r4'}}
    both = {'sub_82000000': {'r3', 'r6'}, 'sub_82000100': {'r3'}}
    assert get(root + HEAD % ('82000100', '', one) + HEAD % ('82000100', ', RexKeep<11>& rex_o', two)) == both
    assert get(root + HEAD % ('82000100', '', two) + HEAD % ('82000100', ', RexKept<11> rex_i', one)) == both
    fork = '\tif (cr6.eq) goto loc_82000108;\n\tctx.r4 = l_r3;\nloc_82000108:\n\tctx.r5 = l_r3;\n'
    assert get(HEAD % ('82000000', '', fork)) == {'sub_82000000': {'r5'}}
    print('codegen_batch9_must_write_test: ok')


if __name__ == '__main__':
    if len(sys.argv) > 1: answers(); sys.exit(0)
    try: r = subprocess.run([sys.executable, __file__, 'answers'], timeout=30)
    except subprocess.TimeoutExpired: print('codegen_batch9_must_write_test: FAIL: it does not end'); sys.exit(1)
    sys.exit(r.returncode)
