"""Port 2402 (legomovie-nx): tools/setjmp_find.py on an image with a pair, a context restore of the same shape and a prologue's helpers, and
tools/import_census.py on a small XEX, its image and a small SDK.

    python tools/tests/port_census_test.py
"""
import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import import_census  # noqa: E402
import setjmp_find  # noqa: E402

BASE, TEXT = 0x82000000, 0x1000
BLR, LI_R3_0, MFLR = 0x4E800020, 0x38600000, 0x7C0802A6
bad = []


def check(what, ok):
    if not ok:
        bad.append(what)


def run(op, regs, base, at):
    return [op << 26 | n << 21 | base << 16 | (at + 8 * k & 0xFFFF) for k, n in enumerate(regs)]


def image(words):
    head = bytearray(TEXT)
    struct.pack_into('<I', head, 0x3C, 0x80)
    struct.pack_into('<4sHHIIIHH', head, 0x80, b'PE\0\0', 0x1F2, 1, 0, 0, 0, 0, 0)
    struct.pack_into('<8sIIII', head, 0x98, b'.text', 4 * len(words), TEXT, 4 * len(words), TEXT)
    return bytes(head) + struct.pack('>%dI' % len(words), *words)


def tool(name, *args):
    p = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', name), *args], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def setjmp_part(d):
    upper = range(14, 32)
    set_ = [MFLR] + run(54, upper, 3, 0) + run(62, range(13, 32), 3, 0x98) + [LI_R3_0, BLR]
    long_ = [MFLR, 0x7C671B78] + run(50, upper, 7, 0) + run(58, range(13, 32), 7, 0x98) + [BLR]
    context = run(50, upper, 4, 0x198) + run(58, upper, 4, 0x88) + [BLR]
    helpers = run(62, upper, 1, 0xFF60) + [BLR] + run(54, upper, 12, 0xFF70) + [BLR]
    frame = [MFLR] + run(54, upper, 1, 0) + run(62, upper, 1, 0x98) + [BLR]
    words, at = [BLR], {}
    for name, code in (('context', context), ('set', set_), ('helpers', helpers), ('long', long_), ('frame', frame)):
        at[name] = BASE + TEXT + 4 * len(words)
        words += code + [0]
    path = os.path.join(d, 'i.bin')
    open(path, 'wb').write(image(words))
    found = setjmp_find.find(words, BASE + TEXT)
    check('shapes: %s' % [(n, hex(s)) for n, s, _ in found],
          sorted((n, s) for n, s, _ in found) == sorted([('setjmp', at['set']), ('longjmp', at['long']), ('longjmp', at['context'])]))
    check('the pair', sorted(setjmp_find.pairs(found)) == sorted([('setjmp', at['set']), ('longjmp', at['long'])]))
    config = os.path.join(d, 'c.toml')
    for text, code in (('setjmp_address = 0x%08X\nlongjmp_address = %d\n' % (at['set'], at['long']), 0),
                       ('setjmp_address = 0x%08X\nlongjmp_address = 0x%08X\n' % (at['set'], at['context']), 1),
                       ('# setjmp_address = 0x%08X\nlongjmp_address = 0x%08X\n' % (at['set'], at['long']), 1)):
        open(config, 'w').write(text)
        rc, out = tool('setjmp_find.py', '--image', path, '--config', config)
        check('config, exit %d for %r: %s' % (rc, text, out), rc == code and out.count('NOT in the file') == code)
    open(path, 'wb').write(image([BLR, 0] + helpers))
    rc, out = tool('setjmp_find.py', '--image', path)
    check('a game without the pair: %s' % out, rc == 0 and 'no pair' in out)


def import_part(d):
    kernel = os.path.join(d, 'sdk', 'src', 'kernel', 'xboxkrnl')
    os.makedirs(kernel)
    os.makedirs(os.path.join(d, 'app', 'src'))
    os.makedirs(os.path.join(d, 'gen'))
    names = {1: 'Real', 2: 'Fixed', 3: 'Nothing', 4: 'Var', 5: 'Raw', 7: 'Census'}
    open(os.path.join(kernel, 'export_table.inc'), 'w').write(''.join(
        'XE_EXPORT(xboxkrnl, 0x%08X, %s,   %s),\n' % (n, s, 'kVariable' if s == 'Var' else 'kFunction') for n, s in names.items()))
    open(os.path.join(kernel, 'a.cpp'), 'w').write(
        'REX_EXPORT(__imp__Real, Real_entry)\nREX_EXPORT_STUB(__imp__Fixed);\nREX_EXPORT_STUB(__imp__Census);\n'
        'extern "C" REX_FUNC(__imp__Census) {\n  REX_EXPORT_CENSUS("__imp__Census");\n}\n// __imp__Nothing is named here only\n')
    open(os.path.join(d, 'app', 'src', 'b.cpp'), 'w').write('REX_HOOK_RAW(__imp__Raw) {\n}\n')
    open(os.path.join(d, 'gen', 'x_recomp.1.cpp'), 'w').write('\t__imp__Fixed(ctx, base);\n\t__imp__Fixed(ctx, base);\n\t__imp__Real(ctx, base);\n')

    def files(records):
        """records: the words the image holds at the import records."""
        lib = struct.pack('>II', 0x28 + 4 * len(records), 0) + bytes(0x1C) + struct.pack('>HH', 0, len(records))
        lib += struct.pack('>%dI' % len(records), *[BASE + 0x40 + 4 * k for k in range(len(records))])
        strings = b'xboxkrnl.exe'.ljust(16, b'\0')
        body = struct.pack('>II', len(strings), 1) + strings + lib
        xex = struct.pack('>4s5I', b'XEX2', 0, 0, 0, 0, 1) + struct.pack('>II', 0x103FF, 0x40)
        open(os.path.join(d, 'g.xex'), 'wb').write(xex.ljust(0x40, b'\0') + struct.pack('>I', len(body) + 4) + body)
        open(os.path.join(d, 'g.bin'), 'wb').write(bytes(0x40) + struct.pack('>%dI' % len(records), *records))
        return tool('import_census.py', os.path.join(d, 'g.xex'), '--image', os.path.join(d, 'g.bin'), '--root', d, '--gen', os.path.join(d, 'gen'))

    linked = [1, 0x01000001, 2, 0x01000002, 5, 0x01000005, 7, 0x01000007]
    rc, out = files(linked + [0x30002000, 4])
    check('nothing missing: %d %s' % (rc, out), rc == 0 and out.startswith('3 here, 1 stub, 0 missing, 2 variable') and '2 calls  Fixed' in out)
    rc, out = files(linked + [3])
    check('a function without an answer: %d %s' % (rc, out), rc == 1 and '1 missing' in out and 'Nothing' in out)
    rc, out = files(linked + [0x999])
    check('an ordinal no table has: %d %s' % (rc, out), rc == 1 and 'ordinal 0x999' in out)
    rc, out = files(linked + [0xD000BEEF | 4 << 16])
    check('a variable the loader had nothing for: %d %s' % (rc, out), rc == 1 and '1 missing' in out and 'Var' in out)
    open(os.path.join(d, 'g.bin'), 'wb').write(bytes(0x44))
    rc, out = tool('import_census.py', os.path.join(d, 'g.xex'), '--image', os.path.join(d, 'g.bin'), '--root', d)
    check('another image: %d %s' % (rc, out), rc == 1 and 'outside the image' in out)


def main():
    with tempfile.TemporaryDirectory() as d:
        setjmp_part(d)
        import_part(d)
    for b in bad:
        print('NOT OK:', b)
    print('port_census_test: %s' % ('%d wrong' % len(bad) if bad else 'ok'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
