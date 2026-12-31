#!/usr/bin/env python3
"""What the GPU's front end gets between two draws, counted from the command words themselves (banjo_gpu7_census writes logs/commands.bin:
for each command list its word count, then its words).

  python tools/command_census.py commands.bin [--list N] [--csv draws.csv]

By pass (the size of the targets): words a draw by kind, how many of them carry a value the GPU has already, the instructions of deko3d's
macro programs a draw (tools/tests/command_census_test.py runs those of libdeko3d.a against the counts here), and how many draws differ from the one before in nothing,
only in constants, or only in their range of indices. Words are counted, not timed: what one costs is for the console to say.
"""
import collections
import struct
import sys

KINDS = ('program', 'program state', 'vertex layout', 'vertex buffers', 'index buffer', 'constants: head', 'constants: vertex', 'constants: pixel',
         'constants: shared', 'constants: other', 'textures', 'buffer binds', 'state', 'waits', 'draw', 'other engines')
INLINE_DATA = range(0x8E4, 0x8F4)


def packets(w):
    """(method, engine, values, words) of each packet; a method that counts up is given per value by the reader."""
    i, n = 0, len(w)
    while i < n:
        h = w[i]
        kind, count, engine, method = h >> 29, h >> 16 & 0x1FFF, h >> 13 & 7, h & 0x1FFF
        if kind == 4:
            yield method, engine, (count,), 1, 0
            i += 1
        elif kind in (1, 3, 5):
            yield method, engine, w[i + 1:i + 1 + count], 1 + count, {1: 1, 3: 0, 5: 2}[kind]
            i += 1 + count
        else:
            raise SystemExit('command_census: word %d (%08x) is no packet: not a list of commands, or a piece of it is missing' % (i, h))


class Draw:
    __slots__ = ('size', 'indexed', 'prim', 'count', 'instances', 'first', 'base', 'words', 'again', 'macro', 'changed', 'pushes', 'mesh')


