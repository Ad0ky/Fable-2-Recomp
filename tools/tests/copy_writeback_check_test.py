#!/usr/bin/env python3
"""Port 1240: tools/copy_writeback_check.py on small copies: a result written back at every return passes; one path that forgets it
is found (a plain return, a return behind a goto, a register a member changes by reference); one in kSkip, r1, and a return the guard
makes (s.Stopped()) are no findings; arguments that are temporaries (t_) do not shift the member's registers.
  python tools/tests/copy_writeback_check_test.py"""
import os
import sys
import tempfile

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, TOOLS)
import copy_writeback_check as c  # noqa: E402

failures = 0
d = tempfile.mkdtemp(prefix='copy_wb_')
HEAD = 'template <class S>\nBANJO_HOT_ROOT_SPEC static void f_sub_82000000(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {\n'
MEMBER = ('[[gnu::always_inline]] static inline void f_sub_82000100(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s, '
          'PPCRegister& l_f1, PPCRegister& l_r3, PPCRegister& l_r4) {\n\tl_r3.s64 = 1;\n}\n')


def case(name, body, want, gpr=0x1FE0, extra=''):
    global failures
    p = os.path.join(d, 'n_82000000.h')
    open(p, 'w').write(extra + HEAD + ''.join('\t' + l + '\n' for l in body) + '}\n'
                       'inline constexpr ::banjo::hot::RegSkip kSkip = {0x%08Xu, 0x00003FE1u, {0x0ull, 0x0ull}, 0xE3u, true, true};\n' % gpr)
    got = [b[1] for b in c.left(p)[1]]
    if got != want:
        failures += 1
        print('FAIL: %s: got %s, want %s' % (name, got, want))


IN = ['PPCRegister l_r1 = ctx.r1;', 'PPCRegister l_r3 = ctx.r3;', 'PPCRegister l_r11 = ctx.r11;', 'l_r1.u64 = l_r1.u64 - 96;']
OUT = '{ ctx.r3 = l_r3; REX_CARD_FLUSH(); return; }'
case('written back', IN + ['l_r3.s64 = 5;', OUT], [])
case('forgotten', IN + ['l_r3.s64 = 5;', '{ REX_CARD_FLUSH(); return; }'], [('r3',)])
case('one path forgets it', IN + ['if (cr6.eq) goto loc_82000040;', 'l_r3.s64 = 5;', OUT, 'loc_82000040:', 'l_r3.u64 = l_r11.u64;',
                                  '{ REX_CARD_FLUSH(); return; }'], [('r3',)])
case('the other path has it stored already', IN + ['l_r3.s64 = 5;', 'ctx.r3 = l_r3;', 'if (cr6.eq) goto loc_82000040;', 'l_r3.s64 = 6;', OUT,
                                                   'loc_82000040:', '{ REX_CARD_FLUSH(); return; }'], [])
