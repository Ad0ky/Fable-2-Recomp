#!/usr/bin/env python3
"""Port 1240 (2026-12-26): every register a machine copy changes is in the context again at each of its returns.

kanelynch-nx (iqbalriz) met a copy (its sub_82309D78) that returned another r3 than the original: the value it had put in its C++ local
was not written back, and the caller got a callee's. The PC's guard found it only because that function was reached; the Switch has no
guard. This reads the generated copies (app/generated/hot/n_*.h) and checks it for all of them, on every path, without running anything:
a forward data flow over the text of each root copy, a register being either in its local only (after an assignment, or a call of a
member that takes it by reference and assigns it) or in the context too (after `ctx.r = l_r` or `l_r = ctx.r`). At a return only the
registers the guard does not compare (the copy's own kSkip) may be in their local only, and r1 and r13 (they come back to the value they
had). Port 1291's rule 602g (tools/batch9/p602.py) leaves a store out where the context has the value already, often because a member of
the copy has stored it: so a member is followed too (tabletennis-nx, 2026-12-28; before, every register a member assigns counted as
lost behind it, and 175 of Table Tennis' 1,313 copies were named). For each register it takes by reference under its own name: is it in
the context at the member's returns, when it was so on entry and when it was not? Beautiful Katamari: 1,588 copies, 0 (kanelynch-nx's own
extra pass, inline_save_rest.py, which is not in the base, is the suspect there).

Port 2105 (pgr3-nx, 2026-12-29: 16 of its 1,374 copies named, all of them right): a store straight to the context (ctx.r7.u64 = .., by the
function or by a member) is the guest's own value, so it counts as stored; where batch 9 joined two branches (`if ((t5_0) | (..)) { if (t5_0)
{ .. goto` ), what was worked out behind the first one is not on its way out; and a copy that is still named is looked at again with what each
real call surely writes (a register the called function writes on every way through is in the context behind it: batch 9's i5312 leaves the
store in front out). That second look reads the whole program (about 15 s) and is made only for copies that are named.

Port 2118 (banjo-nx, 2026-12-29, two of its 542 copies named, both right): a register's value kept in front of a joined branch and put back on its way out
(`t9__0_l_f1 = l_f1; .. else if (t9__0) { l_f1 = t9__0_l_f1; goto`) is in the context when it was there at the first and nothing has written the context's since;
and idea 5531's own copy of a register a member only reads (`n_v77 = l_v77; .. l_v77 = n_v77;`) changes nothing. The halves of an if / else are read each for itself.
So are right: one value to both places (`ctx.r3 = V; l_r3 = V;`), an assignment in a comment, and, in the second look, a register that a member stores into the context
itself on every way through (`f_X(ctx, base, s)`: it was handed the context, not the register), and one that a call behind its last assignment may have written, a call's results
aside: compiled code reads no such register behind a call, and batch 9's 5313 leaves the store out for that (pgr4-nx: 5 of its 13,277 copies; the one still named,
823ED640, has a constant moved behind a loop whose last call left the guest's r3 in the context: read by hand, right).

  python tools/copy_writeback_check.py [--hot app/generated/hot] [--show N]        exit 1 when a copy leaves a register behind
"""
import argparse
import glob
import os
import re
import sys
from concurrent.futures import ProcessPoolExecutor
FN = re.compile(r'^(?:\[\[[^\]]*\]\] |BANJO_HOT_\w+ |static |inline )*(?:static )?(?:inline )?void f_(\w+)\((.*)\) \{$')
STOP = re.compile(r'(?:else )?if \(s\.(?:Stopped|Open)\(\)\) return(?:;|(?=\)))|\bif \(!(?:[\w:]*::)?detail::StoreWords\w*\(base, s, [^;{}]*\)\) return;')      # (a store of the hand natives says no when the guard has stopped)
# (port 2096, rr6-nx: handed to a macro, REX_SKIP_STRCPY(.., if (s.Stopped()) return))
LAB = re.compile(r'^(\w+):')
TOK = re.compile(r'ctx\.(?P<so>\w+)(?:\.u64)? = (?:l_(?P=so)(?:\.u64)?;|x_(?P=so)_;|REX_FRAME_ARG\()'                    # store out
                 r'|l_(?P<si>\w+) = ctx\.(?P=si);'                    # load back
                 r'|\bf_(?P<call>\w+)\(ctx, base, s(?P<args>[^()]*)\)'
                 r'|\bl_(?P<asg>\w+?)(?:\.\w+(?:\[[^\]]*\])?)? (?:[-+|&^]|<<|>>)?=(?!=)'
                 r'|\bgoto (?P<goto>\w+);|\breturn\b[^;]*;|simde_mm_store_\w+\((?:\([^()]*\))?l_(?P<vst>\w+)\.'
                 r'|\bl_(?P<cmp>c?r?\w+)\.compare'
                 r'|\bctx\.(?P<cw>[rfv]\d+)(?:\.\w+(?:\[[^\]]*\])?)? (?:[-+|&^]|<<|>>)?=(?!=)')