class Reader:
    def __init__(self):
        self.r = {}            # the 3D engine's registers
        self.cb = {}           # address -> {word: value}: what was pushed into a constant buffer
        self.bound = {}        # (stage, slot) -> address
        self.programs = {}
        self.driver = False    # the driver's constants are the chosen ones
        self.at = 0
        self.draws = []
        self.fresh()

    def fresh(self):
        self.words = collections.Counter()
        self.again = collections.Counter()
        self.macro = 0
        self.changed = set()
        self.pushes = 0

    def note(self, kind, words, again=0):
        self.words[kind] += words
        if again:
            self.again[kind] += again

    def put(self, method, value):  # whether the register had it
        had = self.r.get(method)
        self.r[method] = value
        return had == value

    def constants_kind(self, address):
        if self.driver:
            return 'textures'
        users = {s for (s, _), a in self.bound.items() if a == address}
        size = self.r.get(0x8E0, 0)
        if size in (1536, 1552, 1792):  # the shared constants' block (its size rounded up to 256 bytes)
            return 'constants: shared'
        return 'constants: vertex' if users == {0} else 'constants: pixel' if users == {4} else 'constants: other'

    def size(self):
        if self.r.get(0x487, 0) & 15:
            return '%dx%d colour' % (self.r.get(0x202, 0), self.r.get(0x203, 0))
        return '%dx%d depth' % (self.r.get(0x48A, 0), self.r.get(0x48B, 0))

    def packet(self, method, engine, values, words, step):
        if engine != 0:
            return self.note('other engines', words)
        if method >= 0xE00:
            return self.call(method, values, words)
        if method in INLINE_DATA or method == 0x8E3 and step == 2:
            if method == 0x8E3:
                self.at, values = values[0] // 4, values[1:]
            address = self.r.get(0x8E1, 0) << 32 | self.r.get(0x8E2, 0)
            kind = self.constants_kind('driver' if self.driver else address)
            held = self.cb.setdefault('driver' if self.driver else address, {})
            same = 0
            for v in values:
                same += held.get(self.at) == v
                held[self.at] = v
                self.at += 1
            self.pushes += 1
            self.note('constants: head' if kind != 'textures' else 'textures', words - len(values))
            self.note(kind, len(values), same)
            if same != len(values):
                self.changed.add(kind)
            return None
        same, kinds = 0, collections.Counter()
        for k, v in enumerate(values):
            m = method + (k if step == 1 else min(k, 1) if step == 2 else 0)
            kind = self.kind(m)
            kinds[kind] += 1
            if m == 0x8E3:
                self.at = v // 4
            if 0x8E0 <= m <= 0x8E2:
                self.driver = False
            if 0x904 <= m < 0x930 and (m - 0x904) % 8 == 0:
                stage, slot = (m - 0x904) // 8, v >> 4 & 31
                address = self.r.get(0x8E1, 0) << 32 | self.r.get(0x8E2, 0) if v & 1 else None
                had = self.bound.get((stage, slot), 0)
                self.bound[stage, slot] = address
                if had == address:
                    same += 1
                else:
                    self.changed.add('buffer binds')
                continue
            if kind == 'waits' or m in (0x68B,):
                continue
            if self.put(m, v):
                same += kind != 'constants: head'
            elif kind not in ('constants: head',):
                self.changed.add(kind)
        kind = kinds.most_common(1)[0][0] if kinds else 'state'
        self.note(kind, words, same)
        return None

    @staticmethod
    def kind(m):
        if 0x8E0 <= m <= 0x8E3 or m == 0x68B:
            return 'constants: head'
        if 0x904 <= m < 0x930:
            return 'buffer binds'
        if 0x458 <= m < 0x478 or 0x620 <= m < 0x630 or 0x700 <= m < 0x740 and (m & 3) in (0, 3):
            return 'vertex layout'
        if 0x700 <= m < 0x740 or 0x7C0 <= m < 0x7E0:
            return 'vertex buffers'
        if m in (0x5F2, 0x5F3, 0x5F4, 0x5F5, 0x5F6):
            return 'index buffer'
        if 0x800 <= m < 0x860 or m in (0x47C, 0x3D0, 0x3D1, 0x3D2, 0x3D3, 0x3D4, 0x084, 0x3C8, 0x0D8, 0x1D5, 0x489, 0x65C) or 0x490 <= m < 0x498:
            return 'program state'
        if m in (0x044, 0x378, 0x3DF, 0x3DD, 0x4A2, 0x369, 0x50A, 0x509, 0x4B2, 0x040, 0x06C):
            return 'waits'
        if m in (0x5F7, 0x586, 0x5F8, 0x585, 0x50D, 0x50E, 0x446, 0x35D, 0x35E, 0x5F9, 0x5FA, 0x5FB):
            return 'draw'
        return 'state'

    def call(self, method, v, words):
        m = method & ~1
        if m == 0xE06:
            self.driver = True
            self.at = v[0]
            self.macro += 7
            return self.note('textures', words)
        if m == 0xE08:
            stage, program = v[0], v[1]
            same = self.programs.get(stage) == program
            self.programs[stage] = program
            self.macro += 10 if same else 24 if v[4] else 21
            self.driver = self.driver and same
            for k, value in zip((0x8E0,), v[5:6]):  # (it chooses the program's own constants)
                self.r[k] = value
            if not same:
                self.changed.add('program')
            self.r[0x8E1] = self.r[0x8E2] = -1
            return self.note('program', words, words if same else 0)
        if m in (0xE00, 0xE02):
            indexed = m == 0xE02
            base = v[4] if indexed else 0
            instance = v[5] if indexed else v[4]
            self.macro += 8 * v[2] + (16 + (8 if base | instance else 0) if indexed else 10 + (5 if instance else 0))
            self.note('draw', words)
            return self.draw(indexed, v[0], v[1], v[2], v[3], base)
        self.macro += 6
        self.changed.add('state')
        return self.note('state', words)

    def draw(self, indexed, prim, count, instances, first, base):
        d = Draw()
        d.size, d.indexed, d.prim, d.count, d.instances, d.first, d.base = self.size(), indexed, prim, count, instances, first, base
        d.words, d.again, d.macro, d.changed, d.pushes = self.words, self.again, self.macro, self.changed, self.pushes
        d.mesh = (indexed, prim, count, first, base)
        self.draws.append(d)
        self.fresh()

    def plain(self, m, v):  # (banjo_gpu7_plain_draws: the registers in place of the macro; 0x5F8 starts the draw)
        if m == 0x5F8:
            self.draw(True, self.r.get(0x586, 0), v, 1, self.r.get(0x5F7, 0), self.r.get(0x50D, 0))