case('a conditional return', IN + ['l_r3.s64 = 5;', 'if (cr6.eq) { REX_CARD_FLUSH(); return; }', OUT], [('r3',)])
case('dead after the function (kSkip)', IN + ['l_r11.s64 = 5;', '{ REX_CARD_FLUSH(); return; }'], [])
case('the guard\'s own return', IN + ['l_r3.s64 = 5;', 'if (s.Stopped()) return;', OUT], [])
case('the guard\'s own return, handed to a macro (2096)', IN + ['l_r3.s64 = 5;', 'REX_SKIP_STRCPY(l_r11, l_r3, BANJO_HOT_STORE_D_, 1, if (s.Stopped()) return);', OUT], [])
case('... and what follows still counts', IN + ['l_r3.s64 = 5;', 'REX_SKIP_STRCPY(l_r11, l_r3, BANJO_HOT_STORE_D_, 1, if (s.Stopped()) return);', '{ REX_CARD_FLUSH(); return; }'], [('r3',)])
case('... from a store of four words at once', IN + ['l_r3.s64 = 5;', 'if (!::banjo::hand::detail::StoreWordsOfVector(base, s, l_r11.u32 & ~0x3u, l_v36)) return;', OUT], [])
case('... any other condition is the function\'s', IN + ['l_r3.s64 = 5;', 'if (!l_r11.u32) return;', OUT], [('r3',)])
call = 'f_sub_82000100(ctx, base, s, t_f1, l_r3, l_r11, rex_card_run);'
case('a member changes it by reference', IN + [call, '{ REX_CARD_FLUSH(); return; }'], [('r3',)], extra=MEMBER)
case('... written back', IN + [call, OUT], [], extra=MEMBER)
case('... into a temporary', IN + [call.replace('l_r3', 't_r3'), '{ REX_CARD_FLUSH(); return; }'], [], extra=MEMBER)
case('loaded after a real call', IN + ['l_r3.s64 = 5;', '{ ctx.r3 = l_r3; sub_82000200(ctx, base); l_r3 = ctx.r3; }', '{ REX_CARD_FLUSH(); return; }'], [])
# Rule 602g's copies (tabletennis-nx, 2026-12-28): the member has stored it, so the root does not
STORES = MEMBER.replace('l_r3.s64 = 1;', 'l_r3.s64 = 1;\n\tctx.r3 = l_r3;')
case('the member stored it itself', IN + [call, '{ REX_CARD_FLUSH(); return; }'], [], extra=STORES)
case('... on one of its ways only', IN + [call, '{ REX_CARD_FLUSH(); return; }'], [('r3',)],
     extra=MEMBER.replace('l_r3.s64 = 1;', 'l_r3.s64 = 1;\n\tif (cr6.eq) goto loc_82000104;\n\tctx.r3 = l_r3;\nloc_82000104:'))
case('a member that only reads keeps what was stored', IN + ['l_r3.s64 = 5;', 'ctx.r3 = l_r3;', call, '{ REX_CARD_FLUSH(); return; }'], [],
     extra=MEMBER.replace('l_r3.s64 = 1;', 'l_r4.u64 = l_r3.u64;'))
case('a member that only reads does not store', IN + ['l_r3.s64 = 5;', call, '{ REX_CARD_FLUSH(); return; }'], [('r3',)],
     extra=MEMBER.replace('l_r3.s64 = 1;', 'l_r4.u64 = l_r3.u64;'))
case('the context\'s own register and m_r1 as arguments', IN + [call.replace('t_f1', 'ctx.f1'), '{ REX_CARD_FLUSH(); return; }'], [('r3',)], extra=MEMBER)
# port 2105: what a member stores straight to the context is the guest's own value there (it was counted as lost until 2026-12-29)
case('a member overwrites the context\'s register', IN + ['l_r3.s64 = 5;', 'ctx.r3 = l_r3;', 'f_sub_82000100(ctx, base, s, t_f1, t_r3, l_r11, rex_card_run);',
                                                    '{ REX_CARD_FLUSH(); return; }'], [], extra=MEMBER.replace('PPCRegister& l_r3, ', '').replace('l_r3.s64 = 1;', 'ctx.r3.s64 = 1;'))
case('stored by its 64 bits, by a loop\'s x_ copy, as a frame address', IN + ['l_r3.s64 = 5;', 'if (cr6.eq) goto loc_82000050;', 'ctx.r3.u64 = l_r3.u64;', 'goto loc_82000060;',
     'loc_82000050:', 'if (cr6.gt) goto loc_82000054;', 'ctx.r3 = x_r3_;', 'goto loc_82000060;', 'loc_82000054:', 'ctx.r3.u64 = REX_FRAME_ARG(rex_sp, 80);', 'loc_82000060:',
     '{ REX_CARD_FLUSH(); return; }'], [])