REAL = re.compile(r'(?<![\w.])(?:(__imp__)?sub_([0-9A-F]{8})\)?\(ctx, base\)|REX_CALL_INDIRECT_FUNC_AT\w*\()')      # a real call (REX_TINY(sub_X)(ctx, base) too)
JDEF = re.compile(r'^\t(t\d+_{1,2}\d+) = ')                                                # batch 9's joined branches: the first one's condition ..
JUSE = re.compile(r'^\tif \(\((t5_\d+)\) \| .*?\{ if \(\1\) \{ (?P<arm>[^{}]*)goto (?P<to>\w+); \} ')      # .. and its way out
JELSE = re.compile(r'\} else if \((?P<t>t\d+_{1,2}\d+)\) \{ (?P<arm>[^{}]*)goto (?P<to>\w+); \}')      # the same behind a call through a class table: the way out is its second branch
KEEP = re.compile(r'\b(?P<t>t\d+_{1,2}\d+_l_(?P<r>\w+)) = l_(?P=r);'); BACK = re.compile(r'\bl_(?P<r>\w+) = (?P<t>t\d+_{1,2}\d+_l_(?P=r));')      # a register's value kept for such a way out, and back
ARM = re.compile(r'\} else\b|\bif \('); BRACE = re.compile(r'[{}]'); HALF = re.compile(r'(?:\)|\]\]|\belse)\s*$')
TWICE = re.compile(r'\bctx\.(?P<r>\w+) = (?P<v>\w+); l_(?P=r) = (?P=v);')      # one value to both places (idea 5562's call through a class table): the local is what the context is
SHADOW = re.compile(r'^\s*PPC\w+ n_(\w+) = l_(?P<r>\w+);')      # idea 5531: a member works on its own copy of a register and hands it back
SURE = {}      # function -> registers it surely writes (the second look)
WCOPY = []     # .. and batch 9's w.py, which says the same of a copy's own members
COMMENT = re.compile(r'^\s*//')
KSKIP = re.compile(r'RegSkip kSkip = \{0x(\w+?)u, 0x(\w+?)u, \{0x(\w+?)ull, 0x(\w+?)ull\}, 0x(\w+?)u, (true|false), (true|false)\}')
def parse(path):
    s = open(path, encoding='utf-8', errors='replace').read(); L = s.split('\n'); fns = {}; i = 0
    while i < len(L):
        m = FN.match(L[i])
        if m:
            j = i + 1
            while j < len(L) and L[j] != '}': j += 1
            k = m.group(1)
            while k in fns: k += '#'      # (port 2118: a second version of the member, batch 10's idea 1832; which one a call means, its arguments' number says)
            fns[k] = (m.group(2), i + 1, quiet_shadows(['' if COMMENT.match(l) else TWICE.sub(r'ctx.\g<r> = \g<v>; l_\g<r> = ctx.\g<r>;', l) for l in L[i + 1:j]])); i = j
        i += 1
    m = KSKIP.search(s); sk = set()
    if m:
        g, f, v0, v1, cr = (int(m.group(k), 16) for k in range(1, 6))
        sk = {'r%d' % n for n in range(32) if g >> n & 1} | {'f%d' % n for n in range(32) if f >> n & 1}
        sk |= {'v%d' % n for n in range(128) if (v0 | v1 << 64) >> n & 1} | {'cr%d' % n for n in range(8) if cr >> n & 1}
        if m.group(6) == 'true': sk.add('ctr')
        if m.group(7) == 'true': sk.add('xer')
    return s, fns, sk
