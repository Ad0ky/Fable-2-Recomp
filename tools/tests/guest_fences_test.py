#!/usr/bin/env python3
"""Port 2336 (di-nx): tools/guest_fences.py gives the lwsync behind an interlocked operation the full fence, and no other one.
Run: python tools/tests/guest_fences_test.py [--mutants]
"""
import importlib.util
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SOURCE = open(ROOT + '/tools/guest_fences.py', encoding='utf-8').read()
CAS = '__sync_bool_compare_and_swap(reinterpret_cast<uint32_t*>(REX_RAW_ADDR(ea)), reserved.s32, __builtin_bswap32(r11.s32));'
TEXT = {'sync': 'std::atomic_thread_fence(std::memory_order_seq_cst);', 'lwsync': 'std::atomic_thread_fence(std::memory_order_acq_rel);',
        'eieio': 'std::atomic_thread_fence(std::memory_order_seq_cst);', 'nop': '', 'blr': 'return;', 'b': 'goto loc_%s;', 'bne': 'if (!cr0.eq) goto loc_%s;',
        'stwcx.': 'cr0.eq = ' + CAS, 'stdcx.': 'cr0.eq = ' + CAS, 'bl': '__imp__sub_82000100(ctx, base);', 'lwz': 'r9.u64 = REX_LOAD_U32(r31.u32 + 0);',
        'stw': 'REX_STORE_U32(r31.u32 + 0, r11.u32);', 'beqlr': 'if (cr6.eq) return;'}


def body(*ops):
    """'name', 'name label' (a branch's), 'label:'."""
    out = ['DEFINE_REX_FUNC(sub_82000000) {', '\tuint32_t ea{};']
    for op in ops:
        name, _, to = op.partition(' ')
        if op.endswith(':'):
            out.append('loc_82%06X:' % int(op[:-1]))
        else:
            out.append('\t// %s ' % name)
            text = TEXT[name]
            out.append('\t' + (text % ('82%06X' % int(to)) if '%s' in text else text))
    return '\n'.join(out + ['}', ''])


LOOP = ['1:', 'lwz', 'stwcx.', 'bne 1']
# a function -> which of its lwsyncs (from 0) are full ones
CASES = [
    ('a job counted down, then who sleeps (Dead Island)', LOOP + ['nop', 'bne 2', 'lwsync', 'bl', '2:', 'blr'], [0]),
    ('a 64-bit one', ['1:', 'lwz', 'stdcx.', 'bne 1', 'lwsync', 'lwz', 'blr'], [0]),
    ('behind a store between them', LOOP + ['stw', 'lwsync', 'lwz', 'blr'], [0]),
    ('a lock given back: the lwsync in front', ['lwsync'] + LOOP + ['blr'], []),
    ('a plain store', ['stw', 'lwsync', 'lwz', 'blr'], []),
    ('a call in between', LOOP + ['bl', 'lwsync', 'lwz', 'blr'], []),
    ('a sync in between', LOOP + ['sync', 'lwsync', 'lwz', 'blr'], []),
    ('two: the first is full, so the second need not be', LOOP + ['lwsync', 'lwz', 'lwsync', 'lwz', 'blr'], [0]),
    ('sixteen instructions on', LOOP + ['nop'] * 14 + ['lwsync', 'blr'], [0]),
    ('too far on', LOOP + ['nop'] * 40 + ['lwsync', 'blr'], []),
    ('reached by a jump', LOOP + ['bne 5', 'blr', '4:', 'lwsync', 'blr', '5:', 'lwsync', 'lwz', 'blr'], [1]),
    ('behind the function that ends there', LOOP + ['blr', '4:', 'lwsync', 'lwz', 'blr'], []),
    ('behind a jump away', LOOP + ['b 6', '4:', 'lwsync', 'lwz', '6:', 'blr'], []),
    ('an answer that may go home', LOOP + ['beqlr', 'lwsync', 'lwz', 'blr'], [0]),
    ('a loop that comes round', ['3:', 'lwsync', 'lwz'] + LOOP + ['b 3'], [0]),
]


def load(source):
    spec = importlib.util.spec_from_loader('guest_fences', loader=None)
    module = importlib.util.module_from_spec(spec)
    exec(compile(source, 'guest_fences.py', 'exec'), module.__dict__)
    return module


def check(source):
    tool, bad = load(source), []
    os.environ.pop('RENUT_LWSYNC_BEHIND_CAS', None)
    for name, ops, want in CASES:
        text = body(*ops)
        new, counts = tool.rewrite(text, False)
        lines = new.split('\n')
        got = [i for i, n in enumerate([k for k, line in enumerate(lines) if line.strip() == '// lwsync']) if lines[n + 1].strip() == 'REX_GUEST_SYNC();']
        rest = [line for line in lines if 'REX_GUEST_LWSYNC();' in line]
        if got != want or counts['full'] != len(want) or len(rest) != ops.count('lwsync') - len(want):
            bad.append(f'{name}: full {got}, wanted {want}')
        if tool.rewrite(new, False)[0] != new:
            bad.append(name + ': a second run changes it')
        if tool.rewrite(new, True)[0] != text:
            bad.append(name + ': --undo does not give the text back')
        # a finished tree (the card run's flush in front), made before this rule, and the switch
        old = new.replace('\tREX_GUEST_SYNC();', '\t{ REX_CARD_FLUSH_G(); REX_GUEST_SYNC(); }')
        before = '\n'.join(line.replace('REX_GUEST_SYNC();', 'REX_GUEST_LWSYNC();') if i and old.split('\n')[i - 1].strip() == '// lwsync' else line
                           for i, line in enumerate(old.split('\n')))
        if tool.rewrite(before, False)[0] != old:
            bad.append(name + ': a finished tree is not brought up to date')
        os.environ['RENUT_LWSYNC_BEHIND_CAS'] = '0'
        if tool.rewrite(old, False)[0] != before:
            bad.append(name + ': the switch does not put a tree back')
        os.environ.pop('RENUT_LWSYNC_BEHIND_CAS')
    two = body(*CASES[0][1]) + body('lwsync', 'lwz', 'blr')
    if tool.rewrite(two, False)[1]['full'] != 1:
        bad.append('a store reaches into the next function')
    return bad


fails = check(SOURCE)
if not fails and '--mutants' in sys.argv:
    for what, old, new in (('a call passed over', "'bl', 'bla', ", "'bla', "), ('returns go on', "('goto ', 'return')", "('goto ',)"),
                           ('jumps away go on', "('goto ', 'return')", "('return',)"), ('no jumps followed', '[labels[t] for t in ops[n][2] if t in labels]', '[]'),
                           ('one kind only', "('stwcx.', 'stdcx.')", "('stwcx.',)"), ('no way back', "if undo:\n        strengthen(lines, False)", 'if False:\n        pass'),
                           ('a sync passed over', "('sync', 'bl',", "('bl',"), ('any distance', 'range(FAR + 1)', 'range(999)')):
        assert old in SOURCE, what
        found = check(SOURCE.replace(old, new))
        print(f'planted: {what}: {"found (" + found[0] + ")" if found else "NOT FOUND"}')
        if not found:
            fails.append('planted, not found: ' + what)
for f in fails:
    print('FAILED:', f)
print('guest_fences_test:', 'FAILED' if fails else f'ok ({len(CASES)} functions)')
sys.exit(1 if fails else 0)
