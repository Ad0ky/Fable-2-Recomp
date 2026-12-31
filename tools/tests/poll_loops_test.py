#!/usr/bin/env python3
"""Port 2554 (after itsv1eds's watchdogs-nx, 2026-12-25): tools/poll_loops.py on made-up generated code (which loops wait for another
thread, which end by themselves), the third form of app/spin_waits.txt ("ADDRESS rest", tools/spin_waits.py: the wait's own way back
alone, the hot copies, taken back byte for byte), and, with clang++, the rule of RexPollTurn (rex/ppc/spin_wait.h PollTurns).

    python tools/tests/poll_loops_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import poll_loops  # noqa: E402
import spin_waits  # noqa: E402


def code(*instructions):
    """Guest instructions as the generator writes them: the comment, then a statement; 'X:' a label, a branch a goto."""
    out = []
    for t in instructions:
        if t.endswith(':'):
            out.append('loc_%s:' % t[:-1])
            continue
        out.append('\t// ' + t)
        op, _, arg = t.partition(' ')
        if poll_loops.BRANCH.match(op.rstrip('.+-')):
            target = arg[-8:].upper()
            out.append('\tgoto loc_%s;' % target if op == 'b' else '\tif (%scr6.eq) goto loc_%s;' % ('' if op == 'beq' else '!', target))
        elif op == 'lwz':
            reg, at = arg.split(',')
            out.append('\t%s.u64 = REX_LOAD_D_U32(%s.u32, %s);' % (reg, at[at.index('(') + 1:-1], at[:at.index('(')]))
        elif op == 'cmpwi':
            out.append('\tcr6.compare<int32_t>(%s.s32, %s, xer);' % tuple(arg.split(',')[1:]))
        elif op != 'nop':
            out.append('\tstatement(%d);' % len(out))
    return '\n'.join(out) + '\n'


def function(address, *instructions):
    return 'DEFINE_REX_FUNC(sub_%s) {\n\tREX_FUNC_PROLOGUE();\n%s}\n' % (address, code(*instructions))


# first line of the loop -> (kind or None for none listed, its code)
CASES = {
    '82000010': ('word', ['82000010:', 'lwz r11,32(r31)', 'cmpwi cr6,r11,0', 'beq cr6,0x82000010']),
    '82000110': ('poll', ['82000110:', 'lwz r11,0(r31)', 'lwz r10,4(r31)', 'cmpwi cr6,r11,0', 'cmpw cr5,r11,r10', 'bne cr5,0x82000110']),
    # a lock looked at until it is free; the stwcx.'s own way back (to the lwarx) is no wait
    '82000210': ('lock', ['82000210:', 'lwarx r11,0,r3', 'cmpwi cr6,r11,0', 'bne cr6,0x82000210', 'stwcx. r4,0,r3', 'bne 0x82000210']),
    '82000310': (None, ['82000310:', 'mfmsr r9', 'mtmsrd r13,1', 'lwarx r11,0,r3', 'addi r11,r11,1', 'stwcx. r11,0,r3', 'mtmsrd r9,1', 'bne 0x82000310']),
    '82000410': ('hinted', ['82000410:', 'db16cyc', 'lwz r11,0(r31)', 'cmpwi cr6,r11,0', 'beq cr6,0x82000410']),
    '82000510': ('timed', ['82000510:', 'mftb r11,268', 'lwz r10,0(r31)', 'cmpw cr6,r11,r10', 'blt cr6,0x82000510']),
    # counts, walks, stores, calls, a trap, a count register: each ends by itself or does something
    '82000610': (None, ['82000610:', 'lwz r11,0(r31)', 'addi r9,r9,1', 'cmpwi cr6,r11,0', 'beq cr6,0x82000610']),
    '82000710': (None, ['82000710:', 'lwz r31,0(r31)', 'cmpwi cr6,r31,0', 'bne cr6,0x82000710']),
    '82000810': (None, ['82000810:', 'lwz r11,0(r31)', 'stw r11,4(r31)', 'cmpwi cr6,r11,0', 'beq cr6,0x82000810']),
    '82000910': (None, ['82000910:', 'lwz r11,0(r31)', 'bl 0x82000010', 'cmpwi cr6,r11,0', 'beq cr6,0x82000910']),
    '82000A10': (None, ['82000A10:', 'lbzu r11,1(r31)', 'cmpwi cr6,r11,0', 'bne cr6,0x82000a10']),
    '82000B10': (None, ['82000B10:', 'lwz r11,0(r31)', 'bdnz 0x82000b10']),
    '82000C10': (None, ['82000C10:', 'mr r11,r10', 'cmpwi cr6,r11,0', 'beq cr6,0x82000c10']),  # (reads nothing: it never ends)
    # two looks on different ways; what leaves (a store there) is not of the loop
    '82000D10': ('poll', ['82000D10:', 'lwz r11,80(r29)', 'cmpwi cr6,r11,3', 'bgt cr6,0x82000d30', 'stw r11,0(r5)', 'b 0x82000d40', '82000D30:',
                          'lwz r10,4(r29)', 'cmpwi cr6,r10,0', 'beq cr6,0x82000d10', '82000D40:', 'blr']),
    '82000E10': (None, ['82000E10:', 'lwz r11,0(r31)', 'mystery r11,r12', 'cmpwi cr6,r11,0', 'beq cr6,0x82000e10']),
}
# A state machine: the look at its state is a wait, the other jumps back to it are not.
MACHINE = function('82001000', '82001010:', 'lwz r11,80(r31)', 'cmpwi cr6,r11,14', 'beq cr6,0x82001030', 'cmpwi cr6,r11,15', 'bne cr6,0x82001010',
                   'stw r11,4(r31)', 'b 0x82001010', '82001030:', 'stw r11,8(r31)', 'beq cr6,0x82001010', 'b 0x82001010')


def hot(text, name):
    """A hot copy's bodies: without the guest's instructions, with the reference body the guard runs."""
    lines = [l for l in text.split('\n') if not l.startswith('\t// ')]
    return '\n'.join(['static void %s_%s(PPCContext& ctx, uint8_t* base) {' % (kind, name) + '\n' + '\n'.join(lines[1:]) for kind in ('o', 'f')])


def read(p):
    return open(p, encoding='utf-8', newline='').read()


def tool(gen, lst, *args):
    r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'spin_waits.py'), '--gen', gen, '--list', lst, *args], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return r.stdout


def main():
    text = '#include "x_pch.h"\n\n' + ''.join(function(a[:-2] + '00', *c) for a, (_, c) in CASES.items()) + MACHINE
    with tempfile.TemporaryDirectory() as tmp:
        gen = os.path.join(tmp, 'generated')
        os.makedirs(os.path.join(gen, 'hot'))
        cpp, copy, odd, pch, lst = (os.path.join(gen, n) for n in ('x_recomp.0.cpp', 'hot/n_82001000.h', 'hot/n_82000110.h', 'x_pch.h', 'list'))
        broken = hot(function('82000100', *CASES['82000110'][1]), 'sub_82000100').replace('\tif (!cr6.eq) goto loc_82000110;\n', '')
        first = {cpp: text, copy: hot(MACHINE, 'sub_82001000'), odd: broken, pch: '#pragma once\n'}
        for p, t in first.items():
            open(p, 'w', encoding='utf-8', newline='').write(t)

        r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'poll_loops.py'), '--gen', gen, '--show'], capture_output=True, text=True)
        assert r.returncode == 0, r.stderr
        listed = {l[:8]: l.split('# ')[1].split(',')[0] for l in r.stdout.split('\n') if l[:2] == '82'}
        want = {a: k for a, (k, _) in CASES.items() if k}
        want['82001010'] = 'poll'
        assert listed == want, (listed, want)
        rests = {l[:8] for l in r.stdout.split('\n') if ' rest  #' in l}
        assert rests == {a for a, k in want.items() if k in ('poll', 'lock')}, rests

        # What --census takes and what this calls a word are the same loops.
        census = tool(gen, lst, '--census')
        assert '1 polling loops' in census and '82000010' in census, census

        open(lst, 'w').write('82001010 rest  # the state\n0x82000210 REST\n82000110 rest\n82000410 rest\n82000610 rest\n82000010\n')
        out = tool(gen, lst)
        assert '4 of 6 listed loops' in out and 'rest (3)' in out and 'left alone: 82000410 82000610' in out, out
        a = read(cpp)
        assert a.count('if (!cr6.eq) { RexPollTurn(0x82001010u); goto loc_82001010; }') == 1 and a.count('RexPollTurn(0x82001010u)') == 1, a
        # (the lock's look alone: not the way back behind its stwcx.)
        assert a.count('RexPollTurn(0x82000210u)') == 1 and a.index('RexPollTurn(0x82000210u)') < a.index('// stwcx. r4,0,r3'), a
        assert a.count('RexPollTurn(') == 3 and a.count('RexWaitWhileSame(') == 1, a
        h = read(copy)
        assert h.count('RexPollTurn(') == 1 and h.index('RexPollTurn(') > h.index('f_sub_82001000'), "the copy, not the guard's body"
        assert read(odd) == broken, 'a copy with other jumps than the function stays'
        assert '#include <rex/ppc/spin_wait.h>' in read(pch)
        again = {p: read(p) for p in first}
        tool(gen, lst)
        assert all(read(p) == t for p, t in again.items()), 'twice is once'
        # The list shorter, then empty, then --restore: what goes comes back byte for byte.
        open(lst, 'w').write('82000110 rest\n')
        tool(gen, lst)
        assert read(cpp).count('RexPollTurn(') == 1 and read(copy) == first[copy]
        open(lst, 'w').write('# none\n')
        tool(gen, lst)
        assert all(read(p) == t for p, t in first.items()), 'an empty list takes it all back'
        open(lst, 'w').write('82001010 rest\n')
        tool(gen, lst)
        tool(gen, lst, '--restore')
        assert all(read(p) == t for p, t in first.items()), 'restored byte for byte'

        clang = shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
        if not os.path.exists(clang):
            print('poll_loops_test: OK (no clang++: the rule left out)')
            return 0
        open(os.path.join(tmp, 't.cpp'), 'w', newline='\n').write('''
#include <rex/ppc/spin_wait.h>
using rex::ppc::PollTurns;
constexpr uint64_t kGap = 95, kSpin = 380;
constexpr bool Check() {
  PollTurns t;
  uint64_t now = 1'000'000;
  if (t.Turn(0x82000010u, now, kGap, kSpin)) return false;  // the first look of a thread's life
  int looks = 0;
  while (!t.Turn(0x82000010u, now += 10, kGap, kSpin)) ++looks;
  if (looks != 37 || now != 1'000'380) return false;        // looks for 380 ticks, rests from then on
  now += 5000;                                              // a rest far longer than the gap ...
  t.Rested(now);
  if (!t.Turn(0x82000010u, now += 10, kGap, kSpin)) return false;  // ... is still the same wait
  if (t.Tell(1'000'000) || !t.Tell(1000) || t.Tell(1000)) return false;  // said once a wait
  if (t.Turn(0x82000020u, now += 10, kGap, kSpin)) return false;   // another loop: looks first
  if (t.Turn(0x82000020u, now += kGap + 1, kGap, kSpin)) return false;
  if (t.from != now || t.told) return false;                       // the same loop after other work: a new wait
  PollTurns none;
  return none.Turn(0x82000010u, now, kGap, 0) && !none.Tell(1);    // no looking: rests at once
}
static_assert(Check());
int main() {}
''')
        r = subprocess.run([clang, '-std=c++20', '-fsyntax-only', '-I', os.path.join(ROOT, 'sdk', 'include'), os.path.join(tmp, 't.cpp')],
                           capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[:2000]
    print('poll_loops_test: OK')
    return 0


if __name__ == '__main__':
    sys.exit(main())