def closed(l):
    """every bracket of the line's blocks opens and closes on it (not `} else {` of a longer one)"""
    n = 0
    for c in BRACE.findall(l):
        n += 1 if c == '{' else -1
        if n < 0: return False
    return n == 0


def quiet_shadows(b):
    """the lines without `l_X = n_X;` where neither has changed since `n_X = l_X;` at the member's head (port 2118: idea 5531's copy of a register that is only read)"""
    for r in {m.group('r') for l in b if (m := SHADOW.match(l)) and m.group(1) == m.group('r')}:
        n = r'(?<![\w.])[nl]_%s' % r; text = '\n'.join(l for l in b if not SHADOW.match(l) or SHADOW.match(l).group('r') != r).replace('l_%s = n_%s;' % (r, r), '')
        changed = n + r'(?:\.\w+(?:\[[^\]]*\])?)?\s*(?:[-+*/|&^]|<<|>>)?=(?!=)|' + n + r'\.compare|simde_mm_store_\w+\((?:\([^()]*\))?' + n[len(r'(?<![\w.])'):] + r'\b|&' + n + r'\b|(?:\+\+|--)' + n + r'\b|\w\(ctx, base[^;]*' + n + r'\s*[,)]'
        if not re.search(changed, text): b = [l.replace('l_%s = n_%s;' % (r, r), '') for l in b]
    return b


