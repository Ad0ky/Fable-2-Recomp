#!/usr/bin/env python3
"""The 3D engine as far as a draw's words go: its registers, deko3d's own macro programs (taken out of libnx's libdeko3d.a by running
Queue::setupEngines, which loads them into the engine) and what is written into constant buffers.

  e = Engine(programs())
  e.run(words)        a list of commands (packets of type 7, a test's own, are left out)
  e.draws             of each draw: what started it (arrays or indices), the primitive with its instance bits, the count, the first one, and
                      what has changed since the draw before in the registers and in the constant buffers
  e.steps             instructions of macro programs run
The programs' instruction set: envytools' and Ryujinx's descriptions of it (delay slots, an exit with one instruction behind it).
"""
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import a64_run  # noqa: E402

ROOT = os.environ.get('DEVKITPRO_WIN', 'C:/devkitPro')
TOOL = os.path.join(ROOT, 'devkitA64', 'bin', 'aarch64-none-elf-')
EXE = '.exe' if os.name == 'nt' else ''
M32 = 0xFFFFFFFF
START = {0x35E: 'arrays', 0x5F8: 'indices'}  # the registers whose write starts a draw
SELECT = (0x8E0, 0x8E1, 0x8E2, 0x8E3)  # the constant buffer that data goes to: no draw looks at it, every write of data chooses its own


