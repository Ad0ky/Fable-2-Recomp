#!/usr/bin/env python3
"""banjo-nx (2026-12-30): two DKSH caches of the same variants, program by program: how many differ, whether every program waits for its results
(tools/uam_hazards.py: no emulator shows a missing wait), and what a warp's time looks like in each.

    python tools/deko3d_cache_compare.py NEW.bin [OLD.bin] [--hazards] [--names VARIANTS.txt --glsl DIR] [--weights WEIGHTS.txt] [--top 30]

  instr   instructions, both sides of a branch; regs: registers; warps: what fits a core with them (2048 / registers in steps of 8, at most 64)
  cost    clocks of the units a warp takes (rates as the emitter's comments and the console's measurements have them)
  alone   clocks one warp needs with the core to itself: its stalls and the waits for its barriers, a fetch taking 300
  time    the larger of cost and alone / warps: the clocks a warp takes of a full core. A model to choose by, never a time.
--names: 'vs|ps_HASH id=value,...' lines (deko3d_variant_cache.py --export-variants), which shader each key is; --weights: 'HASH ms' lines (a
console's profile by shader): the sums weighted by them, and the shaders in that order. Reads caches of either version. Game data: the build tree.
"""
import argparse
import collections
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deko3d_variant_cache as dvc  # noqa: E402

EMITTER = os.path.join(dvc.ROOT, 'app', 'thirdparty', 'uam', 'mesa-imported', 'codegen', 'nv50_ir_emit_gm107.cpp')
CLASSES = {
    'tex': 'TEX TEXS TLD TLDS TLD4 TLD4S TXD TMML TXQ TXA', 'ldc': 'LDC', 'scratch': 'LDL STL',
    'mem': 'LD ST LDG STG LDS STS ATOM ATOMS RED CCTL SUREDx SULDx SUSTx', 'attr': 'ALD AST IPA ISBERD AL2P OUT PIXLD', 'mufu': 'MUFU RRO',
    'f32': 'FADD FMUL FFMA FSWZADD FADD32I FMUL32I FFMA32I', 'fcmp': 'FMNMX FSET FSETP FCMP', 'f64': 'DADD DMUL DFMA DMNMX DSET DSETP',
    'int': 'IADD IMUL IMAD XMAD ISCADD IMNMX ISET ISETP ICMP SHL SHR SHF LOP LOP3 NOT POPC BFE BFI FLO IADD3 LEA', 'conv': 'F2F F2I I2F I2I',
    'move': 'MOV SEL PRMT SHFL S2R CS2R PSETP P2R R2P CSET CSETP',
    'flow': 'BRA JMP JMX BRX CAL JCAL RET PRET SSY SYNC PBK BRK PCNT CONT EXIT KIL BAR DEPBAR SAM RAM', 'nop': 'NOP'}
CLASS_OF = {n: c for c, names in CLASSES.items() for n in names.split()}
RATE = {'tex': 16, 'ldc': 1, 'scratch': 8, 'mem': 4, 'attr': 2, 'mufu': 4, 'f32': 1, 'fcmp': 2, 'f64': 32, 'int': 1, 'conv': 4, 'move': 1, 'flow': 1, 'nop': 1}
HALF = set('IMNMX ISET ISETP ICMP SHL SHR SHF POPC BFE BFI FLO'.split())
LATENCY = {'tex': 300, 'ldc': 40, 'scratch': 40, 'mem': 150, 'attr': 20, 'mufu': 14, 'conv': 10}


def opcode_table():
    table, func = [], None
    for line in open(EMITTER, encoding='utf-8'):
        m = re.match(r'\s*CodeEmitterGM107::emit(\w+)\s*\(', line)
        if m:
            func = m.group(1)
        if 'emitInsn' not in line or func is None:
            continue
        comment = re.search(r'//\s*([A-Z][A-Z0-9]+)', line)
        for v in re.findall(r'0x[0-9a-fA-F]{8}', line):
            top = int(v, 16) >> 16
            if top:
                table.append((top, 16 - ((top & -top).bit_length() - 1), comment.group(1) if comment else func))
    table += [(0xd800, 7, 'TEXS'), (0xda00, 7, 'TLDS'), (0xd000, 7, 'TEXS'), (0xd200, 7, 'TLDS'), (0xdf00, 8, 'TLD4S')]
    return sorted(table, key=lambda e: -e[1])


TABLE, NAMES = opcode_table(), {}


def opcode(hi):
    top = hi >> 16
    if top >> 12 == 0x3:
        top &= ~0x0100
    if top not in NAMES:
        NAMES[top] = next((name for value, bits, name in TABLE if top >> (16 - bits) == value >> (16 - bits)), '?')
    return NAMES[top]


def program(dksh):
    """(stage type, registers, scratch, [(name, scheduling bits)])"""
    _, _, control, code_bytes, programs, _ = struct.unpack_from('<6I', dksh, 0)
    kind, entry, gprs, cb_offset, cb_bytes, scratch = struct.unpack_from('<6I', dksh, programs)
    code = dksh[control + entry + (0x50 if kind != 5 else 0):control + (cb_offset if cb_bytes else code_bytes)]
    rows = []
    for g in range(0, len(code) - 31, 32):
        sched = struct.unpack_from('<Q', code, g)[0]
        for i in range(3):
            lo, hi = struct.unpack_from('<II', code, g + 8 + i * 8)
            rows.append(('NOP' if lo == 0 and hi == 0 else opcode(hi), sched >> (21 * i) & 0x1fffff))
    while rows and rows[-1][0] == 'NOP':
        rows.pop()
    if rows and rows[-1][0] in ('BRA', 'JMP'):
        rows.pop()
    while rows and rows[-1][0] == 'NOP':
        rows.pop()
    return kind, gprs, scratch, rows


