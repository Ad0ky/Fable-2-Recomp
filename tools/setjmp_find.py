#!/usr/bin/env python3
"""Port 2402 (legomovie-nx, 16bryxn, 2026-12-22; written anew): setjmp and longjmp in a dumped image by their shape, for setjmp_address and
longjmp_address in app/renut_config.toml.

Without them the generator translates the pair as it stands: longjmp puts the guest's registers back and returns to its own host caller,
not to setjmp's, and the image and script libraries that leave by it go on in a function that has ended. The CRT's setjmp stores f14 to f31
and r14 to r31 into the buffer one after the other and returns 0; longjmp loads them all back from one register. Nothing else does either:
a prologue's helpers (__savegprlr, __savefpr) store one kind only. The CRT's restore of a whole context has longjmp's shape too (Beautiful
Katamari: 827F904C, f14 at 408 of its context): only a pair that keeps every register at the same place of the buffer is one.

  python tools/setjmp_find.py [--image out/renut_image.bin] [--base 82000000] [--config app/renut_config.toml]

Prints the lines for the file; with --config, says whether it has them. Exit 1: found and not in the file, or other addresses there.
"""
import argparse
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from built_ptr_scan import sections  # noqa: E402

BLR = 0x4E800020
SAVED = frozenset(range(14, 32))
REACH = 80  # instructions from the first f14 to the last register


def find(words, first):
    """[(name, start, {register: its place in the buffer})] in a list of code words that begins at address 'first'."""
    found = []
    for name, whole, real in (('setjmp', 62, 54), ('longjmp', 58, 50)):  # std and stfd, ld and lfd
        for k, w in enumerate(words):
            if w >> 26 != real or w >> 21 & 31 != 14:
                continue
            base = w >> 16 & 31
            r, f, done = {}, {}, False
            for e in range(k, min(k + REACH, len(words))):
                i = words[e]
                if i == BLR:
                    break
                if i >> 16 & 31 != base:
                    continue
                if i >> 26 == real:
                    f.setdefault(i >> 21 & 31, i & 0xFFFF)
                elif i >> 26 == whole and i & 3 == 0:
                    r.setdefault(i >> 21 & 31, i & 0xFFFC)
                if SAVED <= r.keys() and SAVED <= f.keys():
                    done = True
                    break
            if not done or base == 1:  # (a frame of its own is no jump buffer)
                continue
            start = k  # back to the function's first instruction: what is behind a blr, a branch or padding
            while start and k - start < 40 and words[start - 1] not in (0, BLR) and not (words[start - 1] >> 26 == 18 and not words[start - 1] & 1):
                start -= 1
            place = {'r%d' % n: r[n] for n in SAVED}
            place.update({'f%d' % n: f[n] for n in SAVED})
            found.append((name, first + 4 * start, place))
    return found


def pairs(found):
    """The setjmp and longjmp entries of 'found' that agree on where each register is kept, as [(name, start)]."""
    kinds = ('setjmp', 'longjmp')
    return [(name, start) for name, start, place in found
            if any(n == kinds[name == 'setjmp'] and p == place for n, _, p in found)]


def configured(text):
    return {n: int(v, 0) for n, v in re.findall(r'^\s*(setjmp|longjmp)_address\s*=\s*(0x[0-9A-Fa-f]+|\d+)', text, re.M)}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--image', default=os.path.join(ROOT, 'out', 'renut_image.bin'))
    ap.add_argument('--base', default='82000000', type=lambda s: int(s, 16))
    ap.add_argument('--config')
    a = ap.parse_args()
    img = open(a.image, 'rb').read()
    found = []
    for name, (at, size) in sections(img).items():
        if name.startswith('.text') or name == 'BINK':
            size = min(size, len(img) - at) & ~3
            found += find(struct.unpack_from('>%dI' % (size // 4), img, at), a.base + at)
    have = configured(open(a.config, encoding='utf-8').read()) if a.config else {}
    wrong, paired = 0, pairs(found)
    for name, start in paired:
        said = '' if not a.config else '  # in the file' if have.get(name) == start else '  # NOT in the file'
        wrong += said.endswith('NOT in the file')
        print('%s_address = 0x%08X%s' % (name, start, said))
    if not paired:
        print('no pair of setjmp and longjmp: the game was linked without them')
    for name, start, _ in found:
        if (name, start) not in paired:
            print('# %08X has the shape of %s and another layout: no part of a pair' % (start, name))
    for name in ('setjmp', 'longjmp'):
        if sum(n == name for n, _ in paired) > 1:
            print('# more than one %s: the one the game calls is the one (tools/callers.py)' % name)
    return 1 if wrong else 0


if __name__ == '__main__':
    sys.exit(main())