# Port 2105 (pgr3-nx, 2026-12-29)
case('a constant straight into the context', IN + ['l_r3.s64 = 0;', '{ ctx.r3.s64 = 0; REX_CARD_FLUSH(); return; }'], [])
case('... and another value in the local behind it', IN + ['ctx.r3.s64 = 0;', 'l_r3.s64 = 1;', '{ REX_CARD_FLUSH(); return; }'], [('r3',)])
JOIN = ['t5_0 = cr6.eq;', 's.Hit(1);', 'l_r3.s64 = 7;', 'if ((t5_0) | (!cr6.gt)) { if (t5_0) { goto loc_82000060; } goto loc_82000050; }', 'l_r3.s64 = 8;', 'loc_82000050:', OUT, 'loc_82000060:',
        '{ REX_CARD_FLUSH(); return; }']
case('joined branches: what is behind the first condition is not on its way out', IN + JOIN, [])
case('... what is in front of it is', IN + ['l_r3.s64 = 5;'] + JOIN, [('r3',)])
case('... unless its way out stores it', IN + ['l_r3.s64 = 5;'] + [l.replace('{ goto loc_82000060; }', '{ ctx.r3 = l_r3; goto loc_82000060; }') for l in JOIN], [])
case('... or puts the local back', IN + [l.replace('{ goto loc_82000060; }', '{ l_r3 = t5_0_l_r3; goto loc_82000060; }') for l in JOIN], [])
case('... a store to the context between the two has to be taken back', IN + JOIN[:2] + ['ctx.r3.s64 = 7;'] + JOIN[3:], [('r3',)])
case('... and is', IN + JOIN[:2] + ['ctx.r3.s64 = 7;'] + [l.replace('{ goto loc_82000060; }', '{ ctx.r3 = t5_0_l_r3; goto loc_82000060; }') for l in JOIN[3:]], [])
case('... the second way out keeps what was worked out', IN + [l.replace('goto loc_82000050;', 'goto loc_82000060;') for l in JOIN], [('r3',)])
# port 2118 (banjo-nx, 2026-12-29): the value kept for a way out behind a call through a class table, and idea 5531's own copy of a register
KEPT = ['l_r3.s64 = 5;', 'ctx.r3 = l_r3;', 't9__0 = (!cr0.eq); t9__0_l_r3 = l_r3;', 's.Hit(1);', 'l_r3.s64 = 7;',
        'if ((!t9__0) & REX_PROMOTED_IS(ctr.u32, 1u)) [[likely]] { { ctx.r3 = l_r3; __imp__sub_82216120(ctx, base); } } else if (t9__0) { l_r3 = t9__0_l_r3; goto loc_82000060; } else [[unlikely]] { ctx.r3 = l_r3; REX_FAR(); }',
        OUT, 'loc_82000060:', '{ REX_CARD_FLUSH(); return; }']
