#!/usr/bin/env python3
"""Port 2120 (pgr4-nx, 2026-12-29): tools/find_wrong_copy.py against a make-believe program that obeys the list file and "draws" the fault whenever its wrong copy is on. The tool never knows which copy that is;
the pictures say it, and `name` spells it. Also: a list the program would read half written never stands there (it ends with ';' and is moved into place), and nothing is off at the end.

    python tools/tests/find_wrong_copy_test.py
"""
import contextlib, importlib.util, io, os, re, sys, tempfile, threading, time

HERE = os.path.dirname(os.path.abspath(__file__)); spec = importlib.util.spec_from_file_location('fwc', os.path.join(HERE, '..', 'find_wrong_copy.py')); t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
IDS = ['82%06X' % (0x1000 + 0x90 * n) for n in range(21)]; bad = []


def search(d, wrong, *more):
    lst, shots, out, ids = (os.path.join(d, x) for x in ('list.txt', 'shots', 'out', 'ids.txt')); os.makedirs(shots); open(ids, 'w').write('\n'.join(IDS)); stop = threading.Event()

    def program():
        n = 0
        while not stop.is_set():
            try: text = open(lst).read()
            except OSError: text = ''
            if text:
                if text[-1] != ';': bad.append('a list without its end')
                off = {m[1] for m in re.finditer(r'(\w{8})-(\w{8})', text) if int(m[2], 16) == int(m[1], 16) + 4}; n += 1
                with open('%s/%05d.tmp' % (shots, n), 'w') as f: f.write('right' if wrong in off else 'WRONG')
                os.replace('%s/%05d.tmp' % (shots, n), '%s/%05d.png' % (shots, n))
            time.sleep(0.01)
    p = threading.Thread(target=program); p.start()
    with contextlib.redirect_stdout(io.StringIO()) as said: t.main(['run', lst, shots, out, '0.05', '0.12', '--in', ids, *more])
    stop.set(); p.join(); see = {f[:-4]: open(os.path.join(out, f)).read() for f in os.listdir(out) if f.endswith('.png')}
    if 'NO PICTURE' in said.getvalue(): bad.append('a step without a picture')
    if open(lst).read() != ';': bad.append('something is still off at the end')
    if (see['00_on'], see['01_off'], see['02_on']) != ('WRONG', 'right', 'WRONG'): bad.append('the first three pictures: %s' % see)
    pattern = ''
    for k in range(5):
        one, zero = (next(v for n, v in see.items() if n.endswith('bit%02d_%doff' % (k, b))) for b in (1, 0))
        if {one, zero} != {'right', 'WRONG'}: bad.append('bit %d: %s, %s' % (k, one, zero))
        pattern += '1' if one == 'right' else '0'
    with contextlib.redirect_stdout(io.StringIO()) as said: t.main(['name', out, pattern])
    if said.getvalue().strip() != 'sub_' + wrong: bad.append('%s was named for %s' % (said.getvalue().strip(), wrong))


for wrong, more in ((IDS[0], ()), (IDS[13], ()), (IDS[20], ('--off-first',))):
    with tempfile.TemporaryDirectory() as d: search(d, wrong, *more)
if t.names(IDS, '1?0??') != [i for n, i in enumerate(IDS) if n & 1 and not n & 4]: bad.append('a pattern with places that cannot be told')
if t.names(IDS, '111') != [IDS[7]]: bad.append('a number beyond the pattern')
print('\n'.join(['FAIL: ' + b for b in bad]) or 'find_wrong_copy_test: ok'); sys.exit(1 if bad else 0)
