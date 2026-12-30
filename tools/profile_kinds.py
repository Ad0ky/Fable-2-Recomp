#!/usr/bin/env python3
"""Port 2116 (banjo-nx, 2026-12-29): a run's CPU by core, thread, kind of code (machine, native, host) and function, for a game whose generated
functions have names (profile_run_breakdown.py knows sub_<ADDRESS> only, and takes reports from 25 fps on).

    python tools/profile_kinds.py RUN_FOLDER ELF OUT.md FROM-TO [functions a thread, 14]

RUN_FOLDER holds rex_profile.log of a run with switch_profile_stacks = true; FROM-TO: seconds since the profile's start. ELF: the very
build that ran, unstripped. Kinds:
  machine  the game's PowerPC code, recompiled: a function X that shares its address with __imp__X (the generated body), and the
           specialised copies of hot ones (banjo::hot::n_..)
  native   hand-written code in the place of a game function: X at another address than __imp__X (a hook), the copies of the functions in
           app/src/cpu/hot/hand.txt, and the natives of the game's Direct3D library (renut::gpu::native)
  host     the port's own: renderer, graphics library and driver calls, system layer (rex::), C library and the console's calls
Inlined code counts for the function it was inlined into. Samples are of the CPU's program counter: waiting is not in them."""
import bisect
import collections
import os
import re
import subprocess
import sys

run, elf, outp, span = sys.argv[1:5]
top = int(sys.argv[5]) if len(sys.argv) > 5 else 14
t_from, t_to = map(float, span.split('-'))
HERE = os.path.dirname(os.path.abspath(__file__))
NM = os.environ.get('DEVKITA64_NM', 'C:/devkitPro/devkitA64/bin/aarch64-none-elf-nm.exe')
first, at = {}, collections.defaultdict(list)
for line in subprocess.run([NM, '-n', '-C', '--defined-only', elf], capture_output=True, text=True, errors='replace').stdout.splitlines():
    p = line.split(' ', 2)
    if len(p) == 3 and p[1] in 'tTwW':
        a = int(p[0], 16)
        first.setdefault(p[2], a)
        at[a].append(p[2])
addrs = sorted(at)
generated = {n[7:] for n in first if n.startswith('__imp__') and n[7:] in first}
hooked = {n for n in generated if first[n] != first['__imp__' + n]}
# (banjo-nx, 2026-12-30: a function with the memory predictor's hints is built beside its original too, and is the game's own code all the same)
hinted, rules = set(), os.path.join(HERE, '..', 'app', 'src', 'cpu', 'hot', 'prefetch_ahead.txt')
if os.path.exists(rules):
    hinted = set(re.findall(r'(?m)^[0-9A-F]{8} .*# (sub_[0-9A-F]{8})\b', open(rules, encoding='utf-8').read()))
hand = set()
for line in open(os.path.join(HERE, '..', 'app', 'src', 'cpu', 'hot', 'hand.txt'), encoding='utf-8'):
    w = line.split('#')[0].split()
    if w:
        hand.add('sub_' + w[0] if re.fullmatch('[0-9A-F]{8}', w[0]) else w[0])


def bare(n):
    """the name without its arguments, (anonymous namespace) and a return type"""
    n = n.replace('(anonymous namespace)::', '')
    n = re.sub(r' \[clone [^\]]*\]', '', n)
    d, out = 0, ''
    for ch in n:
        if ch == '(' and d == 0:
            break
        d += (ch == '<') - (ch == '>')
        out += ch
    return re.sub(r'^(?:void|bool|auto|unsigned int|unsigned long|int) ', '', out).strip()


def classify(names):
    """(kind, group, label) of the function at one address"""
    for n in names:
        m = re.search(r'banjo::hot::n_\w+::f_(\w+)<', n) or re.search(r'banjo::hot::n_(\w+)::', n)
        if m:
            f = m[1] if m[1] in generated else 'sub_' + m[1]
            return ('native', 'hand-written copy', f) if f in hand else ('machine', 'specialised copy', f)
        if 'banjo::hand::' in n[:60]:
            return 'native', 'hand-written copy', bare(n)
    for n in names:
        b = re.sub(r'\.(?:part|constprop|isra|cold|lto_priv)[.\w]*$', '', n)
        if b.startswith('__imp__') and b[7:] in generated:
            return 'machine', 'recompiled', b[7:]
        if b in hooked:
            return ('machine', 'recompiled, with predictor hints', b) if b in hinted else ('native', 'replaces a game function', b)
        if b in generated or re.match(r'(inl_)?sub_[0-9A-F]{8}', b):
            return 'machine', 'recompiled', b
    b = bare(names[0])
    if 'renut::gpu::native::' in b:
        return 'native', 'the game\'s Direct3D library', b
    for pat, g in ((r'renut::|banjo::renut_gpu|plume::', 'renderer'), (r'dk::|dk[A-Z]|nv[A-Z:]|nv::|Deko|_ZN2nv', 'deko3d / driver'),
                   (r'rex::audio|banjo_reverb|audout|swr_|av_|ff_|xma', 'audio'), (r'rex::|Rex|banjo::|me::', 'system layer'),
                   (r'svc|__sync|mutex|cond|rwlock|thread', 'console calls and locks'),
                   (r'mem|str|malloc|free|_malloc|_free|std::|operator|__aarch64', 'C / C++ library')):
        if re.match(pat, b):
            return 'host', g, b
    return 'host', 'other', b


