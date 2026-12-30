#!/usr/bin/env python3
"""Does the game's code in a linked Switch ELF fuse a multiply and an add that the game does apart? (port 2171, after unleashed-nx's
switch-fused-check.py)

A fused multiply-add rounds once, a multiply and an add round twice, so a compiler that joins the two changes the last bit of a result. GCC
does it unless it is told -ffp-contract=off, and with LTO the link needs the switch too. The base sets both; this reads the finished program and
shows whether a build really came out so.

  python tools/fused_check.py ELF GENERATED [GENERATED ...] [--hand app/src/cpu/hot/hand.txt] [--objdump PATH] [--top N]

GENERATED is the folder of generated code the ELF was built from (app/generated, with its hot/), of the same run of codegen. The listing in its
comments says which instructions the game has. What it prints:

  1. "Fused, and the game never": functions of the ELF with a fused instruction, though neither the game's function nor any it calls (they may be
     inlined, at any depth) has one, or an estimate (vrefp, vrsqrtefp, vexptefp, vlogefp: the base refines those with fused steps of its own). Each is
     a find: the compiler joined two instructions, or C++ of the port in that place fuses on purpose. Two kinds are marked and are none: a call through
     a pointer (GCC inlines the targets the profile saw most, so the instruction may be theirs), and with --hand the hand-written natives. The line
     above the list says how many functions could have shown it: they multiply and add, and have none of all that.
  2. "More than twice the game's": a list to read, no proof. Every fused single instruction of the game may stand twice in the ELF (fma_single.h: the
     single form and, behind a test, the double one), and an unrolled loop or a doubled block has more. Only functions that call none with a
     fused instruction are in it.

Exit code 1 when list 1 has a function without a mark, else 0. Not seen: a function that has both a fused instruction of the
game's and one of the compiler's; code that is not a function of the game (natives called by name, the runtime)."""
import argparse
import os
import re
import shutil
import subprocess
import sys

SCALAR = {'fmadd', 'fmadds', 'fmsub', 'fmsubs', 'fnmadd', 'fnmadds', 'fnmsub', 'fnmsubs'}
VECTOR = {'vmaddfp', 'vmaddfp128', 'vnmsubfp', 'vnmsubfp128', 'vmaddcfp', 'vmaddcfp128'}
FUSED = SCALAR | VECTOR
ESTIMATE = {'vrefp', 'vrefp128', 'vrsqrtefp', 'vrsqrtefp128', 'vexptefp', 'vexptefp128', 'vlogefp', 'vlogefp128'}
MULTIPLY = {'fmul', 'fmuls', 'vmulfp', 'vmulfp128', 'vmsum3fp128', 'vmsum4fp128'}
POINTER = {'bctrl', 'bctr'}
ADD = {'fadd', 'fadds', 'fsub', 'fsubs', 'vaddfp', 'vaddfp128', 'vsubfp', 'vsubfp128', 'vmsum3fp128', 'vmsum4fp128'}

HEAD = re.compile(r'^\S.*\b(?:\w*_)?sub_([0-9A-F]{8})\b.*\{\s*$')
LISTED = re.compile(r'^\s+// ([a-z][a-z0-9]*)\.?(?=\s)')
NAMED = re.compile(r'sub_([0-9A-F]{8})(?![0-9A-Za-z])')
ELF_HEAD = re.compile(r'^[0-9a-f]+ <(.+)>:\s*$')
ELF_FUSED = re.compile(r'^\s+[0-9a-f]+:\s+(?:fn?m(?:add|sub)|fml[as])\s')
HOT_SYMBOL = re.compile(r'\dn_([0-9A-F]{8})L')
SYMBOL = re.compile(r'(?:^|_|\d)sub_([0-9A-F]{8})(?![0-9A-F])')


class Function:
    """What the game's function has: counts of its listing, and the functions its code names."""

    def __init__(self):
        self.fused = self.estimate = self.multiply = self.add = self.pointer = 0
        self.calls = set()


def read_generated(lines, functions):
    """One generated .cpp: adds to functions (address -> Function). A leaf that is there twice (its inl_ copy) counts once."""
    f = None
    for line in lines:
        if f is None:
            m = HEAD.match(line)
            if m:
                address, f = m.group(1), Function()
            continue
        if line.startswith('}'):
            old = functions.get(address)
            if old:
                f.calls |= old.calls
                for n in ('fused', 'estimate', 'multiply', 'add', 'pointer'):
                    setattr(f, n, max(getattr(f, n), getattr(old, n)))
            f.calls.discard(address)
            functions[address] = f
            f = None
            continue
        m = LISTED.match(line)
        if m:
            op = m.group(1)
            f.fused += op in FUSED
            f.estimate += op in ESTIMATE
            f.multiply += op in MULTIPLY
            f.add += op in ADD
            f.pointer += op in POINTER
        elif 'sub_' in line and not line.lstrip().startswith('//'):
            f.calls.update(NAMED.findall(line))


def read_hot(address, text, functions):
    """One hot copy (hot/n_<address>.h): the functions it holds may be inlined into its root."""
    functions.setdefault(address, Function()).calls.update(set(re.findall(r'\bf_sub_([0-9A-F]{8})\b', text)) - {address})


def read_tree(folder, functions):
    files = sorted(n for n in os.listdir(folder) if n.endswith('.cpp'))
    for n in files:
        with open(os.path.join(folder, n), encoding='utf-8', errors='replace') as f:
            read_generated(f, functions)
    hot = os.path.join(folder, 'hot')
    for n in sorted(os.listdir(hot)) if os.path.isdir(hot) else []:
        m = re.match(r'n_([0-9A-F]{8})\.h$', n)
        if m:
            with open(os.path.join(hot, n), encoding='utf-8', errors='replace') as f:
                read_hot(m.group(1), f.read(), functions)
    return len(files)


