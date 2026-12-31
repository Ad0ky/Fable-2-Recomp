#!/usr/bin/env python3
"""Port 2436 (F3NX, 2026-12-30): the machine copies' raw vector pairs and forwarded stack words (tools/ssasr_native_gen.py, tools/ssasr_copy_rewrites.py).

Any mention of the register that is no read ends the span, wherever it stands in the line; a copy that holds a pair of an older rule gets
it made again. The keys (RENUT_RAW_ANY_MENTION, RENUT_RAW_REMAKE = 0) give the lists of before: they must show the mistakes.
Run: python tools/tests/raw_any_mention_test.py
"""
import importlib
import os
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, ROOT + '/tools')
failures = 0


def check(ok, what):
    global failures
    if not ok:
        print('FAIL:', what)
        failures += 1


def load(on):
    os.environ['RENUT_RAW_ANY_MENTION'] = os.environ['RENUT_RAW_REMAKE'] = '1' if on else '0'
    for name in ('ssasr_copy_rewrites', 'ssasr_native_gen'):
        sys.modules.pop(name, None)
    return importlib.import_module('ssasr_native_gen'), importlib.import_module('ssasr_copy_rewrites')


HEAD = 'static void f_sub_82000000(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {'
VL = '\tsimde_mm_store_si128((simde__m128i*)l_v0.u8, REX_BSWAP128(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea))));'
VS = '\tif (s.Note((u32)(ea), 16)) REX_CARD(ea), simde_mm_store_si128((simde__m128i*)REX_RAW_ADDR(ea), REX_BSWAP128(simde_mm_load_si128((simde__m128i*)l_v0.u8)));'
EA1, EA2 = '\tea = l_r3.u32 & ~0xF;', '\tea = l_r4.u32 & ~0xF;'


def patched(cr, body):
    with tempfile.TemporaryDirectory() as d:
        p = d + '/n_82000000.h'
        open(p, 'w', encoding='utf-8', newline='\n').write('\n'.join([HEAD] + body + ['}', '']))
        cr.patch(p, False)
        first = open(p, encoding='utf-8').read()
        changed, _ = cr.patch(p, False)
        check(not changed and open(p, encoding='utf-8').read() == first, 'run twice: the same text')
        return first.split('\n')[1:-2]


def main():
    gen, cr = load(True)
    writes = ['l_v0.u16[3] = f16;', 'x = 1; l_v0.f32[0] += y;', 'l_v0.u32[2]++;', 'f(&l_v0.u32[0]);', 'simde_mm_store_si128((simde__m128i*)l_v0.s32, x);',
              'l_v0 = l_v1;', 'REX_STACK_FWD4(l_v0, 1, 2);', 'std::swap(l_v1, l_v0);', 'l_v0.f32[i] <<= 2;', 'simde_mm_storel_epi64((simde__m128i*)l_v0.u8, x);']
    reads = ['x = l_v0.u16[3];', 'if (l_v0.u32[0] == l_v0.u32[1]) y = 2;', 'simde_mm_store_ps(l_v1.f32, simde_mm_add_ps(simde_mm_load_ps(l_v0.f32), a));',
             'l_v00.u32[0] = 1;', 'll_v0 = l_v1;', 'x = simde_mm_load_si128((simde__m128i*)l_v0.u8);']
    for l in writes:
        check(gen.writes_vector('\t' + l, 'l_v0'), 'a write: ' + l)
    for l in reads:
        check(not gen.writes_vector('\t' + l, 'l_v0'), 'no write: ' + l)
    for l in ('REX_DEAD_DEF(r3, l_r3.s64 = r11.s64 + 4);', 'if (a) l_r3.u64 = 2;', 'l_r3.u64 |= 1;', 'l_r3.u32 += 4;', '++l_r3.u32;', 'l_r3 = l_r4;', 'f(&l_r3.u64);'):
        check(gen.writes_scalar('\t' + l, 'l_r3'), 'a write: ' + l)
    for l in ('l_r4.u64 = l_r3.u64;', 'if (l_r3.u32 == 4) x = 1;', 'll_r3.u64 = 1;', 'l_r33.u64 = 1;', 'x = a & l_r3.u32;', 'x = a && l_r3.u32;', 'x = l_r3.u32 <= 4;'):
        # ("a & l_r3" may be taken for an address: a load less forwarded, never a wrong one)
        check(not gen.writes_scalar('\t' + l, 'l_r3') or ' & ' in l, 'no write: ' + l)

    # a pair of an older rule, with a write between that rule did not know, and an honest one
    write = '\tstd::swap(l_v1, l_v0);'
    stale = ['\t[[maybe_unused]] simde__m128i rraw_l_v0;  /*raw decl*/', EA1,
             '\t/*raw*/ rraw_l_v0 = simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea)); simde_mm_store_si128((simde__m128i*)l_v0.u8, REX_BSWAP128(rraw_l_v0));',
             write, EA2, '\tif (s.Note((u32)(ea), 16)) REX_CARD(ea), simde_mm_store_si128((simde__m128i*)REX_RAW_ADDR(ea), rraw_l_v0);']
    good = [EA1, VL, '\tl_r5.u64 = 1;', EA2, VS]
    check(patched(cr, stale) == [EA1, VL, write, EA2, VS], 'the stale pair is taken back')
    made = patched(cr, good)
    check(sum('rraw_l_v0' in l for l in made) == 3, 'the honest pair is made')
    check(patched(cr, made) == made, 'and stays')
    odd = ['\tfoo(rraw_l_v0);'] + stale[1:]
    check(cr.unraw(odd) is odd, 'a form of another tool: the body as it is')
    fwd = ['\tBANJO_HOT_STORE_D_U64(l_r1.u32, 80, l_r3.u64);', '\tREX_DEAD_DEF(r3, l_r3.s64 = r11.s64 + 4);', '\tl_r4.u64 = REX_LOAD_D_U64(l_r1.u32, 80);']
    check(patched(cr, fwd) == fwd, 'a stack word whose register changed is loaded')
    check('/*fwd*/' in patched(cr, [fwd[0], '\tl_r5.u64 = 1;', fwd[2]])[2], 'one whose register stands is handed on')

    gen, cr = load(False)
    check('/*fwd*/' in patched(cr, fwd)[2], 'planted: the old rule hands the changed register on')
    check(any('rraw_' in l for l in patched(cr, stale)), 'planted: the stale pair stays with the old key')
    check(not gen.writes_vector(write, 'l_v0'), 'planted: the list does not know std::swap')
    print('raw_any_mention_test: %s' % ('ok' if not failures else '%d failures' % failures))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