def programs():
    """(instructions, where each of the 15 programs starts)"""
    with tempfile.TemporaryDirectory() as tmp:
        elf = os.path.join(tmp, 'setup.elf')
        name = '_ZN2dk6detail5Queue12setupEnginesEv'
        subprocess.run([TOOL + 'ld' + EXE, '-Ttext=0x10000', '-e', '0', '--unresolved-symbols=ignore-all', '-u' + name,
                        os.path.join(ROOT, 'libnx', 'lib', 'libdeko3d.a'), '-o', elf], check=True)
        img = a64_run.Image(elf, TOOL + 'objdump' + EXE)
    queue, block, stack = 0x100000, 0x400000, 0x800000
    mem = {a + k: 0 for a, n in ((queue, 0x5000), (block, 0x4000), (stack - 2048, 2048)) for k in range(n)}
    mem.update((queue + 0x4000 + 272 + i, b) for i, b in enumerate(struct.pack('<QQ', block, block + 0x3000)))
    img.run(name, mem, {0: queue}, stack)
    read = lambda a, n: int.from_bytes(bytes(mem[a + i] for i in range(n)), 'little')
    words = [read(block + 4 * i, 4) for i in range((read(queue + 0x4110, 8) - block) // 4)]
    code = start = None
    i = 0
    while i < len(words):
        h = words[i]
        kind, n, method = h >> 29, h >> 16 & 0x1FFF, h & 0x1FFF
        if kind != 4 and method == 0x45:
            code = words[i + 2:i + 1 + n]
        if kind != 4 and method == 0x47:
            start = words[i + 2:i + 1 + n]
        i += 1 if kind == 4 else 1 + n
    if not code or not start:
        sys.exit('mme_run: setupEngines loads no macro programs')
    return code, start


class Engine:
    def __init__(self, loaded):
        self.code, self.start = loaded
        self.r = {}
        self.cb = {}       # (address, byte offset) -> word
        self.draws = []
        self.steps = 0
        self.inside = None  # a draw begun
        self.touched, self.pushed = set(), set()
        self.then = {}, {}  # the registers and the constants as the draw before had them

    def changes(self):
        out = []
        for touched, now, then in ((self.touched, self.r, self.then[0]), (self.pushed, self.cb, self.then[1])):
            out.append({k: now[k] for k in touched if now[k] != then.get(k, 0)})
            then.update(out[-1])
            touched.clear()
        return out

    def started(self, kind, primitive, count, first):
        self.draws.append((kind, primitive, count, first, *self.changes()))

    def put(self, m, v):
        if 0x8E4 <= m < 0x8F4:
            at = self.r.get(0x8E1, 0) << 32 | self.r.get(0x8E2, 0), self.r[0x8E3]
            self.cb[at] = v
            self.pushed.add(at)
            self.r[0x8E3] += 4
            return
        self.r[m] = v
        if m not in SELECT:
            self.touched.add(m)
        if m == 0x586:
            assert self.inside is None, 'a draw begun inside another'
            self.inside = v
        elif m == 0x585:
            assert self.inside is not None, 'an end without a beginning'
            self.inside = None
        elif m in START:
            assert self.inside is not None, 'a draw without a beginning'
            self.started(START[m], self.inside, v, self.r.get(0x5F7 if m == 0x5F8 else 0x35D))

    def call(self, number, values):
        g, pc, at, step = [0] * 8, self.start[number], 0, 0
        queue = list(values)
        g[1] = queue.pop(0)
        ignore, leave = False, None

        def send(v):
            nonlocal at
            self.put(at, v & M32)
            at += step
        jump = None
        while True:
            w = self.code[pc]
            self.steps += 1
            here, pc = pc, pc + 1
            if jump is not None:
                pc, jump = jump, None
            op, a, b = w & 7, g[w >> 11 & 7], g[w >> 14 & 7]
            imm = (w >> 14) - (1 << 18 if w >> 31 else 0)
            out = bool(w >> 7 & 1) and not ignore
            ignore = False
            if op == 7:
                if (a != 0) == bool(w >> 4 & 1):
                    if w >> 5 & 1:
                        pc = here + imm
                    else:
                        jump, ignore = here + imm, True
                        if leave is not None:
                            return
                    continue
            else:
                src, size, dst = w >> 17 & 31, w >> 22 & 31, w >> 27 & 31
                mask = (1 << size) - 1
                if op == 0:
                    v = {0: a + b, 2: a - b, 8: a ^ b, 9: a | b, 10: a & b, 11: a & ~b, 12: ~(a & b)}[src]
                elif op == 1:
                    v = a + imm
                elif op == 2:
                    v = a & ~(mask << dst) | (b >> src & mask) << dst
                elif op == 3:
                    v = (b >> (a & 31) & mask) << dst
                elif op == 4:
                    v = (b >> src & mask) << (a & 31)
                elif op == 5:
                    v = self.r.get((a + imm) & 0xFFF, 0)
                v &= M32
                how, to = w >> 4 & 7, w >> 8 & 7

                def address(x):
                    nonlocal at, step
                    at, step = x & 0xFFF, x >> 12 & 0x3F
                keep = v
                if how in (0, 3, 5):
                    keep = queue.pop(0)
                if how in (2, 6, 7):
                    address(v)
                if how in (3, 4):  # (3: what stood there is sent, then the next value taken)
                    send(v)
                elif how == 5:
                    address(v)
                elif how == 6:
                    send(queue.pop(0))
                elif how == 7:
                    send(v >> 12 & 0x3F)
                if to:
                    g[to] = keep & M32
            if leave is not None:
                return
            if out:
                leave = True

    def run(self, words):
        i, n = 0, len(words)
        while i < n:
            h = words[i]
            kind, count, engine, m = h >> 29, h >> 16 & 0x1FFF, h >> 13 & 7, h & 0x1FFF
            if kind == 7:
                i += 1 + (h & 0xFFFF)
                continue
            assert kind in (1, 3, 4, 5), 'word %d (%08x) is no command' % (i, h)
            v = (count,) if kind == 4 else tuple(words[i + 1:i + 1 + count])
            i += 1 if kind == 4 else 1 + count
            if engine:
                continue
            if m >= 0xE00:
                self.call(m - 0xE00 >> 1, v)
                continue
            for k, x in enumerate(v):
                self.put(m + (k if kind == 1 else min(k, 1) if kind == 5 else 0), x)
