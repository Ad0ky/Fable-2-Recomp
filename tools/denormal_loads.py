#!/usr/bin/env python3
"""Port 2512 (nier-nx, LoLrD, 2026-12-30): a word that a game reads as a single and compares keeps its value in the Switch build's one
flush mode (CG-13, port 123).

Games put whole numbers where a float is expected: NieR's script machine stores the truth values 0 and 1 as integers, and its
conditional jump reads them with `lfs` and compares them with 0.0 (sub_821BDB68). The integer 1 read as a single is the smallest
denormal. The Xenon's scalar unit keeps denormals, so 1 is not 0; the one flush mode reads every denormal single as zero, so every
such test was false: the fight with one of NieR's bosses never went on (theirs, seen on a console; they gave the whole mode up).

So the loads whose value can reach one of these get the exact conversion that the generator's copied pairs have (a compare and a
jump that is never taken for a normal number):
    fcmpu / fcmpo, unless the other side is known to be a constant of normal size (nothing that small changes the answer),
    the choosing operand of fsel,
    with --stores also stfs and its kin, and the store keeps the value too. Not by default: the generator's fp_copy_pairs has the
        copies in one straight line, the compiler drops the two conversions of most others, and both forms cost a test there.
Moves, sign changes and fsel's results are followed, in a function's whole control flow; calls are not. What arithmetic makes of a
denormal is as before: that is what the mode is for. Builds that switch the mode (the PC) always read such words right; their
values do not change.

    X.f64 = double(REX_LOAD_D_F32(r3.u32, 8));    ->  temp.u32 = REX_LOAD_D_U32(r3.u32, 8);
                                                      X.f64 = rex::ppc::SingleToDoublePure(temp.u32);
    temp.f32 = float(X.f64);          (--stores)  ->  temp.u32 = rex::ppc::DoubleToSingleKept(X.f64);

The generator writes SingleToDoublePure with a register's own bits (fbN) only: with `temp` it is this step's mark, and a run first
takes the step before it back out. After ro_constants_cfg.py (the constants), before float_loads.py's second run (which gives the
loads and stores left their vector forms) and before the machine copies.
RENUT_DENORMAL_LOADS in the environment of post_codegen.py: 0: none (all plain, as before); stores: with the stores.

  python tools/denormal_loads.py --gen app/generated [--restore] [--stores] [--check]
"""
import argparse
import collections
import glob
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import leaf_dead_stores as lds  # noqa: E402  (the parser of the guest code and its C++ control flow)
from single_floats import COPIES, freg  # noqa: E402

LOADS = {'lfs', 'lfsx', 'lfsu', 'lfsux'}
STORES = {'stfs', 'stfsx', 'stfsu', 'stfsux'}
OTHER = -1                      # a value that no load of this function gave
F = r'(?:ctx\.)?(?:l+_)?f(\d+)'
T = r'(?:ctx\.)?temp'
# A load: with its own word, or the word in temp a line before
WHOLE = re.compile(r'^\t(%s)\.f64 = (?:double\((REX_LOAD(?:_D)?)_F32\((.*)\)\)|(REX_LOAD(?:_D)?)_F64ANY\((.*)\));(.*)$' % F)
IN_TEMP = re.compile(r'^\t(%s)\.f64 = (?:double\((%s)\.f32\)|rex::ppc::SingleToDoubleAnyMode\((%s)\.u32\));(.*)$' % (F, T, T))
PURE = re.compile(r'^\t%s\.f64 = rex::ppc::SingleToDoublePure\(' % F)
KEPT = re.compile(r'^\t(%s)\.f64 = rex::ppc::SingleToDoublePure\((%s)\.u32\);(.*)$' % (F, T))
# A store: its narrowed value in temp, or the vector form of float_loads.py
NARROW = re.compile(r'^\t(%s)\.(?:f32 = (?:float|rex::ppc::DoubleToSingleAnyMode)\((%s)\.f64\));(.*)$' % (T, F))
STORE_ANY = re.compile(r'^\t(REX_STORE(?:_D)?)_F32ANY(_C)?\((.*), (%s)\.f64\);(.*)$' % F)
KEPT_STORE = re.compile(r'^\t(%s)\.u32 = rex::ppc::DoubleToSingleKept\((%s)\.f64\);(.*)$' % (T, F))
CONSTANT = re.compile(r'REX_RO\w*\((?:REX_KA\()?0x[0-9A-Fa-f]+u?\)?, (?:REX_RO_TINY\d+\()?0x([0-9A-Fa-f]+)')
TEMP = re.compile(r'(?<![\w])temp\b')
DECLARED = re.compile(r'^\tPPCRegister (?:.*\W)?temp\{\}')
DECLARATION = re.compile(r'^\t(?:REX_FUNC_PROLOGUE\(\);|PPC\w*Register \w+\{\};)')


