#!/usr/bin/env python3
"""Port 2554 (itsv1eds's watchdogs-nx, 2026-12-25, its tools/poll_loops.py; reworked 2026-12-30): the guest's loops that wait for
another thread by reading memory alone.

    while (*flag != 2) {}          (Watch Dogs: Havok's solver, each thread waits so for the others' part of an island)
    a lock taken with lwarx: look, compare, back to the look while somebody has it

On the 360, six hardware threads, such a loop costs nothing but heat. Here there are four cores, and Horizon never shares a core
between threads of one priority: threads that wait so can hold every core while the thread they wait for stands ready, and the game
stands still (Watch Dogs: main and three job threads at 100 %, the fifth at 0, until HOME was pressed). The codegen's spin_hint_yield
reaches only loops that say db16cyc; tools/spin_waits.py puts the loops of app/spin_waits.txt to sleep. This finds candidates for
that list, more shapes than its own --census (one word read, compared, back).

A loop is listed when nothing it does can end it but another thread: a way back to its first line over loads, comparisons and
register work only (no store, no call), each turn starting from the same registers. Kinds:
    word    one word read and compared: list its address alone (it sleeps on the word)
    poll    more than that: list it as "ADDRESS rest"
    lock    around lwarx / stwcx.: as poll. An atomic's own retry (back right after its stwcx.) is no wait and not listed
    hinted  it says db16cyc: it yields already (spin_hint_yield), nothing to do
    timed   it reads the clock: it may be a delay, which must not be made longer
A candidate, not a verdict: read the function. A walk that looks like a wait (a switch over values that cannot be) never turns twice.

    python tools/poll_loops.py --gen app/generated [--show]
"""
import argparse
import glob
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spin_waits  # noqa: E402

LABEL = re.compile(r'^loc_([0-9A-F]{8}):')
ASM = re.compile(r'^\s*// ([a-z][a-z0-9_]*)(\.?)([+-]?)(?:[ \t]+(.*?))?\s*$')
FUNC = re.compile(r'^DEFINE_REX_FUNC\((\w+)\)')
REG = re.compile(r'\b(r\d+|cr\d|ctr|lr|f\d+|v\d+)\b')
TARGET = re.compile(r'0x([0-9a-fA-F]{8})\s*$')
BRANCH = re.compile(r'^b(?:eq|ne|lt|le|gt|ge|so|ns|un|nu|dnz|dz)?$')

LOADS = set('lbz lhz lha lwz lwa ld lbzx lhzx lhax lwzx lwax ldx lwbrx lhbrx ldbrx lfs lfd lfsx lfdx'.split())
UPDATES = set('lbzu lhzu lhau lwzu ldu lbzux lhzux lwzux ldux lfsu lfdu lfsux lfdux'.split())  # (move their base on: never the same turn)
PLAIN = set('mr li lis addi addis add subf subfic neg and andc andi andis or ori oris orc xor xori xoris nor not nand eqv rlwinm rlwimi '
            'rldicl rldicr rldic rldimi rlwnm rotlwi rotldi clrlwi clrldi clrrwi slwi srwi sldi srdi slw srw sld srd sraw srawi srad sradi '
            'extsb extsh extsw cntlzw cntlzd mulli mullw addic addze addme adde subfe subfze subfme subfc addc mfcr mfocrf fmr mflr mftb '
            'mtctr'.split())
COMPARE = set('cmpw cmpwi cmplw cmplwi cmpd cmpdi cmpld cmpldi fcmpu fcmpo'.split())
FENCE = set('sync lwsync isync eieio nop ptesync dcbt dcbtst mfmsr mtmsrd mtmsree'.split())
HINT = set('db8cyc db10cyc db12cyc db16cyc cctpl cctpm cctph'.split())
ATOMIC = set('lwarx ldarx stwcx stdcx'.split())
RETURN = re.compile(r'^b(?:eq|ne|lt|le|gt|ge|so|ns)?lr$')
KNOWN = LOADS | PLAIN | COMPARE | FENCE | HINT | ATOMIC
LONGEST = 120  # guest instructions from the first line to the way back


class Ins:
    __slots__ = ('op', 'dot', 'arg', 'line', 'target', 'cond')

    def __init__(self, op, dot, arg, line):
        self.op, self.dot, self.arg, self.line = op, bool(dot), arg or '', line
        t = TARGET.search(self.arg) if BRANCH.match(op) else None
        self.target = t.group(1).upper() if t else None
        self.cond = op != 'b'

    def writes_reads(self):
        r = REG.findall(self.arg)
        if self.op in COMPARE:
            named = bool(r) and r[0].startswith('cr')
            return [r[0]] if named else ['cr0'], r[1:] if named else r
        if BRANCH.match(self.op) or RETURN.match(self.op):
            counts = 'dnz' in self.op or self.op == 'bdz'
            use = [x for x in r if x.startswith('cr')] or (['cr0'] if self.cond and self.op != 'blr' and not counts else [])
            return (['ctr'], use + ['ctr']) if counts else ([], use)
        if self.op in FENCE or self.op in HINT:
            return [], []
        if self.op in ('stwcx', 'stdcx'):
            return ['cr0'], r
        if self.op == 'mtctr':
            return ['ctr'], r
        writes, reads = r[:1], r[1:]
        if self.op in ('rlwimi', 'rldimi'):
            reads = reads + writes
        return writes + (['cr0'] if self.dot else []), reads