def one(path, sure=None):
    if sure is not None: SURE.clear(); SURE.update(sure)
    s, fns, skip = parse(path); root = 'sub_' + os.path.basename(path)[2:-2]; bad = []
    if root not in fns: return path, ['no root'], 0
    refs = {f: re.findall(r'& ?(?:__restrict )?l_(\w+)', a) for f, (a, _, _) in fns.items()}
    # (by their places in the whole list: an argument may be l_, t_ or m_ (a member's own r1) or the context's own register, ctx.r4)
    place = {f: [(m.group(1) if (m := re.search(r'& ?(?:__restrict )?l_(\w+)$', p.strip())) else None) for p in a.split(',')[3:]] for f, (a, _, _) in fns.items()}
    def callee(t):
        c = t.group('call'); V = [c]
        while V[-1] + '#' in fns: V.append(V[-1] + '#')
        n = t.group('args').count(','); return min(V, key=lambda v: abs(len(place.get(v, ())) - n)) if len(V) > 1 else c
    pairs = lambda t: [(p, a.strip()) for p, a in zip(place[callee(t)], t.group('args').split(',')[1:]) if p]
    asg = {f: set() for f in fns}
    for f, (_, _, b) in fns.items():
        for l in b:
            for t in TOK.finditer(l):
                x = t.group('asg') or t.group('vst') or t.group('cmp') or t.group('si')
                if x: asg[f].add(x)
    ch = True
    while ch:
        ch = False
        for f, (_, _, b) in fns.items():
            for l in b:
                for t in TOK.finditer(l):
                    c = t.group('call') and callee(t)
                    if c in refs and refs[c]:
                        new = {a[2:] for p, a in pairs(t) if p in asg[c] and a.startswith('l_')} - asg[f]
                        if new: asg[f] |= new; ch = True
    memo = {}; through = {}      # through: what a member stores into the context itself on every way (it takes the context, not the register: `f_X(ctx, base, s)`)
    if SURE and WCOPY:
        w = WCOPY[0]; mask = lambda S: sum(w._RB[x] for x in S)
        try: through = {k: frozenset(x for x in w._RN if v & w._RB[x]) for k, v in w.must_write(w.functions(s), lambda c, k: mask(SURE.get(c, ()))).items()}
        except w.Unsupported: pass

    def member(c):
        """(lost at a return when all was in the context on entry, lost when nothing was)"""
        if c not in memo:
            memo[c] = (set(refs[c]), set(refs[c]))  # (a member that calls itself: nothing is known)
            memo[c] = (walk(c, frozenset())[0], walk(c, frozenset(refs[c]))[0])
        return memo[c]

    def walk(name, first):
        """(what is in its local only at some return, [(line, registers, text)], returns seen) of one function of the copy"""
        _, at0, b = fns[name]; found = []; rets = 0; gone = set()
        own = set(refs[name]) | {x for l in b for x in re.findall(r'^\s*PPC\w+ l_(\w+)\b', l)}
        lab = {LAB.match(l.strip()).group(1): i for i, l in enumerate(b) if LAB.match(l.strip()) and not l.strip().startswith('default')}
        temps = {m.group('t'): m.group('r') for l in b for m in KEEP.finditer(l)}
        ins = [None] * (len(b) + 1); ins[0] = frozenset(first) | {'~' + t for t in temps}; work = [0]; snap = {}
        use = {m.group(1): i for i, l in enumerate(b) if (m := JUSE.match(l) or JELSE.search(l))}; between = {}
        for i, l in enumerate(b):
            if (m := JDEF.match(l)) and m.group(1) in use:
                Q = b[i + 1:use[m.group(1)]]; w = {x for q in Q for t in TOK.finditer(q) if (x := t.group('cw') or t.group('so'))}
                between[m.group(1)] = between.get(m.group(1), set()) | w & own | {'~' + t for t, r in temps.items() if r in w or any('(ctx, base' in q for q in Q)}
        while work:
            i = work.pop()
            if i >= len(b):
                if i == len(b) and ins[i]: gone |= {r for r in ins[i] if r[0] != '~'}
                continue
            cur = set(ins[i]); l = STOP.sub('', b[i]); out = []; term = False
            cond = bool(re.match(r'\s*(?:if \(|case |default|\} else|switch)', l))
            j = JUSE.match(l)
            if j and j.group(1) in snap:      # the first branch's way out: as it was at its condition, but what went to the context since
                away = snap[j.group(1)] | between[j.group(1)]
                for t in TOK.finditer(re.sub(r'\bl_(\w+) = t5_\d+_l_\1;', '', j.group('arm'))):      # (its old value back in the local: as at the condition)
                    x = t.group('so') or t.group('si') or t.group('cw')
                    away = away - {x} if x else away | {t.group('asg') or t.group('vst') or t.group('cmp')} - {None}
                out.append((lab.get(j.group('to')), frozenset(away))); l = l[j.end():]
            # Port 2118: a kept value is in the context as long as the register was at that point and nothing has written the context's since ('~name' in the state: it is not)
            if (e := JELSE.search(l)):
                away = set(snap[e.group('t')] | between[e.group('t')]) if e.group('t') in snap else set(ins[i])
                arm = e.group('arm'); parts = [*BACK.finditer(arm), *TOK.finditer(BACK.sub(lambda m: ' ' * len(m.group(0)), arm))]
                for t in sorted(parts, key=lambda m: m.start()):
                    if t.re is BACK: away = away | {t.group('r')} if '~' + t.group('t') in away else away - {t.group('r')}
                    elif (x := t.group('so') or t.group('si') or t.group('cw')): away.discard(x)
                    elif (x := t.group('asg') or t.group('vst') or t.group('cmp')): away.add(x)
                out.append((lab.get(e.group('to')), frozenset(away))); l = l[:e.start()] + '} ' + l[e.end():]
            calls = [(m.start(), '*' if not m.group(2) else m.group(2) if m.group(1) or 'h' + m.group(2) not in SURE else 'h' + m.group(2)) for m in REAL.finditer(l)] if SURE else []
            arms = ARM.search(l) and closed(l); stack = []; pend = {}; dead = False      # port 2118: the halves of `if (..) { .. } else { .. }` each for itself
            for t in (sorted([*TOK.finditer(l), *BRACE.finditer(l)], key=lambda m: m.start()) if arms else TOK.finditer(l)):
                g = t.group(0)
                if t.re is BRACE:
                    while calls and calls[0][0] < t.start(): cur -= SURE.get(calls.pop(0)[1], frozenset())
                    if g == '{': stack.append((frozenset(cur), bool(HALF.search(l, 0, t.start())), bool(l[:t.start()].rstrip().endswith('else') or re.search(r'else \[\[\w+\]\]\s*$', l[:t.start()])), dead)); continue
                    at, half, last, was = stack.pop(); k = len(stack)
                    if not half: dead = dead or was; continue
                    pend.setdefault(k, set()); pend[k] |= set() if dead else cur; more = re.match(r'\s*else\b', l[t.end():]); dead = was
                    if more: cur = set(at)
                    else: cur = pend.pop(k) | (set() if last else set(at))
                    continue
                if dead: continue
                while calls and calls[0][0] < t.start(): cur -= SURE.get(calls.pop(0)[1], frozenset())
                if t.group('so'): cur.discard(t.group('so'))
                elif t.group('si'): cur.discard(t.group('si'))
                elif t.group('goto'):
                    out.append((lab.get(t.group('goto')), frozenset(cur)))
                    if not cond: term = True; break
                    # what follows on the line belongs to the branch taken or not: go on with the state before the block
                    if arms: dead = not HALF.search(l, 0, t.start()); continue
                    cur = set(ins[i])
                elif g.startswith('return'):
                    rets += 1; now = {r for r in cur if r[0] != '~'}; gone |= now; left = now - skip
                    if left: found.append((at0 + i + 1, tuple(sorted(left)), l.strip()[:150]))
                    if not cond: term = True; break
                    if arms: dead = not HALF.search(l, 0, t.start()); continue
                    cur = set(ins[i])
                elif t.group('cw'):
                    cur.discard(t.group('cw'))
                elif t.group('call'):
                    c = callee(t)
                    if c in fns:
                        cur -= through.get(c.rstrip('#'), frozenset()) - {a[2:] for _, a in pairs(t)} - {p for p, _ in pairs(t)}
                        lost, kept = member(c); gone_too = SURE.get(c.rstrip('#')[-8:], frozenset())      # (a member is a call in the guest's code: garbage behind it as behind any other)
                        for p, a in pairs(t):
                            if not a.startswith('l_'): continue
                            a = a[2:]
                            if a == p and p in gone_too: cur.discard(a); continue
                            if a != p:
                                if p in asg[c]: cur.add(a)
                            elif p in lost or a in cur and p in kept: cur.add(a)
                            else: cur.discard(a)
                else: cur.add((t.group('asg') or t.group('vst') or t.group('cmp')))
            if not term:
                for _, x in calls: cur -= SURE.get(x, frozenset())
            if temps:
                for m in KEEP.finditer(b[i]): (cur.add if m.group('r') in cur else cur.discard)('~' + m.group('t'))
                hit = {t.group('so') or t.group('cw') for t in TOK.finditer(b[i])}; every = '(ctx, base' in b[i]      # (a call may write any of them)
                cur |= {'~' + t for t, r in temps.items() if every or r in hit}
            if (m := JDEF.match(b[i])) and m.group(1) in use:
                now = frozenset(cur) | snap.get(m.group(1), frozenset())
                if now != snap.get(m.group(1)):
                    snap[m.group(1)] = now
                    if ins[use[m.group(1)]] is not None: work.append(use[m.group(1)])
            if not term: out.append((i + 1, frozenset(cur)))
            for j, st in out:
                if j is None: continue
                n = st if ins[j] is None else ins[j] | st
                if n != ins[j]: ins[j] = n; work.append(j)
        return gone, found, rets

    _, bad, rets = walk(root, frozenset())
    d = {}
    for ln, r, t in bad: d.setdefault(ln, (r, t))
    return path, [(ln, *v) for ln, v in sorted(d.items())], rets