def restore(lines):
    """Every rewrite of an earlier run taken back (to the forms that are right in either mode; float_loads.py makes its own of them)."""
    n = 0
    for k, l in enumerate(lines):
        if 'SingleToDoublePure(' in l:
            m = KEPT.match(l)
            if m:
                lines[k] = '\t%s.f64 = rex::ppc::SingleToDoubleAnyMode(%s.u32);%s' % (m.group(1), m.group(3), m.group(4))
                n += 1
        elif 'DoubleToSingleKept(' in l:
            m = KEPT_STORE.match(l)
            if m:
                lines[k] = '\t%s.f32 = rex::ppc::DoubleToSingleAnyMode(%s.f64);%s' % (m.group(1), m.group(2), m.group(4))
                n += 1
    return n


def temp_free(body, k):
    """May line k use temp for itself: is temp written before it is read again?"""
    for l in body[k + 1:]:
        if TEMP.search(l):
            return bool(re.match(r'^\t%s\.\w+ = (?!.*%s\b)' % (T, T), l))
        if lds.LABEL.match(l):
            return True                 # (every instruction loads temp before it reads it)
    return True


def load_kind(chunk):
    """'plain', 'pure' or the bits of a constant, for the C++ lines of a load; None: no form this step knows."""
    c = CONSTANT.search('\n'.join(chunk))
    if c:
        return int(c.group(1), 16) & 0xFFFFFFFF
    if any(PURE.match(l) for l in chunk):
        return 'pure'
    return 'plain' if any(WHOLE.match(l) or IN_TEMP.match(l) for l in chunk) else None


def normal_constant(kinds, sites):
    """Is the value surely a constant that no denormal can be equal to or pass (a normal number, an infinity)?"""
    return bool(sites) and all(s != OTHER and isinstance(kinds[s], int) and
                               0x00800000 <= (kinds[s] & 0x7FFFFFFF) <= 0x7F800000 for s in sites)


def wanted(body, stores=False):
    """(guest instruction -> its lines' numbers, the loads and the stores that have to keep the value) of one function; None: its
    text and its control flow do not fit together (never seen)."""
    nodes = lds.parse_function(body)
    guest, chunks = [], []
    for k, line in enumerate(body):
        m = lds.COMMENT.match(line)
        if m:
            guest.append((m.group(1).rstrip('.'), [o.strip() for o in m.group(2).split(',')] if m.group(2).strip() else [], m.group(1), m.group(2)))
            chunks.append([])
        elif guest and not lds.LABEL.match(line):
            chunks[-1].append(k)
    if len(guest) != len(nodes):
        return None
    kinds = {n: load_kind([body[k] for k in chunks[n]]) for n, g in enumerate(guest) if g[0] in LOADS}
    unknown = frozenset([OTHER])

    def after(state, n):
        mn, ops, whole, text = guest[n]
        node = nodes[n]
        if node.call or node.use == lds.ALL:
            return (unknown,) * 14 + state[14:]     # f14 to f31 come back as they were
        written, read = lds.defuse(whole, text)
        out = list(state)
        handed = (node.use & ~read) >> 32 & 0xFFFFFFFF   # taken by reference by a hook in the middle: it may write them
        while handed:
            bit = (handed & -handed).bit_length() - 1
            out[bit] = out[bit] | unknown
            handed &= handed - 1
        dest = freg(ops[0]) if ops else None
        if dest is None or not (written >> 32) >> dest & 1:
            return tuple(out)
        if mn in LOADS:
            out[dest] = frozenset([n]) if kinds[n] is not None else unknown
        elif mn in COPIES and len(ops) >= 2 and freg(ops[1]) is not None:
            out[dest] = state[freg(ops[1])]
        elif mn == 'fsel' and len(ops) == 4 and None not in (freg(ops[2]), freg(ops[3])):
            out[dest] = state[freg(ops[2])] | state[freg(ops[3])]
        else:
            out[dest] = unknown
        return tuple(out)

    states = [None] * len(nodes)
    states[0] = (unknown,) * 32
    work = [0]
    while work:
        n = work.pop()
        out = after(states[n], n)
        for s in nodes[n].succ:
            new = out if states[s] is None else tuple(a if a is b else a | b for a, b in zip(states[s], out))
            if new != states[s]:
                states[s] = new
                work.append(s)
    exact, keep = set(), set()
    for n, (mn, ops, _, _) in enumerate(guest):
        if states[n] is None:
            continue                    # nothing gets here
        if mn in ('fcmpu', 'fcmpo') and len(ops) == 3:
            a, b = (states[n][freg(o)] for o in ops[1:])
            exact |= (set() if normal_constant(kinds, b) else a) | (set() if normal_constant(kinds, a) else b)
        elif mn == 'fsel' and len(ops) == 4:
            exact |= states[n][freg(ops[1])]
        elif stores and mn in STORES and ops:
            sites = {s for s in states[n][freg(ops[0])] if s != OTHER and not isinstance(kinds[s], int)}
            if sites and any(NARROW.match(body[k]) or STORE_ANY.match(body[k]) for k in chunks[n]):
                keep.add(n)
                exact |= sites
    return chunks, {s for s in exact if s != OTHER and kinds[s] == 'plain'}, keep