def functions(lines):
    """(name, [(labels in front, Ins), ...]) of each function of a generated file's lines, from the guest instructions in its comments.
    An Ins's line is its comment's, counted from 1: the index of the line under it."""
    name, body, pending = None, [], []
    for n, line in enumerate(lines, 1):
        m = FUNC.match(line)
        if m:
            name, body, pending = m.group(1), [], []
        elif name is None:
            continue
        elif line.startswith('}'):
            yield name, body
            name = None
        elif LABEL.match(line):
            pending.append(LABEL.match(line).group(1))
        else:
            m = ASM.match(line)
            if m:
                body.append((tuple(pending), Ins(m.group(1), m.group(2), m.group(4), n)))
                pending = []


def loops(body):
    """(kind, index of the first instruction, index of the way back, the loop's own indices) of each waiting loop of a function."""
    at = {label: k for k, (labels, _) in enumerate(body) for label in labels}
    found = []
    for j, (_, back) in enumerate(body):
        a = at.get(back.target)
        if a is None or a > j or j - a > LONGEST:
            continue

        def ways(k):
            x = body[k][1]
            out = [at[x.target]] if x.target in at else []
            if x.op not in ('b', 'blr', 'bctr'):
                out.append(k + 1)
            return [n for n in out if a <= n <= j]
        # The loop's own instructions: on a way from its first back to it. What lies between and leaves is not of it.
        reach, todo = {a}, [a]
        while todo:
            for n in ways(todo.pop()):
                if n not in reach:
                    reach.add(n)
                    todo.append(n)
        if j not in reach:
            continue
        own, grown = {j}, True
        while grown:
            more = {k for k in reach - own if any(n in own for n in ways(k))}
            own |= more
            grown = bool(more)
        if a not in own:
            continue
        own = sorted(own)
        part = [body[k][1] for k in own]
        if not all(x.op in KNOWN or RETURN.match(x.op) or (BRANCH.match(x.op) and x.target) for x in part):
            continue  # a store, a call, a trap, an update form, or something this does not know
        written = {r for x in part for r in x.writes_reads()[0]}
        seen, carried = set(), 'ctr' in written
        for x in part:
            writes, reads = x.writes_reads()
            carried = carried or any(r in written and r not in seen for r in reads)
            seen.update(writes)
        if carried:
            continue  # it counts, or walks along something: it ends by itself
        atomics = [x for x in part if x.op in ATOMIC]
        if not atomics and not any(x.op in LOADS for x in part):
            continue
        if atomics:
            before = [x for x in part if x.op not in FENCE and x.line < back.line]
            if before and before[-1].op in ('stwcx', 'stdcx'):
                continue  # the atomic's own retry
        hints = any(x.op in HINT or (x.op in ('or', 'mr') and re.fullmatch(r'(r\d+)(?:,\1){1,2}', x.arg.replace(' ', ''))) for x in part)
        found.append(('hinted' if hints else 'timed' if any(x.op == 'mftb' for x in part) else 'lock' if atomics else 'poll', a, j, own))
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gen', required=True)
    ap.add_argument('--show', action='store_true', help='with the guest code of each loop')
    a = ap.parse_args()
    paths = sorted(glob.glob(os.path.join(a.gen, '*_recomp.*.cpp')))
    if not paths:
        sys.exit('poll_loops: no generated code in ' + a.gen)
    count = {}
    for path in paths:
        text = open(path, encoding='utf-8', errors='replace').read().split('\n')
        for name, body in functions(text):
            for kind, first, back, own in loops(body):
                head = next(l for l in body[first][0] if l == body[back][1].target)
                if kind == 'poll':  # the shape spin_waits.py's first form takes?
                    label = next(i for i in range(body[first][1].line - 1, -1, -1) if text[i].startswith('loc_%s:' % head))
                    kind = 'word' if spin_waits.loop_at(text, label) else kind
                count[kind] = count.get(kind, 0) + 1
                print('%s%s  # %s, %d instructions, in %s (%s:%d)' % (head, ' rest' if kind in ('poll', 'lock') else '', kind, len(own), name,
                                                                    os.path.basename(path), body[first][1].line))
                if a.show:
                    for labels, x in (body[k] for k in own):
                        print('#     %s%s%s %s' % (''.join('loc_%s: ' % l for l in labels), x.op, '.' if x.dot else '', x.arg))
    print('# poll_loops: ' + (', '.join('%d %s' % (n, k) for k, n in sorted(count.items())) or 'none'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