case('a kept value comes back that the context has', IN + KEPT, [])
case('... that the context never had', IN + KEPT[:1] + KEPT[2:], [('r3',)])
case('... that the context has lost since: another store', IN + KEPT[:4] + ['ctx.r3.s64 = 9;'] + KEPT[4:], [('r3',)])
case('... since: a call', IN + KEPT[:4] + ['sub_82000300(ctx, base);'] + KEPT[4:], [('r3',)])
case('... or that is changed again on its way out', IN + [l.replace('l_r3 = t9__0_l_r3;', 'l_r3 = t9__0_l_r3; l_r3.s64 = 3;') for l in KEPT], [('r3',)])
case('... or stored there', IN + KEPT[:1] + [l.replace('l_r3 = t9__0_l_r3;', 'l_r3 = t9__0_l_r3; ctx.r3 = l_r3;') for l in KEPT[2:]], [])
case('the way behind the call has its own value', IN + [l.replace('{ ctx.r3 = l_r3; REX_FAR(); }', '{ goto loc_82000060; }') for l in KEPT], [('r3',)])
BARE = [l.replace('l_r3 = t9__0_l_r3; ', '').replace(' t9__0_l_r3 = l_r3;', '') for l in KEPT]
case('the way out as it was at its condition, nothing kept', IN + BARE, [])
case('... and the context had it not', IN + BARE[:1] + BARE[2:], [('r3',)])
ELSE = ['l_r3.s64 = 5;', 'if (cr6.eq) { ctx.r3 = l_r3; } else { l_r11.s64 = 1; }', '{ REX_CARD_FLUSH(); return; }']
case('a store in the first half does not count for the second', IN + ELSE, [('r3',)])
case('... in both halves', IN + [l.replace('l_r11.s64 = 1;', 'ctx.r3 = l_r3;') for l in ELSE], [])
case('... behind an if without an else', IN + [l.replace(' else { l_r11.s64 = 1; }', '') for l in ELSE], [('r3',)])
case('... or in a half that leaves', IN + [l.replace('l_r11.s64 = 1;', 'l_r3.s64 = 2; goto loc_82000070;') for l in ELSE] + ['loc_82000070:', OUT], [])
OWN = lambda t: MEMBER.replace('\tl_r3.s64 = 1;', '\tPPCRegister n_r3 = l_r3;  // 5531\n\t%s\n\t{ ctx.r5 = n_r5; { l_r3 = n_r3; return; } }' % t)
case('a member hands its own copy back unchanged', IN + ['l_r3.s64 = 5;', 'ctx.r3 = l_r3;', call, '{ REX_CARD_FLUSH(); return; }'], [], extra=OWN('l_r4.u64 = n_r3.u64;'))
for t in ('n_r3.s64 = 1;', 'n_r3.u64 += 4;', 'l_r3.u64 = 4;', 'n_r3 = l_r4;', 'simde_mm_store_si128((simde__m128i*)n_r3.u8, x);', 'f_sub_82000200(ctx, base, s, l_r4, n_r3);'):
    case('... changed by ' + t, IN + ['l_r3.s64 = 5;', 'ctx.r3 = l_r3;', call, '{ REX_CARD_FLUSH(); return; }'], [('r3',)], extra=OWN(t))
both = 'if (REX_PROMOTED_IS(ctr.u32, 0x82000100u)) [[likely]] { { { PPCRegister rex_t_r3_ = l_r3; rex_t_r3_.u64 = 5; ctx.r3 = rex_t_r3_; l_r3 = %s; } } } else [[unlikely]] { { ctx.r3 = l_r3; sub_82000200(ctx, base); l_r3 = ctx.r3; } }'
case('one value to the context and to the local', IN + [both % 'rex_t_r3_', '{ REX_CARD_FLUSH(); return; }'], [])
case('... another one to the local', IN + [both % 'rex_t_r4_', '{ REX_CARD_FLUSH(); return; }'], [('r3',)])
case('... the local changed behind it', IN + [both % 'rex_t_r3_', 'l_r3.u64 = 6;', '{ REX_CARD_FLUSH(); return; }'], [('r3',)])
case('a comment assigns nothing', IN + ['//\tl_r3.s64 = 1;', '{ REX_CARD_FLUSH(); return; }'], [])
TWO = STORES + MEMBER.replace('PPCRegister& l_r4) {', 'PPCRegister& l_r4, u32& rex_card_run, RexKeep<11>& rex_o) {')      # two versions of one member: only the first stores
case('a member of two versions: the call means the one that stores', IN + [call.replace(', rex_card_run', ''), '{ REX_CARD_FLUSH(); return; }'], [], extra=TWO)
case('... the other one', IN + [call.replace('rex_card_run', 'rex_card_run, rex_kp0'), '{ REX_CARD_FLUSH(); return; }'], [('r3',)], extra=TWO)
body = IN + ['l_r3.s64 = 5;', '{ if (s.Open()) return; REX_CARD_FLUSH(); REX_TINY(sub_82000200)(ctx, base); REX_FORGET(); }', '{ REX_CARD_FLUSH(); return; }']
case('a real call, nothing known of it', body, [('r3',)])
p = os.path.join(d, 'n_82000000.h')
for what, sure, want in (('one that surely writes it', {'82000200': frozenset({'r3'})}, []), ('one that surely writes another', {'82000200': frozenset({'r4'})}, [('r3',)])):
    got = [b[1] for b in c.left(p, sure)[1]]
    if got != want:
        failures += 1
        print('FAIL: a real call, %s: got %s, want %s' % (what, got, want))
