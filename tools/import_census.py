#!/usr/bin/env python3
"""Port 2402 (legomovie-nx, 16bryxn, 2026-12-22; written anew): what a game imports from the kernel and XAM, and what the SDK has for it.

  python tools/import_census.py <default.xex> [--image out/renut_image.bin] [--gen app/generated] [--all]

For each import by name (the SDK's export tables): 'here' (a function of the SDK or the app), 'stub' (it answers a fixed value and logs), or
'missing' (no table names it, or nothing answers it: a call ends the game). Variables are counted apart: the loader fills them. With the
generated code the stubs and the missing ones come with the number of places that call them, the most first: what is called and only
stubbed is what to read before the first run. Exit 1: one is missing.

The image is the one a run writes after loading, so its variables hold addresses already: they are only counted, but for the ones the SDK has
nothing for, which the loader marks (0xD000BEEF with the ordinal in it, xex_module.cpp).
"""
import argparse
import collections
import glob
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TABLE = re.compile(r'^\s*XE_EXPORT\((\w+),\s*(0x[0-9A-Fa-f]+),\s*(\w+),\s*(\w+)\)', re.M)
HERE = re.compile(r'\b(?:REX_EXPORT|REX_HOOK|REX_HOOK_RAW|REX_FUNC|XBOXKRNL_EXPORT|XAM_EXPORT)\(\s*__imp__(\w+)')
STUB = re.compile(r'^\s*REX_(?:EXPORT_)?STUB\w*\(\s*__imp__(\w+)', re.M)
CALL = re.compile(r'\b__imp__(\w+)\(ctx, base\)')


def tables(root):
    """{(module without its ending, ordinal): (name, is a variable)}"""
    t = {}
    for path in glob.glob(os.path.join(root, 'sdk', 'src', 'kernel', '*', 'export_table.inc')):
        for module, ordinal, name, kind in TABLE.findall(open(path, encoding='utf-8', errors='replace').read()):
            t[module, int(ordinal, 16)] = (name, kind == 'kVariable')
    return t


def answers(root):
    """(names a function answers, names a stub answers)"""
    here, stub = set(), set()
    for base in ('sdk/src', 'app/src'):
        for path in glob.glob(os.path.join(root, base, '**', '*.cpp'), recursive=True):
            text = open(path, encoding='utf-8', errors='replace').read()
            if '__imp__' in text:
                here.update(HERE.findall(text))
                stub.update(STUB.findall(text))
    return here, stub - here


def imports(xex, image, base):
    """[(module, ordinal, state)] of the import records of an XEX, each import once (a function has a second record, its thunk): state is ''
    for a record as it was linked, 'filled' for a variable the loader gave an address, 'marked' for one it knew nothing for."""
    if xex[:4] != b'XEX2':
        sys.exit('no XEX2 file')
    out = []
    for i in range(struct.unpack_from('>I', xex, 20)[0]):
        key, at = struct.unpack_from('>II', xex, 0x18 + 8 * i)
        if key != 0x000103FF:
            continue
        strings, libraries = struct.unpack_from('>II', xex, at + 4)
        names = [n.decode('latin-1') for n in xex[at + 12:at + 12 + strings].split(b'\0') if n]
        o = at + 12 + strings
        for _ in range(libraries):
            size, = struct.unpack_from('>I', xex, o)
            name, count = struct.unpack_from('>HH', xex, o + 0x24)
            for r in struct.unpack_from('>%dI' % count, xex, o + 0x28):
                if not base <= r <= base + len(image) - 4:
                    sys.exit('record %08X lies outside the image: another game\'s, or another --base' % r)
                w, = struct.unpack_from('>I', image, r - base)
                module = names[name].rsplit('.', 1)[0]
                if w >> 24 == 0:
                    out.append((module, w & 0xFFFF, ''))
                elif w >> 28 == 0xD and w & 0xFFFF == 0xBEEF:
                    out.append((module, w >> 16 & 0xFFF, 'marked'))
                elif w >> 24 != 1:
                    out.append((module, None, 'filled'))
            o += size
    return out


def calls(gen):
    n = collections.Counter()
    for path in glob.glob(os.path.join(gen, '*_recomp.*.cpp')):
        n.update(CALL.findall(open(path, encoding='utf-8', errors='replace').read()))
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('xex')
    ap.add_argument('--image', default=os.path.join(ROOT, 'out', 'renut_image.bin'))
    ap.add_argument('--base', default='82000000', type=lambda s: int(s, 16))
    ap.add_argument('--gen', help='the generated code, for the calls')
    ap.add_argument('--root', default=ROOT)
    ap.add_argument('--all', action='store_true', help='the ones that are here too')
    a = ap.parse_args()
    table, (here, stub) = tables(a.root), answers(a.root)
    called = calls(a.gen) if a.gen else None
    rows = collections.defaultdict(list)
    for module, ordinal, state in imports(open(a.xex, 'rb').read(), open(a.image, 'rb').read(), a.base):
        if state == 'filled':
            rows['variable'].append('(filled)')
            continue
        name, variable = table.get((module, ordinal), ('%s ordinal 0x%X' % (module, ordinal), False))
        kind = 'missing' if state == 'marked' else 'variable' if variable else 'here' if name in here else 'stub' if name in stub else 'missing'
        rows[kind].append(name)
    print(', '.join('%d %s' % (len(rows[k]), k) for k in ('here', 'stub', 'missing', 'variable')))
    for kind in ('missing', 'stub') + (('here', 'variable') if a.all else ()):
        for name in sorted(rows[kind], key=lambda n: (-(called[n] if called else 0), n)):
            print('%-8s %s%s' % (kind, '%4d calls  ' % called[name] if called is not None else '', name))
    return 1 if rows['missing'] else 0


if __name__ == '__main__':
    sys.exit(main())
