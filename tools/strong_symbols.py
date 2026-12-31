#!/usr/bin/env python3
"""Port 2403 (legomovie-nx, 16bryxn, 2026-12-22; written anew): what a build's own objects put in the place of generated functions.

The generated functions are weak, so any strong function of the same name takes the game's place at the link and nothing says so. A hook left
on from the game the base was written for then runs in a new one wherever an address happens to be a function there too. hook_collisions.py
looks for the macros in app/src; this reads the objects, so it also sees what a macro of another name, a named hook (the CRT's and the
libraries' functions the generator names) or the SDK defines, and nothing that an #if leaves out.

  python tools/strong_symbols.py [--build app/out/pc] [--known app/config/strong_symbols.txt] [--write]

Without a list every replaced function is printed by object. --write puts them into the list, to be read through once: each has to be this
game's. With a list only what it does not hold is printed, and what it holds and the build no longer has. Exit 1: there is something to look
at; 2: no generated object with weak functions in the folder (not built, or an LTO build: use the PC's).
"""
import argparse
import collections
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CHUNK = 64


def defined(nm, objects):
    """(object, kind letter, symbol) of what the objects define."""
    for i in range(0, len(objects), CHUNK):
        p = subprocess.run([nm, '--defined-only', '--print-file-name', *objects[i:i + CHUNK]], capture_output=True, text=True, errors='replace')
        if p.returncode:
            sys.exit('%s: %s' % (nm, p.stderr.strip()[-300:]))
        for line in p.stdout.splitlines():
            part = line.rsplit(' ', 2)
            if len(part) == 3 and len(part[1]) == 1:
                yield part[0].rsplit(':', 1)[0], part[1], part[2]


def replaced(nm, build):
    """({symbol: [objects]} of the strong definitions of what the generated objects define weak, how many weak ones there are)"""
    objects = [p for end in ('o', 'obj') for p in glob.glob(os.path.join(glob.escape(build), '**', '*.' + end), recursive=True)]
    generated = [p for p in objects if '/generated/' in p.replace(os.sep, '/')]
    weak = {name for _, kind, name in defined(nm, generated) if kind in 'WV'}
    out = collections.defaultdict(list)
    for path, kind, name in defined(nm, sorted(set(objects) - set(generated))):
        if name in weak and kind.isupper() and kind not in 'WVU':
            out[name].append(os.path.relpath(path, build).replace(os.sep, '/'))
    return out, len(weak)


def read_list(path):
    if not os.path.exists(path):
        return set()
    return {line.split('#')[0].strip() for line in open(path, encoding='utf-8')} - {''}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--build', default=os.path.join(ROOT, 'app', 'out', 'pc'))
    ap.add_argument('--known')
    ap.add_argument('--write', action='store_true')
    ap.add_argument('--nm', default=shutil.which('llvm-nm') or 'C:/devkitPro/msys2/clang64/bin/llvm-nm.exe')
    a = ap.parse_args()
    if a.write and not a.known:
        ap.error('--write needs --known')
    found, weak = replaced(a.nm, a.build)
    if not weak:
        print('no weak generated function in the objects of ' + a.build)
        return 2
    if a.write:
        with open(a.known, 'w', encoding='utf-8', newline='\n') as f:
            f.write('# tools/strong_symbols.py: hooks in the place of generated functions, each meant for this game\n')
            f.writelines('%s  # %s\n' % (name, ' '.join(found[name])) for name in sorted(found))
        print('%d written to %s' % (len(found), a.known))
        return 0
    known = read_list(a.known) if a.known else set()
    new, gone = sorted(set(found) - known), sorted(known - set(found))
    by_object = collections.defaultdict(list)
    for name in new:
        for path in found[name]:
            by_object[path].append(name)
    for path in sorted(by_object):
        print('%s: %s' % (path, ' '.join(by_object[path])))
    if gone:
        print('in the list and not in the build: ' + ' '.join(gone))
    print('%d of %d weak generated functions replaced, %d to look at, %d gone' % (len(found), weak, len(new), len(gone)))
    return 1 if new or gone else 0


if __name__ == '__main__':
    sys.exit(main())