known = {}


def lookup(off):
    i = bisect.bisect_right(addrs, off) - 1
    if i < 0:
        return 'host', 'outside the program', '?'
    a = addrs[i]
    if a not in known:
        known[a] = classify(at[a])
    return known[a]


text = open(os.path.join(run, 'rex_profile.log'), encoding='utf-8', errors='replace').read()
t = 0.0
seconds = frames = 0.0
core = collections.Counter()
T = {}
for rep in re.split(r'(?m)^(?===== )', text)[1:]:
    m = re.match(r'==== ([\d.]+) s .*?game ([\d.]+) fps', rep)
    s, fps = float(m[1]), float(m[2])
    a, t = t, t + s
    if a < t_from or t > t_to:
        continue
    seconds += s
    frames += s * fps
    idle = re.search(r'cores idle: (.*)', rep)
    for c, v in re.findall(r'(\d): ([\d.]+)%', idle[1] if idle else ''):
        core[int(c)] += s * (100 - float(v)) / 100
    for block in re.split(r'(?m)^(?=-- thread )', rep)[1:]:
        m = re.match(r'-- thread (\d+) "([^"]*)": CPU ([\d.]+)% \| priority (\w+), preferred core (-?\d+), mask (\w+)', block)
        if not m:
            continue
        name = re.sub(r' \((F8|F).*$', '', m[2])
        d = T.setdefault((name, m[1]), dict(cpu=0.0, prio=m[4], mask=int(m[6], 16), pcs=collections.Counter()))
        d['cpu'] += s * float(m[3]) / 100
        for off, n in re.findall(r'(?m)^\s+[\d.]+%\s+pc image\+0x([0-9a-f]+) x(\d+)', block):
            d['pcs'][int(off, 16)] += int(n)
if not frames:
    sys.exit('profile_kinds: no reports in that stretch')
ms = lambda sec: 1000 * sec / frames
out = []
W = out.append
W(f'{seconds:.0f} s, {frames / seconds:.2f} frames a second, {1000 * seconds / frames:.1f} ms a frame\n')
W('| Core | busy | ms a frame |\n|---|---|---|')
for c in sorted(core):
    W(f'| {c} | {100 * core[c] / seconds:.0f} % | {ms(core[c]):.1f} |')
W('\n| Thread | cores, priority | ms a frame | machine | native | host | samples |\n|---|---|---|---|---|---|---|')
total = collections.Counter()
groups = collections.Counter()
detail = []
for (name, tid), d in sorted(T.items(), key=lambda x: -x[1]['cpu']):
    v = ms(d['cpu'])
    if v < 0.25:
        continue
    n = sum(d['pcs'].values())
    k, f = collections.Counter(), collections.Counter()
    for off, c in d['pcs'].items():
        e = lookup(off)
        k[e[0]] += c
        f[e] += c
        groups[e[:2]] += v * c / n
    for x in k:
        total[x] += v * k[x] / n
    total['all'] += v
    where = ','.join(str(i) for i in range(4) if d['mask'] >> i & 1)
    cell = lambda x: f'{v * k[x] / n:.2f}' if n and k[x] else '-'
    W(f"| {name} | {where}, {d['prio']} | {v:.2f} | {cell('machine')} | {cell('native')} | {cell('host')} | {n} |")
    detail.append((name, v, n, f))
W(f"| **all** | | **{total['all']:.1f}** | **{total['machine']:.1f}** | **{total['native']:.1f}** | **{total['host']:.1f}** | |")
W('\n| Kind | what | ms a frame |\n|---|---|---|')
for (k, g), v in sorted(groups.items(), key=lambda x: -x[1]):
    if v >= 0.05:
        W(f'| {k} | {g} | {v:.2f} |')
for name, v, n, f in detail:
    if not n:
        continue
    W(f'\n### {name}: {v:.1f} ms a frame\n\n| ms a frame | % | kind | function |\n|---|---|---|---|')
    for (k, g, label), c in f.most_common(top):
        W(f'| {v * c / n:.2f} | {100 * c / n:.1f} | {k} ({g}) | `{label[:110]}` |')
    rest = n - sum(c for _, c in f.most_common(top))
    W(f'| {v * rest / n:.2f} | {100 * rest / n:.1f} | | the other {max(0, len(f) - top)} functions |')
open(outp, 'w', encoding='utf-8', newline='\n').write('\n'.join(out) + '\n')
print('\n'.join(out[:45]))