def surely_written(hot):
    """{function: the volatile registers it writes on every way through}, by batch 9's own reader of the whole program; {} without the program's text beside the copies"""
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(hot)))); here = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'batch9')
    class Plain:      # (w.py asks for renut_recomp.N.cpp; sasrt-nx has sasrt_recomp.N.cpp, a folder deeper)
        @staticmethod
        def glob(p, **k):
            a, b = os.path.split(p); b = b.replace('renut_recomp', '*_recomp'); return glob.glob(p, **k) or '_recomp' in b and (glob.glob(a + '/' + b, **k) or glob.glob(a + '/*/' + b, **k)) or []
    if not Plain.glob(root + '/app/generated/renut_recomp.*.cpp') or not os.path.exists(here + '/w.py'): return {}
    import importlib.util
    if here not in sys.path: sys.path.insert(0, here)
    spec = importlib.util.spec_from_file_location('batch9_w_for_check', here + '/w.py'); w = importlib.util.module_from_spec(spec)
    w.HOT = w.EVERY = lambda r: sorted(glob.glob(r + '/app/generated/hot/n_*.h'))
    spec.loader.exec_module(w); w.glob = Plain; live = w.Live3(root, left=True); WCOPY[:] = [w]
    if not live.F: print('copy_writeback_check: tools/batch9/w.py finds none of this program\'s functions (their files\' name?): no second look'); return {}
    # .. and (left=True) what it may leave garbage in, its results aside (rule 5313): a compiled caller reads no volatile register behind a call that may have written it, so it is lost there anyway
    names = lambda v: frozenset(x for x in w._RN if v & w._RB[x]); sure = {}
    for f in live.F:      # ('h': called by its own name, where a hook of the app may stand in for it)
        c = live.callee(f, False); sure[f] = names(c[2] | c[3]); sure['h' + f] = names(c[2] | c[3] | live.callee(f, True)[2])
    sure['*'] = names(w.R_LEFT); return sure      # (a call through a pointer)


