#!/usr/bin/env python3
"""Port 2112 (pgr4-nx): i2302b (tools/batch9/g.py) looks for its loops in the whole file, so no body was in hand when it asked tools/line_reader.py what a line writes: a
LookupError wherever a loop of its shape stood, and the whole rule was taken back with one line in the log. Here: a loop it can take (with the prefetch it counts on) and one
it cannot (without): no error, one place, the other loop as it was; a loop outside of every body is left alone.

    python tools/tests/codegen_batch9_body_in_hand_test.py
"""
import contextlib, io, os, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, '..'), os.path.join(HERE, '..', 'batch9')]
os.environ['RENUT_RESET_GUARD'] = '0'   # (else tools/reset_guard.py's claim comes first)
import g

HEAD = 'static inline void f_sub_%s(PPCContext& ctx, uint8_t* base, HotScope& s, PPCRegister& l_r3) {\n\tuint32_t ea{};\n'
LOOP = '''\t{  // game-code idea 272: the list and its count stay
\tu32 rex_keep_0 = REX_LOAD_D_U32(REX_RQ(r31), 236);
\tu32 rex_keep_1 = REX_LOAD_D_U32(REX_RQ(r31), 240);
loc_%s:
\ts.Hit(4);
\tREX_LOOP_BARRIER_W();
\tr9.u64 = rex_keep_0;
%s\tr8.u64 = REX_LOAD_U32(r9.u32 + r10.u32);
\tif (__builtin_expect((REX_CHANGED_U32(r8.u32 + 8, r7.u32)) != 0, 0)) {
\t\tBANJO_HOT_STORE_U32_C(r8.u32 + 8, r7.u32);
\t\tif (s.Stopped()) return;
\t}
\tr11.s64 = r11.s64 + 1;
\tr10.s64 = r10.s64 + 4;
\tr6.u64 = rex_keep_1;
\tcr6.compare<int32_t>(r11.s32, r6.s32, xer);
\tif (cr6.lt) goto loc_%s;
\t}
'''
PF = '\tREX_PF_ARRAY(r9.u32 + r10.u32, 0x82000100u, 16, 0, 64);\n'


def main():
    text = (HEAD % '82000100' + LOOP % ('82000120', PF, '82000120') + '\treturn;\n}\n' + HEAD % '82000200' + LOOP % ('82000220', '', '82000220') + '\treturn;\n}\n'
            + '#if 0\n' + LOOP % ('82000320', PF, '82000320') + '#endif\n')
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, 'app', 'generated', 'hot')); p = os.path.join(d, 'app', 'generated', 'hot', 'n_82000100.h')
        g.HOT = lambda root: [p]   # (codegen_batch9.py gives a rule its share of the files this way)
        open(p, 'w', encoding='utf-8', newline='').write(text)
        with contextlib.redirect_stdout(io.StringIO()) as out: g.i2302b_silent_loop_eight_turns(d)
        new = open(p, encoding='utf-8', newline='').read()
    assert ': 1 places' in out.getvalue(), out.getvalue()
    a, b = new.split('void f_sub_82000200('); a0, b0 = text.split('void f_sub_82000200(')
    assert 'idea 2302b: eight turns in one' in a and a != a0, 'the loop it can take'
    assert b == b0, 'the loop without a prefetch, and the one outside of a body'
    print('codegen_batch9_body_in_hand_test: ok'); return 0


if __name__ == '__main__': sys.exit(main())
