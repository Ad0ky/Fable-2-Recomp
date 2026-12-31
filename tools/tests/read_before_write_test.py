#!/usr/bin/env python3
"""Port 2238 (LP2-nx, ramonDias07, 2026-12-03, and the base's own): tools/read_before_write.py knows the forms of today's generated code. Made-up
functions, no game's: each form alone is no report, and with the write in front of it taken out it is one; a function whose way out stands on one
line returns, so that what follows a call of it is still looked at.

    python tools/tests/read_before_write_test.py
"""
import os
import subprocess
import sys
import tempfile

TOOL = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'read_before_write.py')
HEAD = ['REX_FUNC_PROLOGUE();', 'REX_LEAF_LOCAL(PPCRegister, l_r3, r3);', 'PPCRegister r30{};', 'PPCCRRegister cr6{};', 'PPCVRegister v29{};']
WAY_OUT = '{ REX_LEAF_STORE(l_r3, r3); { REX_CARD_FLUSH_G(); return; } }'

# name: (lines, the register that is reported when the line marked '@' is left out; None: nothing to leave out)
CASES = {
    'saves': (['REX_DEAD_SAVE(REX_STORE_D_U64(l_r1.u32, -16, r30.u64));', 'REX_DEAD_SAVE(REX_STORE_D_F64(ctx.r1.u32, -24, f31.f64));',
               '@r30.u64 = l_r3.u64;', 'l_r3.u64 = r30.u64;'], 'r30'),
    'leaf copies': (['@r30.s64 = 1;', 'REX_LEAF_STORE(l_cr6, cr6); l_r3.u64 = r30.u64; REX_LEAF_STORE(l_r29, r29);'], 'r30'),
    'way out in braces': (['@r30.s64 = 1;', 'if (l_r3.u32) goto loc_82000010;', WAY_OUT, 'loc_82000010:', 'l_r3.u64 = r30.u64;'], 'r30'),
    'way out before a write': (['if (l_r3.u32) goto loc_82000010;', 'l_r3.u64 = 0;', WAY_OUT, 'loc_82000010:', '@r30.s64 = 1;', 'l_r3.u64 = r30.u64;'], 'r30'),
    'record form': (['@REX_DEAD_REC(r11, r11.u64 = 1, rex_dead.u64 = 1, cr0.compare<int32_t>(rex_dead.s32, 0, xer));', 'if (cr0.eq) goto loc_82000010;',
                     'loc_82000010:'], 'cr0'),
    'negation': (['@f31.f64 = ctx.f1.f64;', 'REX_FNEG(f30, f31);', 'ctx.f1.f64 = f30.f64;'], 'f31'),
    'negation writes': (['@REX_FABS(f30, ctx.f1);', 'ctx.f1.f64 = f30.f64;'], 'f30'),
    'xor with itself': (['r30.u64 = r30.u64 ^ r30.u64;', 'r31.u64 = ~r31.u64 + r31.u64;', 'l_r3.u64 = r30.u64 + r31.u64;'], None),
    'xor of two': (['@r30.s64 = 1;', 'r29.s64 = 2;', 'l_r3.u64 = r30.u64 ^ r29.u64;'], 'r30'),
    'loop skipper': (['REX_SKIP_STRCMP(r11, l_r10, cr6);', 'REX_SKIP_MEMCMP(r11, l_r10, r11, l_r9, cr6, int32_t);', '@cr6.compare<int32_t>(l_r3.s32, 0, xer);',
                      'if (cr6.eq) goto loc_82000010;', 'loc_82000010:'], 'cr6'),
    'loop skipper reads': (['@r30.u64 = l_r3.u64;', 'REX_SKIP_STRCMP(r30, l_r10, cr6);'], 'r30'),
    'words at hand': (['@REX_STACK_FWD4(v29, ea, (u32)(ctx.r1.u32) + (-160), rex_fw1, rex_fw2, rex_fw3, rex_fw4);', 'simde_mm_store_ps(ctx.v1.f32, v29.f32);'], 'v29'),
    'text behind a line': (['simde_mm_store_si128((simde__m128i*)v29.u8, rex_uv0);  // was: simde_mm_store_si128((simde__m128i*)v29.u8, v28.u8);',
                            '@v28.u64[0] = 1;', 'simde_mm_store_ps(ctx.v1.f32, v28.f32);'], 'v28'),
    'snapshot': (['env.xer = xer; env.cr6 = cr6; env.r30 = r30;', 'if (temp.s64 != 0) { ctx = env; xer = env.xer; cr6 = env.cr6; r30 = env.r30;  }',
                  '@r30.s64 = 1;', 'l_r3.u64 = r30.u64;'], 'r30'),
    'behind a call': (['sub_82990000(ctx, base);', '@r30.s64 = 1;', 'l_r3.u64 = r30.u64;'], 'r30'),
    'behind a call that may end': (['sub_82991000(ctx, base);', '@r30.s64 = 1;', 'l_r3.u64 = r30.u64;'], 'r30'),
}
EXTRA = {'82990000': ['l_r3.u64 = 0;', WAY_OUT],                                     # returns, on one line alone
         '82991000': ['if (l_r3.u32) { REX_CARD_FLUSH_G(); return; }', '__builtin_trap();']}  # and one that does not always


def run(functions):
    with tempfile.TemporaryDirectory() as d:
        with open(os.path.join(d, 'made_recomp.0.cpp'), 'w', encoding='utf-8', newline='\n') as f:
            for address, lines in functions.items():
                f.write('DEFINE_REX_FUNC(sub_%s) {\n%s}\n\n' % (address, ''.join('\t%s\n' % l for l in HEAD + lines)))
        r = subprocess.run([sys.executable, TOOL, d], capture_output=True, text=True, encoding='utf-8')
        assert r.returncode == 0, r.stderr
        return {l.split()[0]: l.split(' |')[0].split()[1:] for l in r.stdout.splitlines()}, r.stderr


def main():
    address = {name: '8200%04X' % (0x100 * (k + 1)) for k, name in enumerate(CASES)}
    end = lambda lines: lines if lines[-1] == WAY_OUT else lines + ['return;']
    whole = {address[n]: end([l.lstrip('@') for l in lines]) for n, (lines, _) in CASES.items()} | EXTRA
    left_out = {address[n]: end([l for l in lines if l[0] != '@']) for n, (lines, _) in CASES.items()} | EXTRA
    found, said = run(whole)
    assert not found, 'reports in code that is right: %s' % {n: found.get('sub_' + a) for n, a in address.items() if 'sub_' + a in found}
    assert 'noreturn: 0 functions' in said, said.splitlines()[0]
    found, _ = run(left_out)
    bad = [n for n, (_, register) in CASES.items() if found.get('sub_' + address[n], []) != ([register] if register else [])]
    assert not bad, 'a write left out and not noticed as it should be: %s' % {n: found.get('sub_' + address[n]) for n in bad}
    print('read_before_write_test: OK (%d forms, %d writes left out and named)' % (len(CASES), sum(r is not None for _, r in CASES.values())))
    return 0


if __name__ == '__main__':
    sys.exit(main())