def left(path, sure=None):
    """[(line, registers, text)] of the root copy's returns that leave a register in its local (r1, r13 aside)."""
    out = []
    for b in one(path, sure)[1]:
        if b != 'no root' and 'REX_SKIP_COPY(' not in b[2]:  # (a macro with a guard's `return` in its arguments)
            r = tuple(x for x in b[1] if x not in ('r1', 'r13'))
            if r:
                out.append((b[0], r, b[2]))
    return path, out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--hot', default=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'app', 'generated', 'hot'))
    ap.add_argument('--show', type=int, default=10)
    a = ap.parse_args()
    files = sorted(glob.glob(os.path.join(a.hot, 'n_*.h')))
    if not files:
        print('copy_writeback_check: no copies in ' + a.hot)
        return 0
    with ProcessPoolExecutor(max(1, min(10, (os.cpu_count() or 2) - 1))) as pool:
        bad = [(p, b) for p, b in pool.map(left, files, chunksize=40) if b]
    if bad:
        named = len(bad); sure = surely_written(a.hot)
        if sure:
            bad = [(p, b) for p, b in (left(p, sure) for p, _ in bad) if b]
            print('copy_writeback_check: %d copies looked at again with what the called functions surely write: %d are right' % (named, named - len(bad)))
    print('copy_writeback_check: %d copies, %d leave a register in its local at a return' % (len(files), len(bad)))
    for p, b in bad[:a.show]:
        print('  %s:%d %s: %s' % (os.path.basename(p), b[0][0], ' '.join(b[0][1]), b[0][2]))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