# (port 2118) a call through a pointer: what may be garbage behind it, in front of it and behind the last assignment
for what, body, want in (('garbage behind it', ['l_r3.s64 = 5;', 'REX_CALL_INDIRECT_FUNC_AT(0x82000000, 0, ctr.u32);', '{ REX_CARD_FLUSH(); return; }'], []),
                         ('assigned behind it', ['REX_CALL_INDIRECT_FUNC_AT(0x82000000, 0, ctr.u32);', 'l_r3.s64 = 5;', '{ REX_CARD_FLUSH(); return; }'], [('r3',)]),
                         ('one way past it', ['l_r3.s64 = 5;', 'if (cr6.eq) goto loc_82000040;', 'REX_CALL_INDIRECT_FUNC_AT(0x82000000, 0, ctr.u32);', 'loc_82000040:', '{ REX_CARD_FLUSH(); return; }'], [('r3',)])):
    c.SURE.clear(); case('a call through a pointer, first look: ' + what, IN + body, [('r3',)]); got = [b[1] for b in c.left(p, {'*': frozenset({'r3'})})[1]]
    if got != want:
        failures += 1
        print('FAIL: a call through a pointer, %s: got %s, want %s' % (what, got, want))
# ... and a member, which is a call in the guest's code
for what, sure, more, want in (('garbage behind it', {'82000100': frozenset({'r3'})}, [], []), ('another register is', {'82000100': frozenset({'r4'})}, [], [('r3',)]),
                               ('assigned behind it', {'82000100': frozenset({'r3'})}, ['l_r3.s64 = 6;'], [('r3',)])):
    c.SURE.clear(); case('a member, first look: ' + what, IN + [call] + more + ['{ REX_CARD_FLUSH(); return; }'], [('r3',)], extra=MEMBER); got = [b[1] for b in c.left(p, sure)[1]]
    if got != want:
        failures += 1
        print('FAIL: a member, %s: got %s, want %s' % (what, got, want))
# (port 2118) a member that is handed the context: what it stores there on every way through
import importlib.util
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(c.__file__)), 'batch9')); spec = importlib.util.spec_from_file_location('w9', sys.path[0] + '/w.py'); w = importlib.util.module_from_spec(spec); spec.loader.exec_module(w)
c.WCOPY[:] = [w]; HANDED = MEMBER.replace(', PPCRegister& l_r3', '').replace('l_r3.s64 = 1;', '%s')
for what, line, want in (('stores it', '\tctx.r3 = l_r11;', []), ('stores it on one way', '\tif (cr6.eq) goto loc_82000108;\n\tctx.r3 = l_r11;\nloc_82000108:', [('r3',)]), ('stores another', '\tctx.r4 = l_r11;', [('r3',)])):
    c.SURE.clear()
    case('a member handed the context, first look: ' + what, IN + ['l_r3.s64 = 5;', 'f_sub_82000100(ctx, base, s, t_f1, l_r11);', '{ REX_CARD_FLUSH(); return; }'], [('r3',)], extra=HANDED.replace('\t%s', line).replace('%s', line))
    got = [b[1] for b in c.left(p, {'82000200': frozenset()})[1]]
    if got != want:
        failures += 1
        print('FAIL: a member handed the context %s: got %s, want %s' % (what, got, want))
c.WCOPY.clear(); c.SURE.clear()
print('copy_writeback_check_test:', 'FAIL (%d)' % failures if failures else 'ok')
sys.exit(1 if failures else 0)