def stats(dksh):
    kind, regs, scratch, rows = program(dksh)
    now, ready, cost, tex = 0, [0] * 6, 0, 0
    for name, s in rows:
        cls = CLASS_OF.get(name, 'int')
        cost += 2 if name in HALF else RATE[cls]
        tex += cls == 'tex'
        stall, write, read_, wait = s & 15, s >> 5 & 7, s >> 8 & 7, s >> 11 & 63
        for b in range(6):
            if wait >> b & 1:
                now = max(now, ready[b])
        if write < 6:
            ready[write] = max(ready[write], now + LATENCY.get(cls, 20))
        if read_ < 6:
            ready[read_] = max(ready[read_], now + 8)
        now += stall
    warps = min(64, 2048 // max(24, (regs + 7) & ~7))
    return dict(kind=kind, instr=len(rows), tex=tex, regs=regs, scratch=scratch, warps=warps, cost=cost, alone=now, time=max(cost, now / warps))


KEYS = ('instr', 'tex', 'regs', 'warps', 'cost', 'alone', 'time')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('new')
    ap.add_argument('old', nargs='?')
    ap.add_argument('--hazards', action='store_true')
    ap.add_argument('--names')
    ap.add_argument('--glsl')
    ap.add_argument('--weights')
    ap.add_argument('--top', type=int, default=30)
    a = ap.parse_args()
    new, old = dvc.read_cache(a.new), dvc.read_cache(a.old) if a.old else {}
    both = [k for k in new if k in old]
    differ = [k for k in both if new[k] != old[k]]
    print(f'{len(new)} programs' + (f', {len(old)} in the old cache; {len(both)} in both: {len(differ)} differ, {len(both) - len(differ)} the same bytes; '
                                    f'{len(new) - len(both)} only in the new, {len(old) - len(both)} only in the old' if a.old else ''))
    bad = 0
    if a.hazards:
        import uam_hazards
        seen, unknown, instructions, checked = {}, 0, 0, 0
        for k, d in new.items():
            if d in seen:
                continue
            found, dead, n, strange = uam_hazards.check(d)
            seen[d] = 1
            checked, instructions, unknown = checked + 1, instructions + n, unknown + (len(strange) if hasattr(strange, '__len__') else strange)
            if found:
                bad += 1
                if bad <= 10:
                    print(f'  MISSING WAIT {k:016X}: {found[:3]}')
        print(f'waits: {checked} different programs of {len(new)} looked at, {instructions} instructions, {bad} programs with a missing wait, {unknown} unknown instructions')
    name_of = {}
    if a.names:
        texts = {}
        for line in open(a.names, encoding='utf-8'):
            stem, _, pairs = line.rstrip('\n').partition(' ')
            if stem not in texts:
                texts[stem] = open(os.path.join(a.glsl, stem + '.glsl'), 'rb').read().decode('utf-8')
            defines = ''.join('#define SPIRV_CROSS_CONSTANT_ID_%s %su\n' % tuple(p.split('=')) for p in pairs.split(',') if p)
            name_of[dvc.fnv1a64(dvc.variant_text(texts[stem], defines).encode('utf-8'))] = stem
    weights = {}
    if a.weights:
        weights = {h.upper(): float(w) for h, w in (l.split()[:2] for l in open(a.weights) if l.strip())}
    for kind, label in ((1, 'pixel'), (0, 'vertex')):
        rows = [(k, stats(new[k]), stats(old[k]) if k in old else None) for k in (name_of if name_of else new) if k in new]
        rows = [r for r in rows if r[1]['kind'] == kind and (not a.old or r[2])]
        if not rows:
            continue
        side = (1, 2) if a.old else (1,)
        print(f'{label}: {len(rows)} programs; mean ' + ', '.join(f'{x} ' + ' -> '.join(f'{sum(r[s][x] for r in rows) / len(rows):.1f}' for s in reversed(side)) for x in KEYS))
        if a.old:
            step = lambda s: (s['regs'] + 7) // 8
            print(f'  registers in steps of 8: fewer in {sum(step(r[1]) < step(r[2]) for r in rows)}, more in {sum(step(r[1]) > step(r[2]) for r in rows)}; '
                  f'time less in {sum(r[1]["time"] < r[2]["time"] for r in rows)}, more in {sum(r[1]["time"] > r[2]["time"] for r in rows)}')
        if name_of:
            by = collections.defaultdict(list)
            for r in rows:
                by[name_of[r[0]]].append(r)
            order = sorted(by, key=lambda n: -weights.get(n[3:], 0) if weights else -sum(r[1]['time'] for r in by[n]) / len(by[n]))
            mean = {n: [{x: sum(r[s][x] for r in by[n]) / len(by[n]) for x in KEYS} for s in side] for n in by}
            if weights:
                total = sum(weights.get(n[3:], 0) for n in by)
                if total:
                    for x in KEYS:
                        v = [sum(weights.get(n[3:], 0) * mean[n][i][x] for n in by) / total for i in range(len(side))]
                        print(f'  weighted {x}: ' + ' -> '.join(f'{y:.1f}' for y in reversed(v)))
                    if a.old:
                        print(f'  weighted time, each shader by its own: {100 * sum(weights.get(n[3:], 0) * (mean[n][0]["time"] / mean[n][1]["time"] - 1) for n in by) / total:+.1f} %')
            for n in order[:a.top]:
                print(f'   {n} {weights.get(n[3:], 0):7.3f}  {len(by[n]):3} variants  ' + '  '.join(f'{x} ' + '->'.join(f'{m[x]:.0f}' for m in reversed(mean[n])) for x in KEYS))
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