def address_of(symbol):
    """The game's function a symbol of the ELF is a copy of, or None: sub_X, __imp__sub_X and their clones, inl_sub_X, and every part of the
    hot copy n_X (whatever function it holds, it was compiled into X's)."""
    m = HOT_SYMBOL.search(symbol) or SYMBOL.search(symbol)
    return m.group(1) if m else None


def read_objdump(lines):
    """[(symbol, address, fused instructions)] for the game's functions in 'objdump -d --no-show-raw-insn'."""
    out, now, n = [], None, 0
    for line in lines:
        if line.startswith(' '):
            if now and ELF_FUSED.match(line):
                n += 1
            continue
        m = ELF_HEAD.match(line)
        if m:
            if now:
                out.append((now, address, n))
            address = address_of(m.group(1))
            now, n = (m.group(1) if address else None), 0
    if now:
        out.append((now, address, n))
    return out


def reach(address, functions, memo):
    """What the function and all it may have inlined hold: (a fused instruction or an estimate, the same in a function called, a call through a
    pointer)."""
    if address in memo:
        return memo[address]
    seen, todo, own = {address}, [address], functions[address]
    some, below, pointer = bool(own.fused or own.estimate), False, bool(own.pointer)
    while todo and not below:
        for c in functions[todo.pop()].calls:
            if c in seen or c not in functions:
                continue
            seen.add(c)
            todo.append(c)
            pointer = pointer or bool(functions[c].pointer)
            if functions[c].fused or functions[c].estimate:
                some = below = True
    memo[address] = some, below, pointer
    return memo[address]


def compare(functions, symbols):
    """(never, more, able, unknown): the two lists of the head [(symbol, address, in the ELF, in the game, calls through a pointer)], the number of
    functions in the ELF that could have shown the first, and the symbols whose function is not in the generated tree."""
    memo, never, more, able, unknown = {}, [], [], set(), []
    for symbol, address, n in symbols:
        if address not in functions:
            unknown.append(symbol)
            continue
        f = functions[address]
        some, below, pointer = reach(address, functions, memo)
        if not some:
            if n:
                never.append((symbol, address, n, 0, pointer))
            if f.multiply and f.add and not pointer:
                able.add(address)
        elif not below and not f.estimate and n > 2 * f.fused:
            more.append((symbol, address, n, f.fused, pointer))
    never.sort(key=lambda x: (-x[2], x[0]))
    more.sort(key=lambda x: (-(x[2] - 2 * x[3]), x[0]))
    return never, more, len(able), unknown


def hand_list(path):
    """The addresses at the line starts of hand.txt."""
    with open(path, encoding='utf-8', errors='replace') as f:
        return {m.group(1).upper() for m in (re.match(r'\s*(?:0x|sub_)?([0-9A-Fa-f]{8})\b', l) for l in f) if m}


def find_objdump():
    exe = 'aarch64-none-elf-objdump'
    for d in (os.environ.get('DEVKITPRO', ''), '/opt/devkitpro'):
        p = shutil.which(exe, path=os.path.join(d, 'devkitA64', 'bin')) if d else None
        if p:
            return p
    return shutil.which(exe) or exe


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('elf')
    ap.add_argument('generated', nargs='+')
    ap.add_argument('--hand', help='hand.txt: marks the hand-written natives')
    ap.add_argument('--objdump', default=find_objdump(), help="devkitA64's aarch64-none-elf-objdump (default: $DEVKITPRO's, else the PATH's)")
    ap.add_argument('--top', type=int, default=30, help='lines printed of each list')
    a = ap.parse_args()
    functions = {}
    for g in a.generated:
        if not read_tree(g, functions):
            sys.exit('no .cpp file in ' + g)
    if not functions:
        sys.exit('no function of the game in ' + ' '.join(a.generated))
    hand = hand_list(a.hand) if a.hand else set()
    p = subprocess.Popen([a.objdump, '-d', '--no-show-raw-insn', a.elf], stdout=subprocess.PIPE, text=True, encoding='utf-8', errors='replace',
                         bufsize=1 << 20)
    symbols = read_objdump(p.stdout)
    if p.wait():
        sys.exit('objdump failed (%d)' % p.returncode)
    if not symbols:
        sys.exit('no function of the game in the ELF: is it stripped?')
    never, more, able, unknown = compare(functions, symbols)
    print('the game: %d functions, %d fused instructions in %d of them' %
          (len(functions), sum(f.fused for f in functions.values()), sum(f.fused > 0 for f in functions.values())))
    print('the ELF: %d symbols of %d functions of the game, %d fused instructions%s' %
          (len(symbols), len({s[1] for s in symbols}), sum(s[2] for s in symbols),
           '; %d symbols are not in the generated code (another tree?): %s' % (len(unknown), ', '.join(unknown[:3])) if unknown else ''))
    print('%d functions could show a joined pair: they multiply and add, with no fused instruction there or in what they call' % able)
    for title, rows in (('Fused, and the game never', never), ("More than twice the game's (to read)", more)):
        print('\n%s: %d' % (title, len(rows)))
        for symbol, address, n, own, pointer in rows[:a.top]:
            print('  %s  ELF %d, game %d  %s%s%s' % (address, n, own, symbol[:110], '  (hand-written native)' if address in hand else '',
                                                     '  (calls through a pointer)' if pointer else ''))
        if len(rows) > a.top:
            print('  ... %d more (--top)' % (len(rows) - a.top))
    return 1 if any(r[1] not in hand and not r[4] for r in never) else 0


if __name__ == '__main__':
    sys.exit(main())
