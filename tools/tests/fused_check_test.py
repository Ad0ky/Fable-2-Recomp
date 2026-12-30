#!/usr/bin/env python3
"""tools/fused_check.py (port 2171) on made-up code: a generated tree of a few functions, and the text objdump would print of a program
compiled from it, once as it should be and once with a multiply and an add joined.

  python tools/tests/fused_check_test.py        exit code 0: all pass"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, '..', 'fused_check.py')
sys.path.insert(0, os.path.join(HERE, '..'))
import fused_check as fc  # noqa: E402

GAME = '''static inline void inl_sub_82000100(PPCContext& __restrict ctx, uint8_t* base) {
	// fmuls f0,f1,f2
	ctx.f0.f64 = REX_FMULS(ctx.f1.f64, ctx.f2.f64);
	// fadds f1,f0,f3
	ctx.f1.f64 = REX_FADDS(ctx.f0.f64, ctx.f3.f64);
	// blr
	return;
}
DEFINE_REX_FUNC(sub_82000100) {
	// fmuls f0,f1,f2
	ctx.f0.f64 = REX_FMULS(ctx.f1.f64, ctx.f2.f64);
	// fadds f1,f0,f3
	ctx.f1.f64 = REX_FADDS(ctx.f0.f64, ctx.f3.f64);
	// blr
	return;
}

DEFINE_REX_FUNC(sub_82000200) {
	// fmadds f1,f1,f2,f3
	ctx.f1.f64 = REX_FMADDS(ctx.f1.f64, ctx.f2.f64, ctx.f3.f64);
	// fnmsub. f1,f1,f2,f3
	ctx.f1.f64 = REX_FNEG_FUSED(std::fma(ctx.f1.f64, ctx.f2.f64, -ctx.f3.f64));
	// blr
	return;
}

DEFINE_REX_FUNC(sub_82000300) {
	// fmul f0,f1,f2
	f0.f64 = ctx.f1.f64 * ctx.f2.f64;
	// fsub f1,f0,f3
	ctx.f1.f64 = f0.f64 - ctx.f3.f64;
	// bl 0x82000400
	__imp__sub_82000400(ctx, base);
	// blr
	return;
}

DEFINE_REX_FUNC(sub_82000400) {
	// sub_82000500 is named in a comment only
	// b 0x82000200
	sub_82000200(ctx, base); return;
}

DEFINE_REX_FUNC(sub_82000500) {
	// vrsqrtefp v0,v1
	simde_mm_store_ps(ctx.v0.f32, REX_VRSQRTEFP(simde_mm_load_ps(ctx.v1.f32)));
	// vmulfp128 v0,v0,v2
	// vaddfp v0,v0,v3
	// blr
	return;
}

DEFINE_REX_FUNC(sub_82000600) {
	// vmulfp128 v0,v0,v2
	// vaddfp v0,v0,v3
	if (REX_PROMOTED_IS(ctr.u32, 0x82000200u)) { sub_82000200(ctx, base); }
	// blr
	return;
}

DEFINE_REX_FUNC(sub_82000700) {
	// fmuls f0,f1,f2
	// fadds f1,f0,f3
	// blr
	return;
}

DEFINE_REX_FUNC(sub_82000800) {
	// fmuls f0,f1,f2
	// fadds f1,f0,f3
	// bl 0x82000900
	__imp__sub_82000900(ctx, base);
	// blr
	return;
}

DEFINE_REX_FUNC(sub_82000900) {
	// mtctr r11
	// bctrl 
	REX_CALL_INDIRECT_FUNC(ctr.u32);
	// blr 
	return;
}
'''
HOT = '''#pragma once
namespace banjo::hot::n_82000700 {
[[gnu::always_inline]] static inline void f_sub_82000200(PPCContext& __restrict ctx, uint8_t* base, S& s) {
	ctx.f1.f64 = REX_FMADDS(ctx.f1.f64, ctx.f2.f64, ctx.f3.f64);
}
BANJO_HOT_ROOT static void f_sub_82000700(PPCContext& __restrict ctx, uint8_t* base, S& s) {
	f_sub_82000200(ctx, base, s);
}
}
'''
HOT7 = '_ZN5banjo3hot10n_82000700L14f_sub_82000700INS0_4FastEEEvR10PPCContextPhRT_.isra.0'
HOT2 = '_ZN5banjo3hot10n_82000200L14f_sub_82000100INS0_4FastEEEvR10PPCContextPhRT_'


def dump(rows):
    """What objdump prints for [(symbol, instructions)]."""
    t, a = '\nx.elf:     file format elf64-littleaarch64\n\n\nDisassembly of section .text:\n', 0x1000
    for symbol, code in rows:
        t += '\n%016x <%s>:\n' % (a, symbol)
        for i in code:
            t += '    %x:\t%s\n' % (a, i)
            a += 4
    return t


APART = ('fmul\ts0, s1, s2', 'fadd\ts1, s0, s3', 'ret')
JOINED = ('fmadd\ts1, s1, s2, s3', 'ret')
GOOD = [
    ('sub_82000100', APART), ('__imp__sub_82000100.constprop.0', APART), ('_ZL16inl_sub_82000100R10PPCContextPh.lto_priv.0', APART),
    ('sub_82000200', ('fmadd\td1, d1, d2, d3', 'fmadd\ts1, s1, s2, s3', 'fnmsub\td1, d1, d2, d3', 'ret')),
    ('__imp__sub_82000300', ('fmul\td0, d1, d2', 'fsub\td1, d0, d3', 'fmadd\ts1, s1, s2, s3', 'fmsub\td1, d1, d2, d3', 'ret')),
    ('sub_82000400', ('b\t1030 <sub_82000200>',)),
    ('sub_82000500', ('frsqrte\tv0.4s, v1.4s', 'fmls\tv3.4s, v0.4s, v0.4s', 'fmla\tv0.4s, v0.4s, v3.4s', 'ret')),
    ('sub_82000600', ('fmadd\ts1, s1, s2, s3', 'ret')),
    (HOT7, ('fmadd\ts1, s1, s2, s3', 'ret')),
    ('_ZN3rex5audio3MixEv', ('fmla\tv0.4s, v1.4s, v2.4s', 'ret')),
    ('__imp__sub_82000999', ('ret',)),
]


def names(rows):
    return [(r[0], r[2], r[3]) for r in rows]


def main():
    f = {}
    fc.read_generated(GAME.splitlines(True), f)
    fc.read_hot('82000700', HOT, f)
    assert len(f) == 9, sorted(f)
    assert (f['82000100'].multiply, f['82000100'].add, f['82000100'].fused) == (1, 1, 0)       # its two copies count once
    assert f['82000200'].fused == 2 and f['82000500'].estimate == 1 and f['82000900'].pointer == 1
    assert f['82000300'].calls == {'82000400'} and f['82000400'].calls == {'82000200'} and f['82000700'].calls == {'82000200'}

    assert fc.address_of(HOT7) == '82000700' and fc.address_of(HOT2) == '82000200'             # the root, not the function it holds
    assert fc.address_of('_ZL16inl_sub_82000100R10PPCContextPh.lto_priv.0') == '82000100'
    assert fc.address_of('_ZN3rex5audio3MixEv') is None and fc.address_of('resub_820001000') is None

    never, more, able, unknown = fc.compare(f, fc.read_objdump(dump(GOOD).splitlines(True)))
    assert not never and not more, (never, more)                      # 300 and 600 have it from a call, 700 from its hot copy, 500 is an estimate
    assert able == 1 and unknown == ['__imp__sub_82000999'], (able, unknown)

    bad = [r for r in GOOD if r[0] != 'sub_82000100'] + [('sub_82000100', JOINED)]
    never, more, able, unknown = fc.compare(f, fc.read_objdump(dump(bad).splitlines(True)))
    assert names(never) == [('sub_82000100', 1, 0)] and not never[0][4] and not more, (never, more)

    far = GOOD + [('sub_82000800', JOINED)]                            # 900 calls through a pointer, whose target GCC may have put into 800
    never, more, able, unknown = fc.compare(f, fc.read_objdump(dump(far).splitlines(True)))
    assert names(never) == [('sub_82000800', 1, 0)] and never[0][4] and able == 1, (never, able)

    many = [('sub_82000200', ('fmadd\td1, d1, d2, d3',) * 5), ('sub_82000300', ('fmla\tv1.4s, v2.4s, v3.4s',) * 9)]
    never, more, able, unknown = fc.compare(f, fc.read_objdump(dump(many).splitlines(True)))
    assert not never and names(more) == [('sub_82000200', 5, 2)], more  # 300 calls one that fuses: its count proves nothing

    # the whole tool, with a program in objdump's place that prints the text above
    with tempfile.TemporaryDirectory() as d:
        gen = os.path.join(d, 'generated')
        os.makedirs(os.path.join(gen, 'hot'))
        for name, text in (('renut_recomp.0.cpp', GAME), (os.path.join('hot', 'n_82000700.h'), HOT)):
            with open(os.path.join(gen, name), 'w', encoding='utf-8') as o:
                o.write(text)
        hand = os.path.join(d, 'hand.txt')
        with open(hand, 'w', encoding='utf-8') as o:
            o.write('# natives\n82000100 exact=r3   # made up\n')
        for rows, args, code, text in ((GOOD, [], 0, 'the game never: 0'), (bad, [], 1, '82000100  ELF 1, game 0  sub_82000100'),
                                       (bad, ['--hand', hand], 0, '(hand-written native)'), (far, [], 0, '(calls through a pointer)')):
            elf = os.path.join(d, 'text.txt')
            with open(elf, 'w', encoding='utf-8') as o:
                o.write(dump(rows))
            # -c in place of the tool's own start: objdump is this Python, reading the text
            start = ('import sys, subprocess; sys.path.insert(0, %r); import fused_check as fc; real = subprocess.Popen; '
                     'subprocess.Popen = lambda a, **k: real([sys.executable, "-c", "import sys; sys.stdout.write(open(sys.argv[1]).read())", a[-1]], **k); '
                     'sys.argv = ["fused_check.py"] + %r; sys.exit(fc.main())') % (os.path.join(HERE, '..'), [elf, gen] + args)
            r = subprocess.run([sys.executable, '-c', start], capture_output=True, text=True, encoding='utf-8')
            assert r.returncode == code and text in r.stdout, (code, r.returncode, r.stdout, r.stderr)
    r = subprocess.run([sys.executable, TOOL, '--help'], capture_output=True, text=True, encoding='utf-8')
    assert r.returncode == 0 and 'ffp-contract=off' in r.stdout, r.stderr
    print('fused_check_test: PASS')


if __name__ == '__main__':
    main()
