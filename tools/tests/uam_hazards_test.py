#!/usr/bin/env python3
"""banjo-nx (2026-12-30): tools/uam_hazards.py sees every source register of a texture instruction. Small programs of an interpolant into each register a
fetch reads, waited for or not: the check says so for exactly the ones that do not wait. The encodings are the ones uam's emitter writes (its base words
are cut out of nv50_ir_emit_gm107.cpp, so a changed one fails here).

    python tools/tests/uam_hazards_test.py
"""
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import uam_hazards as h

emitter = open(os.path.join(ROOT, 'app', 'thirdparty', 'uam', 'mesa-imported', 'codegen', 'nv50_ir_emit_gm107.cpp'), encoding='utf-8').read()


def words(function):
    body = emitter[emitter.index(f'CodeEmitterGM107::{function}()\n'):]
    body = body[:body.index('\n}\n')]
    return [int(x, 16) << 32 for x in re.findall(r'0x[0-9a-f]{8}', body)]


def fetches():
    """(text, the word without registers, registers read from the first field on, from the second on), counted here from the emitter's rules."""
    for base in words('emitTEXS'):
        top = base >> 56
        if top in (0xd0, 0xd8):  # x y / x y + level or value / layer x y / x y z ...
            for target, (n, m) in enumerate(((1, 0), (1, 1), (1, 1), (2, 1), (2, 1), (2, 2), (2, 1), (2, 1), (2, 1), (2, 2), (2, 1), (2, 1), (2, 1), (2, 2))):
                yield f'TEXS target {target}', base | target << 53, n, m
        elif top in (0xd2, 0xda):
            for target, n, m in ((0, 1, 0), (1, 1, 1), (2, 1, 1), (4, 2, 1), (5, 2, 1), (6, 2, 1), (7, 2, 1), (8, 1, 2), (12, 2, 2)):
                yield f'TLDS target {target}', base | target << 53, n, m
        else:
            for value in (0, 1):
                for offsets in (0, 1):
                    n = 2 + value + offsets
                    yield f'TLD4S {value}{offsets}', base | value << 50 | offsets << 51, 1 if n == 2 else 2, 1 if n < 4 else 2
    shapes = [(dim, array) for dim in range(4) for array in (0, 1) if not (dim == 2 and array)]
    for name, low_bits in (('emitTEX', (37, 55)), ('emitTLD', None), ('emitTLD4', None), ('emitTMML', None), ('emitTXD', None)):
        handle, bound = words(name)[:2]
        for base, has_handle in ((handle, 1), (bound, 0)):
            for dim, array in shapes:
                n, word = min(dim + 1, 3) + array, base | dim << 29 | array << 28
                if name == 'emitTEX':
                    at = 36 if has_handle else 54
                    for mode in range(4):  # (0 no level, 1 level zero, 2 a bias, 3 a level)
                        for value in (0, 1):
                            for offsets in (0, 1):
                                yield f'TEX {mode}{value}{offsets}', word | mode << (at + 1) | value << 50 | offsets << at, n, has_handle + (mode > 1) + value + offsets
                elif name == 'emitTLD':
                    for bits in range(8):
                        yield f'TLD {bits}', word | (bits & 1) << 55 | (bits >> 1 & 1) << 50 | (bits >> 2) << 35, n, has_handle + bin(bits).count('1')
                elif name == 'emitTLD4':
                    at = 36 if has_handle else 54
                    for value in (0, 1):
                        for offsets in (0, 1, 2):
                            yield f'TLD4 {value}{offsets}', word | value << 50 | offsets << at, n, has_handle + value + offsets
                elif name == 'emitTMML':
                    yield 'TMML', word, n, has_handle
                else:
                    yield 'TXD', word, has_handle + n, 2 * min(dim + 1, 3)


def program(slots):
    """A DKSH of a pixel program: [(word, control bits)], then the branch to itself."""
    slots = slots + [(0xe2400fffff87000f, 0x7ff)]
    slots += [(0x50b0000000070f00, 0x7e0)] * (-len(slots) % 3)
    code = b''
    for i in range(0, len(slots), 3):
        code += struct.pack('<4Q', sum(c << 21 * k for k, (_, c) in enumerate(slots[i:i + 3])), *(w for w, _ in slots[i:i + 3]))
    return struct.pack('<4s5I', b'DKSH', 24, 64, 0, 24, 1) + struct.pack('<2I', 1, 0).ljust(40, b'\0') + bytes(0x50) + code  # (the program header at 24, the code at 64)


CONTROL = lambda stall, write=7, read=7, wait=0: stall | 1 << 4 | write << 5 | read << 8 | wait << 11
IPA = lambda register: (0xe043ff8000070000 & ~0xff) | 0xff00 | 0xff << 20 | 0xff << 39 | register  # (its result comes through a barrier)
EXIT = (0xe30000000007000f, CONTROL(15))


def main():
    bad = looked = planted = found = 0
    texts = set()
    for text, word, n, m in fetches():
        texts.add(text.split()[0])
        first, second = 8, 16
        word = word & ~(0xff | 0xff << 8 | 0xff << 20) | 7 << 16 | 40 | first << 8 | second << 20
        word |= 0xff << 28 if text.split()[0] in ('TEXS', 'TLDS', 'TLD4S') else 1 << 31  # (no second result; one component)
        reads = {first + k for k in range(n)} | {second + k for k in range(m)}
        for register in range(6, 24):
            for waits in (0, 1):
                slots = [(IPA(register), CONTROL(2, write=3)), (word, CONTROL(2, write=1, wait=8 if waits else 0)), EXIT]
                got, _, count, unknown = h.check(program(slots))
                want = register in reads and not waits
                planted, found = planted + want, found + (want and any(x[1] == 'raw' and x[2] == ('r', register) for x in got))
                looked += 1
                if bool(got) != want or unknown or count != 3:
                    bad += 1
                    if bad <= 8:
                        print('FAIL ', text, f'{word:016x}', 'register', register, 'waits' if waits else 'does not wait', got, 'unknown', unknown)
    kinds = {'TEXS', 'TLDS', 'TLD4S', 'TEX', 'TLD', 'TLD4', 'TMML', 'TXD'}
    bad += texts != kinds
    print(f'{looked} programs with {len(texts)} kinds of fetches: {bad} wrong; missing waits planted {planted}, found {found}')
    print('uam_hazards_test:', 'FAILED' if bad else 'ok')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