def relation(d, before):
    """What sets a draw apart from the one before it in the same targets."""
    if before is None or before.size != d.size:
        return 'first of its targets'
    left = {c for c in d.changed if c != 'draw'}
    constants = {c for c in left if c.startswith('constants')}
    other = left - constants
    mesh = d.mesh == before.mesh and not left & {'vertex buffers', 'index buffer', 'vertex layout'}
    if not left:
        if d.mesh == before.mesh:
            return 'the same draw again'
        if d.base == before.base and d.first == before.first + before.count and d.prim == before.prim:
            return 'the range behind, nothing else'
        return 'another range, nothing else'
    if not other:
        return 'the same mesh, other constants' if mesh else 'another range, other constants'
    if not other - {'vertex buffers', 'index buffer'}:
        return 'another mesh, the same constants' if not constants else 'another mesh, other constants'
    if not other - {'vertex buffers', 'index buffer', 'textures', 'buffer binds'}:
        return 'the same program and state, other textures'
    if 'program' not in other:
        return 'the same program, other state'
    return 'another program'


def read(data):
    lists, i = [], 0
    while i + 4 <= len(data):
        n, = struct.unpack_from('<I', data, i)
        if i + 4 + 4 * n > len(data):
            raise SystemExit('command_census: the file ends inside a list')
        lists.append(struct.unpack_from('<%dI' % n, data, i + 4))
        i += 4 + 4 * n
    return lists


def census(words):
    r = Reader()
    for method, engine, values, count, step in packets(words):
        r.packet(method, engine, values, count, step)
        if engine == 0 and method <= 0x5F8 < method + max(1, len(values) if step == 1 else 1):
            r.plain(0x5F8, values[0x5F8 - method])
    return r


def report(r, out=print):
    passes = collections.defaultdict(list)
    for d in r.draws:
        passes[d.size].append(d)
    out('%d draws; words behind the last one: %d' % (len(r.draws), sum(r.words.values())))
    ordered = sorted(passes.items(), key=lambda e: -len(e[1]))
    for size, draws in [('all', r.draws)] + ordered[:8]:
        n = len(draws)
        if not n:
            continue
        words, again = collections.Counter(), collections.Counter()
        for d in draws:
            words.update(d.words)
            again.update(d.again)
        out('\n%s: %d draws, %.1f words and %.1f macro instructions a draw, %.2f constant updates a draw, %.1f %% with a base vertex' % (
            size, n, sum(words.values()) / n, sum(d.macro for d in draws) / n, sum(d.pushes for d in draws) / n,
            100.0 * sum(d.base not in (0, -1) for d in draws) / n))
        out('  %-20s %8s %12s %14s' % ('kind', 'words', 'a draw', 'set already'))
        for k in KINDS:
            if words[k]:
                out('  %-20s %8d %12.2f %13.1f%%' % (k, words[k], words[k] / n, 100.0 * again[k] / words[k]))
        kinds, before = collections.Counter(), None
        for d in draws if size != 'all' else r.draws:
            kinds[relation(d, before)] += 1
            before = d
        for k, c in kinds.most_common():
            out('  %6d  %5.1f %%  %s' % (c, 100.0 * c / n, k))


def main():
    a = [x for x in sys.argv[1:] if not x.startswith('--')]
    opt = {sys.argv[i]: sys.argv[i + 1] for i in range(1, len(sys.argv) - 1) if sys.argv[i].startswith('--')}
    a = [x for x in a if x not in opt.values()]
    lists = read(open(a[0], 'rb').read())
    print('%d lists: %s words' % (len(lists), ', '.join(str(len(w)) for w in lists)))
    pick = int(opt['--list']) if '--list' in opt else max(range(len(lists)), key=lambda i: len(lists[i]))
    r = census(lists[pick])
    print('list %d' % pick)
    report(r)
    if '--csv' in opt:
        with open(opt['--csv'], 'w') as f:
            f.write('n,targets,indexed,prim,count,instances,first,base,words,macro,pushes,changed\n')
            for i, d in enumerate(r.draws):
                f.write('%d,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%s\n' % (i, d.size, d.indexed, d.prim, d.count, d.instances, d.first, d.base,
                                                                   sum(d.words.values()), d.macro, d.pushes, ' '.join(sorted(d.changed)).replace(',', ';')))


if __name__ == '__main__':
    main()