def rewrite(lines, stores=False, counts=None):
    """The file's lines with the loads and stores rewritten (every earlier rewrite is taken back first)."""
    counts = counts if counts is not None else collections.Counter()
    counts['before'] += restore(lines)
    out, i = [], 0
    while i < len(lines):
        if not lds.HEAD.match(lines[i]):
            out.append(lines[i])
            i += 1
            continue
        j = i + 1
        while j < len(lines) and lines[j] != '}':
            j += 1
        body = lines[i + 1:j]
        out.append(lines[i])
        i = j
        if not any(l.startswith('\t// lfs') for l in body):
            out += body
            continue
        found = wanted(body, stores)
        if found is None:
            counts['not understood'] += 1
            out += body
            continue
        chunks, exact, keep = found
        new, uses_temp = {}, False
        for n in exact:
            for k in chunks[n]:
                m = WHOLE.match(body[k])
                if m and not temp_free(body, k):
                    counts['temp in use'] += 1
                    break
                if m:
                    macro, args = (m.group(3), m.group(4)) if m.group(3) else (m.group(5), m.group(6))
                    new[k] = ['\ttemp.u32 = %s_U32(%s);' % (macro, args),
                              '\t%s.f64 = rex::ppc::SingleToDoublePure(temp.u32);%s' % (m.group(1), m.group(7))]
                    uses_temp = True
                else:
                    m = IN_TEMP.match(body[k])
                    if m:
                        new[k] = ['\t%s.f64 = rex::ppc::SingleToDoublePure(%s.u32);%s' % (m.group(1), m.group(3) or m.group(4), m.group(5))]
                if m:
                    counts['loads'] += 1
                    break
        for n in keep:
            for k in chunks[n]:
                m = NARROW.match(body[k])
                if m:
                    new[k] = ['\t%s.u32 = rex::ppc::DoubleToSingleKept(%s.f64);%s' % (m.group(1), m.group(2), m.group(4))]
                else:
                    m = STORE_ANY.match(body[k])
                    if m and not temp_free(body, k):
                        counts['temp in use'] += 1
                        break
                    if m:
                        new[k] = ['\ttemp.u32 = rex::ppc::DoubleToSingleKept(%s.f64);' % m.group(4),
                                  '\t%s_U32%s(%s, temp.u32);%s' % (m.group(1), m.group(2) or '', m.group(3), m.group(6))]
                        uses_temp = True
                if m:
                    counts['stores'] += 1
                    break
        at = None
        if uses_temp and not any(DECLARED.match(l) for l in body):
            at = -1                     # an earlier step has taken the declaration of an unused temp away
            for k, l in enumerate(body):
                if lds.COMMENT.match(l):
                    break
                if DECLARATION.match(l):
                    at = k
            if at < 0:
                out.append('\tPPCRegister temp{};')
        for k, l in enumerate(body):
            out += new.get(k, [l])
            if k == at:
                out.append('\tPPCRegister temp{};')
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--gen', required=True)
    ap.add_argument('--restore', action='store_true')
    ap.add_argument('--stores', action='store_true')
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    files = sorted(glob.glob(os.path.join(a.gen, '*_recomp.*.cpp')))
    if not files:
        sys.exit('ERROR (post-codegen patch): denormal_loads: no *_recomp.*.cpp in %s' % a.gen)
    counts = collections.Counter()
    for path in files:
        original = open(path, encoding='utf-8').read()
        lines = original.split('\n')
        if a.restore:
            counts['before'] += restore(lines)
        else:
            lines = rewrite(lines, a.stores, counts)
        text = '\n'.join(lines)
        if text != original:
            counts['files'] += 1
            if not a.check:
                open(path, 'w', encoding='utf-8', newline='\n').write(text)
    if a.restore:
        print('denormal_loads: %d places taken back in %d files' % (counts['before'], counts['files']))
        return
    print('denormal_loads%s: %d loads and %d stores keep a word that is no normal single (%d were in that form before this run; %d '
          'files changed%s)' % (' (check only)' if a.check else '', counts['loads'], counts['stores'], counts['before'], counts['files'],
                                ''.join('; %d %s' % (counts[k], what) for k, what in (('not understood', 'functions NOT UNDERSTOOD'),
                                        ('temp in use', 'places left, temp in use')) if counts[k])))


if __name__ == '__main__':
    main()
